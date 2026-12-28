#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Audio/SoundPlaybackLive.hpp"
#include "Battle/Feedback.hpp"
#include "Battle/Hud.hpp"
#include "Battle/HudRenderingLiveFixture.hpp"
#include "Battle/StatusEffects.hpp"
#include "Boot/SessionLive.hpp"
#include "Content/CdDriveLive.hpp"
#include "Content/DataStore.hpp"
#include "Content/DiscLayout.hpp"
#include "Content/DiscQueue.hpp"
#include "Content/DiscReaderLive.hpp"
#include "Content/MapText.hpp"
#include "Content/ModuleData.hpp"
#include "Content/RoomGameplay.hpp"
#include "Core/Math/Matrix.hpp"
#include "Core/Math/Records.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Event/ScriptVmLiveState.hpp"
#include "Field/BackgroundLive.hpp"
#include "Field/BackgroundLiveState.hpp"
#include "Field/Doors.hpp"
#include "Field/EnvironmentLive.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/Manual.hpp"
#include "Field/Minimap.hpp"
#include "Field/Mpd.hpp"
#include "Field/RoomRenderingLive.hpp"
#include "Field/RoomRenderingLiveState.hpp"
#include "Field/RoomStateLive.hpp"
#include "Field/RoomStateLiveState.hpp"
#include "Input/ControllerLive.hpp"
#include "Menu/AreaScene.hpp"
#include "Menu/EquipmentDetailControllersLiveFixture.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/GameClearLifecycleLiveFixture.hpp"
#include "Menu/Map.hpp"
#include "Menu/MapDrawingLive.hpp"
#include "Menu/MapLoadingLive.hpp"
#include "Menu/MapSceneStorageLive.hpp"
#include "Menu/MapTerminalLive.hpp"
#include "Menu/MenuSessionRestore.hpp"
#include "Menu/OverlayLoadFixture.hpp"
#include "Menu/TextBoxStateLive.hpp"
#include "Menu/TextBoxTextLive.hpp"
#include "Render/DepthCueLive.hpp"
#include "Render/GameFontLive.hpp"
#include "Render/NativeTextLayout.hpp"
#include "Render/PageSpace.hpp"
#include "Render/RoomDrawLive.hpp"
#include "Save/MenuAssetsLive.hpp"
#include "State/Progress.hpp"
#include "State/StateFlags.hpp"
#include "TestSupport/CompactFontFixture.hpp"
#include "TestSupport/LiveProjection.hpp"
#include "TestSupport/NativeGpu.hpp"
#include "TestSupport/RoomInstances.hpp"

using VS::Content::disc::Locate;
using VS::Content::disc::LocateAs;

using VS::Core::Math::MATRIX;
using VS::test_support::SetProjectionDistance;
using VS::test_support::SetScreenOffset;

using VS::Legacy::ClearOTagR;

namespace {
namespace map = VS::Menu::map;
namespace content = VS::Content;
namespace memory = VS::Core::Memory;
namespace framework = VS::Menu::Framework;
using equipment_detail_tests::ArrayRestore;
using equipment_detail_tests::ValueRestore;
constexpr std::size_t kPrimitiveWords = 0x20000 / sizeof(std::uint32_t);
constexpr std::size_t kSceneEntry = 18;
constexpr std::uint32_t kUnwritten = 0xDEADBEEF;
constexpr std::size_t kTickBudget = 128;
constexpr std::uint8_t kMenuReturnTransition = 0x7F;
constexpr int kMapScreen = static_cast<int>(framework::Submenu::kMap) + 1;

struct RestorePages {
  VS::Render::PageSpace pages = VS::Render::GamePages();
  ~RestorePages() { VS::Render::GamePages() = std::move(pages); }
};

struct LiveWorld {
  ValueRestore<decltype(framework::SessionWorkspace().backdrop)> saved_panel{
      framework::SessionWorkspace().backdrop};
  VS::test_support::GpuFixture gpu;
  hud_rendering_fixture::InterfaceScene scene{&gpu.renderer};
  VS::test_support::CompactFontFixture compact;
  ValueRestore<map::AreaMapState> saved_area_map{map::AreaMap()};
  VS::Render::ScopedLiveVariableFont variable{
      VS::test_support::StockFonts().advances};
  ValueRestore<VS::Render::FrameScratch> saved_frame{
      VS::Render::FrameScratchpad()};
  ArrayRestore<void*, 2> saved_buffers{VS::Render::legacyPrimitiveBuffers};
  ArrayRestore<void*, 2> saved_tables{VS::Render::legacyOrderingTables};
  ValueRestore<int> saved_framebuffer{VS::Render::frameBuf};
  ValueRestore<decltype(VS::State::stateFlags)> saved_progress{
      VS::State::stateFlags};
  ValueRestore<decltype(VS::State::roomVisitProgress)> saved_visits{
      VS::State::roomVisitProgress};
  ValueRestore<decltype(VS::Input::LiveControllerState().buttons.pressed)>
      saved_pressed{VS::Input::LiveControllerState().buttons.pressed};
  ValueRestore<std::uint32_t> saved_previous{
      VS::Input::LiveControllerState().buttons.previous};
  ValueRestore<std::uint32_t> saved_repeat{
      VS::Input::LiveControllerState().buttons.repeat};
  ValueRestore<decltype(VS::Input::LiveControllerState().sticks)> saved_sticks{
      VS::Input::LiveControllerState().sticks};
  menu_session_tests::SavedMenuControl saved_menu;
  ValueRestore<std::span<VS::Menu::Framework::MenuRow>> saved_rows{
      VS::Menu::Framework::SessionWorkspace().rows};
  ValueRestore<std::uint8_t> saved_hide{
      VS::Menu::Framework::SessionState().main_menu.hide_menu};
  ValueRestore<int> saved_fade{
      VS::Menu::Framework::SessionState().main_menu.background_fade_step};
  ValueRestore<decltype(VS::Battle::hudHidden)> saved_hud{
      VS::Battle::hudHidden};
  ValueRestore<int> saved_hud_slide{VS::Battle::hudSlideOffset};
  ValueRestore<decltype(VS::Field::isFieldRenderingEnabled)> saved_field{
      VS::Field::isFieldRenderingEnabled};
  RestorePages saved_pages;
  ArrayRestore<VS::Menu::TextBoxState, std::size(VS::Menu::textBoxes)>
      saved_boxes{VS::Menu::textBoxes};
  ArrayRestore<VS::Content::DiscQueueSlot, 32> saved_requests{
      VS::Content::discRequestSlots.data()};
  ValueRestore<VS::Content::DiscRequestCounts> saved_counts{
      VS::Content::discRequestCounts};
  ValueRestore<VS::Content::DiscDrive> saved_drive{VS::Content::discDriveState};
  content::DataStore::ScopedOverride store;
  std::vector<std::byte> arena = std::vector<std::byte>(0x80000);
  memory::ScopedLiveGameHeap heap{arena};
  std::vector<std::uint32_t> primitives =
      std::vector<std::uint32_t>(kPrimitiveWords + 2, kUnwritten);
  std::array<std::uint32_t, 2084> ordering{};
  std::array<VS::Menu::Framework::MenuRow, framework::kRowCount> rows{};
  // With data, a room instance whose environment shows area map scene 1 and
  // whose minimap's current room is that scene's first room.
  std::optional<VS::test_support::ScopedRoomInstance> room;
  std::array<std::uint32_t, 0x180> sound_offsets{};
  std::array<std::uint16_t, 0x180> sound_banks{};
  VS::Audio::Playback::ScopedLiveEffectTables sounds{
      {.program_offsets = sound_offsets,
       .bank_selectors = sound_banks,
       .program_data = {}}};

  explicit LiveWorld(bool data = false) {
    const auto fonts = hud_rendering_fixture::Artwork();
    scene.field.BindFont(fonts.Get(content::SystemImage::kPrimaryFont),
                         fonts.Get(content::SystemImage::kSecondaryFont));
    if (data && !content::DataStore::OpenShared(R"(Native\data)")) {
      throw std::runtime_error(
          "Map terminal Live integration needs extracted data");
    }
    content::ResetLiveDiscDrive();
    content::InitializeLiveDiscQueue();
    REQUIRE(map::ResetMapTerminalColdState());
    framework::ResetLiveMainMenuStatics();
    VS::Menu::Framework::SessionWorkspace().rows = rows;
    menu_session_tests::ClearMenuControl();
    VS::Menu::Framework::SessionState().main_menu.background_fade_step = 0;
    VS::Menu::Framework::SessionState().main_menu.hide_menu = 0;
    VS::Battle::hudHidden = 0;
    VS::Battle::hudSlideOffset = 0;
    VS::Field::isFieldRenderingEnabled = 1;
    VS::Input::LiveControllerState().buttons.pressed = 0;
    VS::Input::LiveControllerState().buttons.previous = 0;
    VS::Input::LiveControllerState().buttons.repeat = 0;
    VS::Input::LiveControllerState().sticks.right.x = 128;
    VS::Input::LiveControllerState().sticks.right.y = 128;
    VS::Input::LiveControllerState().sticks.left.x = 128;
    VS::Input::LiveControllerState().sticks.left.y = 128;
    sound_offsets.fill(std::numeric_limits<std::uint32_t>::max());
    std::ranges::fill(VS::State::stateFlags.map_paling, 0);
    std::ranges::fill(VS::Menu::textBoxes, VS::Menu::TextBoxState{});
    SetProjectionDistance(256);
    SetScreenOffset(160, 112);
    VS::Render::frameBuf = 0;
    for (int buffer = 0; buffer < 2; ++buffer) {
      VS::Render::legacyPrimitiveBuffers[buffer] = primitives.data() + 1;
      VS::Render::legacyOrderingTables[buffer] = ordering.data();
    }
    ResetFrame();
    if (data) {
      REQUIRE(content::DataStore::Get()->SaveText() != nullptr);
      room.emplace(SceneFirstRoom(1));
    }
  }

  ~LiveWorld() {
    framework::DrainLiveMapScreen();
    if (!map::ResetMapTerminalColdState()) std::terminate();
    if (VS::Menu::Framework::SessionItemRows().items != nullptr) {
      static_cast<void>(framework::CloseLiveRowsAndRememberCursor());
    }
    framework::ClearLiveMenuExcept(framework::kNoRow);
    framework::ResetLiveMainMenuStatics();
    content::ResetLiveDiscDrive();
    content::InitializeLiveDiscQueue();
  }

  void ResetFrame() {
    scene.Open(ordering);
    VS::Render::FrameScratchpad().primitive_cursor = primitives.data() + 1;
    VS::Render::FrameScratchpad().ordering_table =
        ordering.data() + kSceneEntry;
    VS::Render::FrameScratchpad().overlay_ordering_table = ordering.data() + 2;
    ClearOTagR(ordering.data(), static_cast<int>(ordering.size()));
  }

  // A room whose environment shows the area map scene and whose minimap's
  // current room is that scene's first room.
  static VS::Content::RoomDefinition SceneFirstRoom(int scene) {
    const auto area = map::OpenLiveAreaScene(scene);
    if (!area || area->Area().rooms.empty()) {
      throw std::runtime_error("the area map has no first room");
    }
    const auto& first = area->Area().rooms.front();
    VS::Content::RoomDefinition definition = VS::test_support::MinimapRoomAt(
        first.zone, static_cast<std::int32_t>(first.slot));
    VS::Content::RoomEnvironment environment;
    environment.area_map_scene = scene;
    definition.gameplay.environment = environment;
    return definition;
  }

  int Tick(map::MapScreenInstance& screen, std::uint32_t pressed = 0,
           int held = 0, int repeat = 0, bool framework_tick = false) {
    ResetFrame();
    VS::Input::LiveControllerState().buttons.pressed = pressed;
    VS::Input::LiveControllerState().buttons.previous = held;
    VS::Input::LiveControllerState().buttons.repeat = repeat;
    if (framework_tick) framework::UpdateLiveScreen();
    return map::LiveUpdateOwnedScreen(screen);
  }

  bool OpenChooser(map::MapScreenInstance& screen) {
    VS::State::roomVisitProgress.area_flags[0] = (1 << 1) | (1 << 11);
    if (Tick(screen, 0x20) != 0 || screen.menu.view.menu_state != 2) {
      return false;
    }
    for (std::size_t tick = 0; tick < 40; ++tick) Tick(screen, 0, 0, 0, true);
    return screen.menu.view.menu_state == 2;
  }

  bool ChooseOtherScene(map::MapScreenInstance& screen) {
    const int original = screen.menu.view.current_scene;
    if (!OpenChooser(screen)) return false;
    const int direction = original == 1 ? 0x4000 : 0x1000;
    Tick(screen, 0, direction, direction, true);
    Tick(screen, 0x20, 0, 0, true);
    for (std::size_t tick = 0; tick < 40; ++tick) {
      if (screen.menu.view.menu_state == 4) return true;
      Tick(screen, 0, 0, 0, true);
    }
    return false;
  }

  // Runs the area swap the chooser began until the new area is shown.
  bool FinishSwap(map::MapScreenInstance& screen) {
    for (std::size_t tick = 0;
         tick < kTickBudget && screen.menu.view.menu_state != 1; ++tick) {
      Tick(screen, 0, 0, 0, true);
    }
    return screen.menu.view.menu_state == 1;
  }
};

map::AreaScene& ShownArea(map::MapScreenInstance& screen) {
  if (!screen.scene) throw std::runtime_error("the map shows no area");
  return *screen.scene;
}

template <typename File>
bool HasPendingRead(const File& file) {
  return std::ranges::any_of(
      VS::Content::discRequestSlots, [&file](const auto& slot) {
        return slot.file.lba == file.lba && slot.file.size == file.size &&
               slot.destination != nullptr;
      });
}

void CheckNoSceneOwners() {
  CHECK(VS::Menu::ReadLiveTextBox(0).text == nullptr);
  CHECK(VS::Menu::LivePageSource() != VS::Menu::PageTextSource::kMapRoom);
}

void CheckFrameworkMapScreenDrained() {
  framework::DrainLiveMapScreen();
  CHECK(memory::GameHeap().Empty());
  CHECK(map::AreaMap().current_map_row == 23);
  CHECK(std::ranges::all_of(map::AreaMap().scene_row_id_map,
                            [](std::int32_t scene) { return scene == -7; }));
}

void StartFrameworkMapScreen() {
  VS::Menu::Framework::SessionState().loaded_sub_menu = kMapScreen;
  VS::Menu::Framework::SessionState().opened_without_main_menu = 1;
  VS::Menu::Framework::SessionState().control.current_menu = kMapScreen;
  VS::Menu::Framework::SessionState().control.loading = 0;
  VS::Menu::Framework::SessionState().action_restrictions = 0;
  VS::Menu::Framework::SessionState().submenu_states[kMapScreen] = 3;
  VS::Menu::Framework::SessionState().submenu_states[kMapScreen - 1] =
      static_cast<char>(0xAA);
  map::AreaMap().current_map_row = 23;
  std::ranges::fill(map::AreaMap().scene_row_id_map, -7);
  REQUIRE(VS::Save::MemoryCard::LiveMenuAssetPhase() ==
          VS::Save::MemoryCard::MenuAssetPhase::kIdle);
  framework::UpdateLiveMainMenu(kMapScreen);
  CHECK(VS::Menu::Framework::SessionState().submenu_states[kMapScreen] == 4);
  CHECK(
      static_cast<unsigned char>(
          VS::Menu::Framework::SessionState().submenu_states[kMapScreen - 1]) ==
      0xAA);
  CHECK(map::AreaMap().current_map_row == 23);
  CHECK(std::ranges::all_of(map::AreaMap().scene_row_id_map,
                            [](std::int32_t scene) { return scene == -7; }));
  CHECK(VS::Content::discRequestCounts.waiting == 0);
  CHECK_FALSE(HasPendingRead(Locate("MENU/MAPBG.BIN")));
  CHECK(VS::Save::MemoryCard::LiveMenuAssetPhase() ==
        VS::Save::MemoryCard::MenuAssetPhase::kIdle);
}

bool AdvanceFrameworkMapToInput(LiveWorld& world) {
  for (std::size_t tick = 0; tick < kTickBudget; ++tick) {
    content::UpdateLiveDiscQueue();
    world.ResetFrame();
    framework::UpdateLiveScreen();
    framework::UpdateLiveMainMenu(kMapScreen);
    if (static_cast<unsigned char>(
            VS::Menu::Framework::SessionState().submenu_states[kMapScreen]) ==
            7 &&
        map::AreaMap().menu_state == 1) {
      return true;
    }
  }
  return false;
}

void OpenFrameworkAreaChooser(LiveWorld& world) {
  VS::State::roomVisitProgress.area_flags[0] = (1 << 1) | (1 << 11);
  world.ResetFrame();
  framework::UpdateLiveScreen();
  VS::Input::LiveControllerState().buttons.pressed = 0x20;
  framework::UpdateLiveMainMenu(kMapScreen);
  VS::Input::LiveControllerState().buttons.pressed = 0;
  REQUIRE(map::AreaMap().menu_state == 2);
  CHECK(VS::Menu::Framework::SessionState().main_menu.sub_menu_row_count == 2);
  for (std::size_t tick = 0; tick < 40; ++tick) {
    world.ResetFrame();
    framework::UpdateLiveScreen();
    framework::UpdateLiveMainMenu(kMapScreen);
  }
  CHECK(VS::Menu::Framework::SessionState().main_menu.sub_menu_row_count == 2);
}

bool ExitFrameworkMapThroughTriangle(LiveWorld& world) {
  world.ResetFrame();
  framework::UpdateLiveScreen();
  VS::Input::LiveControllerState().buttons.pressed = 0x10;
  framework::UpdateLiveMainMenu(kMapScreen);
  VS::Input::LiveControllerState().buttons.pressed = 0;
  for (std::size_t tick = 0; tick < kTickBudget; ++tick) {
    world.ResetFrame();
    framework::UpdateLiveScreen();
    framework::UpdateLiveMainMenu(kMapScreen);
    if (VS::Menu::Framework::SessionState().control.current_menu ==
        kMenuReturnTransition) {
      return true;
    }
  }
  return false;
}

void HideResetAndCancel(LiveWorld& world, map::MapScreenInstance& screen) {
  REQUIRE(world.Tick(screen, 0x100) == 0);
  CHECK(std::pair<int, int>{
            screen.menu.view.trigger_hide_ui,
            VS::Menu::Framework::SessionState().main_menu.hide_menu} ==
        std::pair{1, 1});
  REQUIRE(world.Tick(screen, 0, 0x800) == 0);
  CHECK(std::pair<int, int>{screen.menu.view.geometry_offset_x,
                            screen.menu.view.camera_distance} ==
        std::pair{0, 768});
  REQUIRE(world.Tick(screen, 0x40) == 0);
  CHECK(screen.menu.view.menu_state == 3);
  int result = 0;
  for (std::size_t tick = 0; tick < kTickBudget && result == 0; ++tick) {
    result = world.Tick(screen, 0, 0, 0, true);
  }
  CHECK(result == 1);
  CHECK_FALSE(screen.scene.has_value());
  CheckNoSceneOwners();
  REQUIRE(map::ReleaseMapScreenInstance(screen));
}

bool ReachOwnedInput(LiveWorld& world, map::MapScreenInstance& screen) {
  for (std::size_t tick = 0; tick < kTickBudget; ++tick) {
    content::UpdateLiveDiscQueue();
    world.ResetFrame();
    framework::UpdateLiveScreen();
    if (map::LiveUpdateOwnedScreen(screen) != 0) return false;
    if (screen.step == 7 && map::AreaMap().menu_state == 1) return true;
  }
  return false;
}

void ExitOwnedScreen(LiveWorld& world, map::MapScreenInstance& screen) {
  VS::Input::LiveControllerState().buttons.pressed = 0x10;
  REQUIRE(map::LiveUpdateOwnedScreen(screen) == 0);
  VS::Input::LiveControllerState().buttons.pressed = 0;
  int result = 0;
  for (std::size_t tick = 0; tick < kTickBudget && result == 0; ++tick) {
    world.ResetFrame();
    framework::UpdateLiveScreen();
    result = map::LiveUpdateOwnedScreen(screen);
  }
  CHECK(result == 1);
  CHECK(screen.step == 0);
}

bool StartOwnedScreen(LiveWorld& world, map::MapScreenInstance& screen) {
  content::NativeImage image;
  image.depth = content::ImageDepth::kIndexed8;
  image.width = 192;
  image.height = 240;
  image.indices.assign(std::size_t{192} * 240, 0x34);
  image.indices.back() = 0x12;
  image.palettes.emplace_back(256, 0x4321);
  framework::WithLiveContext([&](framework::Context& ctx) {
    REQUIRE(ctx.host.BindBackground(image));
  });
  const auto parent = framework::SessionWorkspace().backdrop;
  screen.step = 3;
  if (map::LiveUpdateOwnedScreen(screen) != 0 ||
      !ReachOwnedInput(world, screen)) {
    return false;
  }
  CHECK(screen.resources.background == parent);
  CHECK(framework::SessionWorkspace().backdrop != parent);
  return true;
}

void UpdateOwnedMenuFrame(LiveWorld& world, map::MapScreenInstance& screen) {
  world.ResetFrame();
  framework::UpdateLiveScreen();
  REQUIRE(map::LiveUpdateOwnedScreen(screen) == 0);
}

void CheckOwnedMapMenuState(LiveWorld& world, map::MapScreenInstance& screen) {
  UpdateOwnedMenuFrame(world, screen);
  const auto owned_view = screen.menu.view;
  const auto owned_map = screen.menu.selected_map;
  const auto owned_label_y = screen.menu.label_y;
  auto external_view = owned_view;
  external_view.menu_frames = 1234567;
  external_view.legend_offset = 6543;
  map::WriteLiveMapView(external_view);
  map::AreaMap().chosen_map = 6543;
  map::AreaMap().map_label_y = -321;

  UpdateOwnedMenuFrame(world, screen);
  CHECK(screen.menu.view.menu_frames != external_view.menu_frames);
  const auto published_view = map::ReadLiveMapView();
  auto owned_legacy_view = screen.menu.view;
  owned_legacy_view.legend_offset = published_view.legend_offset;
  CHECK(owned_legacy_view == published_view);
  CHECK(screen.menu.view.legend_offset != external_view.legend_offset);
  CHECK(screen.menu.view != external_view);
  CHECK(screen.menu.selected_map == map::AreaMap().chosen_map);
  CHECK(screen.menu.selected_map == owned_map);
  CHECK(screen.menu.label_y == map::AreaMap().map_label_y);
  CHECK(screen.menu.label_y == owned_label_y);
}

void CheckRestoredDisplay() {
  CHECK(VS::Field::isFieldRenderingEnabled == 1);
  CHECK(VS::Battle::hudHidden == 0);
  CHECK(VS::Battle::hudSlideOffset == 0);
  CHECK(VS::Menu::Framework::SessionState().main_menu.hide_menu == 0);
}

void CheckRestoredPixels() {
  const auto& panel = framework::SessionWorkspace().backdrop;
  if (!panel) FAIL("missing restored menu image");
  const auto& image = panel->Image();
  CHECK(image.indices.at(64) == 0x34);
  CHECK(image.indices.at(239 * 320 + 255) == 0x12);
  CHECK(image.indices.at(63) == 0);
  CHECK(image.indices.at(256) == 0);
  CHECK(image.palettes.at(0).at(0x34) == 0x4321);
  CHECK(VS::Render::GamePages().At(672, 256) == 0x1F);
}

void CheckReleasedScreen(const map::MapScreenInstance& screen) {
  CHECK(screen.screen == map::MapScreenState{});
  CHECK_FALSE(screen.resources.background);
  CHECK_FALSE(screen.scene.has_value());
  CHECK_FALSE(screen.pending_scene.has_value());
  CHECK(screen.menu.view == map::SceneMapView{});
  CHECK(screen.menu.selected_map == 0);
  CHECK(screen.menu.label_y == 0);
  CHECK(!screen.menu_state_initialized);
}

void CompleteOwnedScreen(LiveWorld& world, map::MapScreenInstance& screen) {
  VS::Render::GamePages().Fill({640, 256, 160, 240}, 255, 0, 0);
  ExitOwnedScreen(world, screen);
  CHECK(VS::Menu::Framework::SessionState().control.current_menu == 6);
  CheckRestoredDisplay();
  CheckRestoredPixels();
  REQUIRE(map::ReleaseMapScreenInstance(screen));
  CheckReleasedScreen(screen);
}

// Leaves the open chooser with `button` and lets it close.
void CancelChooser(LiveWorld& world, map::MapScreenInstance& screen,
                   unsigned button) {
  REQUIRE(world.Tick(screen, button, 0, 0, true) == 0);
  for (std::size_t tick = 0; tick < 40 && screen.menu.view.menu_state == 2;
       ++tick) {
    world.Tick(screen, 0, 0, 0, true);
  }
}

// The swap to `scene` finished and its area is shown.
void CheckSwappedTo(map::MapScreenInstance& screen, std::int32_t scene) {
  CHECK(ShownArea(screen).Scene() == scene);
  CHECK_FALSE(screen.pending_scene.has_value());
  CHECK(map::AreaMap().current_scene == scene);
  CHECK(VS::Menu::LivePageSource() == VS::Menu::PageTextSource::kMapRoom);
  CHECK(VS::Menu::LivePageText() != nullptr);
  CHECK(screen.menu.view.geometry_offset_x == 0);
}

void CheckResetExports() {
  CHECK(map::ReadLiveMapView() == map::SceneMapView{});
  CHECK(map::AreaMap().current_map_row == -1);
  CHECK(std::to_array<int>(
            {map::AreaMap().chosen_map, map::AreaMap().map_label_count,
             map::AreaMap().map_labels[0].x,
             map::AreaMap().compass_bounds[0].x}) == std::array{0, 0, 0, 0});
  CheckNoSceneOwners();
}

std::vector<content::NativeText> AreaLabels() {
  const auto& catalog = content::DataStore::Get()->SaveText()->catalog;
  std::vector<content::NativeText> labels;
  for (const auto id : content::kMapAreaIds) {
    const auto label = catalog.Find(id);
    if (!label) FAIL(label.error());
    labels.emplace_back(label->begin(), label->end());
  }
  return labels;
}

void CheckPreservedData(
    const std::vector<content::NativeText>& names,
    const decltype(VS::Render::FrameScratchpad().camera)& camera) {
  CHECK(AreaLabels() == names);
  CHECK(VS::State::stateFlags.map_paling[5] == 19);
  CHECK(std::memcmp(&VS::Render::FrameScratchpad().camera, &camera,
                    sizeof(camera)) == 0);
}

VS::Content::DiscQueueSlot* RecycleRequest(
    VS::Content::DiscQueueSlot* request) {
  const auto generation = content::LiveDiscRequestGeneration(request);
  content::ReleaseLiveDiscRequest(request);
  const VS::Content::DiscFile other_file{86100, 2048};
  auto* replacement = content::AllocateLiveDiscRequest(&other_file);
  REQUIRE(replacement == request);
  REQUIRE(content::LiveDiscRequestGeneration(replacement) != generation);
  return replacement;
}

MATRIX FieldView() {
  MATRIX view{};
  for (int axis = 0; axis < 3; ++axis) {
    view.m[axis][axis] = 4096;
  }
  view.t[0] = 77;
  view.t[1] = 88;
  view.t[2] = 99;
  return view;
}

void SetFieldView() {
  VS::Render::FrameScratchpad().view_matrix = FieldView();
  SetScreenOffset(171, 93);
}

void CheckFieldViewKept() {
  const MATRIX expected = FieldView();
  const MATRIX& view = VS::Render::FrameScratchpad().view_matrix;
  for (std::size_t axis = 0; axis < std::size(expected.m); ++axis) {
    CHECK(std::ranges::equal(view.m[axis], expected.m[axis]));
  }
  CHECK(std::ranges::equal(view.t, expected.t));
}

std::array<std::uint8_t, 30> OriginalPalingCaption() {
  const auto* data = content::DataStore::Get();
  REQUIRE(data != nullptr);
  const auto* entry = data->Find("MENU/MENU5.PRG");
  REQUIRE(entry != nullptr);
  std::array<std::uint8_t, 30> bytes{};
  REQUIRE(data->Read(*entry, 0x64C6, bytes));
  return bytes;
}

void CheckShownOriginalCaption() {
  const auto original = OriginalPalingCaption();
  constexpr std::size_t kPrefix = 6;
  const auto line =
      std::span(original).subspan(kPrefix, original.size() - kPrefix - 1);
  const auto& widths = VS::test_support::StockFonts().advances;
  int length = 0;
  for (const auto glyph : line) length += widths.at(glyph);
  int x = (32 - length / 6) * 3;
  const auto* layout = VS::Menu::LivePageText();
  REQUIRE(layout != nullptr);
  std::size_t index = 0;
  for (const auto glyph : line) {
    if (glyph != VS::Render::kTextSpaceGlyph) {
      const auto& placed = layout->glyphs.at(index++);
      CHECK(VS::Render::VariableLayoutCell(placed) == glyph);
      CHECK(placed.x == x);
    }
    x += widths.at(glyph);
  }
  CHECK(layout->glyphs.size() == index);
  CHECK(VS::Menu::ReadLiveTextBox(0).text == nullptr);
}

void CheckCaptionSurvivesModuleReset() {
  CheckShownOriginalCaption();
  framework::EndProgramState(framework::MenuProgram::kMenu5);
  CheckShownOriginalCaption();
}

// Shows the Paling caption on a loaded map: its area is marked jammed and
// one menu frame draws it.
void ShowPalingCaption(LiveWorld& world, map::MapScreenInstance& screen) {
  REQUIRE(screen.menu.view.current_scene == 1);
  VS::State::stateFlags.map_paling[1] = 1;
  UpdateOwnedMenuFrame(world, screen);
}

// Stop after decode, before the next call can upload the MENU5-owned image.
void BeginBackground() {
  REQUIRE(map::LiveLoadBackground(1) == 0);
  REQUIRE(map::LiveLoadBackground(0) == 0);
  CHECK_FALSE(HasPendingRead(Locate("MENU/MAPBG.BIN")));
}

void CheckBackgroundReleased() {
  CHECK(map::LiveLoadBackground(0) == -1);
  CHECK_FALSE(HasPendingRead(Locate("MENU/MAPBG.BIN")));
}
}  // namespace

TEST_CASE(
    "F02699 Live samples the displayed target without touching the old frame",
    "[map-terminal][map-terminal-live][F02699]") {
  LiveWorld world;
  VS::Render::frameBuf = GENERATE(0, 1);
  const auto initial = world.ordering;
  map::LiveDarkenBackground();
  const auto items = render_tests::ListedItems();
  REQUIRE(items.size() == 1);
  CHECK(items.front().slot == kSceneEntry + 2046);
  CHECK(items.front().polygon.material.picture ==
        VS::Render::PictureSample{VS::Render::Picture::kDisplayed});
  CHECK(items.front().polygon.material.semi_transparent);
  CHECK(VS::Render::FrameScratchpad().primitive_cursor ==
        world.primitives.data() + 1);
  CHECK(world.ordering == initial);
  CHECK(std::ranges::all_of(world.primitives,
                            [](auto word) { return word == kUnwritten; }));
}

TEST_CASE("F02702 Live displaces whole rows and refuses an incomplete run",
          "[map-terminal][map-terminal-live][F02702]") {
  LiveWorld world;
  VS::Render::frameBuf = GENERATE(0, 1);
  map::AreaMap().menu_frames_counter = -1;
  map::LiveDrawPalingDistortion();
  const auto items = render_tests::ListedItems();
  REQUIRE(items.size() == 239);
  CHECK(items.front().slot == kSceneEntry + 8);
  CHECK(items.front().polygon.corners.front().x == 3);
  CHECK(items.front().polygon.corners.back().x == 323);
  CHECK(items.back().polygon.corners.front().v == 238);
  const auto limit = VS::Render::FrameDrawList::kCapacity - 238;
  const auto tile = VS::Render::SolidRectangle({0, 0, 1, 1}, 0);
  REQUIRE(VS::Render::SubmitSceneOverlay(
      1, std::vector<VS::Render::DrawPolygon>(limit - items.size(), tile)));
  map::LiveDrawPalingDistortion();
  CHECK(VS::Render::FieldDrawCount() == limit);
  CHECK(VS::Render::FrameScratchpad().primitive_cursor ==
        world.primitives.data() + 1);
}

TEST_CASE(
    "F02690 Live camera leaves the field's stored view and projection intact",
    "[map-terminal][map-terminal-live][F02690]") {
  LiveWorld world;
  map::AreaMap().camera_angles = {0, 1024, 17, -19};
  map::AreaMap().camera_pos = {51, 52, 53, -1234};
  map::AreaMap().camera_distance = 768;
  const auto frame_view = VS::Render::FrameScratchpad().view_matrix;
  map::LiveApplyCamera();
  CHECK(map::ReadLiveMapView().camera_position ==
        map::MapAngles{768, 0, 0, -1234});
  for (std::size_t axis = 0; axis < std::size(frame_view.m); ++axis) {
    CHECK(std::ranges::equal(
        frame_view.m[axis], VS::Render::FrameScratchpad().view_matrix.m[axis]));
  }
  CHECK(std::ranges::equal(frame_view.t,
                           VS::Render::FrameScratchpad().view_matrix.t));
  CHECK(map::AreaMap().camera_transform.translation ==
        VS::Core::Math::Vec3{.x = 0, .y = 0, .z = 768});
  const auto offset = VS::Render::GetLiveProjectionScreenOffset();
  CHECK(std::pair<int, int>{offset.x, offset.y} == std::pair{160, 112});
}

TEST_CASE(
    "F02689 Live Paling uses original caption bytes and cold reset clears its "
    "borrow",
    "[map-terminal][map-terminal-live][F02689]") {
  LiveWorld world(true);
  map::MapScreenInstance screen;
  REQUIRE(StartOwnedScreen(world, screen));
  ShowPalingCaption(world, screen);
  CheckShownOriginalCaption();
  REQUIRE(map::ReleaseMapScreenInstance(screen));
  CheckCaptionSurvivesModuleReset();
  CHECK(VS::State::stateFlags.map_paling[1] == 1);
  REQUIRE(map::ResetMapTerminalColdState());
  CHECK(VS::Menu::ReadLiveTextBox(0).text == nullptr);
  CHECK(VS::Menu::LivePageText() == nullptr);
}

TEST_CASE(
    "F04151 Live controller actions rotate pan reset and cancel without an "
    "output override",
    "[map-terminal][map-terminal-live][F04151]") {
  LiveWorld world(true);
  map::MapScreenInstance screen;
  REQUIRE(StartOwnedScreen(world, screen));
  const auto start = screen.menu.view;
  REQUIRE(world.Tick(screen, 0, 0x8001) == 0);
  CHECK(screen.menu.view.camera_angles.y ==
        static_cast<std::int16_t>(start.camera_angles.y - 64));
  CHECK(screen.menu.view.menu_commands_state == 3);
  REQUIRE(world.Tick(screen, 0, 0x4002) == 0);
  CHECK(screen.menu.view.camera_distance == start.camera_distance + 16);
  REQUIRE(world.Tick(screen, 0, 0x2000) == 0);
  CHECK(screen.menu.view.geometry_offset_x == start.geometry_offset_x + 4);
  HideResetAndCancel(world, screen);
}

TEST_CASE("Owned F04149 screen releases capture and transition resources",
          "[map-terminal][map-terminal-owned][F04149]"
          "[map-terminal-integration][map-terminal-framework]") {
  LiveWorld world(true);
  SetFieldView();
  map::MapScreenInstance instance;
  REQUIRE(StartOwnedScreen(world, instance));
  CHECK(VS::Field::isFieldRenderingEnabled == 0);
  CHECK(VS::Battle::hudHidden == 1);
  CHECK(VS::Battle::hudSlideOffset == 0x200000);
  UpdateOwnedMenuFrame(world, instance);
  const auto expected_camera = map::ApplyCamera(
      instance.menu.view.camera_angles, instance.menu.view.camera_distance,
      instance.menu.view.camera_position);
  CHECK(instance.menu.view.camera_position == expected_camera.position);
  CheckOwnedMapMenuState(world, instance);
  CompleteOwnedScreen(world, instance);
  const auto projection = VS::Render::GetLiveProjectionScreenOffset();
  CHECK(std::pair<int, int>{projection.x, projection.y} == std::pair{171, 93});
  CheckFieldViewKept();
  CHECK(memory::GameHeap().Empty());
}

TEST_CASE("Owned Map keeps its camera view out of the registers",
          "[map-terminal-integration][map-terminal-framework][map-camera]") {
  LiveWorld world(true);
  SetFieldView();
  map::MapScreenInstance instance;
  REQUIRE(StartOwnedScreen(world, instance));
  UpdateOwnedMenuFrame(world, instance);
  const auto expected_camera = map::ApplyCamera(
      instance.menu.view.camera_angles, instance.menu.view.camera_distance,
      instance.menu.view.camera_position);
  CHECK(instance.menu.view.camera_transform == expected_camera.transform);
  CheckFieldViewKept();
  CompleteOwnedScreen(world, instance);
}

TEST_CASE("Owned Map loading and menu frames set the frame far colour black",
          "[map-terminal-integration][map-terminal-framework][fog][F04150]"
          "[F04151]") {
  LiveWorld world(true);
  SetFieldView();
  map::MapScreenInstance instance;
  VS::Render::SetLiveFarColor(24, 192, 96);
  REQUIRE(StartOwnedScreen(world, instance));
  CHECK(VS::Render::LiveFarColor() == VS::Render::FarColor{});
  VS::Render::SetLiveFarColor(24, 192, 96);
  UpdateOwnedMenuFrame(world, instance);
  CHECK(VS::Render::LiveFarColor() == VS::Render::FarColor{});
  CompleteOwnedScreen(world, instance);
}

TEST_CASE("Owned Map controls keep slide offsets on each screen view",
          "[map-terminal-integration][map-drawing-live]") {
  LiveWorld world;
  map::SceneMapView first{};
  first.trigger_hide_ui = 1;
  first.ui_animation_state = 1;
  first.legend_offset = -16;
  map::SceneMapView second{};
  second.trigger_hide_ui = 1;
  second.ui_animation_state = 1;
  second.legend_offset = -64;
  map::AreaMap().ui_animation_state = 9;

  map::LiveDrawControlsOwned(first);
  const auto first_offset = first.legend_offset;
  map::LiveDrawControlsOwned(second);
  const auto second_offset = second.legend_offset;
  map::LiveDrawControlsOwned(second);

  CHECK(first.ui_animation_state == 1);
  CHECK(second.ui_animation_state == 1);
  CHECK(first_offset > -16);
  CHECK(second_offset > -64);
  CHECK(first.legend_offset == first_offset);
  CHECK(second.legend_offset > second_offset);
  CHECK(first.legend_offset != second.legend_offset);
  CHECK(map::AreaMap().ui_animation_state == 9);
}

TEST_CASE("Owned Map room stepping uses its view's current room",
          "[map-terminal-integration][map-terminal-framework][F04151]") {
  LiveWorld world(true);
  map::MapScreenInstance screen;
  REQUIRE(StartOwnedScreen(world, screen));
  auto& area = ShownArea(screen);
  REQUIRE(area.Rooms().size() > 1);
  for (auto& room : area.Rooms()) room.visited = 1;
  const auto links = area.Links();
  const std::int32_t next = links[0].next;
  REQUIRE((next > 0 && static_cast<std::size_t>(next) < links.size()));
  REQUIRE(links[static_cast<std::size_t>(next)].next != next);
  screen.menu.view.current_room = 0;
  map::AreaMap().current_room_index = next;

  world.ResetFrame();
  framework::UpdateLiveScreen();
  VS::Input::LiveControllerState().buttons.repeat =
      static_cast<int>(map::MapButton::kR1);
  REQUIRE(map::LiveUpdateOwnedScreen(screen) == 0);
  VS::Input::LiveControllerState().buttons.repeat = 0;

  CHECK(screen.menu.view.current_room == next);
  CHECK(map::AreaMap().current_room_index == next);
  CompleteOwnedScreen(world, screen);
}

TEST_CASE(
    "Actual chooser cancellation preserves its scene and distinct destinations",
    "[map-terminal][map-terminal-live][F04151]") {
  LiveWorld world(true);
  map::MapScreenInstance screen;
  REQUIRE(StartOwnedScreen(world, screen));
  REQUIRE(world.Tick(screen, 0x100) == 0);
  REQUIRE(world.OpenChooser(screen));
  CHECK(std::pair<int, int>{
            VS::Menu::Framework::SessionState().main_menu.hide_menu,
            screen.menu.view.trigger_hide_ui} == std::pair{0, 1});
  const bool triangle = GENERATE(false, true);
  CancelChooser(world, screen, triangle ? 0x10U : 0x40U);
  CHECK(screen.menu.view.menu_state == (triangle ? 3 : 1));
  CHECK(screen.menu.view.quit_state == (triangle ? 2 : 1));
  CHECK(ShownArea(screen).Scene() == 1);
  CHECK_FALSE(screen.pending_scene.has_value());
  REQUIRE(map::ReleaseMapScreenInstance(screen));
}

TEST_CASE(
    "Map module reload drains its background read and preserves immutable or "
    "external state",
    "[map-terminal][map-terminal-live][F04149][F04151]") {
  LiveWorld world(true);
  BeginBackground();
  const auto names = AreaLabels();
  map::AreaMap().chosen_map = 27;
  map::AreaMap().camera_distance = 512;
  map::AreaMap().map_label_count = 8;
  map::AreaMap().map_labels[0].x = 123;
  map::AreaMap().compass_bounds[0].x = 456;
  VS::State::stateFlags.map_paling[5] = 19;
  const auto field_camera = VS::Render::FrameScratchpad().camera;
  framework::EndProgramState(framework::MenuProgram::kMenu5);
  CheckResetExports();
  CheckBackgroundReleased();
  CheckPreservedData(names, field_camera);
  framework::EndProgramState(framework::MenuProgram::kMenu5);
  CHECK(memory::GameHeap().Empty());
}

TEST_CASE("Map background drainage cannot release a recycled queue slot",
          "[map-terminal][map-terminal-live][F04149]") {
  LiveWorld world(true);
  const auto file = LocateAs<VS::Content::DiscFile>("MENU/MENU4.PRG");
  auto* request = content::AllocateLiveDiscRequest(&file);
  REQUIRE(request != nullptr);
  BeginBackground();
  auto* replacement = RecycleRequest(request);
  const auto generation = content::LiveDiscRequestGeneration(replacement);
  map::DrainMapTerminalLive();
  CheckBackgroundReleased();
  CHECK(replacement->state == VS::Content::DiscRequestState::kAllocated);
  CHECK(content::LiveDiscRequestGeneration(replacement) == generation);
  content::ReleaseLiveDiscRequest(replacement);
}

TEST_CASE(
    "Map teardown restores the captured projection, field camera and display",
    "[map-terminal][map-terminal-live][map-terminal-heap][F04149][F02690]") {
  const game_clear_live_tests::SavedModuleData saved_module;
  LiveWorld world(true);
  const menu_session_tests::SavedMenuState saved_menu;
  const bool heap_reset = GENERATE(false, true);
  CAPTURE(heap_reset);
  SetFieldView();
  StartFrameworkMapScreen();
  REQUIRE(AdvanceFrameworkMapToInput(world));
  SetScreenOffset(17, 19);
  if (heap_reset) {
    VS::Boot::ResetLiveSessionHeap();
  } else {
    menu_overlay_tests::Load reload(
        kMapScreen,
        {Locate("MENU/MENU5.PRG").lba, Locate("MENU/MENU5.PRG").size});
    REQUIRE(reload.Complete() != 0);
  }
  const auto projection = VS::Render::GetLiveProjectionScreenOffset();
  CHECK(std::pair<int, int>{projection.x, projection.y} == std::pair{171, 93});
  CheckFieldViewKept();
  CheckRestoredDisplay();
  CHECK(memory::GameHeap().Empty());
}

TEST_CASE("Map area swap opens the chosen area on its screen",
          "[map-terminal][map-terminal-live][F04151]") {
  LiveWorld world(true);
  map::MapScreenInstance screen;
  REQUIRE(StartOwnedScreen(world, screen));
  REQUIRE(ShownArea(screen).Scene() == 1);
  REQUIRE(world.ChooseOtherScene(screen));
  CHECK(screen.menu.view.current_scene == 11);
  CHECK((screen.pending_scene && screen.pending_scene->Scene() == 11));
  CHECK(ShownArea(screen).Scene() == 1);
  REQUIRE(world.FinishSwap(screen));
  CheckSwappedTo(screen, 11);
  CompleteOwnedScreen(world, screen);
}

TEST_CASE("Map menu refuses to run without an open area",
          "[map-terminal][map-terminal-live][F04151]") {
  LiveWorld world;
  map::MapScreenInstance screen;
  screen.step = 7;
  map::AreaMap().current_scene = 1;
  map::AreaMap().menu_state = 3;
  map::AreaMap().background_brightness = 128;
  map::AreaMap().quit_state = 2;
  const auto refusals = map::MapTerminalLiveRefusalCount();
  CHECK(map::LiveUpdateOwnedScreen(screen) == 0);
  CHECK(map::MapTerminalLiveRefusalCount() > refusals);
  CHECK(screen.step == 7);
  CHECK_FALSE(screen.menu_state_initialized);
}

namespace {
template <typename Entry>
Entry MapModuleEntry(unsigned address, Entry expected) {
  auto* resolved = content::ResolveModuleAddress(VS::Content::ModuleSymbols(),
                                                 "MENU/MENU5.PRG", address);
  CHECK(resolved == reinterpret_cast<void*>(expected));
  if (resolved != reinterpret_cast<void*>(expected)) {
    throw std::runtime_error("incorrect map terminal module entry");
  }
  return reinterpret_cast<Entry>(resolved);
}

struct FullDiscQueue {
  std::vector<VS::Content::DiscQueueSlot*> requests;
  std::vector<std::uint64_t> generations;

  FullDiscQueue() {
    const auto file = LocateAs<VS::Content::DiscFile>("MENU/MAPBG.BIN");
    while (auto* request = content::AllocateLiveDiscRequest(&file)) {
      requests.push_back(request);
      generations.push_back(content::LiveDiscRequestGeneration(request));
    }
    REQUIRE_FALSE(requests.empty());
  }
  FullDiscQueue(const FullDiscQueue&) = delete;
  FullDiscQueue& operator=(const FullDiscQueue&) = delete;
  FullDiscQueue(FullDiscQueue&&) = delete;
  FullDiscQueue& operator=(FullDiscQueue&&) = delete;
  ~FullDiscQueue() {
    for (std::size_t index = 0; index < requests.size(); ++index) {
      if (content::LiveDiscRequestGeneration(requests[index]) ==
          generations[index]) {
        content::ReleaseLiveDiscRequest(requests[index]);
      }
    }
  }
  void CheckPreserved() const {
    for (std::size_t index = 0; index < requests.size(); ++index) {
      CHECK(content::LiveDiscRequestGeneration(requests[index]) ==
            generations[index]);
      CHECK(requests[index]->state ==
            VS::Content::DiscRequestState::kAllocated);
    }
  }
};

struct RestoreRoomRuntime {
  const game_clear_live_tests::SavedGlobals<
      VS::Field::backgroundReferenceVectors, VS::Field::entranceDoorRecord,
      VS::Battle::menu9CursorMemory, VS::Field::manualDisplayState,
      VS::Field::roomPalettes, VS::Battle::floatingLabels,
      VS::Battle::placedLabelPositions, VS::Field::enteredDoorId,
      VS::Field::areRoomUpdatesPaused, VS::Field::roomTint,
      VS::Battle::submenuState, VS::Field::isMinimapVisible,
      VS::Field::minimapSlideFrame, VS::Field::gimmickAnimationQueue,
      VS::Field::pendingGimmickAnimationCount>
      saved;
  VS::Field::RoomBackgroundState background =
      VS::Field::LoadLiveRoomBackgroundState();
  VS::Field::RoomWeatherState weather = VS::Field::LoadLiveRoomWeatherState();

  ~RestoreRoomRuntime() {
    VS::Field::StoreLiveRoomBackgroundState(background);
    VS::Field::StoreLiveRoomWeatherState(weather);
  }
};

void CheckMapFrameEntries(LiveWorld& world) {
  CHECK(content::ResolveModuleAddress(content::ModuleSymbols(),
                                      "MENU/MENU5.PRG", 0x80102D1C) == nullptr);
  world.ResetFrame();
  MapModuleEntry(0x8010625C, &map::LiveDarkenBackground)();
  CHECK(VS::Render::FieldDrawCount() == 1);
  world.ResetFrame();
  MapModuleEntry(0x801066E0, &map::LiveDrawPalingDistortion)();
  CHECK(VS::Render::FieldDrawCount() == 239);
}
}  // namespace

TEST_CASE(
    "Original map drawing entries execute the native background and camera",
    "[map-terminal-integration][map-terminal-module]"
    "[F02690][F02699][F02702]") {
  LiveWorld world(true);
  CheckMapFrameEntries(world);
  map::AreaMap().camera_angles = {0, 1024, 0, 0};
  map::AreaMap().camera_distance = 768;
  MapModuleEntry(0x80104384, &map::LiveApplyCamera)();
  CHECK(map::AreaMap().camera_transform.translation ==
        VS::Core::Math::Vec3{.x = 0, .y = 0, .z = 768});
}

TEST_CASE("Production framework dispatch owns Map and builds rows on Context",
          "[map-terminal-integration][map-terminal-framework][F04149]") {
  LiveWorld world(true);
  const menu_session_tests::SavedMenuState saved_menu;
  StartFrameworkMapScreen();
  REQUIRE(AdvanceFrameworkMapToInput(world));
  CHECK(VS::Menu::LivePageSource() == VS::Menu::PageTextSource::kMapRoom);
  CHECK(VS::Menu::LivePageText() != nullptr);
  OpenFrameworkAreaChooser(world);
  CheckFrameworkMapScreenDrained();
}

TEST_CASE("Owned Map room drawing uses its screen geometry offsets",
          "[map-terminal-integration][map-terminal-framework]"
          "[map-drawing-live]") {
  LiveWorld world(true);
  map::MapScreenInstance screen;
  REQUIRE(StartOwnedScreen(world, screen));
  auto& scene = ShownArea(screen);
  for (auto& room : scene.Rooms()) room.visited = 1;
  const auto draw = [&](std::int32_t legacy_x, std::int32_t legacy_y,
                        std::int32_t geometry_x, std::int32_t geometry_y) {
    map::AreaMap().geom_offset_x = legacy_x;
    map::AreaMap().geom_offset_y = legacy_y;
    world.ResetFrame();
    auto view = screen.menu.view;
    view.geometry_offset_x = geometry_x;
    view.geometry_offset_y = geometry_y;
    map::LiveDrawVisitedRoomsOwned(scene, view);
    return render_tests::ListedItems();
  };

  const auto first = draw(120, -90, 0, 0);
  const auto same_view = draw(-120, 90, 0, 0);
  const auto moved_view = draw(-120, 90, 16, 0);
  REQUIRE_FALSE(first.empty());
  CHECK(same_view == first);
  CHECK(moved_view != first);
  CompleteOwnedScreen(world, screen);
}

TEST_CASE("Owned Map rooms project through the screen camera, not registers",
          "[map-terminal-integration][map-terminal-framework]"
          "[map-drawing-live][map-camera]") {
  LiveWorld world(true);
  map::MapScreenInstance screen;
  REQUIRE(StartOwnedScreen(world, screen));
  auto& scene = ShownArea(screen);
  for (auto& room : scene.Rooms()) room.visited = 1;
  const auto draw = [&](const map::SceneMapView& view) {
    world.ResetFrame();
    map::LiveDrawVisitedRoomsOwned(scene, view);
    return render_tests::ListedItems();
  };

  const auto view = screen.menu.view;
  const auto first = draw(view);
  auto& unrelated = VS::Render::FrameScratchpad().view_matrix.t;
  unrelated[0] = 300;
  unrelated[1] = 200;
  unrelated[2] = 2000;
  const auto loaded_elsewhere = draw(view);
  auto farther = view;
  farther.camera_transform.translation.z += 256;
  const auto farther_view = draw(farther);
  REQUIRE_FALSE(first.empty());
  CHECK(loaded_elsewhere == first);
  CHECK(farther_view != first);
  CompleteOwnedScreen(world, screen);
}

TEST_CASE("Owned Map opens its area on its screen instance",
          "[map-terminal-integration][map-terminal-framework][F04149]") {
  LiveWorld world(true);
  map::MapScreenInstance screen;
  CHECK(map::LiveLoadSceneMapOwned(nullptr, screen) == 0);
  CHECK((screen.scene && screen.scene->Scene() == 1));
  const std::int32_t scene = screen.menu.view.current_scene;
  map::AreaMap().current_scene = -1;
  CHECK(map::LiveLoadSceneMapOwned(nullptr, screen) == 1);
  CHECK(screen.menu.view.current_scene == scene);
  CHECK(map::AreaMap().current_scene == scene);
  REQUIRE(map::ReleaseMapScreenInstance(screen));
  CHECK_FALSE(screen.scene.has_value());
  CHECK(memory::GameHeap().Empty());
}

TEST_CASE("Releasing a loaded owned Map closes its area and room name",
          "[map-terminal-integration][map-terminal-framework][F04149]") {
  LiveWorld world(true);
  map::MapScreenInstance screen;
  REQUIRE(StartOwnedScreen(world, screen));
  REQUIRE(screen.scene.has_value());
  REQUIRE(map::ReleaseMapScreenInstance(screen));
  CHECK_FALSE(screen.scene.has_value());
  CheckNoSceneOwners();
  CHECK(memory::GameHeap().Empty());
}

TEST_CASE(
    "Draining the owned Map cancels its pending background request",
    "[map-terminal-integration][map-terminal-framework][F04149][menu-images]") {
  LiveWorld world(true);
  const menu_session_tests::SavedMenuState saved_menu;
  StartFrameworkMapScreen();
  const auto background_file = Locate("MENU/MAPBG.BIN");
  world.ResetFrame();
  framework::UpdateLiveMainMenu(kMapScreen);
  REQUIRE_FALSE(HasPendingRead(background_file));
  CHECK(memory::GameHeap().Empty());
  CheckFrameworkMapScreenDrained();
  CHECK_FALSE(HasPendingRead(background_file));
  StartFrameworkMapScreen();
  REQUIRE(AdvanceFrameworkMapToInput(world));
  CheckFrameworkMapScreenDrained();
}

TEST_CASE("Framework Map Triangle exit drains its Context-owned screen",
          "[map-terminal-integration][map-terminal-framework][F04149]") {
  LiveWorld world(true);
  const menu_session_tests::SavedMenuState saved_menu;
  StartFrameworkMapScreen();
  REQUIRE(AdvanceFrameworkMapToInput(world));
  REQUIRE(ExitFrameworkMapThroughTriangle(world));
  CHECK(VS::Menu::Framework::SessionState().control.current_menu ==
        kMenuReturnTransition);
  CHECK(VS::Menu::Framework::SessionState().submenu_states[kMapScreen] == 0);
  CHECK(VS::Menu::Framework::SessionState().main_menu.sub_menu_row_count == 0);
  CHECK(memory::GameHeap().Empty());
  CHECK(map::AreaMap().current_map_row == 23);
  CHECK(std::ranges::all_of(map::AreaMap().scene_row_id_map,
                            [](std::int32_t scene) { return scene == -7; }));
}

TEST_CASE(
    "Only completed MENU5 drains the map background and restores its state",
    "[map-terminal-integration][map-terminal-boundary-prehook]"
    "[F04149][F04151]") {
  LiveWorld world(true);
  const bool map_reload = GENERATE(false, true);
  BeginBackground();
  map::AreaMap().chosen_map = 27;
  map::AreaMap().camera_distance = 512;
  const auto names = AreaLabels();
  VS::State::stateFlags.map_paling[5] = 19;
  const auto camera = VS::Render::FrameScratchpad().camera;
  const VS::Content::DiscFile file =
      map_reload ? VS::Content::DiscFile{Locate("MENU/MENU5.PRG").lba,
                                         Locate("MENU/MENU5.PRG").size}
                 : LocateAs<VS::Content::DiscFile>("MENU/MENU4.PRG");
  menu_overlay_tests::Load overlay(kMapScreen, file);
  CHECK(overlay.Poll() == 0);
  CHECK_FALSE(HasPendingRead(Locate("MENU/MAPBG.BIN")));
  CHECK(map::AreaMap().chosen_map == 27);
  CHECK(overlay.Complete() != 0);
  if (!map_reload) {
    REQUIRE(map::LiveLoadBackground(0) == 0);
    CHECK(map::LiveLoadBackground(0) == 1);
    CHECK(map::AreaMap().chosen_map == 27);
    return;
  }
  CheckBackgroundReleased();
  CheckResetExports();
  CheckPreservedData(names, camera);
}

TEST_CASE("Cold session drains the map before disc and UI invalidation",
          "[map-terminal-integration][map-terminal-boundary-prehook]"
          "[F04149][F04151]") {
  const game_clear_live_tests::SavedModuleData saved_module;
  const game_clear_live_tests::SavedGlobals<VS::Menu::textBoxSelector,
                                            VS::Event::isTextBoxAwaitingClose>
      saved_ui;
  LiveWorld world(true);
  BeginBackground();
  auto* foreign = memory::AllocateLiveFromLowEnd(64);
  REQUIRE(foreign != nullptr);
  CHECK(VS::Boot::RunLiveSessionLoop([] { return 7; }, [] { return 9; }) == 7);
  CheckBackgroundReleased();
  CHECK(memory::LivePayloadCapacity(foreign).has_value());
  memory::FreeLiveFromLowEnd(foreign);
}

TEST_CASE("Stopped-frame heap reset drains map ownership and permits reentry",
          "[map-terminal-integration][map-terminal-heap][F04149][F04151]") {
  const game_clear_live_tests::SavedModuleData saved_module;
  LiveWorld world(true);
  BeginBackground();
  VS::Boot::ResetLiveSessionHeap();
  CheckBackgroundReleased();
  CHECK(memory::GameHeap().Empty());
  BeginBackground();
  REQUIRE(map::LiveLoadBackground(0) == 0);
  CHECK(map::LiveLoadBackground(0) == 1);
  CHECK(memory::GameHeap().Empty());
}

TEST_CASE(
    "Full production queue does not stop map area swaps",
    "[map-terminal-integration][map-terminal-queue][F04151][menu-images]") {
  LiveWorld world(true);
  map::MapScreenInstance screen;
  {
    const FullDiscQueue busy;
    REQUIRE(StartOwnedScreen(world, screen));
    busy.CheckPreserved();
    for (const std::uint32_t destination : {11U, 1U}) {
      REQUIRE(world.ChooseOtherScene(screen));
      REQUIRE(world.FinishSwap(screen));
      CHECK(ShownArea(screen).Scene() == destination);
      busy.CheckPreserved();
    }
  }
  REQUIRE(map::ReleaseMapScreenInstance(screen));
}

TEST_CASE(
    "Room runtime initialization drains the map before replacing room records",
    "[map-terminal-integration][map-terminal-room][F04151]") {
  const game_clear_live_tests::SavedModuleData saved_module;
  LiveWorld world(true);
  const RestoreRoomRuntime saved_room;
  REQUIRE(VS::Field::pendingGimmickAnimationCount == 0);
  BeginBackground();
  VS::Field::LiveInitializeRoomRuntimeState();
  CheckBackgroundReleased();
  CHECK(VS::Field::CurrentRoomInstance() == nullptr);
  CHECK(VS::Field::roomPalettes != nullptr);
  CHECK(VS::Battle::floatingLabels != nullptr);
  CHECK(VS::Battle::placedLabelPositions != nullptr);
  memory::FreeLiveFromLowEnd(VS::Field::roomPalettes);
  memory::FreeLiveFromLowEnd(VS::Battle::floatingLabels);
  memory::FreeLiveFromLowEnd(VS::Battle::placedLabelPositions);
}

TEST_CASE("Original map caption survives module reset but not a cold session",
          "[map-terminal-integration][map-terminal-caption][F02689]") {
  const game_clear_live_tests::SavedModuleData saved_module;
  const game_clear_live_tests::SavedGlobals<VS::Menu::textBoxSelector,
                                            VS::Event::isTextBoxAwaitingClose>
      saved_ui;
  LiveWorld world(true);
  map::MapScreenInstance screen;
  REQUIRE(StartOwnedScreen(world, screen));
  ShowPalingCaption(world, screen);
  REQUIRE(map::ReleaseMapScreenInstance(screen));
  CheckCaptionSurvivesModuleReset();
  CHECK(VS::Boot::RunLiveSessionLoop([] { return 7; }, [] { return 9; }) == 7);
  CHECK(VS::Menu::ReadLiveTextBox(0).text == nullptr);
  const content::DataStore::ScopedOverride unavailable;
  CHECK(VS::Menu::LivePageText() == nullptr);
  CHECK_FALSE(map::ShowLivePalingCaption());
}

TEST_CASE("Normal map exit leaves the stored view for the next field draw",
          "[map-terminal-integration][map-terminal-field][F02690][F04149]") {
  LiveWorld world(true);
  SetFieldView();
  map::MapScreenInstance screen;
  REQUIRE(StartOwnedScreen(world, screen));
  ExitOwnedScreen(world, screen);
  REQUIRE(map::ReleaseMapScreenInstance(screen));
  CHECK(VS::Field::isFieldRenderingEnabled == 1);
  REQUIRE((world.room && world.room->Room().geometry.groups.empty()));
  world.ResetFrame();
  VS::Field::LiveDrawRoomGeometry();
  CheckFieldViewKept();
}
