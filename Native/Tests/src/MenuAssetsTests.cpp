#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Boot/SessionLive.hpp"
#include "Content/DataStore.hpp"
#include "Content/SaveScreenAssets.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Files.hpp"
#include "Menu/FilesLiveState.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/MenuSessionRestore.hpp"
#include "Render/TexturePagesLive.hpp"
#include "Save/MemoryCard/GameFilesLive.hpp"
#include "Save/MemoryCard/SaveImage.hpp"
#include "Save/MenuAssets.hpp"
#include "Save/MenuAssetsLive.hpp"
#include "Title/SaveFiles.hpp"

using VS::Legacy::LoadImage;
using VS::Legacy::RECT;
using VS::Legacy::setRECT;
using VS::Legacy::StoreImage;

namespace {
using VS::Save::MemoryCard::InitializeMenuResourcesStep;
using VS::Save::MemoryCard::InitializeResourcesStep;
using VS::Save::MemoryCard::MenuAssetHost;
using VS::Save::MemoryCard::MenuAssetLoad;
using VS::Save::MemoryCard::MenuAssetMisuse;
using VS::Save::MemoryCard::MenuAssetOwner;
using VS::Save::MemoryCard::MenuAssetPhase;
using VS::Save::MemoryCard::ReleaseMenuResources;
using VS::Save::MemoryCard::ReleaseResources;

class RecordingAssets final : public MenuAssetHost {
 public:
  std::vector<std::string> calls;
  std::vector<MenuAssetMisuse> misuse;
  bool loaded = false;
  bool allocates = true;

  void ReserveTexturePages() override { calls.emplace_back("reserve"); }
  void RetireTexturePages() override { calls.emplace_back("retire"); }
  bool AllocateAssets(MenuAssetOwner owner) override {
    calls.emplace_back(owner == MenuAssetOwner::kDataMenu ? "allocate:menu"
                                                          : "allocate:title");
    return allocates;
  }
  void FreeAssets() override { calls.emplace_back("free"); }
  void RequestImage() override { calls.emplace_back("request:image"); }
  void RequestText() override { calls.emplace_back("request:text"); }
  bool RequestLoaded() const override { return loaded; }
  void ReleaseRequest() override { calls.emplace_back("release-request"); }
  void UploadImage() override { calls.emplace_back("upload"); }
  void SetSoftResetEnabled(bool enabled) override {
    calls.emplace_back(enabled ? "soft-reset:on" : "soft-reset:off");
  }
  void ReportMisuse(MenuAssetMisuse kind) override { misuse.push_back(kind); }
};

// Runs a begun load to completion with each disc read arriving after one
// pending step.
void LoadThroughText(MenuAssetLoad& load, RecordingAssets& host, bool menu) {
  const auto step = [&] {
    return menu ? InitializeMenuResourcesStep(load, host, false)
                : InitializeResourcesStep(load, host, false);
  };
  host.loaded = false;
  REQUIRE_FALSE(step());
  host.loaded = true;
  REQUIRE_FALSE(step());
  REQUIRE(load.phase == MenuAssetPhase::kQueueText);
  host.loaded = false;
  REQUIRE_FALSE(step());
  REQUIRE(load.phase == MenuAssetPhase::kLoadingText);
  host.loaded = true;
  REQUIRE(step());
}
}  // namespace

TEST_CASE("Data-menu asset load reserves pages and loads image then text",
          "[menu-assets]") {
  MenuAssetLoad load;
  RecordingAssets host;
  REQUIRE_FALSE(InitializeMenuResourcesStep(load, host, true));
  CHECK(load.phase == MenuAssetPhase::kLoadingImage);
  CHECK(load.owner == MenuAssetOwner::kDataMenu);
  LoadThroughText(load, host, true);
  CHECK(load.phase == MenuAssetPhase::kReady);
  ReleaseMenuResources(load, host);
  CHECK(load.phase == MenuAssetPhase::kIdle);
  CHECK(host.calls ==
        std::vector<std::string>{"reserve", "allocate:menu", "request:image",
                                 "release-request", "upload", "request:text",
                                 "release-request", "soft-reset:off",
                                 "soft-reset:on", "free", "retire"});
  CHECK(host.misuse.empty());
}

TEST_CASE("Title asset load leaves texture pages alone", "[menu-assets]") {
  MenuAssetLoad load;
  RecordingAssets host;
  REQUIRE_FALSE(InitializeResourcesStep(load, host, true));
  CHECK(load.owner == MenuAssetOwner::kTitle);
  LoadThroughText(load, host, false);
  ReleaseResources(load, host);
  CHECK(host.calls == std::vector<std::string>{
                          "allocate:title", "request:image", "release-request",
                          "upload", "request:text", "release-request",
                          "soft-reset:off", "soft-reset:on", "free"});
  CHECK(host.misuse.empty());
}

TEST_CASE("Asset load finishes when the text read completes at once",
          "[menu-assets]") {
  MenuAssetLoad load;
  RecordingAssets host;
  REQUIRE_FALSE(InitializeResourcesStep(load, host, true));
  host.loaded = true;
  REQUIRE_FALSE(InitializeResourcesStep(load, host, false));
  CHECK(load.phase == MenuAssetPhase::kQueueText);
  // The queue step falls through to the text check: a read that completes
  // immediately finishes the load in the same step.
  REQUIRE(InitializeResourcesStep(load, host, false));
  CHECK(load.phase == MenuAssetPhase::kReady);
}

TEST_CASE("Ready asset load repeats without touching the disc queue",
          "[menu-assets]") {
  MenuAssetLoad load;
  RecordingAssets host;
  REQUIRE_FALSE(InitializeResourcesStep(load, host, true));
  LoadThroughText(load, host, false);
  const auto calls = host.calls.size();
  host.loaded = false;
  CHECK(InitializeResourcesStep(load, host, false));
  CHECK(InitializeResourcesStep(load, host, false));
  CHECK(host.calls.size() == calls);
  CHECK(host.misuse.empty());
}

TEST_CASE("Asset step before begin reports and does nothing", "[menu-assets]") {
  MenuAssetLoad load;
  RecordingAssets host;
  host.loaded = true;
  CHECK_FALSE(InitializeMenuResourcesStep(load, host, false));
  CHECK(load.phase == MenuAssetPhase::kIdle);
  CHECK(host.calls.empty());
  CHECK(host.misuse == std::vector{MenuAssetMisuse::kNotStarted});
}

TEST_CASE("Asset begin while active keeps the active load", "[menu-assets]") {
  MenuAssetLoad load;
  RecordingAssets host;
  REQUIRE_FALSE(InitializeMenuResourcesStep(load, host, true));
  const auto calls = host.calls.size();
  CHECK_FALSE(InitializeResourcesStep(load, host, true));
  CHECK(host.calls.size() == calls);
  CHECK(load.owner == MenuAssetOwner::kDataMenu);
  CHECK(load.phase == MenuAssetPhase::kLoadingImage);
  CHECK(host.misuse == std::vector{MenuAssetMisuse::kAlreadyActive});
}

namespace {
// Begins a Data-menu load and leaves it waiting for the text read.
void LoadUntilTextPending(MenuAssetLoad& load, RecordingAssets& host) {
  REQUIRE_FALSE(InitializeMenuResourcesStep(load, host, true));
  host.loaded = true;
  REQUIRE_FALSE(InitializeMenuResourcesStep(load, host, false));
  host.loaded = false;
  REQUIRE_FALSE(InitializeMenuResourcesStep(load, host, false));
  REQUIRE(load.phase == MenuAssetPhase::kLoadingText);
}
}  // namespace

TEST_CASE("Asset release while a read is pending keeps the buffer",
          "[menu-assets]") {
  MenuAssetLoad load;
  RecordingAssets host;
  LoadUntilTextPending(load, host);
  const auto calls = host.calls.size();
  ReleaseMenuResources(load, host);
  CHECK(host.calls.size() == calls);
  CHECK(load.phase == MenuAssetPhase::kLoadingText);
  CHECK(host.misuse == std::vector{MenuAssetMisuse::kReleaseWhileLoading});
}

TEST_CASE("Asset load refused a release still completes and releases",
          "[menu-assets]") {
  MenuAssetLoad load;
  RecordingAssets host;
  LoadUntilTextPending(load, host);
  ReleaseMenuResources(load, host);
  host.loaded = true;
  REQUIRE(InitializeMenuResourcesStep(load, host, false));
  ReleaseMenuResources(load, host);
  CHECK(load.phase == MenuAssetPhase::kIdle);
  CHECK(host.calls.back() == "retire");
}

TEST_CASE("Asset release with nothing loaded is reported", "[menu-assets]") {
  MenuAssetLoad load;
  RecordingAssets host;
  ReleaseResources(load, host);
  CHECK(host.calls.empty());
  CHECK(host.misuse == std::vector{MenuAssetMisuse::kNotLoaded});
}

TEST_CASE("Asset load can begin again after release", "[menu-assets]") {
  MenuAssetLoad load;
  RecordingAssets host;
  REQUIRE_FALSE(InitializeMenuResourcesStep(load, host, true));
  LoadThroughText(load, host, true);
  ReleaseMenuResources(load, host);
  host.calls.clear();
  REQUIRE_FALSE(InitializeResourcesStep(load, host, true));
  CHECK(load.owner == MenuAssetOwner::kTitle);
  CHECK(host.calls ==
        std::vector<std::string>{"allocate:title", "request:image"});
  CHECK(host.misuse.empty());
}

namespace {
// Begins a load whose asset buffer is refused (#301).
void BeginRefused(MenuAssetLoad& load, RecordingAssets& host, bool menu) {
  host.allocates = false;
  const bool ready = menu ? InitializeMenuResourcesStep(load, host, true)
                          : InitializeResourcesStep(load, host, true);
  REQUIRE_FALSE(ready);
  REQUIRE(load.phase == MenuAssetPhase::kAllocating);
  REQUIRE(host.misuse == std::vector{MenuAssetMisuse::kAllocationRefused});
}
}  // namespace

TEST_CASE("Refused asset buffer queues nothing and retries on each step",
          "[menu-assets]") {
  MenuAssetLoad load;
  RecordingAssets host;
  BeginRefused(load, host, true);
  REQUIRE_FALSE(InitializeMenuResourcesStep(load, host, false));
  CHECK(load.phase == MenuAssetPhase::kAllocating);
  host.allocates = true;
  REQUIRE_FALSE(InitializeMenuResourcesStep(load, host, false));
  CHECK(load.phase == MenuAssetPhase::kLoadingImage);
  CHECK(host.calls == std::vector<std::string>{"reserve", "allocate:menu",
                                               "allocate:menu", "allocate:menu",
                                               "request:image"});
  LoadThroughText(load, host, true);
  CHECK(host.misuse.size() == 1);
}

TEST_CASE("Data-menu release after a refused asset buffer retires its pages",
          "[menu-assets]") {
  MenuAssetLoad load;
  RecordingAssets host;
  BeginRefused(load, host, true);
  ReleaseMenuResources(load, host);
  CHECK(load.phase == MenuAssetPhase::kIdle);
  CHECK(host.calls ==
        std::vector<std::string>{"reserve", "allocate:menu", "retire"});
  CHECK(host.misuse.size() == 1);
}

TEST_CASE("Title release after a refused asset buffer frees nothing",
          "[menu-assets]") {
  MenuAssetLoad load;
  RecordingAssets host;
  BeginRefused(load, host, false);
  ReleaseResources(load, host);
  CHECK(load.phase == MenuAssetPhase::kIdle);
  CHECK(host.calls == std::vector<std::string>{"allocate:title"});
  host.allocates = true;
  REQUIRE_FALSE(InitializeResourcesStep(load, host, true));
  CHECK(load.phase == MenuAssetPhase::kLoadingImage);
  CHECK(host.misuse.size() == 1);
}

namespace {
using VS::Save::MemoryCard::LiveMenuAssetPhase;
using VS::Save::MemoryCard::LiveSaveScreenAssets;

// The save image's VRAM rectangle (MenuAssetsLive.cpp UploadImage).
constexpr std::int16_t kImageX = 800;
constexpr std::int16_t kImageY = 256;
constexpr std::int16_t kImageWidth = 224;
constexpr std::int16_t kImageHeight = 256;
constexpr int kImagePixels = kImageWidth * kImageHeight;

// Opens the converted Native\data store and freshly initializes the texture
// pages, and restores them, the soft-reset flag, the text views and the save
// image's VRAM afterwards.
class LiveAssetFixture {
 public:
  LiveAssetFixture() {
    const auto opened = VS::Content::DataStore::OpenShared("Native\\data");
    if (!opened) {
      SKIP("Converted Native/data is unavailable: " << opened.error());
    }
    VS::Render::InitializeLiveTexturePages();
    setRECT(&image_, kImageX, kImageY, kImageWidth, kImageHeight);
    StoreImage(&image_, reinterpret_cast<std::uint32_t*>(saved_vram_.data()));
  }
  ~LiveAssetFixture() {
    VS::Render::LiveTexturePages() = saved_pages_;
    LoadImage(&image_, reinterpret_cast<std::uint32_t*>(saved_vram_.data()));
    VS::Menu::Files::dataMessages = saved_menu_text_;
    VS::Title::fileMessages = saved_title_text_;
    VS::Boot::LiveSessionState().soft_reset.enabled = saved_soft_reset_;
  }
  LiveAssetFixture(const LiveAssetFixture&) = delete;
  LiveAssetFixture& operator=(const LiveAssetFixture&) = delete;
  LiveAssetFixture(LiveAssetFixture&&) = delete;
  LiveAssetFixture& operator=(LiveAssetFixture&&) = delete;

  // The save image as it is in VRAM.
  [[nodiscard]] std::vector<std::uint16_t> Vram() const {
    std::vector<std::uint16_t> pixels(std::size_t{kImagePixels});
    RECT image = image_;
    StoreImage(&image, reinterpret_cast<std::uint32_t*>(pixels.data()));
    return pixels;
  }

 private:
  VS::Render::TexturePageTable saved_pages_ = VS::Render::LiveTexturePages();
  bool saved_soft_reset_ = VS::Boot::LiveSessionState().soft_reset.enabled;
  const VS::Content::CardMessages* saved_menu_text_ =
      VS::Menu::Files::dataMessages;
  const VS::Content::CardMessages* saved_title_text_ = VS::Title::fileMessages;
  RECT image_{};
  std::vector<std::uint16_t> saved_vram_ =
      std::vector<std::uint16_t>(std::size_t{kImagePixels});
};

// Runs a live load: the image and text requests complete as they are made,
// so the load is ready on the third step.
void LoadLive(int (*step)(int)) {
  REQUIRE(LiveMenuAssetPhase() == MenuAssetPhase::kIdle);
  REQUIRE(step(1) == 0);
  REQUIRE(LiveMenuAssetPhase() == MenuAssetPhase::kLoadingImage);
  REQUIRE(step(0) == 0);
  REQUIRE(LiveMenuAssetPhase() == MenuAssetPhase::kQueueText);
  REQUIRE(step(0) == 1);
  REQUIRE(LiveMenuAssetPhase() == MenuAssetPhase::kReady);
  REQUIRE(LiveSaveScreenAssets() != nullptr);
  REQUIRE(VS::Save::MemoryCard::LiveFileGlyphAdvances().size() ==
          VS::Menu::Files::kGlyphCount);
  REQUIRE(VS::Save::MemoryCard::LiveCardSummary(0) != nullptr);
}

// The asset views a refused load must leave unchanged (#301).
struct AssetViews {
  const VS::Content::CardMessages* menu_text = VS::Menu::Files::dataMessages;
  const VS::Content::CardMessages* title_text = VS::Title::fileMessages;
  const VS::Content::SaveScreenAssets* assets = LiveSaveScreenAssets();
  VS::Save::CardFileInfoRecord* summary =
      VS::Save::MemoryCard::LiveCardSummary(0);

  bool operator==(const AssetViews&) const = default;
};

// #300: no view the load derived may outlive the assets.
void CheckViewsCleared() {
  CHECK(LiveMenuAssetPhase() == MenuAssetPhase::kIdle);
  CHECK(LiveSaveScreenAssets() == nullptr);
  CHECK(VS::Save::MemoryCard::LiveFileGlyphAdvances().empty());
  CHECK(VS::Menu::Files::dataMessages == nullptr);
  CHECK(VS::Title::fileMessages == nullptr);
  CHECK_FALSE(VS::Menu::Files::memoryCardMessage);
  CHECK_FALSE(VS::Title::memoryCardMessage);
  CHECK(VS::Save::MemoryCard::LiveCardSummary(0) == nullptr);
  CHECK(VS::Save::MemoryCard::LiveCardWorkspaceImage(0) == nullptr);
}

bool AllZero(std::span<const std::byte> bytes) {
  return std::ranges::all_of(bytes,
                             [](std::byte b) { return b == std::byte{}; });
}

std::vector<std::byte> SourceBytes(std::string_view path) {
  const auto* store = VS::Content::DataStore::Get();
  REQUIRE(store != nullptr);
  const auto* entry = store->Find(path);
  REQUIRE(entry != nullptr);
  const auto bytes = store->ReadAll(*entry);
  REQUIRE(bytes.has_value());
  const auto view = std::as_bytes(std::span{*bytes});
  return {view.begin(), view.end()};
}
}  // namespace

TEST_CASE("Live data-menu asset release clears every view into the assets",
          "[menu-assets][save-screen]") {
  const LiveAssetFixture fixture;
  const auto refused_pages = VS::Render::RefusedLiveTexturePageRequestCount();
  LoadLive(&VS::Save::MemoryCard::StepLiveMenuResources);
  CHECK(VS::Menu::Files::dataMessages == &LiveSaveScreenAssets()->messages);
  VS::Menu::Files::memoryCardMessage = VS::Menu::Files::kTextLoading;
  VS::Save::MemoryCard::ReleaseLiveMenuResources();
  CheckViewsCleared();
  CHECK(VS::Render::RefusedLiveTexturePageRequestCount() == refused_pages);
}

TEST_CASE("Live title asset release clears every view into the assets",
          "[menu-assets][save-screen]") {
  const LiveAssetFixture fixture;
  LoadLive(&VS::Save::MemoryCard::StepLiveTitleResources);
  CHECK(VS::Title::fileMessages == &LiveSaveScreenAssets()->messages);
  VS::Title::memoryCardMessage = VS::Menu::Files::kTextChecking;
  VS::Save::MemoryCard::ReleaseLiveTitleResources();
  CheckViewsCleared();
}

TEST_CASE("Live save image upload matches SPMCIMG.BIN byte for byte",
          "[menu-assets][save-screen]") {
  const LiveAssetFixture fixture;
  const std::vector<std::byte> original = SourceBytes("MENU/SPMCIMG.BIN");
  REQUIRE(original.size() == std::size_t{kImagePixels} * 2);
  LoadLive(&VS::Save::MemoryCard::StepLiveTitleResources);
  const std::vector<std::uint16_t> vram = fixture.Vram();
  CHECK(std::ranges::equal(std::as_bytes(std::span{vram}), original));
  VS::Save::MemoryCard::ReleaseLiveTitleResources();
}

TEST_CASE("Repeated live save-screen opens leave no stale state",
          "[menu-assets][save-screen]") {
  const LiveAssetFixture fixture;
  for (int round = 0; round < 3; ++round) {
    INFO("round " << round);
    const bool title = round % 2 != 0;
    const auto step = title ? &VS::Save::MemoryCard::StepLiveTitleResources
                            : &VS::Save::MemoryCard::StepLiveMenuResources;
    LoadLive(step);
    // The card adapter's workspace starts empty with each screen.
    auto* summary = VS::Save::MemoryCard::LiveCardSummary(2);
    REQUIRE(summary != nullptr);
    CHECK(AllZero(std::as_bytes(std::span{summary, 1})));
    CHECK(AllZero(std::span{VS::Save::MemoryCard::LiveCardWorkspaceImage(0),
                            std::size_t{0x2000}}));
    std::memset(summary, 0x5A, sizeof *summary);
    std::memset(VS::Save::MemoryCard::LiveCardWorkspaceImage(0), 0x5A, 0x2000);
    CHECK((title ? VS::Title::fileMessages : VS::Menu::Files::dataMessages) ==
          &LiveSaveScreenAssets()->messages);
    CHECK((title ? VS::Menu::Files::dataMessages : VS::Title::fileMessages) ==
          nullptr);
    if (title) {
      VS::Save::MemoryCard::ReleaseLiveTitleResources();
    } else {
      VS::Save::MemoryCard::ReleaseLiveMenuResources();
    }
    CheckViewsCleared();
  }
}

TEST_CASE("Live asset load without a converted store derives no views",
          "[menu-assets][save-screen]") {
  const LiveAssetFixture fixture;
  VS::Content::DataStore::ScopedOverride no_store;
  REQUIRE(VS::Content::DataStore::Get() == nullptr);
  const AssetViews before;
  REQUIRE(VS::Save::MemoryCard::StepLiveMenuResources(1) == 0);
  REQUIRE(VS::Save::MemoryCard::StepLiveMenuResources(0) == 0);
  CHECK(LiveMenuAssetPhase() == MenuAssetPhase::kAllocating);
  const AssetViews after;
  CHECK(after == before);
  VS::Save::MemoryCard::ReleaseLiveMenuResources();
  CHECK(LiveMenuAssetPhase() == MenuAssetPhase::kIdle);
  CHECK(AssetViews() == before);
}

TEST_CASE("Live asset load retries once a converted store is open",
          "[menu-assets][save-screen]") {
  const LiveAssetFixture fixture;
  const auto refused_pages = VS::Render::RefusedLiveTexturePageRequestCount();
  {
    VS::Content::DataStore::ScopedOverride no_store;
    REQUIRE(VS::Save::MemoryCard::StepLiveMenuResources(1) == 0);
    REQUIRE(LiveMenuAssetPhase() == MenuAssetPhase::kAllocating);
  }
  REQUIRE(VS::Save::MemoryCard::StepLiveMenuResources(0) == 0);
  REQUIRE(LiveMenuAssetPhase() == MenuAssetPhase::kLoadingImage);
  REQUIRE(VS::Save::MemoryCard::StepLiveMenuResources(0) == 0);
  REQUIRE(VS::Save::MemoryCard::StepLiveMenuResources(0) == 1);
  CHECK(LiveSaveScreenAssets() != nullptr);
  VS::Save::MemoryCard::ReleaseLiveMenuResources();
  CheckViewsCleared();
  CHECK(VS::Render::RefusedLiveTexturePageRequestCount() == refused_pages);
}

namespace {
namespace fw = VS::Menu::Framework;

// Restores the framework variables the data screen's exit writes and ends
// any screen a failed check leaves open.
class SavedDataExit {
 public:
  SavedDataExit() = default;
  ~SavedDataExit() {
    fw::DestroyLiveMenuScreens();
    fw::SessionState().submenu_states = states_;
    fw::SessionState().main_menu.background_fade_step = fade_step_;
  }
  SavedDataExit(const SavedDataExit&) = delete;
  SavedDataExit& operator=(const SavedDataExit&) = delete;
  SavedDataExit(SavedDataExit&&) = delete;
  SavedDataExit& operator=(SavedDataExit&&) = delete;

 private:
  decltype(fw::State::submenu_states) states_ =
      fw::SessionState().submenu_states;
  menu_session_tests::SavedMenuControl control_;
  int fade_step_ = fw::SessionState().main_menu.background_fade_step;
};
}  // namespace

// The framework runs the data screen on its State: the exit to the main menu
// sets the current menu in the State, which the framework entry stores last,
// and releases the assets through a call-out.
TEST_CASE("Data framework path leaves through the framework State",
          "[menu-assets][menu-screen]") {
  // vs_menu7_dataMenu's close-to-menu step, the step that waits for the fade
  // and the menu it returns to.
  constexpr std::uint8_t kCloseToMenu = 12;
  constexpr std::uint8_t kFadeToMenu = 14;
  constexpr std::uint8_t kMainMenu = 7;
  constexpr int kDataState = static_cast<int>(fw::Submenu::kData) + 1;
  const LiveAssetFixture fixture;
  LoadLive(&VS::Save::MemoryCard::StepLiveMenuResources);
  const SavedDataExit saved;
  const auto run = [] {
    return fw::RunLiveSubmenu(static_cast<int>(fw::Submenu::kData), kDataState);
  };
  fw::SessionState().control.current_menu = 0;
  fw::SessionState().main_menu.background_fade_step = 2;
  fw::SessionState().submenu_states[kDataState] =
      static_cast<char>(kCloseToMenu);

  REQUIRE(run() == 0);
  REQUIRE(fw::SessionState().submenu_states[kDataState] ==
          static_cast<char>(kFadeToMenu));
  REQUIRE(run() == 0);
  CHECK(fw::SessionState().control.current_menu == 0);
  CHECK(LiveMenuAssetPhase() == MenuAssetPhase::kReady);
  fw::SessionState().main_menu.background_fade_step = 0;
  CHECK(run() == 1);
  CHECK(fw::SessionState().control.current_menu == kMainMenu);
  CHECK(fw::SessionState().submenu_states[kDataState] == 0);
  CheckViewsCleared();
}
