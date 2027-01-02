#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Battle/HudRenderingLiveFixture.hpp"
#include "Content/BattleNotices.hpp"
#include "Content/CdDriveLive.hpp"
#include "Content/DiscLayout.hpp"
#include "Content/DiscQueue.hpp"
#include "Content/MenuImages.hpp"
#include "Content/NativeText.hpp"
#include "Content/OverlayWorkspaceLive.hpp"
#include "Content/VariableFont.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Effects/ScreenDistortion/ScreenOverlaysLive.hpp"
#include "Effects/ScreenEffectState.hpp"
#include "Extract/ImageConversion.hpp"
#include "Field/GameModeLive.hpp"
#include "Input/Actions.hpp"
#include "Input/Pad.hpp"
#include "Items/ItemHandle.hpp"
#include "Legacy/Psx.hpp"
#include "Legacy/Render/LibGpu.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/ItemRowsLiveHost.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/Framework/SortingKeysLive.hpp"
#include "Menu/Map.hpp"
#include "Menu/MapMarkersLive.hpp"
#include "Menu/MenuSessionRestore.hpp"
#include "Menu/RenameLive.hpp"
#include "Menu/Status/DetailTransitionsLive.hpp"
#include "Platform/Enhancements.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/GameFont.hpp"
#include "Render/Sprites.hpp"
#include "Render/TextureInstance.hpp"
#include "Render/UiPackets.hpp"
#include "TestSupport/NativeGpu.hpp"
#include "TestSupport/ScratchDataRoot.hpp"

namespace {
namespace fw = VS::Menu::Framework;
namespace content = VS::Content;
namespace screen_overlay = VS::Effects::ScreenDistortion;
using content::OverlayLoadResult;

struct LiveMenuImageFixture {
  menu_session_tests::SavedMenuState menu;
  menu_session_tests::SavedWorkspace workspace;
  decltype(content::discRequestSlots) requests = content::discRequestSlots;
  content::DiscRequestCounts counts = content::discRequestCounts;
  char owner = content::overlayWorkspaceOwner;
  VS::Effects::LiveScreenEffectOverlay screen =
      VS::Effects::screenEffectDefaults;
  VS::Effects::LiveScreenEffectOverlay* active =
      VS::Effects::screenEffectOverlay;

  LiveMenuImageFixture() {
    fw::WithLiveContext([](fw::Context& ctx) { ctx.host.ForgetOverlayLoad(); });
    VS::Effects::screenEffectOverlay = nullptr;
    screen_overlay::ResetLiveScreenOverlay();
    std::ranges::fill(content::discRequestSlots, content::DiscQueueSlot{});
    content::discRequestCounts = {};
    content::overlayWorkspaceOwner = 0;
    fw::SessionState().control = {};
    fw::SessionState().shortcut_invoked = 0;
    fw::SessionState().opened_without_main_menu = 0;
    fw::SessionState().loaded_sub_menu = 0;
    fw::SessionWorkspace() = {};
  }
  ~LiveMenuImageFixture() {
    fw::WithLiveContext([](fw::Context& ctx) { ctx.host.ForgetOverlayLoad(); });
    VS::Effects::screenEffectOverlay = nullptr;
    screen_overlay::ResetLiveScreenOverlay();
    content::discRequestSlots = requests;
    content::discRequestCounts = counts;
    content::overlayWorkspaceOwner = owner;
    VS::Effects::screenEffectDefaults = screen;
    VS::Effects::screenEffectOverlay = active;
  }
};

content::DiscQueueSlot* BeginMenuImage(fw::Context& ctx, int submenu) {
  ctx.host.BeginOverlayLoad(submenu, false);
  auto* request = fw::MenuOverlayRequest();
  REQUIRE(request != nullptr);
  REQUIRE(content::LiveDiscRequestGeneration(request) != 0);
  return request;
}

void CompleteMenuImage(fw::Context& ctx, content::DiscQueueSlot& request) {
  REQUIRE(request.state == content::DiscRequestState::kEnqueued);
  request.state = content::DiscRequestState::kLoaded;
  --content::discRequestCounts.waiting;
  REQUIRE(ctx.host.PollOverlayLoad() == OverlayLoadResult::kReady);
  CHECK(content::LiveDiscRequestGeneration(&request) == 0);
}

void WriteMenuBackground(const VS::test_support::ScratchDataRoot& data) {
  std::string bytes(512, '\0');
  bytes.append("\xFF\x2C\x01\x00\x53\x53\x53\x53", 8);
  data.Write(content::DataStore::ManifestName,
             "lba\tsize\tform\tpath\n100\t520\traw\tMENU/MENUBG.BIN\n");
  data.Write("disc/MENU/MENUBG.BIN", bytes);
  auto converted = VS::Extract::ConvertDiscMenuImages(data.Root(), false);
  if (!converted) FAIL(converted.error());
  data.Open();
}

void CheckMenuHandoffRequest(
    const content::DiscQueueSlot& request, std::uint64_t generation,
    const void* destination,
    content::DiscRequestState state = content::DiscRequestState::kEnqueued) {
  CHECK(request.state == state);
  CHECK(request.destination == destination);
  CHECK(content::LiveDiscRequestGeneration(&request) == generation);
}

TEST_CASE("Live menu image cleanup retires its pending read",
          "[menu-overlay-images]") {
  const bool release_workspace = GENERATE(false, true);
  const LiveMenuImageFixture fixture;
  fw::WithLiveContext([release_workspace](fw::Context& ctx) {
    auto* request = BeginMenuImage(ctx, 0);
    CHECK(content::discRequestCounts.waiting == 1);
    if (release_workspace) {
      ctx.host.ReleaseWorkspace();
    } else {
      ctx.host.ForgetOverlayLoad();
    }
    CHECK(content::discRequestCounts.waiting == 0);
    CHECK(request->state == content::DiscRequestState::kFree);
    CHECK(content::LiveDiscRequestGeneration(request) == 0);
  });
}

void LoadMainMenuImage(fw::Context& ctx) {
  auto* main = BeginMenuImage(ctx, 0);
  REQUIRE(main->destination != nullptr);
  REQUIRE(main->file.size == content::disc::Locate("MENU/MAINMENU.PRG").size);
  std::fill_n(static_cast<std::uint8_t*>(main->destination), main->file.size,
              std::uint8_t{0x11});
  CompleteMenuImage(ctx, *main);
}

TEST_CASE("Live submenu writes preserve the main menu background image",
          "[menu-overlay-images]") {
  const LiveMenuImageFixture fixture;
  const VS::test_support::ScratchDataRoot data("test-menu-background");
  WriteMenuBackground(data);
  fw::WithLiveContext([](fw::Context& ctx) {
    LoadMainMenuImage(ctx);
    const auto* image = ctx.host.AcquireBackground();
    if (!image) FAIL("missing menu background");
    CHECK(image->indices.front() == 0);
    CHECK(image->indices.back() == 0x53);
    auto* submenu = BeginMenuImage(ctx, 3);
    REQUIRE(submenu->destination != nullptr);
    std::fill_n(static_cast<std::uint8_t*>(submenu->destination),
                submenu->file.size, std::uint8_t{0x27});
    CHECK(image->indices.back() == 0x53);
    CHECK(ctx.host.ReleaseBackgroundBuffer());
    CHECK_FALSE(ctx.host.ReleaseBackgroundBuffer());
  });
}

const content::NativeImage& BindMenuArt(fw::Context& ctx) {
  const auto* image = ctx.host.AcquireBackground();
  if (!image) FAIL("missing menu artwork");
  REQUIRE(ctx.host.BindBackground(*image));
  return *image;
}

TEST_CASE("Menu image release and failed reentry retain no stale pixels",
          "[menu-overlay-images][menu-background]") {
  const LiveMenuImageFixture fixture;
  const VS::test_support::ScratchDataRoot data("test-menu-background");
  WriteMenuBackground(data);
  fw::WithLiveContext([&](fw::Context& ctx) {
    BindMenuArt(ctx);
    ctx.host.ForgetOverlayLoad();
    CHECK_FALSE(fw::SessionWorkspace().background);
    CHECK_FALSE(fw::SessionWorkspace().backdrop);
    BindMenuArt(ctx);
    data.Write("textures/ui/menu-background.png", "invalid");
    CHECK(ctx.host.AcquireBackground() == nullptr);
    CHECK_FALSE(fw::SessionWorkspace().background);
    CHECK_FALSE(fw::SessionWorkspace().backdrop);
  });
}

TEST_CASE("A retained menu panel centers authored indices and outlives staging",
          "[menu-background][menu-overlay-images]") {
  const LiveMenuImageFixture fixture;
  const VS::test_support::ScratchDataRoot data("test-menu-panel");
  WriteMenuBackground(data);
  fw::WithLiveContext([](fw::Context& ctx) {
    const auto& image = BindMenuArt(ctx);
    const auto retained = fw::SessionWorkspace().backdrop;
    if (!retained) FAIL("missing retained texture");
    const auto& panel = retained->Image();
    CHECK(panel.palettes == image.palettes);
    REQUIRE(ctx.host.ReleaseBackgroundBuffer());
    CHECK(fw::SessionWorkspace().backdrop == retained);
    CHECK(panel.width == 320);
    constexpr auto kLast = std::size_t{239} * 320;
    const std::array samples{panel.indices.at(kLast + 63),
                             panel.indices.at(kLast + 255),
                             panel.indices.at(kLast + 256)};
    CHECK(samples == std::array<std::uint8_t, 3>{0, 0x53, 0});
  });
}

TEST_CASE("Live screen and menu image handoffs preserve the new read",
          "[menu-overlay-images][screen-overlay-cleanup]") {
  const LiveMenuImageFixture fixture;
  screen_overlay::AcquireLiveScreenOverlay();
  screen_overlay::ReleaseLiveScreenOverlay();
  fw::WithLiveContext([](fw::Context& ctx) {
    auto* menu = BeginMenuImage(ctx, 0);
    const auto generation = content::LiveDiscRequestGeneration(menu);
    const auto destination = menu->destination;
    screen_overlay::ResetLiveScreenOverlay();
    CheckMenuHandoffRequest(*menu, generation, destination);
    CompleteMenuImage(ctx, *menu);
    screen_overlay::AcquireLiveScreenOverlay();
    auto* screen = VS::Effects::screenEffectDefaults.slot;
    REQUIRE(screen != nullptr);
    const auto screen_generation = content::LiveDiscRequestGeneration(screen);
    const auto screen_destination = screen->destination;
    ctx.host.ForgetOverlayLoad();
    CheckMenuHandoffRequest(*screen, screen_generation, screen_destination);
  });
}

TEST_CASE("Live menu image replacement retires the previous generation",
          "[menu-overlay-images]") {
  const int submenu = GENERATE(0, 3);
  const LiveMenuImageFixture fixture;
  fw::WithLiveContext([submenu](fw::Context& ctx) {
    auto* previous = BeginMenuImage(ctx, submenu);
    const auto generation = content::LiveDiscRequestGeneration(previous);
    auto* current = BeginMenuImage(ctx, submenu);
    CHECK(content::LiveDiscRequestGeneration(current) > generation);
    CHECK(content::discRequestCounts.waiting == 1);
    CHECK(ctx.host.PollOverlayLoad() == OverlayLoadResult::kPending);
    ctx.host.ForgetOverlayLoad();
    CHECK(content::discRequestCounts.waiting == 0);
    CHECK(content::LiveDiscRequestGeneration(current) == 0);
  });
}

TEST_CASE("Live menu stale reads cannot poll or release a reused slot",
          "[menu-overlay-images]") {
  const int submenu = GENERATE(0, 3);
  const bool loaded = GENERATE(false, true);
  const LiveMenuImageFixture fixture;
  fw::WithLiveContext([submenu, loaded](fw::Context& ctx) {
    auto* previous = BeginMenuImage(ctx, submenu);
    content::CancelLiveDiscRequest(previous);
    content::ReleaseLiveDiscRequest(previous);
    const content::DiscFile file{.lba = 0, .size = 8};
    auto* other = content::AllocateLiveDiscRequest(&file);
    REQUIRE(other != nullptr);
    REQUIRE(other == previous);
    const auto generation = content::LiveDiscRequestGeneration(other);
    std::array<std::byte, 8> bytes{};
    content::EnqueueLiveDiscRequest(other, bytes.data());
    if (loaded) {
      other->state = content::DiscRequestState::kLoaded;
      --content::discRequestCounts.waiting;
    }
    const auto state = other->state;
    ctx.state.loaded_sub_menu = static_cast<std::int8_t>(submenu);
    ctx.state.control.loading = 1;
    CHECK(fw::LoadMenuOverlay(ctx, submenu) == OverlayLoadResult::kFailed);
    CHECK(fw::MenuOverlayRequest() == nullptr);
    CHECK(ctx.state.control.loading == 0);
    CheckMenuHandoffRequest(*other, generation, bytes.data(), state);
    content::CancelLiveDiscRequest(other);
    content::ReleaseLiveDiscRequest(other);
  });
}

TEST_CASE("Live empty submenu images retain the completion boundary",
          "[menu-overlay-images]") {
  const LiveMenuImageFixture fixture;
  fw::WithLiveContext([](fw::Context& ctx) {
    ctx.state.opened_without_main_menu = 1;
    REQUIRE(fw::LoadMenuOverlay(ctx, 11) == OverlayLoadResult::kPending);
    auto* request = fw::MenuOverlayRequest();
    REQUIRE(request != nullptr);
    CHECK(request->file.size == 0);
    CHECK(ctx.host.PollOverlayLoad() == OverlayLoadResult::kPending);
    content::CancelLiveDiscRequest(request);
    request->state = content::DiscRequestState::kLoaded;
    CHECK(fw::LoadMenuOverlay(ctx, 11) == OverlayLoadResult::kReady);
    CHECK(content::LiveDiscRequestGeneration(request) == 0);
    CHECK(fw::LoadMenuOverlay(ctx, 11) == OverlayLoadResult::kReady);
    CHECK(content::discRequestCounts.waiting == 0);
  });
}

TEST_CASE("Live invalid menu image loads cannot report completion",
          "[menu-overlay-images]") {
  const LiveMenuImageFixture fixture;
  fw::WithLiveContext([](fw::Context& ctx) {
    auto* previous = BeginMenuImage(ctx, 0);
    ctx.host.BeginOverlayLoad(-1, false);
    CHECK(content::discRequestCounts.waiting == 0);
    CHECK(content::LiveDiscRequestGeneration(previous) == 0);
    CHECK(ctx.host.PollOverlayLoad() == OverlayLoadResult::kFailed);
  });
}

TEST_CASE("A lost menu request closes once and the same image can retry",
          "[menu-overlay-images][overlay-failure]") {
  const int submenu = GENERATE(0, 3);
  const LiveMenuImageFixture fixture;
  fw::WithLiveContext([submenu](fw::Context& ctx) {
    ctx.state.loaded_sub_menu = -1;
    REQUIRE(fw::LoadMenuOverlay(ctx, submenu) == OverlayLoadResult::kPending);
    auto* request = fw::MenuOverlayRequest();
    REQUIRE(request != nullptr);
    const auto generation = content::LiveDiscRequestGeneration(request);
    fw::MenuOverlayRequest() = nullptr;
    CHECK(fw::LoadMenuOverlay(ctx, submenu) == OverlayLoadResult::kFailed);
    CHECK(content::LiveDiscRequestGeneration(request) == 0);
    CHECK(content::discRequestCounts.waiting == 0);
    CHECK(ctx.state.control.current_menu == fw::kMenuClosed);
    REQUIRE(fw::LoadMenuOverlay(ctx, submenu) == OverlayLoadResult::kPending);
    CHECK(content::LiveDiscRequestGeneration(fw::MenuOverlayRequest()) >
          generation);
  });
}

TEST_CASE("Live item shortcuts cannot expose a missing menu background",
          "[menu-overlay-images]") {
  const int submenu = GENERATE(0, 1);
  const LiveMenuImageFixture fixture;
  fw::WithLiveContext([submenu](fw::Context& ctx) {
    ctx.state.loaded_sub_menu = static_cast<signed char>(submenu);
    ctx.host.BeginOverlayLoad(submenu, true);
    auto* request = fw::MenuOverlayRequest();
    REQUIRE(request != nullptr);
    CHECK(request->file.size ==
          content::disc::Locate("MENU/MAINMENU.PRG").size);
    CompleteMenuImage(ctx, *request);
    CHECK_FALSE(fw::SessionWorkspace().background);
  });
}

// The text codes SetMenuItem reads (BATTLE.PRG 5BF94.c:2660).
constexpr std::uint8_t kGlyphA = 0x10;
constexpr std::uint8_t kGlyphB = 0x11;
constexpr std::uint8_t kGlyphC = 0x12;
constexpr std::uint8_t kNonPrinting = 0xE5;
constexpr std::uint8_t kTerminator = 0xE7;
constexpr std::uint8_t kChunkSize = 0xF8;
constexpr std::uint8_t kSpacing = 0xFA;
constexpr std::uint8_t kRowEnd = 0xFF;
constexpr std::uint8_t kSpacingWidth = 5;

constexpr int kRowX = 20;
constexpr int kRowY = 30;
constexpr int kRowWidth = 64;
constexpr int kRowBackground = 9;
constexpr int kSampleRow = 3;
constexpr int kScreenWidth = 320;

struct MenuSprite {
  VS::Render::InterfaceSample sample;
  VS::Render::InterfaceSprite geometry;
};

struct CompactTextDraw {
  std::string text;
  std::uint32_t position = 0;
  std::uint32_t color = 0;

  bool operator==(const CompactTextDraw&) const = default;
};

// Every request lands in the fake's records; nothing touches a live global.
class FakeHost final : public fw::Host {
 public:
  void Refuse(std::string_view what) override { refusals.emplace_back(what); }
  std::span<fw::MenuRow> Rows() override {
    if (!workspace) return {};
    return rows;
  }
  std::span<std::uint8_t> Strings() override { return strings; }
  std::span<std::int32_t> RowTypes() override { return row_types; }
  std::span<std::uint8_t> MenuMemory() override { return memory; }
  bool AllocateWorkspace() override {
    workspace = true;
    return true;
  }
  void ReleaseWorkspace() override { workspace = false; }
  void ForgetWorkspace() override { workspace = false; }
  std::span<fw::ItemText> Items(fw::ItemList list) override {
    return items.at(static_cast<std::size_t>(list));
  }
  bool HasItems(fw::ItemList list) override { return !Items(list).empty(); }
  std::span<fw::ItemText> AllocateItems(fw::ItemList list, int count) override {
    items.at(static_cast<std::size_t>(list))
        .assign(static_cast<std::size_t>(count), {});
    return Items(list);
  }
  void FreeItems(fw::ItemList list) override {
    items.at(static_cast<std::size_t>(list)).clear();
  }
  fw::Buttons Input() override { return buttons; }
  fw::Buttons buttons;
  fw::Settings MenuSettings() override { return settings; }
  void SetMenuFlags(std::uint32_t /*flags*/) override {}
  void PlaySound(fw::MenuSound sound) override { sounds.push_back(sound); }
  void InitInformationBox(fw::InformationHeader /*header*/) override {}
  std::string setting_help;
  bool settings_backdrop = false;
  void ShowSettingHelp(std::string_view text) override { setting_help = text; }
  void SetSettingsBackdrop(bool active) override { settings_backdrop = active; }
  void SetInformationBoxState(std::uint8_t /*state*/) override {}
  void ShowCommandRestriction(std::size_t reason) override {
    restriction_reason = reason;
  }
  std::optional<std::size_t> restriction_reason;
  void ShowInformationMessage(std::span<const std::uint8_t> text) override {
    shown.assign(text.begin(), text.end());
  }
  const content::NativeTextCatalog* TextCatalog() const override {
    return &catalog;
  }
  void ShowItemHelp(std::string_view id,
                    const content::EquipmentDetail& detail) override {
    shown_id = id;
    shown_detail = detail;
  }
  std::optional<int> shown_slots;
  void ShowSlotCount(std::string_view id, int count) override {
    shown_id = id;
    shown_slots = count;
  }
  void DismissInformationBox() override {}
  void SetStringArgument(std::span<const std::uint8_t> /*text*/) override {}
  int CurrentSceneId() override { return 0; }
  std::optional<fw::RestrictionInputs> Restrictions() override {
    return restrictions;
  }
  bool IsActionUnlocked(int /*action*/) override { return false; }
  fw::StoryFlags Story() override { return story; }
  bool HasUnlockedSpellClass(int /*spell_class*/) override { return false; }
  bool HasUnlockedWeaponBreakArt() override { return false; }
  bool HasUnlockedBattleAbility(int /*ability*/) override { return false; }
  std::span<const std::uint8_t> AshleyName() override { return {}; }
  const char* LimbName(int /*limb*/) override { return ""; }
  void BeginOverlayLoad(int sub_menu, bool /*main_menu_program*/) override {
    overlay_begins.push_back(sub_menu);
  }
  OverlayLoadResult PollOverlayLoad() override {
    ++overlay_polls;
    return overlay_result;
  }
  void ForgetOverlayLoad() override { ++overlay_discards; }
  OverlayLoadResult overlay_result = OverlayLoadResult::kReady;
  std::vector<int> overlay_begins;
  int overlay_polls = 0;
  int overlay_discards = 0;
  void ResetMainMenuOverlay() override {}
  bool ReleaseBackgroundBuffer() override { return false; }
  void StoreEquippedStats() override {}
  const content::NativeImage* AcquireBackground() override {
    return background ? &*background : nullptr;
  }
  bool BindBackground(const content::NativeImage& image) override {
    if (!background || &image != &*background) return false;
    bound_image = image;
    return true;
  }
  void ForgetBackgroundBuffer() override {}
  void UpdateMiscItemShortcut(int mode) override {
    shortcut_steps.push_back(mode);
  }
  std::vector<int> shortcut_steps;
  int RunSubmenu(fw::Submenu submenu, int /*state_index*/) override {
    submenus_run.push_back(submenu);
    return submenu_result;
  }
  void DestroyScreens() override { ++screens_destroyed; }
  void BindInventoryViews() override {}
  void UpdateStatPanels() override {}
  void ResetBattleInterface() override {}
  void SetBackgroundRaised(bool /*raised*/) override {}
  std::vector<std::uint8_t> field_shades;
  std::vector<std::uint8_t> panel_brightness;
  std::vector<VS::Render::DrawPolygon> geometry;
  void DrawGeometry(fw::Layer,
                    std::span<const VS::Render::DrawPolygon> draws) override {
    geometry.insert(geometry.end(), draws.begin(), draws.end());
  }
  void DrawBackdrop(std::int32_t /*depth*/, std::uint8_t brightness,
                    std::optional<std::uint8_t> underlay) override {
    panel_brightness.push_back(brightness);
    if (underlay) field_shades.push_back(*underlay);
  }
  void DrawSprite(fw::Layer layer, VS::Render::InterfaceSample sample,
                  const VS::Render::InterfaceSprite& sprite) override {
    if (sprites.empty()) first_layer = layer;
    sprites.push_back({sample, sprite});
  }
  fw::Layer first_layer{};
  VS::Render::FontStyle& FontStyle() override { return font; }
  void DrawCompactText(fw::Layer /*layer*/, std::string_view text,
                       std::uint32_t position, std::uint32_t color) override {
    compact_draws.push_back({std::string(text), position, color});
  }
  int FrameBufferIndex() override { return 0; }
  bool TabArrowsFrozen() override { return false; }
  fw::AshleyPreviewState AshleyPreview() override { return {}; }
  void SetAshleyPreview(const fw::AshleyPreviewState& /*preview*/) override {}
  std::optional<fw::AshleyMetrics> Ashley() override {
    if (settings_backdrop) return fw::AshleyMetrics{};
    return std::nullopt;
  }
  void BeginAshleyPreview() override {}
  void LoadActorPreview() override {}
  void ReleaseActorPreview() override {}
  void EndAshleyPreview() override {}
  void DrawAshleyPreview(const VS::Core::Math::Vec3& /*look_at*/,
                         const VS::Core::Math::Vec3& /*position*/) override {}
  void UpdateActorAssetQueue() override {}
  int FindFreeActorAssetRequest() override { return 0; }

  bool workspace = true;
  fw::StoryFlags story{};
  std::optional<content::NativeImage> background;
  std::optional<content::NativeImage> bound_image;
  fw::Settings settings{};
  std::array<fw::MenuRow, fw::kRowCount> rows{};
  std::array<std::uint8_t, fw::kStringBufferBytes> strings{};
  std::array<std::int32_t, fw::kRowTypeCount> row_types{};
  std::array<std::uint8_t, fw::kMenuMemoryBytes> memory{};
  std::optional<fw::RestrictionInputs> restrictions;
  std::vector<std::string> refusals;
  std::vector<fw::MenuSound> sounds;
  std::vector<std::uint8_t> shown;
  std::array<std::vector<fw::ItemText>, 2> items;
  content::NativeTextCatalog catalog;
  std::string shown_id;
  content::EquipmentDetail shown_detail;
  std::vector<CompactTextDraw> compact_draws;
  std::vector<fw::Submenu> submenus_run;
  int submenu_result = 0;
  int screens_destroyed = 0;
  std::vector<MenuSprite> sprites;
  VS::Render::FontStyle font;
};

struct Fixture {
  FakeHost host;
  fw::State state;
  fw::Tables tables;
  fw::Context ctx{.state = state, .host = host, .tables = tables};
};

content::NativeImage ExtractedBackground() {
  if (!std::filesystem::exists("Native\\data\\files.tsv")) {
    SKIP("No extracted data");
  }
  const auto manifest = content::LoadConversionManifest("Native\\data");
  if (!manifest) FAIL(manifest.error());
  if (!*manifest) FAIL("No native images");
  auto image = content::LoadMenuImage("Native\\data", **manifest,
                                      content::kMainMenuImage);
  if (!image) FAIL(image.error());
  return std::move(*image);
}

TEST_CASE("Menu background shades the current field only during a fade",
          "[menu-framework][field-geometry]") {
  Fixture f;
  f.state.main_menu.background_brightness = 100;
  fw::DrawBackground(f.ctx, 16);
  CHECK(f.host.field_shades.empty());
  fw::DrawBackground(f.ctx, 2);
  CHECK(f.host.field_shades == std::vector<std::uint8_t>{112});
  CHECK(f.host.panel_brightness == std::vector<std::uint8_t>{100, 16});
  CHECK(f.host.geometry.empty());
}

TEST_CASE("A scrolling menu row dims behind its twelve additive lines",
          "[menu-framework][scroll-panel]") {
  Fixture f;
  fw::MenuRow row{};
  row.x = 194;
  row.y = 162;
  row.w = 126;
  row.is_scrollable = 2;
  row.gradient_state = 4;
  row.text[0] = 0xFF;
  fw::DrawScrollableRow(f.ctx, row);
  REQUIRE(f.host.geometry.size() == 12);
  CHECK(f.host.geometry.front().corners[0].x == 194);
  CHECK(f.host.geometry.back().corners[1].x == 319);
  CHECK(f.host.geometry.back().underlay ==
        VS::Render::UnderlayShade{
            32, 8, VS::Render::ScreenRect{194, 162, 126, 12}, 0});
  CHECK(row.gradient_state == 3);
}

TEST_CASE("Menu background binds the native palette and full index plane",
          "[menu-framework][menu-background][extract]") {
  const bool game_over = GENERATE(false, true);
  const auto image = ExtractedBackground();
  Fixture f;
  f.host.background = image;
  if (game_over) {
    f.state.control.current_menu = 7;
    f.state.action_restrictions = 0x200;
    f.host.story.game_over = 1;
  }
  fw::LoadBackgroundTexture(f.ctx);
  REQUIRE(f.host.refusals.empty());
  const auto& bound = f.host.bound_image;
  if (!bound) FAIL("background not bound");
  CHECK(bound->indices == image.indices);
  CHECK(bound->palettes == image.palettes);
  CHECK(f.state.main_menu.background_brightness == 128);
}

TEST_CASE("Feathered rows reject missing glyphs before emitting scanlines",
          "[menu-framework][font-bounds]") {
  Fixture f;
  const std::array<std::uint16_t, 1> widths{6};
  f.tables.glyph_widths = widths;
  CHECK(fw::DrawFeatheredRowCharacter(f.ctx, 1, 12, {}, {}) == 12);
  CHECK(f.host.refusals.size() == 1);
  CHECK(f.host.sprites.empty());
}

void CheckFeatheredGlyph(std::span<const MenuSprite> sprites, bool reversed) {
  REQUIRE(sprites.size() == 12);
  CHECK(sprites.front().sample.sheet == VS::Render::InterfaceSheet::kVariable);
  CHECK(sprites.front().sample.blend == VS::Render::BlendMode::kAdd);
  CHECK(sprites.front().geometry.brightness_transparency ==
        (reversed ? 352 : 264));
  CHECK(sprites.back().geometry.brightness_transparency ==
        (reversed ? 264 : 352));
}

TEST_CASE("Feathered rows draw W and skip the game font space",
          "[menu-framework][font-bounds]") {
  const auto direction = GENERATE(0U, 0x80000000U);
  Fixture f;
  std::array<std::uint16_t, VS::Render::kVariableFontGlyphCount> widths{};
  const auto letter = content::VariableFontCell("W");
  const auto space = content::VariableFontCell(" ");
  if (!letter || !space) FAIL("missing W or space in the menu font");
  widths.at(*letter) = 9;
  f.tables.glyph_widths = widths;
  CHECK(fw::DrawFeatheredRowCharacter(f.ctx, *letter | direction, 12, {}, {}) ==
        21);
  CheckFeatheredGlyph(f.host.sprites, direction != 0);
  f.host.sprites.clear();
  CHECK(fw::DrawFeatheredRowCharacter(f.ctx, *space | direction, 21, {}, {}) ==
        21 + VS::Render::kVariableFontSpaceAdvance);
  CHECK(f.host.sprites.empty());
  CHECK(f.host.refusals.empty());
}

TEST_CASE("Menu integer glyphs retain the full signed native domain",
          "[menu-framework][menu][native-stat-display]") {
  const auto value = GENERATE(std::numeric_limits<std::int32_t>::min(),
                              std::numeric_limits<std::int32_t>::max(),
                              1342177280, -99, 0, 999);
  Fixture fixture;
  fw::DrawColoredInteger(
      fixture.ctx,
      {.value = value, .position = fw::PackXy(300, 80), .color = 0x808080}, {});
  std::string rendered;
  for (auto glyph = fixture.host.compact_draws.rbegin();
       glyph != fixture.host.compact_draws.rend(); ++glyph) {
    rendered += glyph->text.substr(1);
  }
  CHECK(rendered == std::to_string(value));
  CHECK(fixture.host.refusals.empty());
}

TEST_CASE("Menu integer comparison preserves stock digit placement and color",
          "[menu-framework][menu][native-stat-display]") {
  Fixture fixture;
  const auto end =
      fw::DrawComparedInteger(fixture.ctx, 432, fw::PackXy(100, 80), 400, {});
  CHECK(end == fw::PackXy(76, 80));
  CHECK(fixture.host.compact_draws ==
        std::vector<CompactTextDraw>{{"#2", fw::PackXy(100, 80), 0x804020},
                                     {"#3", fw::PackXy(92, 80), 0x804020},
                                     {"#4", fw::PackXy(84, 80), 0x804020}});
}

std::size_t Index(int row) { return static_cast<std::size_t>(row); }

// A row text with a spacing code and a non-printing code.
constexpr std::array<std::uint8_t, 7> kSampleText{
    kGlyphA,      kGlyphB, kSpacing,    kSpacingWidth,
    kNonPrinting, kGlyphC, kTerminator,
};

// SetMenuItem over a row a previous menu left selected.
fw::MenuRow& SetSampleRow(Fixture& f) {
  f.host.rows[Index(kSampleRow)].selected = 1;
  f.host.rows[Index(kSampleRow)].target0 = kRowX;
  return fw::SetMenuItem(f.ctx,
                         {.row = kSampleRow,
                          .x = kRowX,
                          .y = kRowY,
                          .w = kRowWidth,
                          .background_width = kRowBackground},
                         kSampleText);
}

// Every row idle and kRowWidth wide.
void IdleRows(Fixture& f) {
  for (auto& row : f.host.rows) {
    row.state = fw::RowState::kIdle;
    row.w = kRowWidth;
  }
}

TEST_CASE("Menu framework can force cursor memory for a screen",
          "[menu-framework][menu]") {
  Fixture fixture;
  constexpr int kMenuId = 3;
  fixture.host.memory[static_cast<std::size_t>(kMenuId) * 2] = 1;
  const std::array<fw::RowText, 2> texts{};
  const std::array<std::int32_t, 2> row_types{};

  fixture.host.settings.cursor_memory = 1;
  fw::CreateMenuRows(fixture.ctx, 2, kMenuId, texts, row_types);
  CHECK(fixture.state.main_menu.selected_row == 1);

  fixture.host.settings.cursor_memory = 0;
  fw::CreateMenuRows(fixture.ctx, 2, kMenuId, texts, row_types, true);
  CHECK(fixture.state.main_menu.selected_row == 1);
  CHECK(fixture.host.settings.cursor_memory == 0);

  fw::CreateMenuRows(fixture.ctx, 2, kMenuId, texts, row_types);
  CHECK(fixture.state.main_menu.selected_row == 0);
}

void OpenTeaList(Fixture& f) {
  const std::string name = "text.item.tea.name";
  const std::string help = "text.item.tea.help";
  const auto tokens = content::ParseNativeText("Practice{spacing:6}Tea", name);
  if (!tokens) FAIL(tokens.error());
  f.host.catalog.strings[name] = *tokens;
  const std::array rows{fw::RowText{
      .name = {}, .description = {}, .name_id = name, .help_id = help}};
  constexpr std::array<std::int32_t, 1> kFlags{5 << 9};
  fw::CreateMenuRows(f.ctx, 1, 3, rows, kFlags);
}

TEST_CASE("Inventory lists retain named labels and help until cancellation",
          "[menu-framework][named-inventory-rows]") {
  Fixture f;
  std::array<std::uint16_t, VS::Render::kVariableFontGlyphCount> widths{};
  widths.fill(6);
  f.tables.glyph_widths = widths;
  OpenTeaList(f);
  fw::UpdateRowSelection(f.ctx);
  CHECK(f.host.rows.front().count == 5);
  CHECK(f.state.row_text.front().label);
  IdleRows(f);
  fw::UpdateRowSelection(f.ctx);
  CHECK(f.host.shown_id == "text.item.tea.help");
  f.host.buttons.pressed = 0x40;
  fw::UpdateRowSelection(f.ctx);
  CHECK(fw::GetSelectedRow(f.ctx) == -2);
  CHECK(f.state.main_menu.list_text.empty());
  f.host.buttons = {};
  const std::array rows{
      fw::RowText{.name = kSampleText, .description = kSampleText}};
  fw::CreateMenuRows(f.ctx, 1, 3, rows, std::array<std::int32_t, 1>{});
  fw::UpdateRowSelection(f.ctx);
  CHECK_FALSE(f.state.row_text.front().label);
  CHECK(f.host.rows.front().text.front() == kGlyphA);
  CHECK(f.host.refusals.empty());
}

TEST_CASE("Action definitions keep their own row names after list creation",
          "[menu-framework][art-text]") {
  Fixture f;
  std::array<std::uint16_t, VS::Render::kVariableFontGlyphCount> widths{};
  widths.fill(6);
  f.tables.glyph_widths = widths;
  {
    const std::string name = "Technique with a longer native name";
    const std::array rows{fw::RowText{.name = {},
                                      .description = {},
                                      .name_id = "action.technique",
                                      .help_id = "text.break-arts.sirocco.help",
                                      .name_markup = name}};
    fw::CreateMenuRows(f.ctx, 1, 3, rows, std::array<std::int32_t, 1>{});
  }
  fw::UpdateRowSelection(f.ctx);
  CHECK(f.state.row_text.front().label);
  IdleRows(f);
  fw::UpdateRowSelection(f.ctx);
  CHECK(f.host.shown_id == "text.break-arts.sirocco.help");
  f.host.buttons.pressed = 0x40;
  fw::UpdateRowSelection(f.ctx);
  CHECK(f.state.main_menu.list_text.empty());
}

TEST_CASE("Action text and inventory text retain separate label owners",
          "[menu-framework][inventory-text]") {
  Fixture f;
  std::array<std::uint16_t, VS::Render::kVariableFontGlyphCount> widths{};
  widths.fill(6);
  f.tables.glyph_widths = widths;
  OpenTeaList(f);
  const std::array actions{
      fw::RowText{.name = {},
                  .description = {},
                  .name_id = "text.item.tea.name",
                  .help_id = "text.loot.restriction.use-prohibited"}};
  fw::CreateActionRows(f.ctx, 1, 3, actions, std::array<std::int32_t, 1>{});
  fw::UpdateActionMenu(f.ctx);
  IdleRows(f);
  fw::UpdateActionMenu(f.ctx);
  CHECK(f.state.row_text.at(fw::kActionRowBase).label);
  CHECK(f.host.shown_id == "text.loot.restriction.use-prohibited");
  f.host.buttons.pressed = 0x40;
  fw::UpdateActionMenu(f.ctx);
  CHECK(f.state.main_menu.action_text.empty());
  REQUIRE(f.state.main_menu.list_text.size() == 1);
  CHECK(f.state.main_menu.list_text.front().help == "text.item.tea.help");
}

TEST_CASE("Gem help retains its own slot count until the list is replaced",
          "[menu-framework][setup-text]") {
  Fixture f;
  const std::array rows{fw::RowText{.name = kSampleText,
                                    .description = {},
                                    .help_id = "text.setup.attach.weapon.slots",
                                    .slot_count = 3}};
  fw::CreateMenuRows(f.ctx, 1, 3, rows, std::array<std::int32_t, 1>{});
  fw::UpdateRowSelection(f.ctx);
  IdleRows(f);
  fw::UpdateRowSelection(f.ctx);
  CHECK(f.host.shown_id == "text.setup.attach.weapon.slots");
  CHECK(f.host.shown_slots == 3);
  fw::CloseRowsAndRememberCursor(f.ctx);
  OpenTeaList(f);
  REQUIRE(f.state.main_menu.list_text.size() == 1);
  CHECK_FALSE(f.state.main_menu.list_text.front().slot_count);
}

TEST_CASE("Equipment help keeps the copied stat line when changing pages",
          "[menu-framework][named-equipment]") {
  Fixture f;
  std::array<std::uint16_t, VS::Render::kVariableFontGlyphCount> widths{};
  widths.fill(6);
  f.tables.glyph_widths = widths;
  const auto tokens = content::ParseNativeText("Axe", "text.axe");
  if (!tokens) FAIL(tokens.error());
  f.host.catalog.strings["text.axe"] = *tokens;
  const content::EquipmentDetail detail{.line = "text.equipment.line.weapon",
                                        .material_name = *tokens};
  const fw::RowText text{.name = {},
                         .description = {},
                         .name_id = "text.axe",
                         .help_id = "text.help",
                         .detail = detail};
  fw::CreateMenuRows(f.ctx, 1, 3, std::array{text},
                     std::array<std::int32_t, 1>{});
  fw::UpdateRowSelection(f.ctx);
  IdleRows(f);
  fw::UpdateRowSelection(f.ctx);
  CHECK(f.host.shown_id == "text.help");
  CHECK(f.host.shown_detail == detail);
  f.host.shown_detail = {};
  fw::UpdateItemDetailsSelection(f.ctx, 3, text, 1U << 26, 1);
  CHECK(f.state.row_text[3].label);
  CHECK(f.host.rows[3].row_icon == 1);
  CHECK(f.host.shown_detail == detail);
  CHECK(f.host.refusals.empty());
}

TEST_CASE("Equipment cursor memory retains pages beyond a byte",
          "[menu-framework][dynamic-body-plans]") {
  Fixture f;
  f.host.settings.cursor_memory = 1;
  f.state.equipment_row = 299;
  std::vector<fw::RowText> texts(300);
  std::vector<std::int32_t> types(300);
  fw::CreateMenuRows(f.ctx, 300, 0x19142, texts, types);
  CHECK(fw::HighlightedRow(f.ctx) == 299);
  CHECK(f.state.main_menu.sub_menu_page > 255);
  static_cast<void>(fw::CloseRowsAndRememberCursor(f.ctx));
  fw::CreateMenuRows(f.ctx, 300, 0x19142, texts, types);
  CHECK(fw::HighlightedRow(f.ctx) == 299);
  CHECK(f.state.equipment_row + f.state.equipment_page == 299);
}

TEST_CASE("Owned Status detail transitions use Context rows",
          "[menu-framework][status-terminal-framework]") {
  Fixture fixture;
  auto& row = fixture.host.rows[13];
  row.x = 47;
  VS::Menu::Status::HoistOwnedEquipmentRow(fixture.ctx, 3);
  CHECK(row.state == fw::RowState::kSlideX);
  CHECK(row.target0 == 155);
  CHECK(row.selected == 1);
  CHECK(row.x == 47);
}

void CheckStatusRowStorage(Fixture& fixture, fw::LiveItemRowsHost& host) {
  const auto strings = host.StringBuffer();
  CHECK(strings.data() == fixture.host.strings.data());
  CHECK(strings.size() == fw::kStringBufferBytes);

  host.DeactivateRow(5);
  CHECK(fixture.host.rows[5].state == fw::RowState::kInactive);
}

TEST_CASE("Owned Status item rows use Context storage",
          "[menu-framework][status-terminal-framework]") {
  Fixture fixture;
  fw::LiveItemRowsHost host(&fixture.ctx);
  CheckStatusRowStorage(fixture, host);

  std::array<std::uint16_t, VS::Render::kVariableFontGlyphCount> widths{};
  widths.fill(6);
  fixture.tables.glyph_widths = widths;
  const auto tokens = content::ParseNativeText("AB", "text.test");
  if (!tokens) FAIL(tokens.error());
  fixture.host.catalog.strings["text.test"] = *tokens;
  const auto* row = host.SetMenuItemLabel({.row = 6,
                                           .x = kRowX,
                                           .y = kRowY,
                                           .w = kRowWidth,
                                           .background_width = kRowBackground},
                                          "text.test");
  REQUIRE(row == &fixture.host.rows[6]);
  CHECK(row->state == fw::RowState::kIdle);
  CHECK(row->x == kRowX);
  CHECK(row->y == kRowY);
  CHECK(fixture.state.row_text[6].label);
  CHECK(row->native_text_slot == 7);
}

TEST_CASE("Status detail transitions resolve the selected equipment page",
          "[menu-framework][status-terminal-framework][dynamic-body-plans]") {
  Fixture f;
  f.state.equipment_page = 291;
  auto& row = f.host.rows[18];
  row.x = 47;
  VS::Menu::Status::HoistOwnedEquipmentRow(f.ctx, 299);
  CHECK(row.state == fw::RowState::kSlideX);
  CHECK(row.target0 == 155);
  CHECK(row.selected == 1);
  CHECK(f.host.rows[10].selected == 0);
}

class SavedLabelPosition {
 public:
  SavedLabelPosition() = default;
  ~SavedLabelPosition() { VS::Menu::map::AreaMap().map_label_y = label_y_; }
  SavedLabelPosition(const SavedLabelPosition&) = delete;
  SavedLabelPosition& operator=(const SavedLabelPosition&) = delete;

 private:
  int label_y_ = VS::Menu::map::AreaMap().map_label_y;
};

void CheckDoorLabelRow(const fw::MenuRow& row, int label_y) {
  constexpr int kLabelRowX = 194;
  constexpr int kDoorRowWidth = 128;
  constexpr int kDoorRowBackground = 16;
  CHECK(row.native_text_slot == 1);
  CHECK(row.x == kLabelRowX);
  CHECK(row.y == label_y);
  CHECK(row.w == kDoorRowWidth);
  CHECK(row.background_width == kDoorRowBackground);
  CHECK(row.state == fw::RowState::kInactive);
}

void CheckDoorLeader() {
  using VS::Render::DrawCorner;
  const auto items = render_tests::ListedItems();
  REQUIRE(items.size() == 2);
  for (const auto& item : items) {
    CHECK(item.slot == 26);
    CHECK(VS::Render::IsFieldLine(item.polygon));
  }
  CHECK(items[0].polygon.corners[0] == DrawCorner{0, 0, 128, 128, 128});
  CHECK(items[0].polygon.corners[1] == DrawCorner{140, 48, 128, 128, 128});
  CHECK(items[1].polygon.corners[0] == items[0].polygon.corners[1]);
  CHECK(items[1].polygon.corners[1] == DrawCorner{194, 48, 128, 128, 128});
}

TEST_CASE("Owned Map door labels draw on Context rows",
          "[menu-framework][map-markers-live]") {
  constexpr int kLabelY = 40;
  constexpr int kLabelRowStep = 16;
  const SavedLabelPosition saved;
  VS::test_support::GpuFixture gpu;
  hud_rendering_fixture::LiveFrame frame(&gpu.renderer);
  VS::Legacy::ClearOTagR(frame.ordering.data(),
                         static_cast<int>(frame.ordering.size()));
  Fixture fixture;
  const std::array<std::uint32_t, fw::kGradientWindowWords> gradient{};
  fixture.tables.gradient_colors = gradient;
  std::array<std::uint16_t, VS::Render::kVariableFontGlyphCount> widths{};
  widths.fill(6);
  fixture.tables.glyph_widths = widths;
  const std::string name = "text.map.door.unknown.students-of-death";
  const auto label = content::ParseNativeText("Door{spacing:6}A", name);
  if (!label) FAIL(label.error());
  fixture.host.catalog.strings[name] = *label;
  VS::Menu::map::AreaMap().map_label_y = kLabelY;

  VS::Menu::map::LiveDrawDoorLabelContext(fixture.ctx, 0, 0, 0);

  CheckDoorLabelRow(fixture.host.rows[0], kLabelY);
  CheckDoorLeader();
  CHECK(fixture.host.geometry.size() == 2);
  CHECK(fixture.host.refusals.empty());
  CHECK(VS::Menu::map::AreaMap().map_label_y == kLabelY - kLabelRowStep);
}

TEST_CASE("Owned Status detail exit uses Context rows and sound",
          "[menu-framework][status-terminal-framework]") {
  Fixture fixture;
  IdleRows(fixture);
  fixture.host.rows[Index(fw::kActionRowBase)].w = 80;

  VS::Menu::Status::ExitOwnedEquipmentDetails(fixture.ctx, false);

  CHECK(fixture.host.sounds.size() == 1);
  CHECK(fixture.host.sounds[0] == fw::MenuSound::kLeave);
  CHECK(fixture.host.rows[0].state == fw::RowState::kSlideX);
  CHECK(fixture.host.rows[0].target0 == kScreenWidth);
  CHECK(fixture.host.rows[Index(fw::kActionRowBase)].state ==
        fw::RowState::kDismiss);
  CHECK(fixture.host.rows[Index(fw::kActionRowBase)].target0 == -80);
}

// func_800CABE0's state bits and restriction flags (BATTLE.PRG
// 5BF94.c:3535).
constexpr std::uint32_t kLocked = 0x80000;
constexpr std::uint32_t kLimited = 0x100000;
constexpr std::uint32_t kLimitBlocker = 0x40000000;
constexpr std::uint32_t kRegen = 1U << 12U;
constexpr std::uint32_t kWard = 1U << 13U;
constexpr std::int32_t kLockedFlag = 2;
constexpr std::int32_t kLimitedFlag = 4;
constexpr std::int32_t kSheathed = 8;
constexpr std::int32_t kNoMp = 0x20;
constexpr std::int32_t kNoHp = 0x40;
constexpr std::int32_t kRegenOrStrDown = 0x80;
constexpr std::int32_t kWarded = 0x100;
constexpr std::int32_t kEvent = 0x200;
constexpr int kEventMode = 2;
constexpr std::int32_t kHealthy = 10;

// The sort stat numbers of items1.h:695-949.
constexpr int kStatCategory = 0;
constexpr int kStatMaterial = 1;
constexpr int kStatRange = 2;
constexpr int kStatStrength = 8;
constexpr int kStatFirstClass = 11;
constexpr int kStatFirstAffinity = 17;
constexpr int kStatShieldFirstClass = 27;
constexpr int kStatShieldFirstAffinity = 33;
constexpr int kStatShieldFirstType = 40;
constexpr int kStatOutsideClasses = 40;
constexpr std::int32_t kSortId = 7;
constexpr std::int32_t kSortCount = 3;
constexpr std::int32_t kSortValue = 11;

fw::SortStats SampleSortStats() {
  fw::SortStats stats{.category = kSortId,
                      .material = kSortCount,
                      .range = kSortValue,
                      .strength = kSortValue};
  stats.classes[0] = kSortValue;
  stats.affinities[0] = kSortId;
  stats.types[1] = kSortCount;
  return stats;
}

// vs_MenuState.currentMenu values, menuStatus done, and the event
// menu that runs MENUF.PRG's results screen (BATTLE.PRG 5BF94.c:2966,
// MAINMENU.PRG C48.c:316).
constexpr std::uint8_t kChallengeMenu = 15;
constexpr std::uint8_t kMenuReturning = 0x7F;
constexpr std::int16_t kMenuDone = 2;

// An event opened the results screen and its overlay is already loaded.
void OpenEventResults(Fixture& f, std::uint8_t opened_without_main_menu) {
  f.state.loaded_sub_menu = static_cast<std::int8_t>(kChallengeMenu);
  f.state.control.current_menu = kChallengeMenu;
  f.state.control.loading = 0;
  f.state.action_restrictions = kEvent;
  f.state.opened_without_main_menu = opened_without_main_menu;
  f.host.submenu_result = 1;
}

// The first update ran the results screen once and left the event menu.
void CheckResultsReturned(const Fixture& f) {
  REQUIRE(f.host.submenus_run.size() == 1);
  CHECK(f.host.submenus_run.front() == fw::Submenu::kResults);
  CHECK(f.state.control.current_menu == kMenuReturning);
  CHECK(f.state.action_selection.menu_status == 0);
}

void CheckEventMenuClosed(const Fixture& f) {
  CHECK(f.host.submenus_run.size() == 1);
  CHECK(f.state.action_selection.menu_status == kMenuDone);
  CHECK(f.state.control.current_menu == fw::kMenuClosed);
}

void CheckFailedMenu(const Fixture& f) {
  CHECK(f.state.loaded_sub_menu == -1);
  CHECK(f.state.control.loading == 0);
  CHECK(f.state.control.current_menu == fw::kMenuClosed);
  CHECK(f.state.action_selection.menu_status == kMenuDone);
  CHECK(f.state.action_selection.selection_kind == 0);
  CHECK_FALSE(f.state.action_selection.item);
  CHECK(fw::ExecuteAbilityAction(f.state.action_selection) == 0);
  CHECK(f.host.submenus_run.empty());
  CHECK(f.host.overlay_discards == 1);
}

// One in 4.12 fixed point, and a quarter turn.
constexpr std::int16_t kFixedOne = 0x1000;
constexpr std::int16_t kQuarterTurn = 0x400;

// Points the generated row table at local rows for one test.
class LiveRows {
 public:
  LiveRows() : saved_(VS::Menu::Framework::SessionWorkspace().rows) {
    VS::Menu::Framework::SessionWorkspace().rows = rows;
  }
  ~LiveRows() { VS::Menu::Framework::SessionWorkspace().rows = saved_; }
  LiveRows(const LiveRows&) = delete;
  LiveRows& operator=(const LiveRows&) = delete;
  LiveRows(LiveRows&&) = delete;
  LiveRows& operator=(LiveRows&&) = delete;

  std::array<fw::MenuRow, fw::kRowCount> rows{};

 private:
  std::span<fw::MenuRow> saved_;
};

fw::MenuRow* SetLiveSampleRow() {
  std::array<char, 3> text{static_cast<char>(kGlyphA),
                           static_cast<char>(kGlyphB),
                           static_cast<char>(kTerminator)};
  return fw::SetLiveMenuItem(kSampleRow, kRowX, kRowY, kRowWidth,
                             kRowBackground, text.data());
}
}  // namespace

TEST_CASE("Menu framework refuses rows outside the menu table",
          "[menu-framework][menu]") {
  Fixture f;
  const int past_end = static_cast<int>(fw::kRowCount);
  CHECK(&fw::MenuItem(f.ctx, past_end) == &f.state.discard_row);
  CHECK(&fw::MenuItem(f.ctx, -1) == &f.state.discard_row);
  CHECK(f.host.refusals.size() == 2);
  CHECK(&fw::MenuItem(f.ctx, kSampleRow) == &f.host.rows[Index(kSampleRow)]);
  CHECK(f.host.refusals.size() == 2);

  // Without the workspace every row request is refused; the row loops refuse
  // the missing table once.
  constexpr std::size_t kWorkspaceRefusals = 4;
  f.host.workspace = false;
  CHECK(&fw::MenuItem(f.ctx, 0) == &f.state.discard_row);
  fw::FlyOutRowRight(f.ctx, kSampleRow);
  fw::ClearMenuExcept(f.ctx, kSampleRow);
  CHECK(fw::AreMenuRowsIdle(f.ctx));
  CHECK(f.host.refusals.size() == 2 + kWorkspaceRefusals);
  CHECK(f.state.discard_row.state == fw::RowState::kInactive);
}

TEST_CASE("Menu framework SetMenuItem places the row",
          "[menu-framework][menu]") {
  Fixture f;
  const fw::MenuRow& row = SetSampleRow(f);
  CHECK(&row == &f.host.rows[Index(kSampleRow)]);
  CHECK(row.state == fw::RowState::kIdle);
  CHECK(row.x == kRowX);
  CHECK(row.y == kRowY);
  CHECK(row.w == kRowWidth);
  CHECK(row.background_width == kRowBackground);
  CHECK(row.selected == 0);
  CHECK(row.target0 == 0);
}

TEST_CASE("Menu framework SetMenuItem copies the row text to its end",
          "[menu-framework][menu]") {
  Fixture f;
  const fw::MenuRow& row = SetSampleRow(f);
  // The spacing code keeps its width; the non-printing code is dropped.
  const std::array<std::uint8_t, 6> expected{kGlyphA,       kGlyphB, kSpacing,
                                             kSpacingWidth, kGlyphC, kRowEnd};
  CHECK(std::equal(expected.begin(), expected.end(), row.text.begin()));
  CHECK(f.host.refusals.empty());
}

TEST_CASE("Menu framework retains enemy names longer than the legacy slot",
          "[menu-framework][menu]") {
  Fixture f;
  std::vector<std::uint8_t> long_name(GENERATE(31, 39, 96), kGlyphA);
  long_name[5] = 0;
  long_name.back() = kTerminator;
  const fw::MenuRow& row =
      fw::SetMenuItem(f.ctx, {.row = kSampleRow}, long_name);

  const auto text = fw::MenuRowText(f.state, row);
  REQUIRE(text.size() >= long_name.size());
  CHECK(std::equal(long_name.begin(), long_name.end() - 1, text.begin()));
  CHECK(text[long_name.size() - 1] == kRowEnd);
  CHECK(f.host.refusals.empty());
}

TEST_CASE("Native menu names survive state copies and clear on reuse and exit",
          "[menu-framework][menu]") {
  Fixture f;
  std::vector<std::uint8_t> name(96, kGlyphA);
  name.back() = kTerminator;
  const auto original = fw::SetMenuItem(f.ctx, {.row = kSampleRow}, name);
  const auto saved = f.state;
  const auto& replacement =
      fw::SetMenuItem(f.ctx, {.row = kSampleRow}, kSampleText);
  CHECK(replacement.native_text_slot == 0);
  CHECK(fw::MenuRowText(f.state, replacement)[0] == kGlyphA);
  CHECK(fw::MenuRowText(f.state, replacement)[5] == kRowEnd);
  CHECK(fw::MenuRowText(saved, original).size() == name.size());
  CHECK(fw::MenuRowText(saved, original).back() == kRowEnd);
  fw::SetMenuItem(f.ctx, {.row = kSampleRow}, name);
  fw::ReleaseMenuRows(f.ctx);
  CHECK(f.state.row_text[kSampleRow].overflow.empty());
  CHECK(f.host.refusals.empty());
}

namespace {
void CheckLabelScroll(Fixture& f, const fw::RowPlacement& at) {
  content::NativeTextCatalog catalog;
  const std::string id = "text.item.tea.name";
  const auto name = content::ParseNativeText(std::string(40, 'A') + "Z", id);
  if (!name) FAIL(name.error());
  catalog.strings[id] = *name;
  std::vector<int> tail_frames;
  bool clipped = true;
  for (int frame = 0; frame < 187; ++frame) {
    auto* row = fw::SetMenuItemLabel(f.ctx, at, catalog, id);
    if (!row) FAIL("label refused");
    row->count = 100;
    f.host.sprites.clear();
    fw::DrawMenuItem(f.ctx, *row);
    for (const auto& sprite : f.host.sprites) {
      if (sprite.sample.sheet != VS::Render::InterfaceSheet::kVariable) {
        continue;
      }
      const int x = static_cast<std::int16_t>(sprite.geometry.packed_position);
      clipped = clipped && x >= 30 && x + 12 <= 150;
      if (sprite.sample.uv != f.host.sprites.front().sample.uv) {
        tail_frames.push_back(frame);
      }
    }
  }
  CHECK(clipped);
  // Nineteen cells fit alongside a three-digit count. The 22nd step
  // presents the final Z after the initial pause and 21 six-frame advances.
  REQUIRE(tail_frames.size() == 30);
  CHECK(tail_frames.front() == 156);
  CHECK(tail_frames.back() == 185);
}
}  // namespace

TEST_CASE(
    "Native row labels retain scroll on repeated placement and reset on "
    "replacement",
    "[menu-framework][native-loot-labels]") {
  Fixture f;
  std::array<std::uint16_t, VS::Render::kVariableFontGlyphCount> widths{};
  widths.fill(6);
  f.tables.glyph_widths = widths;
  const fw::RowPlacement at{.row = kSampleRow, .x = 24, .y = 50, .w = 152};
  CheckLabelScroll(f, at);
  CHECK(f.host.first_layer.base == fw::LayerBase::kOverlay);
  CHECK(f.host.first_layer.slot == 2);
  CHECK(f.host.refusals.empty());
  const auto& replacement = fw::SetMenuItem(f.ctx, at, kSampleText);
  CHECK(replacement.native_text_slot == 0);
  CHECK_FALSE(f.state.row_text.at(kSampleRow).label);
}

TEST_CASE("Command slides and restriction reasons use the same selected row",
          "[menu-framework][battle-menu]") {
  Fixture f;
  f.host.AllocateWorkspace();
  std::array<std::uint16_t, VS::Render::kVariableFontGlyphCount> widths{};
  widths.fill(6);
  f.tables.glyph_widths = widths;
  const std::array<std::uint8_t, 36> steps{};
  const std::array<std::uint8_t, 256> cursor{};
  f.tables.row_animation_steps = steps;
  f.tables.cursor_brightness = cursor;
  f.host.settings.menu_flags = 1;
  f.host.catalog.strings["text.battle.menu.magic"] = {{.identity = "A"}};
  f.state.action_restrictions = 2;
  fw::UpdateMainMenuSelection(f.ctx, 1);
  for (int i = 0; i < 11; ++i) fw::UpdateMainMenuSelection(f.ctx, 0);
  CHECK(fw::MenuItem(f.ctx, 0).native_text_slot != 0);
  CHECK(fw::MenuItem(f.ctx, 0).unselectable == 1);
  CHECK(f.host.restriction_reason == 1);
  CHECK(f.host.refusals.empty());
}

namespace {
using fw::CommandPage;
using VS::Input::Button;

struct CommandFixture : Fixture {
  std::array<std::uint16_t, VS::Render::kVariableFontGlyphCount> widths{};
  std::array<std::uint8_t, 36> steps{};
  std::array<std::uint8_t, 256> cursor{};

  explicit CommandFixture(bool enhanced) {
    state.enhanced = enhanced;
    widths.fill(6);
    tables.glyph_widths = widths;
    tables.row_animation_steps = steps;
    tables.cursor_brightness = cursor;
    host.settings.menu_flags = 0x3FF;
    for (auto id : content::kCommandTitles) {
      host.catalog.strings[std::string(id)] = {{.identity = "A"}};
    }
    fw::UpdateMainMenuSelection(ctx, 2);
    while (state.main_menu_cursor_animation < 0) {
      fw::UpdateMainMenuSelection(ctx, 0);
    }
  }

  void Press(Button button) {
    host.buttons = {.pressed = button, .repeat = button, .held = button};
    fw::UpdateMenuOverlay(ctx);
  }

  void CheckClosedWithTriangleHeld() {
    host.buttons = {.held = Button::Triangle};
    for (int i = 0; i < 6; ++i) fw::UpdateMenuOverlay(ctx);
    CHECK(state.control.current_menu == fw::kMenuClosed);
    CHECK(state.action_selection.menu_status == kMenuDone);
  }
};
}  // namespace

TEST_CASE("Command wrapping follows the visible rows and their pixel positions",
          "[menu-framework][preset]") {
  const bool enhanced = GENERATE(false, true);
  CommandFixture f(enhanced);
  const int last = enhanced ? 11 : 9;
  CHECK(f.host.rows.at(last).y == (enhanced ? 183 : 162));
  CHECK(f.host.rows.at(last + 1).state == fw::RowState::kInactive);
  f.host.buttons.repeat = Button::Up;
  fw::UpdateMainMenuSelection(f.ctx, 0);
  CHECK(f.state.submenu_states[0] == last);
  REQUIRE_FALSE(f.host.sprites.empty());
  CHECK(f.host.sprites.back().geometry.packed_position ==
        fw::PackXy(180, enhanced ? 175 : 154));
  f.Press(Button::Down);
  CHECK(f.state.submenu_states[0] == 0);
  CHECK(f.host.refusals.empty());
}

TEST_CASE("Enhanced cursor follows visible commands even with locked entries",
          "[menu-framework][preset]") {
  CommandFixture f(true);
  f.host.settings.menu_flags = GENERATE(0x3FFU, 0x3F8U, 0x88U);
  fw::UpdateMainMenuSelection(f.ctx, 2);
  while (f.state.main_menu_cursor_animation < 0) {
    fw::UpdateMainMenuSelection(f.ctx, 0);
  }
  int y = 18;
  for (int entry = 0; entry < 12; ++entry) {
    if (entry < 10 && !(f.host.settings.menu_flags & (1U << entry))) continue;
    CAPTURE(entry, y);
    f.host.sprites.clear();
    fw::UpdateMainMenuSelection(f.ctx, 0);
    CHECK(f.state.submenu_states[0] == entry);
    CHECK(f.host.rows.at(entry).y == y);
    REQUIRE_FALSE(f.host.sprites.empty());
    CHECK(f.host.sprites.back().geometry.packed_position ==
          fw::PackXy(180, y - 8));
    y += 15;
    f.host.buttons.repeat = Button::Down;
  }
}

namespace {
void CheckCompactPanel(CommandFixture& f, int lines) {
  for (int i = 0; i < lines; ++i) {
    const auto& row = f.host.rows.at(i);
    CAPTURE(i);
    CHECK(row.state != fw::RowState::kInactive);
    CHECK(row.y == 18 + 15 * i);
    CHECK(row.native_text_slot != 0);
  }
  CHECK(f.host.rows.at(lines).state == fw::RowState::kInactive);
  f.host.sprites.clear();
  f.host.buttons = {};
  fw::UpdateMainMenuSelection(f.ctx, 0);
  REQUIRE_FALSE(f.host.sprites.empty());
  const int first_choice = lines == 5 ? 3 : 2;
  const auto& choice = f.host.rows.at(first_choice);
  CHECK(choice.w < f.host.rows[1].w);
  CHECK(choice.x + choice.w == 320);
  CHECK(f.host.sprites.back().geometry.packed_position ==
        fw::PackXy(choice.x - 14, choice.y - 3));
}
}  // namespace

TEST_CASE("Enhanced commands never load event overlays or change unlocks",
          "[menu-framework][preset]") {
  CommandFixture f(true);
  f.Press(Button::Up);
  f.Press(Button::Up);
  const auto entry = f.state.submenu_states[0];
  f.Press(Button::Circle);
  CHECK(f.state.main_menu.panel.page == CommandPage::kConfig);
  CheckCompactPanel(f, 3);
  f.Press(Button::Cross);
  CHECK(f.state.main_menu.panel.page == CommandPage::kRoot);
  CHECK(f.state.submenu_states[0] == entry);
  CHECK(f.host.overlay_begins.empty());
  CHECK(f.host.submenus_run.empty());
  CHECK(f.host.refusals.empty());
}

namespace {
void OpenDisplayConfig(CommandFixture& f,
                       VS::Platform::EnhancementControls& controls) {
  auto accept = [](std::string_view, std::string_view) {
    return std::expected<void, std::string>{};
  };
  for (const auto* id :
       {"vsync", "resolution-scale", "aspect-ratio", "room-detail",
        "wide-scenes", "interface-scale", "image-filtering", "window-mode",
        "texture-stability", "scene-edges", "room-loading", "frame-stats",
        "field-fit", "edge-smoothing", "anisotropy", "crt", "hd-text"}) {
    REQUIRE(
        controls.settings.Attach(id, VS::Platform::DisplayModes(id), accept));
  }
  for (const auto* feature :
       {"frame-interpolation", "loading-prefetch", "control-help",
        "controller-notices", "device-prompts"}) {
    REQUIRE(controls.settings.Attach(feature, {"off", "on"}, accept));
  }
  REQUIRE(
      controls.settings.Attach("frame-pacing", {"off", "60", "120"}, accept));
  f.state.controls = &controls;
  f.Press(Button::Up);
  f.Press(Button::Up);
  f.Press(Button::Circle);
  REQUIRE(f.state.main_menu.panel.page == CommandPage::kConfig);
}
}  // namespace

TEST_CASE("Enhanced command information follows the scrolling selection",
          "[menu-framework][preset][command-help]") {
  VS::Platform::EnhancementSettings settings(false);
  VS::Platform::EnhancementControls controls{settings};
  CommandFixture f(true);
  OpenDisplayConfig(f, controls);
  REQUIRE(f.host.settings_backdrop);
  const auto& panel = f.state.main_menu.panel;
  for (int tab = 0; tab < 8; ++tab) {
    REQUIRE(panel.tab == tab);
    do {
      const auto before = f.host.setting_help;
      f.Press(Button::Down);
      CHECK(f.host.setting_help != before);
      CHECK(f.host.refusals.empty());
    } while (panel.choice != 0);
    f.Press(Button::R1);
  }
  CHECK(panel.tab == 0);
  CHECK_FALSE(f.host.panel_brightness.empty());
  f.Press(Button::Cross);
  CHECK_FALSE(f.host.settings_backdrop);
}

TEST_CASE("Enhanced Config queues individual display changes",
          "[menu-framework][preset][pacing]") {
  VS::Platform::EnhancementSettings settings(false);
  VS::Platform::EnhancementControls controls{settings};
  CommandFixture f(true);
  OpenDisplayConfig(f, controls);
  f.Press(Button::R1);
  f.Press(Button::R1);
  f.Press(Button::Right);
  CHECK(settings.Mode("vsync") == "on");
  REQUIRE(settings.ApplyPending().size() == 1);
  CHECK(settings.Mode("vsync") == "off");
  f.Press(Button::Down);
  f.Press(Button::Left);
  REQUIRE(settings.ApplyPending().size() == 1);
  CHECK(settings.Mode("frame-pacing") == "120");
}

TEST_CASE("Triangle closes a settings list to the field while Cross backs up",
          "[menu-framework][preset][settings-exit]") {
  VS::Platform::EnhancementSettings settings(false);
  VS::Platform::EnhancementControls controls{settings};
  CommandFixture f(true);
  f.state.controls = &controls;
  f.Press(Button::Up);
  f.Press(Button::Up);
  f.Press(Button::Circle);
  REQUIRE(f.state.main_menu.panel.page == CommandPage::kConfig);
  f.Press(Button::L1);
  REQUIRE(f.state.main_menu.panel.tab == 7);
  const bool close = GENERATE(true, false);
  f.Press(close ? Button::Triangle : Button::Cross);
  CHECK_FALSE(f.host.settings_backdrop);
  CHECK(f.state.main_menu.panel.page == CommandPage::kRoot);
  CHECK(f.state.control.current_menu == (close ? fw::kMenuClosing : 0));
  if (close) f.CheckClosedWithTriangleHeld();
  CHECK(f.host.refusals.empty());
}

TEST_CASE("Config tabs use the Items title and list spacing with a Back row",
          "[menu-framework][preset][controller-notices]") {
  VS::Platform::EnhancementSettings settings(false);
  VS::Platform::EnhancementControls controls{settings};
  CommandFixture f(true);
  OpenDisplayConfig(f, controls);
  const auto& bottom = f.host.rows.at(7);
  const auto width = bottom.w;
  CHECK(f.host.rows.at(0).y == 18);
  CHECK(f.host.rows.at(1).y == 34);
  CHECK(f.host.rows.at(2).y == 50);
  CHECK(f.host.rows.at(1).selected != 0);
  f.Press(Button::Up);
  CHECK(bottom.selected != 0);
  CHECK(width < f.host.rows.at(2).w);
  CHECK(f.host.rows.at(8).state == fw::RowState::kInactive);
  f.Press(Button::Down);
  CHECK(bottom.w == width);
  CHECK(f.state.main_menu.panel.choice == 0);
}

namespace {
void ChangeSetting(CommandFixture& f,
                   VS::Platform::EnhancementSettings& settings,
                   Button direction) {
  f.Press(direction);
  const auto changes = settings.ApplyPending();
  REQUIRE(changes.size() == 1);
  REQUIRE_FALSE(changes.front().error);
}
}  // namespace

TEST_CASE("Graphics effects switch independently in the running Config menu",
          "[menu-framework][display-effects]") {
  VS::Platform::EnhancementSettings settings(false);
  VS::Platform::EnhancementControls controls{settings};
  CommandFixture f(true);
  OpenDisplayConfig(f, controls);
  f.Press(Button::R1);
  for (int i = 0; i < 4; ++i) f.Press(Button::Down);
  ChangeSetting(f, settings, Button::Right);
  f.Press(Button::Down);
  ChangeSetting(f, settings, Button::Right);
  f.Press(Button::Down);
  ChangeSetting(f, settings, Button::Right);
  CHECK(settings.Mode("edge-smoothing") == "on");
  CHECK(settings.Mode("anisotropy") == "2x");
  CHECK(settings.Mode("crt") == "on");
  ChangeSetting(f, settings, Button::Left);
  CHECK(settings.IsBase("crt"));
  CHECK(settings.IsBase("texture-stability"));
  CHECK(settings.IsBase("image-filtering"));
}

TEST_CASE("The optional button guide wraps and returns without a submenu load",
          "[menu-framework][preset][control-help]") {
  VS::Platform::EnhancementSettings settings(false);
  VS::Platform::EnhancementControls controls{settings};
  CommandFixture f(true);
  OpenDisplayConfig(f, controls);
  f.Press(Button::Square);
  CHECK(f.state.main_menu.panel.page == CommandPage::kConfig);
  for (int i = 0; i < 4; ++i) f.Press(Button::R1);
  f.Press(Button::Up);
  f.Press(Button::Up);
  ChangeSetting(f, settings, Button::Right);
  f.Press(Button::Square);
  REQUIRE(f.state.main_menu.panel.page == CommandPage::kGuide);
  CHECK(f.host.rows.front().w != 0);
  f.Press(Button::Left);
  CHECK(f.state.main_menu.panel.choice == 2);
  f.Press(Button::Right);
  CHECK(f.state.main_menu.panel.choice == 0);
  f.Press(Button::Cross);
  CHECK(f.state.main_menu.panel.page == CommandPage::kConfig);
  ChangeSetting(f, settings, Button::Left);
  CHECK(settings.IsBase("control-help"));
}

TEST_CASE(
    "Guide and tab controls follow the effective keyboard without reopening",
    "[menu-framework][device-prompts]") {
  VS::Platform::EnhancementSettings settings(false);
  VS::Platform::EnhancementControls controls{settings};
  VS::Input::InputSystem input;
  VS::Input::BindingProfile profile(input.CurrentBindings(), {});
  CommandFixture f(true);
  OpenDisplayConfig(f, controls);
  input.EnableDevicePrompts(true);
  for (int i = 0; i < 4; ++i) f.Press(Button::R1);
  f.Press(Button::Up);
  f.Press(Button::Up);
  ChangeSetting(f, settings, Button::Right);
  f.Press(Button::Square);
  const auto jump = f.state.row_text.at(3).label;
  REQUIRE(jump);
  const auto heading = f.state.row_text.front().label;
  input.SetBindings(profile.Effective(false, true));
  f.Press(Button::L1);
  CHECK(f.state.row_text.at(3).label != jump);
  CHECK(f.state.row_text.front().label == heading);
  fw::DrawTabNavigation(f.ctx, 1);
  REQUIRE_FALSE(f.host.compact_draws.empty());
  CHECK(f.host.compact_draws.back().text == "R");
  input.EnableDevicePrompts(false);
  f.host.compact_draws.clear();
  fw::DrawTabNavigation(f.ctx, 1);
  REQUIRE(f.host.compact_draws.size() == 4);
  CHECK(f.host.compact_draws.at(2).text == "1");
}

TEST_CASE("Original cadence and window mode restore independently of the cap",
          "[menu-framework][preset][pacing]") {
  VS::Platform::EnhancementSettings settings(false);
  VS::Platform::EnhancementControls controls{settings};
  CommandFixture f(true);
  OpenDisplayConfig(f, controls);
  f.Press(Button::R1);
  f.Press(Button::R1);
  f.Press(Button::Down);
  f.Press(Button::Down);
  ChangeSetting(f, settings, Button::Right);
  CHECK(settings.Mode("frame-interpolation") == "on");
  ChangeSetting(f, settings, Button::Left);
  f.Press(Button::L1);
  f.Press(Button::L1);
  ChangeSetting(f, settings, Button::Left);
  VS::Platform::EnhancementSettings restored(false);
  VS::Platform::EnhancementControls next{restored};
  CommandFixture restart(true);
  OpenDisplayConfig(restart, next);
  REQUIRE(restored.RequestPreferences(settings.FormatPreferences()).empty());
  REQUIRE(restored.ApplyPending().size() == 1);
  CHECK(restored.Mode("window-mode") == "borderless");
  CHECK(restored.IsBase("frame-interpolation"));
  CHECK(restored.IsBase("frame-pacing"));
}

TEST_CASE("Room prefetch is independent of display modes and wraps to Back",
          "[menu-framework][preset][prefetch]") {
  VS::Platform::EnhancementSettings settings(false);
  VS::Platform::EnhancementControls controls{settings};
  CommandFixture f(true);
  OpenDisplayConfig(f, controls);
  f.Press(Button::R1);
  f.Press(Button::R1);
  f.Press(Button::Down);
  f.Press(Button::Down);
  f.Press(Button::Down);
  f.Press(Button::Circle);
  REQUIRE(settings.ApplyPending().size() == 1);
  CHECK(settings.Mode("loading-prefetch") == "on");
  CHECK(settings.IsBase("vsync"));
  CHECK(settings.IsBase("frame-pacing"));
  f.Press(Button::L1);
  f.Press(Button::L1);
  f.Press(Button::Down);
  ChangeSetting(f, settings, Button::Right);
  CHECK(settings.Mode("aspect-ratio") == "16:9");
  for (int i = 0; i < 5; ++i) f.Press(Button::Down);
  CHECK(f.state.main_menu.panel.choice == 0);
  f.Press(Button::Up);
  f.Press(Button::Circle);
  CHECK(f.state.main_menu.panel.page == CommandPage::kRoot);
}

TEST_CASE("Performance tab exposes room art and frame statistics",
          "[menu-framework][preset][pacing]") {
  VS::Platform::EnhancementSettings settings(false);
  VS::Platform::EnhancementControls controls{settings};
  CommandFixture f(true);
  OpenDisplayConfig(f, controls);
  f.Press(Button::R1);
  f.Press(Button::R1);
  for (int i = 0; i < 4; ++i) f.Press(Button::Down);
  ChangeSetting(f, settings, Button::Right);
  CHECK(settings.Mode("room-loading") == "black");
  CHECK(settings.IsBase("loading-prefetch"));
  f.Press(Button::Down);
  ChangeSetting(f, settings, Button::Right);
  CHECK(settings.Mode("frame-stats") == "on");
  CHECK(settings.IsBase("frame-pacing"));
}

TEST_CASE("Wide scene choice is independent of the selected aspect",
          "[menu-framework][preset][aspect]") {
  VS::Platform::EnhancementSettings settings(false);
  VS::Platform::EnhancementControls controls{settings};
  CommandFixture f(true);
  OpenDisplayConfig(f, controls);
  f.Press(Button::Down);
  f.Press(Button::Down);
  ChangeSetting(f, settings, Button::Right);
  CHECK(settings.Mode("wide-scenes") == "on");
  CHECK(settings.IsBase("aspect-ratio"));
  ChangeSetting(f, settings, Button::Left);
  CHECK(settings.IsBase("wide-scenes"));
  f.Press(Button::Down);
  ChangeSetting(f, settings, Button::Right);
  CHECK(settings.Mode("scene-edges") == "sharp");
  f.Press(Button::Down);
  ChangeSetting(f, settings, Button::Right);
  CHECK(settings.Mode("field-fit") == "fill");
  CHECK(settings.IsBase("wide-scenes"));
  CHECK(settings.IsBase("aspect-ratio"));
}

namespace {
struct BindingFixture : CommandFixture {
  VS::Input::BindingProfile profile{VS::Input::DefaultBindings(), {}};
  VS::Platform::EnhancementSettings settings{false};
  VS::Platform::EnhancementControls controls{settings, {}, &profile};

  BindingFixture() : CommandFixture(true) {
    for (auto id : {"control-remapping", "mouse-controls", "free-look"}) {
      REQUIRE(settings.Attach(id, {"off", "on"},
                              [](std::string_view, std::string_view) {
                                return std::expected<void, std::string>{};
                              }));
      REQUIRE(
          settings.Request(id, "on", VS::Platform::EnhancementSource::kPlayer));
    }
    REQUIRE(settings.ApplyPending().size() == 3);
    state.controls = &controls;
    Press(Button::Up);
    Press(Button::Up);
    Press(Button::Circle);
    for (int i = 0; i < 3; ++i) Press(Button::L1);
    Press(Button::Down);
    Press(Button::Circle);
    REQUIRE(state.main_menu.panel.page == CommandPage::kBindings);
  }
};
}  // namespace

TEST_CASE("Edit controls returns to its row on the unified Config strip",
          "[menu-framework][remap][preset]") {
  BindingFixture f;
  f.Press(Button::Cross);
  const auto& panel = f.state.main_menu.panel;
  REQUIRE(panel.page == CommandPage::kConfig);
  CHECK(panel.tab == 5);
  CHECK(panel.choice == 1);
  f.Press(Button::R1);
  ChangeSetting(f, f.settings, Button::Left);
  CHECK(f.settings.IsBase("free-look"));
  f.Press(Button::Cross);
  CHECK(panel.page == CommandPage::kRoot);
  f.host.buttons = {};
  while (f.state.main_menu_cursor_animation < 0) {
    fw::UpdateMainMenuSelection(f.ctx, 0);
  }
  f.Press(Button::Down);
  f.Press(Button::Circle);
  CHECK(panel.page == CommandPage::kExit);
}

TEST_CASE("Action list selects Jump directly, previews a WASD swap and cancels",
          "[menu-framework][remap]") {
  BindingFixture f;
  for (int i = 0; i < 7; ++i) f.Press(Button::Down);
  CHECK(f.host.rows.at(9).selected != 0);
  f.Press(Button::Circle);
  auto& panel = f.state.main_menu.panel;
  REQUIRE(panel.candidate == "Space");
  f.Press(Button::Left);
  CHECK(panel.candidate == "Tab");
  f.Press(Button::Cross);
  CHECK(panel.candidate.empty());
  CHECK_FALSE(f.profile.TakeChange());
  f.Press(Button::Circle);
  f.Press(Button::Left);
  f.Press(Button::Circle);
  CHECK(f.profile.Custom().Primary(VS::Input::Action::kTriangle, false) ==
        "Space");
  CHECK(f.profile.Custom().Primary(VS::Input::Action::kSquare, false) == "Tab");
  CHECK(f.host.refusals.empty());
}

TEST_CASE("Controller actions scroll, swap and require reset confirmation",
          "[menu-framework][remap]") {
  BindingFixture f;
  f.Press(Button::Right);
  for (int i = 0; i < 6; ++i) f.Press(Button::Down);
  f.Press(Button::Circle);
  REQUIRE(f.state.main_menu.panel.candidate == "East");
  f.Press(Button::Left);
  f.Press(Button::Circle);
  const auto& pad = f.profile.Custom();
  CHECK(pad.Primary(VS::Input::Action::kCross, true) == "East");
  for (int i = 0; i < 11; ++i) f.Press(Button::Down);
  CHECK(f.host.rows.at(12).selected != 0);
  f.Press(Button::Circle);
  f.Press(Button::Cross);
  CHECK(pad != f.profile.Original());
  f.Press(Button::Circle);
  f.Press(Button::Circle);
  CHECK(pad == f.profile.Original());
  f.Press(Button::Down);
  f.Press(Button::Down);
  CHECK(f.state.main_menu.panel.choice == 0);
  CHECK(f.host.refusals.empty());
}

TEST_CASE("Both exits require a fresh direction and confirmation after No",
          "[menu-framework][preset]") {
  CommandFixture f(true);
  const bool desktop = GENERATE(false, true);
  f.Press(Button::Up);
  f.Press(Button::Circle);
  REQUIRE(f.state.main_menu.panel.page == CommandPage::kExit);
  CheckCompactPanel(f, 4);
  if (desktop) f.Press(Button::Down);
  f.Press(Button::Circle);
  CheckCompactPanel(f, 5);
  const auto& panel = f.state.main_menu.panel;
  CHECK(panel.page ==
        (desktop ? CommandPage::kConfirmDesktop : CommandPage::kConfirmTitle));
  f.host.buttons = {.repeat = Button::Down, .held = Button::Down};
  fw::UpdateMenuOverlay(f.ctx);
  f.Press(Button::Circle);
  REQUIRE(panel.page == CommandPage::kExit);
  f.Press(Button::Circle);
  f.Press(Button::Down);
  f.Press(Button::Circle);
  CHECK(panel.page == (desktop ? CommandPage::kLeaveForDesktop
                               : CommandPage::kLeaveForTitle));
  CHECK(f.host.overlay_begins.empty());
  CHECK(f.host.refusals.empty());
}

TEST_CASE("An overlay still loading cannot open an Enhanced exit prompt",
          "[menu-framework][preset]") {
  CommandFixture f(true);
  f.Press(Button::Up);
  f.state.control.loading = 1;
  f.host.overlay_result = OverlayLoadResult::kPending;
  f.Press(Button::Circle);
  CHECK(f.state.main_menu.panel.page == CommandPage::kRoot);
  CHECK(f.state.control.loading == 1);
  CHECK(f.host.sounds.back() == fw::MenuSound::kInvalid);
}

TEST_CASE("Native row labels reject unknown strings and unbound values",
          "[menu-framework][native-loot-labels]") {
  Fixture f;
  content::NativeTextCatalog catalog;
  const fw::RowPlacement at{.row = kSampleRow, .w = 152};
  const std::string id = "text.item.test.name";
  CHECK_FALSE(fw::SetMenuItemLabel(f.ctx, at, catalog, id));
  catalog.strings[id] = {{content::TextTokenKind::kArgument, "name"}};
  CHECK_FALSE(fw::SetMenuItemLabel(f.ctx, at, catalog, id));
  CHECK(f.host.refusals.size() == 2);
  CHECK(f.host.sprites.empty());
}

TEST_CASE("Long actor headers reveal their final glyph within the row",
          "[menu-framework][menu][names]") {
  Fixture f;
  std::array<std::uint16_t, VS::Render::kVariableFontGlyphCount> widths{};
  std::ranges::fill(widths, 7);
  f.tables.glyph_widths = widths;
  std::vector<std::uint8_t> name(40, kGlyphA);
  name.push_back(kGlyphC);
  name.push_back(kTerminator);
  auto& row =
      fw::SetMenuItem(f.ctx, {.row = kSampleRow, .x = 180, .w = 140}, name);
  row.scroll_text = true;
  bool inside = true;
  bool saw_tail = false;
  for (int frame = 0; frame < 400; ++frame) {
    f.host.sprites.clear();
    fw::DrawMenuItem(f.ctx, row);
    for (const auto& sprite : f.host.sprites) {
      if (sprite.sample.sheet != VS::Render::InterfaceSheet::kVariable) {
        continue;
      }
      const int x = static_cast<std::int16_t>(sprite.geometry.packed_position);
      const int width = static_cast<std::uint16_t>(sprite.geometry.packed_size);
      inside = inside && x >= row.x && x + width <= row.x + row.w;
      saw_tail = saw_tail || sprite.sample.uv == 216;
    }
  }
  CHECK(inside);
  CHECK(saw_tail);
  CHECK(f.host.refusals.empty());
  CHECK(fw::MenuRowText(f.state, row).size() == name.size());
}

TEST_CASE("Menu framework SetMenuItem stops at the end of an open source",
          "[menu-framework][menu]") {
  Fixture f;
  // A source without its terminator stops at the end of the span.
  const std::array<std::uint8_t, 2> open{kGlyphA, kGlyphB};
  const fw::MenuRow& refused = fw::SetMenuItem(f.ctx, {.row = 0}, open);
  CHECK(refused.text[0] == kGlyphA);
  CHECK(refused.text[2] == kRowEnd);
  CHECK(f.host.refusals.size() == 1);
}

TEST_CASE("Menu row text refuses a missing spacing argument without leaking it",
          "[menu-framework][menu]") {
  Fixture f;
  const std::array<std::uint8_t, 2> open{kGlyphA, kSpacing};
  const auto& row = fw::SetMenuItem(f.ctx, {.row = 0}, open);
  CHECK(row.text[0] == kGlyphA);
  CHECK(row.text[1] == kRowEnd);
  CHECK(f.host.refusals.size() == 1);
}

TEST_CASE("Menu framework fly-out left moves the action row",
          "[menu-framework][menu]") {
  Fixture f;
  IdleRows(f);
  CHECK(fw::AreMenuRowsIdle(f.ctx));

  // vs_mainMenu_menuItemFlyoutLeft moves the action row (row + 32).
  fw::FlyOutRowLeft(f.ctx, 0);
  const fw::MenuRow& action = f.host.rows[Index(fw::kActionRowBase)];
  CHECK(action.state == fw::RowState::kDismiss);
  CHECK(action.target0 == -kRowWidth);
  CHECK_FALSE(fw::AreMenuRowsIdle(f.ctx));
}

TEST_CASE("Menu framework ClearMenuExcept sends the other rows right",
          "[menu-framework][menu]") {
  Fixture f;
  IdleRows(f);
  // vs_mainMenu_clearMenuExcept sends every other list row right.
  fw::ClearMenuExcept(f.ctx, kSampleRow);
  CHECK(f.host.rows[Index(kSampleRow)].state == fw::RowState::kIdle);
  CHECK(f.host.rows[0].state == fw::RowState::kSlideX);
  CHECK(f.host.rows[0].target0 == kScreenWidth);
  CHECK(f.host.rows[Index(fw::kActionRowBase - 1)].state ==
        fw::RowState::kSlideX);
}

TEST_CASE("Menu framework fly-outs leave inactive rows in place",
          "[menu-framework][menu]") {
  Fixture f;
  IdleRows(f);
  f.host.rows[1].state = fw::RowState::kInactive;
  f.host.rows[1].target0 = 0;
  fw::FlyOutRowRight(f.ctx, 1);
  CHECK(f.host.rows[1].state == fw::RowState::kInactive);
  CHECK(f.host.rows[1].target0 == 0);
  CHECK(f.host.refusals.empty());
}

TEST_CASE("Menu framework quit delay closes on the fifth frame",
          "[menu-framework][menu]") {
  constexpr int kQuitFrames = 5;
  Fixture f;
  for (int frame = 1; frame <= kQuitFrames; ++frame) {
    CHECK(fw::QuitDelay(f.ctx) == (frame == kQuitFrames ? 1 : 0));
  }
  CHECK(fw::QuitDelay(f.ctx) == 0);
  f.state.main_menu = fw::MainMenuStatics{};
  CHECK(f.state.main_menu.quit_delay == 0);
  CHECK(f.state.main_menu.background_brightness ==
        fw::kInitialBackgroundBrightness);
  CHECK(f.state.main_menu.action_cost_panel_step == fw::kActionCostPanelHidden);
}

TEST_CASE("Menu framework restriction flags follow func_800CABE0",
          "[menu-framework][menu]") {
  fw::RestrictionInputs inputs;
  CHECK(fw::RestrictionFlagsOf(inputs, 0) == (kSheathed | kNoMp | kNoHp));
  inputs = {.weapon_drawn = true, .mp = kHealthy, .hp = kHealthy};
  CHECK(fw::RestrictionFlagsOf(inputs, 0) == 0);
  inputs.state_flags = kLocked | kLimited;
  CHECK(fw::RestrictionFlagsOf(inputs, 0) == (kLockedFlag | kLimitedFlag));
  inputs.state_flags = kLimited | kLimitBlocker;
  CHECK(fw::RestrictionFlagsOf(inputs, 0) == 0);
  inputs.state_flags = 0;
  inputs.statuses = kRegen;
  CHECK(fw::RestrictionFlagsOf(inputs, kEventMode) ==
        (kRegenOrStrDown | kEvent));
  inputs.statuses = 1U | kWard;
  CHECK(fw::RestrictionFlagsOf(inputs, 1) == (kRegenOrStrDown | kWarded));
}

TEST_CASE("Menu framework action restrictions need Ashley",
          "[menu-framework][menu]") {
  // Without Ashley the host refuses and only the event bit remains.
  Fixture f;
  CHECK(fw::ActionRestrictionFlags(f.ctx, kEventMode) == kEvent);
  CHECK(fw::ActionRestrictionFlags(f.ctx, 0) == 0);
  CHECK(f.host.refusals.size() == 2);
  f.host.restrictions = fw::RestrictionInputs{.weapon_drawn = true,
                                              .mp = kHealthy,
                                              .hp = kHealthy,
                                              .statuses = 1U | kWard};
  CHECK(fw::ActionRestrictionFlags(f.ctx, 0) == (kRegenOrStrDown | kWarded));
}

TEST_CASE("Menu framework information message keeps 96 bytes",
          "[menu-framework][menu]") {
  constexpr std::size_t kLongMessage = 120;
  constexpr std::uint8_t kLetter = 0x41;
  Fixture f;
  const std::vector<std::uint8_t> message(kLongMessage, kLetter);
  fw::SetInformationMessage(f.ctx, message);
  const auto& buffer = f.state.information_message;
  CHECK(buffer[0] == kChunkSize);
  CHECK(buffer[1] == 0);
  const std::span<const std::uint8_t> copied =
      std::span(buffer).subspan(2, fw::kInformationMessageCopyBytes);
  CHECK(std::all_of(copied.begin(), copied.end(),
                    [](std::uint8_t c) { return c == kLetter; }));
  CHECK(buffer[fw::kInformationMessageCopyBytes + 2] == kTerminator);
  CHECK(buffer[fw::kInformationMessageCopyBytes + 3] == kTerminator);
  CHECK(buffer[fw::kInformationMessageCopyBytes + 4] == 0);
  CHECK(f.host.shown.size() == fw::kInformationMessageBytes);
  CHECK(std::equal(f.host.shown.begin(), f.host.shown.end(), buffer.begin()));
}

TEST_CASE("Menu framework misc sort key reads the id or the count",
          "[menu-framework][menu]") {
  constexpr fw::MiscSortStats kMisc{.definition_order = kSortId,
                                    .count = kSortCount};
  CHECK(fw::MiscSortValue(kStatCategory, kMisc) == -kSortId);
  CHECK(fw::MiscSortValue(kStatStrength, kMisc) == kSortCount);
}

TEST_CASE("Menu framework weapon sort key reads the loadout stats",
          "[menu-framework][menu]") {
  Fixture f;
  const fw::SortStats stats = SampleSortStats();
  CHECK(fw::WeaponSortValue(f.ctx, kStatCategory, stats) == -kSortId);
  CHECK(fw::WeaponSortValue(f.ctx, kStatRange, stats) == kSortValue);
  CHECK(fw::WeaponSortValue(f.ctx, kStatStrength, stats) == kSortValue);
  CHECK(fw::WeaponSortValue(f.ctx, kStatFirstClass, stats) == kSortValue);
  CHECK(fw::WeaponSortValue(f.ctx, kStatFirstAffinity, stats) == kSortId);
  CHECK(f.host.refusals.empty());
}

TEST_CASE("Menu framework shield and equipment sort keys read the stats",
          "[menu-framework][menu]") {
  Fixture f;
  const fw::SortStats stats = SampleSortStats();
  CHECK(fw::ShieldSortValue(f.ctx, kStatMaterial, stats) == -kSortCount);
  CHECK(fw::ShieldSortValue(f.ctx, kStatShieldFirstClass, stats) == kSortValue);
  CHECK(fw::ShieldSortValue(f.ctx, kStatShieldFirstAffinity, stats) == kSortId);
  CHECK(fw::ShieldSortValue(f.ctx, kStatShieldFirstType, stats) == kSortCount);
  // Equipment stats past the shield's classes fold onto the weapon's.
  CHECK(fw::EquipmentSortValue(f.ctx, kStatShieldFirstClass, stats) ==
        kSortValue);
  CHECK(f.host.refusals.empty());
}

// The sorts a category reached: which list, the category the equipment sort
// was given (-1 for the others) and the stat.
struct SortCalls {
  std::vector<std::array<std::int32_t, 3>> made;
};

TEST_CASE("Owned category sorts run the sort for each category's list",
          "[menu-framework][menu]") {
  using Category = VS::Items::ItemCategory;
  constexpr fw::CategorySorts<SortCalls> kSorts{
      .weapons = [](SortCalls& calls,
                    std::int32_t stat) { calls.made.push_back({0, -1, stat}); },
      .shields = [](SortCalls& calls,
                    std::int32_t stat) { calls.made.push_back({1, -1, stat}); },
      .misc = [](SortCalls& calls,
                 std::int32_t stat) { calls.made.push_back({2, -1, stat}); },
      .equipment =
          [](SortCalls& calls, std::int32_t category, std::int32_t stat) {
            calls.made.push_back({3, category, stat});
          },
  };
  SortCalls calls;
  kSorts.Sort(calls, Category::kWeapon, kStatStrength);
  kSorts.Sort(calls, Category::kShield, kStatMaterial);
  kSorts.Sort(calls, Category::kMisc, kStatCategory);
  kSorts.Sort(calls, Category::kGem, kStatRange);
  kSorts.Sort(calls, Category::kBlade, kStatStrength);
  const std::vector<std::array<std::int32_t, 3>> expected{
      {0, -1, kStatStrength},
      {1, -1, kStatMaterial},
      {2, -1, kStatCategory},
      {3, static_cast<std::int32_t>(Category::kGem), kStatRange},
      {3, static_cast<std::int32_t>(Category::kBlade), kStatStrength},
  };
  CHECK(calls.made == expected);
}

TEST_CASE("Menu framework sort keys refuse elements past the record",
          "[menu-framework][menu]") {
  Fixture f;
  // The original read past the affinity array; the native key refuses.
  CHECK(fw::WeaponSortValue(f.ctx, kStatFirstAffinity + kStatOutsideClasses,
                            SampleSortStats()) == 0);
  CHECK(f.host.refusals.size() == 1);
}

TEST_CASE("Menu framework yaw and pitch matrices start at the identity",
          "[menu-framework][menu]") {
  const VS::Core::Math::Mat3 identity{
      .m = {{{kFixedOne, 0, 0}, {0, kFixedOne, 0}, {0, 0, kFixedOne}}}};
  CHECK(fw::BuildYawMatrix(0) == identity);
  CHECK(fw::BuildPitchMatrix(0) == identity);
}

TEST_CASE("Menu framework yaw matrix turns by the negated angle",
          "[menu-framework][menu]") {
  // _buildYawMatrix rotates by the negated angle about Y.
  const VS::Core::Math::Mat3 yaw = fw::BuildYawMatrix(kQuarterTurn);
  CHECK(yaw.m[0][0] == 0);
  CHECK(yaw.m[0][2] == kFixedOne);
  CHECK(yaw.m[2][0] == -kFixedOne);
  CHECK(yaw.m[1][1] == kFixedOne);
}

TEST_CASE("Menu framework pitch matrix turns about X",
          "[menu-framework][menu]") {
  const VS::Core::Math::Mat3 pitch = fw::BuildPitchMatrix(kQuarterTurn);
  CHECK(pitch.m[1][1] == 0);
  CHECK(pitch.m[1][2] == -kFixedOne);
  CHECK(pitch.m[2][1] == kFixedOne);
  CHECK(pitch.m[0][0] == kFixedOne);
}

TEST_CASE("Menu framework live SetMenuItem fills the generated row",
          "[menu-framework][menu]") {
  LiveRows live;
  const fw::MenuRow* row = SetLiveSampleRow();
  CHECK(row == &live.rows[Index(kSampleRow)]);
  CHECK(row->state == fw::RowState::kIdle);
  CHECK(row->x == kRowX);
  CHECK(row->y == kRowY);
  CHECK(row->w == kRowWidth);
  CHECK(row->background_width == kRowBackground);
  CHECK(row->text[0] == kGlyphA);
  CHECK(row->text[2] == kRowEnd);
}

TEST_CASE("Menu framework live rows fly out and deactivate",
          "[menu-framework][menu]") {
  const LiveRows live;
  const fw::MenuRow* row = SetLiveSampleRow();
  CHECK(fw::LiveMenuItem(kSampleRow) == row);
  CHECK(fw::AreLiveMenuRowsIdle() == 1);
  fw::FlyOutLiveRowRight(kSampleRow);
  CHECK(row->state == fw::RowState::kSlideX);
  CHECK(row->target0 == kScreenWidth);
  CHECK(fw::AreLiveMenuRowsIdle() == 0);
  fw::DeactivateLiveRow(kSampleRow);
  CHECK(row->state == fw::RowState::kInactive);
}

TEST_CASE("Menu framework live rows outside the table land in the discard row",
          "[menu-framework][menu]") {
  LiveRows live;
  // A row past the table, or no table at all, lands in the discard row.
  fw::MenuRow* const past_end =
      fw::LiveMenuItem(static_cast<int>(fw::kRowCount));
  REQUIRE(past_end != nullptr);
  CHECK(std::none_of(
      live.rows.begin(), live.rows.end(),
      [past_end](const fw::MenuRow& entry) { return &entry == past_end; }));
  VS::Menu::Framework::SessionWorkspace().rows = {};
  CHECK(fw::LiveMenuItem(0) != nullptr);
  CHECK(fw::AreLiveMenuRowsIdle() == 1);
}

TEST_CASE("Menu framework live quit delay restarts after a reload",
          "[menu-framework][menu]") {
  constexpr int kQuitFrames = 5;
  const LiveRows live;
  fw::ResetLiveMainMenuStatics();

  for (int frame = 1; frame < kQuitFrames; ++frame) {
    CHECK(fw::LiveQuitDelay() == 0);
  }
  fw::ResetLiveMainMenuStatics();
  for (int frame = 1; frame <= kQuitFrames; ++frame) {
    CHECK(fw::LiveQuitDelay() == (frame == kQuitFrames ? 1 : 0));
  }
  fw::ResetLiveMainMenuStatics();
}

TEST_CASE("Menu framework closes an event results screen after one completion",
          "[menu-framework][menu]") {
  // #410: the results screen returns 1 once its reward completes; the event
  // menu then returns and closes, so the screen is never called again.
  const auto without_main_menu = GENERATE(std::uint8_t{0}, std::uint8_t{1});
  Fixture f;
  OpenEventResults(f, without_main_menu);

  fw::UpdateMenuOverlay(f.ctx);
  CheckResultsReturned(f);
  fw::UpdateMenuOverlay(f.ctx);
  CheckEventMenuClosed(f);
  fw::UpdateMenuOverlay(f.ctx);
  CheckEventMenuClosed(f);
}

TEST_CASE("Menu framework keeps calling a pending event results screen",
          "[menu-framework][menu]") {
  constexpr std::size_t kPendingFrames = 3;
  Fixture f;
  OpenEventResults(f, 1);
  f.host.submenu_result = 0;

  for (std::size_t frame = 0; frame < kPendingFrames; ++frame) {
    fw::UpdateMenuOverlay(f.ctx);
  }
  CHECK(f.host.submenus_run.size() == kPendingFrames);
  CHECK(f.state.control.current_menu == kChallengeMenu);
  CHECK(f.state.action_selection.menu_status == 0);
}

TEST_CASE("A failed submenu cancels the selection without dispatch or repoll",
          "[menu-framework][menu-overlay-images][overlay-failure]") {
  const bool event = GENERATE(false, true);
  Fixture f;
  const auto target = event ? kChallengeMenu : 3;
  f.state.control.current_menu =
      static_cast<std::uint8_t>(target | (event ? 0 : fw::kOpenedFromMainMenu));
  f.state.action_restrictions = event ? kEvent : 0;
  f.state.action_selection.menu_status = 1;
  f.state.action_selection.selection_kind = 3;
  fw::SetExecuteAbility(
      f.state.action_selection, 42,
      VS::Items::ItemHandle{VS::Items::InventoryTable::kMisc, 280, 7, 99});
  f.state.submenu_states[Index(target)] = 3;
  f.host.overlay_result = OverlayLoadResult::kPending;
  fw::UpdateMenuOverlay(f.ctx);
  REQUIRE(f.state.control.loading == 1);
  f.host.overlay_result = OverlayLoadResult::kFailed;
  fw::UpdateMenuOverlay(f.ctx);
  fw::UpdateMenuOverlay(f.ctx);
  CheckFailedMenu(f);
  CHECK(f.state.submenu_states[Index(target)] == 0);
  CHECK(f.host.overlay_polls == 2);
  CHECK(f.host.overlay_begins == std::vector<int>{target});
  CHECK_FALSE(f.host.refusals.empty());
}

namespace {
void CheckShortcutCancelled(const Fixture& f) {
  CheckFailedMenu(f);
  CHECK(f.state.shortcut_invoked == 0);
  CHECK(f.state.opened_without_main_menu == 0);
  CHECK(f.host.shortcut_steps.empty());
}
}  // namespace

TEST_CASE("A failed main image cannot enter an item shortcut before retry",
          "[menu-framework][menu-overlay-images][overlay-failure]") {
  Fixture f;
  f.state.loaded_sub_menu = -1;
  f.state.control.current_menu = fw::kMenuClosed;
  f.host.overlay_result = OverlayLoadResult::kFailed;
  REQUIRE(fw::OpenShortcutMenu(f.ctx, 5) == 1);
  fw::UpdateMenuOverlay(f.ctx);
  fw::UpdateMenuOverlay(f.ctx);
  CheckShortcutCancelled(f);
  REQUIRE(fw::OpenShortcutMenu(f.ctx, 5) == 1);
  f.host.overlay_result = OverlayLoadResult::kReady;
  fw::UpdateMenuOverlay(f.ctx);
  fw::UpdateMenuOverlay(f.ctx);
  CHECK(f.host.overlay_begins == std::vector<int>{0, 0});
  CHECK(f.host.overlay_polls == 2);
  CHECK(f.host.shortcut_steps == std::vector<int>{1, 0});
  CHECK(f.host.overlay_discards == 1);
}

namespace {
// A Break Arts screen open in submenu state 2 under a returning main menu.
constexpr int kScreenStateIndex = 2;
constexpr std::uint8_t kBreakArtsMenu = 2;  // Break Arts entry 1, plus one
constexpr std::uint8_t kScreenOpenStep = 7;
constexpr std::uint8_t kArtResumeStep = 5;
constexpr std::uint16_t kArt = 187;
constexpr std::int16_t kArtSelection = 6;

struct ScreenExitFixture : Fixture {
  ScreenExitFixture() {
    state.submenu_states[kScreenStateIndex] = kScreenOpenStep;
    state.control.current_menu = kMenuReturning;
  }

  int Apply(fw::ScreenOutcome outcome, int index = kScreenStateIndex) {
    return fw::ApplyScreenExit(ctx, index,
                               {.outcome = outcome,
                                .screen = fw::Submenu::kBreakArts,
                                .action = kArt,
                                .resume_step = kArtResumeStep,
                                .selection_kind = kArtSelection});
  }
  [[nodiscard]] std::uint8_t Byte() const {
    return state.submenu_states[kScreenStateIndex];
  }
};
}  // namespace

TEST_CASE("Menu framework leaves a running screen's state byte",
          "[menu-framework][menu][menu-screen]") {
  ScreenExitFixture f;
  CHECK(f.Apply(fw::ScreenOutcome::kRunning) == 0);
  CHECK(f.Byte() == kScreenOpenStep);
  CHECK(f.state.control.current_menu == kMenuReturning);
}

TEST_CASE("Menu framework returns from a screen to the main menu",
          "[menu-framework][menu][menu-screen]") {
  ScreenExitFixture f;
  CHECK(f.Apply(fw::ScreenOutcome::kReturn) == 1);
  CHECK(f.Byte() == 0);
  CHECK(f.state.control.current_menu == kMenuReturning);
  CHECK(fw::ExecuteAbilityAction(f.state.action_selection) == 0);
}

TEST_CASE(
    "Closing the owned rename editor resumes Setup without closing the menu",
    "[menu-framework][menu-screen][rename-return]") {
  namespace rename = VS::Menu::Rename;
  constexpr int kRename = 8;
  constexpr int kSetup = 13;
  constexpr std::uint8_t kHidden = 10;
  constexpr auto kClose = static_cast<std::uint8_t>(rename::ScreenStep::kClose);
  Fixture f;
  fw::OwnedScreen<rename::Screen> editor(fw::MenuProgram::kMenu8);
  f.state.submenu_states[kSetup] = kScreenOpenStep;
  f.state.control.current_menu = kRename;
  f.state.submenu_states[kRename] = kClose;
  editor.Enter(kClose).Model().animation_step = kHidden;

  CHECK(rename::RunLiveScreen(f.ctx, editor, kRename) == 0);
  CHECK_FALSE(editor.Active());
  CHECK(f.state.control.current_menu == kSetup);
  CHECK(f.state.submenu_states[kRename] == 0);
  CHECK(f.state.submenu_states[kSetup] == kScreenOpenStep);
}

TEST_CASE("Menu framework closes the menu from a screen",
          "[menu-framework][menu][menu-screen]") {
  ScreenExitFixture f;
  CHECK(f.Apply(fw::ScreenOutcome::kClose) == 1);
  CHECK(f.Byte() == 0);
  CHECK(f.state.control.current_menu == kBreakArtsMenu);
  CHECK(f.state.control.return_state == 0);
  CHECK(f.state.action_selection.selection_kind == 0);
}

TEST_CASE("Menu framework runs a screen's action and resumes the screen",
          "[menu-framework][menu][menu-screen]") {
  ScreenExitFixture f;
  CHECK(f.Apply(fw::ScreenOutcome::kExecuteAction) == 1);
  CHECK(f.Byte() == 0);
  CHECK(fw::ExecuteAbilityAction(f.state.action_selection) == kArt);
  CHECK_FALSE(f.state.action_selection.item);
  CHECK(f.state.action_selection.selection_kind == kArtSelection);
  CHECK(f.state.control.execute_ability_type == kArtResumeStep);
  CHECK(f.state.control.return_state == kMenuReturning);
  CHECK(f.state.control.current_menu == kBreakArtsMenu);
}

TEST_CASE("Menu framework retains action identities beyond the halfword range",
          "[menu-framework][menu][menu-screen]") {
  ScreenExitFixture f;
  constexpr std::int32_t kNativeAction = 70000;
  CHECK(fw::ApplyScreenExit(f.ctx, kScreenStateIndex,
                            {.outcome = fw::ScreenOutcome::kExecuteAction,
                             .screen = fw::Submenu::kBreakArts,
                             .action = kNativeAction,
                             .resume_step = kArtResumeStep,
                             .selection_kind = kArtSelection}) == 1);
  CHECK(fw::ExecuteAbilityAction(f.state.action_selection) == kNativeAction);
  CHECK_FALSE(f.state.action_selection.item);
}

TEST_CASE("Menu framework preserves the packed item selection boundary",
          "[menu-framework][menu][menu-screen]") {
  fw::ActionSelection selection{};
  const VS::Items::ItemHandle item{VS::Items::InventoryTable::kMisc, 280, 7,
                                   99};
  selection.selection_kind =
      static_cast<std::int16_t>(VS::Field::ActionMenuChoice::kItem);
  fw::SetExecuteAbility(selection, 70000, item);
  CHECK(VS::Field::ActionMenuResultOf(selection).action_id == 70000);
  CHECK(selection.item == item);
  fw::SetExecuteAbility(selection, 42);
  CHECK_FALSE(selection.item);
}

TEST_CASE("Menu framework refuses a screen exit outside the state bytes",
          "[menu-framework][menu][menu-screen]") {
  ScreenExitFixture f;
  const int past_end = static_cast<int>(f.state.submenu_states.size());
  CHECK(f.Apply(fw::ScreenOutcome::kClose, past_end) == 0);
  CHECK(f.Apply(fw::ScreenOutcome::kClose, -1) == 0);
  CHECK(f.host.refusals.size() == 2);
  CHECK(f.state.control.current_menu == kMenuReturning);
  CHECK(f.Byte() == kScreenOpenStep);
}
TEST_CASE("Menu framework destroys owned screens with the interface",
          "[menu-framework][menu][menu-screen]") {
  Fixture f;
  f.state.submenu_states[1] = 9;
  fw::InitGameInterface(f.ctx);
  CHECK(f.host.screens_destroyed == 1);
  CHECK(f.state.submenu_states[1] == 0);
}

namespace {
// Module state as a program keeps it (Program.hpp).
struct ContainerProgramProbe {
  static constexpr fw::ProgramSet kPrograms{fw::MenuProgram::kMenuD};
  int value = 7;
  std::vector<int>* releases = nullptr;
  void Release() const {
    if (releases != nullptr) releases->push_back(value);
  }
};
struct SharedProgramProbe {
  static constexpr fw::ProgramSet kPrograms{fw::MenuProgram::kMenu3,
                                            fw::MenuProgram::kMenuB};
  int value = 0;
};
struct PeerProgramProbe {
  static constexpr fw::ProgramSet kPrograms{fw::MenuProgram::kMenuA};
  int value = 0;
};
struct ReleasingProgramProbe {
  static constexpr fw::ProgramSet kPrograms{fw::MenuProgram::kMenuA};
  int* seen = nullptr;
  void Release() const {
    if (seen != nullptr) *seen = fw::ProgramState<PeerProgramProbe>().value;
  }
};
}  // namespace

TEST_CASE("Program state lasts until its own program reloads",
          "[menu-framework][menu][menu-program]") {
  fw::EndProgramState(fw::MenuProgram::kMenuD);
  std::vector<int> releases;
  ContainerProgramProbe& state = fw::ProgramState<ContainerProgramProbe>();
  CHECK(state.value == 7);
  state.value = 9;
  state.releases = &releases;
  fw::EndProgramState(fw::MenuProgram::kMenu3);
  fw::EndProgramState(fw::MenuProgram::kMainMenu);
  CHECK(state.value == 9);
  CHECK(releases.empty());
  fw::EndProgramState(fw::MenuProgram::kMenuD);
  CHECK(releases == std::vector{9});
  CHECK(state.value == 7);
  CHECK(state.releases == nullptr);
  fw::EndProgramState(fw::MenuProgram::kMenuD);
  CHECK(releases == std::vector{9});
}

TEST_CASE("Program state keeps its address across reloads",
          "[menu-framework][menu][menu-program]") {
  ContainerProgramProbe* const state =
      &fw::ProgramState<ContainerProgramProbe>();
  CHECK(&fw::ProgramState<ContainerProgramProbe>() == state);
  state->value = 3;
  // The reload restarts the state where it was, as it re-read the statics.
  fw::EndProgramState(fw::MenuProgram::kMenuD);
  CHECK(&fw::ProgramState<ContainerProgramProbe>() == state);
  CHECK(state->value == 7);
}

TEST_CASE("Program state shared by two programs ends with either",
          "[menu-framework][menu][menu-program]") {
  fw::ProgramState<SharedProgramProbe>().value = 4;
  fw::EndProgramState(fw::MenuProgram::kMenuB);
  CHECK(fw::ProgramState<SharedProgramProbe>().value == 0);
  fw::ProgramState<SharedProgramProbe>().value = 5;
  fw::EndProgramState(fw::MenuProgram::kMenu4);
  CHECK(fw::ProgramState<SharedProgramProbe>().value == 5);
  fw::EndProgramState(fw::MenuProgram::kMenu3);
  CHECK(fw::ProgramState<SharedProgramProbe>().value == 0);
}

TEST_CASE("Program state releases before any of the program's state restarts",
          "[menu-framework][menu][menu-program]") {
  int seen = -1;
  fw::ProgramState<ReleasingProgramProbe>().seen = &seen;
  fw::ProgramState<PeerProgramProbe>().value = 6;
  fw::EndProgramState(fw::MenuProgram::kMenuA);
  CHECK(seen == 6);
  CHECK(fw::ProgramState<PeerProgramProbe>().value == 0);
  CHECK(fw::ProgramState<ReleasingProgramProbe>().seen == nullptr);
}

TEST_CASE("Menu programs are found by their disc image",
          "[menu-framework][menu][menu-program]") {
  using VS::Content::disc::Locate;
  CHECK(fw::ProgramAt(Locate("MENU/MAINMENU.PRG").lba) ==
        fw::MenuProgram::kMainMenu);
  CHECK(fw::ProgramAt(Locate("MENU/MENU9.PRG").lba) == fw::MenuProgram::kMenu9);
  CHECK(fw::ProgramAt(Locate("MENU/MENUD.PRG").lba) == fw::MenuProgram::kMenuD);
  CHECK_FALSE(fw::ProgramAt(Locate("MENU/MENUBG.BIN").lba).has_value());
}
