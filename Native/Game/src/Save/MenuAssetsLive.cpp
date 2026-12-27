// Hand-maintained (tools/port/owned.csv).
// Live binding for the save screens' asset load (MenuAssets.cpp): the save
// screen assets from the open data store, texture pages and the screens'
// text tables (#62: no disc read, no memory-card resource block).
#include "Save/MenuAssetsLive.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>

#include "Boot/SessionLive.hpp"
#include "Content/DataStore.hpp"
#include "Content/FileFonts.hpp"
#include "Content/NativeImage.hpp"
#include "Content/SaveScreenAssets.hpp"
#include "Core/Diagnostics.hpp"
#include "Menu/FilesLiveState.hpp"
#include "Render/TexturePagesLive.hpp"
#include "Render/UiPacketsLive.hpp"
#include "Save/MemoryCard/GameFilesLive.hpp"
#include "Title/SaveFiles.hpp"

namespace VS::Save::MemoryCard {
namespace {
constexpr unsigned kSaveTexturePages = 3;
constexpr unsigned kSaveTexturePage = 0x1D;
constexpr int kSaveTextureOwner = 6;
// Each transfer word contains two eight-bit location or placeholder indices.
constexpr int kImageX = 800;
constexpr int kImageY = 256;
constexpr std::uint32_t kImageWidth = 224;
constexpr std::uint32_t kImageHeight = 256;
static_assert(Content::kSaveScreenImageWidth == kImageWidth * 2 &&
              Content::kSaveScreenImageHeight == kImageHeight);

// GPU rectangles pack x/width in the low halfword and y/height in the high.
constexpr int kHalfwordBits = 16;
constexpr int kHalfwordMask = 0xFFFF;
constexpr int PackedPair(int low, int high) {
  return (high << kHalfwordBits) | (low & kHalfwordMask);
}

MenuAssetLoad liveLoad;
// The open screen's assets, and whether its image or text "request" is
// pending: the assets are loaded whole when the screen allocates them, so a
// request is complete as soon as it is made.
struct FileAssets {
  Content::SaveScreenAssets screen;
  Content::VariableFontAdvances advances;
};
std::optional<FileAssets> liveAssets;
bool liveRequestPending = false;
// The store (or no store) whose assets last failed to load; its refusal is
// logged once.
using AssetSource = std::pair<const Content::DataStore*, MenuAssetOwner>;
std::optional<AssetSource> liveRefusedSource;

const char* MisuseName(MenuAssetMisuse misuse) {
  switch (misuse) {
    case MenuAssetMisuse::kAlreadyActive:
      return "begin while a load is active";
    case MenuAssetMisuse::kNotStarted:
      return "step with no load";
    case MenuAssetMisuse::kReleaseWhileLoading:
      return "release while a load is pending";
    case MenuAssetMisuse::kNotLoaded:
      return "release with nothing loaded";
    case MenuAssetMisuse::kAllocationRefused:
      return "save-screen assets refused; retrying on each step";
  }
  return "unknown";
}

// The save-screen assets of the open data store, or none (logged once per
// store and screen) when it has none or they are invalid.
std::optional<FileAssets> LoadAssets(MenuAssetOwner owner) {
  const Content::DataStore* const store = Content::DataStore::Get();
  const AssetSource source{store, owner};
  if (source == liveRefusedSource) return std::nullopt;
  if (store == nullptr || store->Conversions() == nullptr ||
      !store->SaveText()) {
    VS::Core::Errorf("save.assets",
                     "Save-screen assets: no open converted data store");
    liveRefusedSource = source;
    return std::nullopt;
  }
  auto assets = Content::LoadSaveScreenAssets(
      store->Root(), *store->Conversions(), &store->SaveText()->catalog);
  if (!assets) {
    VS::Core::Errorf("save.assets", "Save-screen assets: %s",
                     assets.error().c_str());
    liveRefusedSource = source;
    return std::nullopt;
  }
  const auto& font = owner == MenuAssetOwner::kTitle ? Content::kTitleFileFont
                                                     : Content::kDataFileFont;
  const auto advances =
      Content::LoadVariableFont(store->Root(), *store->Conversions(), font);
  if (!advances) {
    VS::Core::Errorf("save.assets", "File font: %s", advances.error().c_str());
    liveRefusedSource = source;
    return std::nullopt;
  }
  return FileAssets{std::move(*assets), *advances};
}

class LiveMenuAssets final : public MenuAssetHost {
 public:
  void ReserveTexturePages() override {
    VS::Render::ReserveLiveTexturePageRange(kSaveTexturePage, kSaveTexturePages,
                                            kSaveTextureOwner);
  }
  void RetireTexturePages() override {
    VS::Render::RetireLiveTexturePageRange(kSaveTexturePage, kSaveTexturePages,
                                           kSaveTextureOwner);
  }
  bool AllocateAssets(MenuAssetOwner owner) override {
    auto assets = LoadAssets(owner);
    // #301: refused assets derive no views.
    if (!assets) return false;
    liveRefusedSource.reset();
    liveAssets = std::move(*assets);
    if (owner == MenuAssetOwner::kDataMenu) {
      VS::Menu::Files::dataMessages = &liveAssets->screen.messages;
    } else {
      VS::Title::fileMessages = &liveAssets->screen.messages;
    }
    // The PS1 card adapter's workspace starts empty with each screen.
    ResetLiveCardWorkspace();
    return true;
  }
  void FreeAssets() override {
    liveAssets.reset();
    liveRequestPending = false;
    CloseLiveCardWorkspace();
    // #300: no view may outlive the assets it points into.
    VS::Menu::Files::dataMessages = nullptr;
    VS::Title::fileMessages = nullptr;
    VS::Menu::Files::memoryCardMessage.reset();
    VS::Title::memoryCardMessage.reset();
  }
  void RequestImage() override { liveRequestPending = liveAssets.has_value(); }
  void RequestText() override { liveRequestPending = liveAssets.has_value(); }
  bool RequestLoaded() const override { return liveRequestPending; }
  void ReleaseRequest() override { liveRequestPending = false; }
  void UploadImage() override {
    if (!liveAssets) return;
    const auto words = Content::PackedWords(liveAssets->screen.image);
    VS::Render::UploadLiveImageRectangle(PackedPair(kImageX, kImageY),
                                         words.data(),
                                         PackedPair(kImageWidth, kImageHeight));
  }
  void SetSoftResetEnabled(bool enabled) override {
    VS::Boot::SetSoftResetEnabledLive(enabled ? 1 : 0);
  }
  void ReportMisuse(MenuAssetMisuse misuse) override {
    VS::Core::Errorf("save.assets", "Save-screen assets: %s (phase %d)",
                     MisuseName(misuse), static_cast<int>(liveLoad.phase));
  }
};
}  // namespace

int StepLiveMenuResources(int init) {
  LiveMenuAssets host;
  return InitializeMenuResourcesStep(liveLoad, host, init != 0) ? 1 : 0;
}

void ReleaseLiveMenuResources() {
  LiveMenuAssets host;
  ReleaseMenuResources(liveLoad, host);
}

int StepLiveTitleResources(int init) {
  LiveMenuAssets host;
  return InitializeResourcesStep(liveLoad, host, init != 0) ? 1 : 0;
}

void ReleaseLiveTitleResources() {
  LiveMenuAssets host;
  ReleaseResources(liveLoad, host);
}

MenuAssetPhase LiveMenuAssetPhase() { return liveLoad.phase; }

const Content::SaveScreenAssets* LiveSaveScreenAssets() {
  return liveAssets ? &liveAssets->screen : nullptr;
}

std::span<const std::uint16_t> LiveFileGlyphAdvances() {
  if (!liveAssets) return {};
  return std::span(liveAssets->advances).first(Content::kFileFontSlots);
}
}  // namespace VS::Save::MemoryCard
