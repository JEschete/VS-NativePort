#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <limits>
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
#include "Battle/StatusEffects.hpp"
#include "Boot/OverlayReset.hpp"
#include "Boot/SessionLive.hpp"
#include "Content/CdDriveLive.hpp"
#include "Content/DataStore.hpp"
#include "Content/DiscLayout.hpp"
#include "Content/DiscQueue.hpp"
#include "Content/DiscReaderLive.hpp"
#include "Core/Gte.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Event/ScriptVmLiveState.hpp"
#include "Field/BackgroundLive.hpp"
#include "Field/BackgroundLiveState.hpp"
#include "Field/Doors.hpp"
#include "Field/EnvironmentLive.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/Manual.hpp"
#include "Field/Minimap.hpp"
#include "Field/MinimapScene.hpp"
#include "Field/MinimapSceneLive.hpp"
#include "Field/Mpd.hpp"
#include "Field/Room.hpp"
#include "Field/RoomRenderingLive.hpp"
#include "Field/RoomRenderingLiveState.hpp"
#include "Field/RoomStateLive.hpp"
#include "Field/RoomStateLiveState.hpp"
#include "Menu/EquipmentDetailControllersLiveFixture.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/GameClearLifecycleLiveFixture.hpp"
#include "Menu/Map.hpp"
#include "Menu/MapDrawingLive.hpp"
#include "Menu/MapLoadingLive.hpp"
#include "Menu/MapNavigationLive.hpp"
#include "Menu/MapSceneStorageLive.hpp"
#include "Menu/MapTerminalLive.hpp"
#include "Menu/MenuSessionRestore.hpp"
#include "Menu/OverlayLoadFixture.hpp"
#include "Menu/TextBoxStateLive.hpp"
#include "Render/PageSpace.hpp"
#include "Render/RoomDrawLive.hpp"
#include "Save/MenuAssetsLive.hpp"
#include "State/Progress.hpp"
#include "State/StateFlags.hpp"

using VS::Content::disc::Locate;
using VS::Content::disc::LocateAs;

using VS::Core::Gte::LoadV0;
using VS::Core::Gte::Rtv0Tr;
using VS::Core::Gte::SetGeomOffset;
using VS::Core::Gte::SetGeomScreen;
using VS::Core::Gte::StoreLvnl;
using VS::Core::Gte::SVECTOR;
using VS::Core::Gte::VECTOR;

using VS::Legacy::ClearOTagR;
using VS::Legacy::nextPrim;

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
constexpr std::uint32_t kLinkMask = 0xFFFFFF;
constexpr std::size_t kTickBudget = 128;
constexpr std::byte kCancelledReadPoison{0xA5};
constexpr std::uint8_t kMenuReturnTransition = 0x7F;
constexpr int kMapScreen = static_cast<int>(framework::Submenu::kMap) + 1;

struct RestoreMapView {
  map::SceneMapView view = map::ReadLiveMapView();
  ~RestoreMapView() { map::WriteLiveMapView(view); }
};

struct RestorePages {
  VS::Render::PageSpace pages = VS::Render::GamePages();
  ~RestorePages() { VS::Render::GamePages() = std::move(pages); }
};

struct HeapBlocker {
  void* payload = nullptr;

  HeapBlocker() {
    const std::size_t units = memory::GameHeap().LargestFreeUnits();
    REQUIRE(units > 1);
    payload =
        memory::AllocateLiveFromHighEnd((units - 1) * memory::kHeapUnitBytes);
    REQUIRE(payload != nullptr);
  }
  ~HeapBlocker() { Release(); }
  void Release() {
    if (payload != nullptr) {
      memory::FreeLiveFromHighEnd(payload);
      payload = nullptr;
    }
  }
};

struct LiveWorld {
  RestoreMapView saved_view;
  ValueRestore<void*> saved_scene{VS::Battle::sceneBuffer};
  ValueRestore<void*> saved_staging{map::armFileBuff};
  ValueRestore<VS::Content::DiscQueueSlot*> saved_scene_slot{
      map::sceneCdQueueSlot};
  ValueRestore<VS::Field::MapRoomName*> saved_names{map::roomNamesTable};
  ValueRestore<int> saved_map_row{map::currentMapRow};
  ValueRestore<int> saved_selected{map::chosenMap};
  ValueRestore<int> saved_label_y{map::mapLabelY};
  ValueRestore<int> saved_label_count{map::mapLabelCount};
  ValueRestore<int> saved_current{map::isCurrentScene};
  ValueRestore<SVECTOR> saved_center{map::centerPoint};
  ArrayRestore<int, 32> saved_scene_rows{map::sceneRowIdMap};
  ArrayRestore<std::uint16_t, 282> saved_map_names{map::mapNames};
  ArrayRestore<map::CompassPoint, 4> saved_compass{map::compassBounds};
  ArrayRestore<map::MapLabel, 8> saved_labels{map::mapLabels};
  ValueRestore<VS::Render::FrameScratch> saved_frame{
      VS::Render::FrameScratchpad()};
  ArrayRestore<void*, 2> saved_buffers{VS::Render::legacyPrimitiveBuffers};
  ArrayRestore<void*, 2> saved_tables{VS::Render::legacyOrderingTables};
  ValueRestore<int> saved_framebuffer{VS::Render::frameBuf};
  ValueRestore<decltype(VS::Field::roomData)> saved_room{VS::Field::roomData};
  ValueRestore<decltype(VS::State::stateFlags)> saved_progress{
      VS::State::stateFlags};
  ValueRestore<decltype(VS::State::roomVisitProgress)> saved_visits{
      VS::State::roomVisitProgress};
  ValueRestore<decltype(VS::Input::buttonsPressed)> saved_pressed{
      VS::Input::buttonsPressed};
  ValueRestore<int> saved_previous{VS::Input::previousButtons};
  ValueRestore<int> saved_repeat{VS::Input::buttonRepeat};
  ValueRestore<decltype(VS::Input::stickPosBuf)> saved_sticks{
      VS::Input::stickPosBuf};
  menu_session_tests::SavedMenuControl saved_menu;
  ValueRestore<VS::Menu::Framework::MenuRow*> saved_rows{
      VS::Menu::Framework::menuItems};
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
  std::vector<std::uint8_t> minimap;
  VS::Field::MpdEnvironment environment{};
  std::array<std::uint32_t, 0x180> sound_offsets{};
  std::array<std::uint16_t, 0x180> sound_banks{};
  VS::Audio::Playback::ScopedLiveEffectTables sounds{
      {.program_offsets = sound_offsets,
       .bank_selectors = sound_banks,
       .program_data = {}}};

  explicit LiveWorld(bool data = false) {
    REQUIRE(VS::Battle::sceneBuffer == nullptr);
    if (data && !content::DataStore::OpenShared(R"(Native\data)")) {
      throw std::runtime_error(
          "Map terminal Live integration needs extracted data");
    }
    content::ResetLiveDiscDrive();
    content::InitializeLiveDiscQueue();
    REQUIRE(map::ResetMapTerminalColdState());
    framework::ResetLiveMainMenuStatics();
    VS::Menu::Framework::menuItems = rows.data();
    menu_session_tests::ClearMenuControl();
    VS::Menu::Framework::SessionState().main_menu.background_fade_step = 0;
    VS::Menu::Framework::SessionState().main_menu.hide_menu = 0;
    VS::Battle::hudHidden = 0;
    VS::Battle::hudSlideOffset = 0;
    VS::Field::isFieldRenderingEnabled = 1;
    VS::Input::buttonsPressed = 0;
    VS::Input::previousButtons = 0;
    VS::Input::buttonRepeat = 0;
    VS::Input::stickPosBuf.l_stick_x = 128;
    VS::Input::stickPosBuf.l_stick_y = 128;
    VS::Input::stickPosBuf.r_stick_x = 128;
    VS::Input::stickPosBuf.r_stick_y = 128;
    sound_offsets.fill(std::numeric_limits<std::uint32_t>::max());
    std::ranges::fill(VS::State::stateFlags.map_paling, 0);
    std::ranges::fill(VS::Menu::textBoxes, VS::Menu::TextBoxState{});
    VS::Core::Gte::Reset();
    SetGeomScreen(256);
    SetGeomOffset(160, 112);
    VS::Render::frameBuf = 0;
    for (int buffer = 0; buffer < 2; ++buffer) {
      VS::Render::legacyPrimitiveBuffers[buffer] = primitives.data() + 1;
      VS::Render::legacyOrderingTables[buffer] = ordering.data();
    }
    ResetFrame();
    if (data) {
      const auto* entry = content::DataStore::Get()->Find("MENU/MENU5.PRG");
      REQUIRE(entry != nullptr);
      REQUIRE(content::DataStore::Get()->Read(
          *entry, 0x5BFC,
          {reinterpret_cast<std::uint8_t*>(map::mapNames),
           sizeof(map::mapNames)}));
      minimap = SceneFile(1);
      VS::Field::roomData.minimap_scene =
          reinterpret_cast<VS::Field::MapScene*>(minimap.data());
      VS::Field::roomData.header.minimap_scene_length =
          static_cast<std::uint32_t>(minimap.size());
      environment.scene_id = 1;
      VS::Field::roomData.environment = &environment;
      VS::Field::roomData.header.environment_length = sizeof(environment);
    }
  }

  ~LiveWorld() {
    if (!framework::DrainLiveMapScreen()) std::terminate();
    if (!map::ResetMapTerminalColdState()) std::terminate();
    if (VS::Menu::Framework::SessionItemRows().items != nullptr) {
      static_cast<void>(framework::CloseLiveRowsAndRememberCursor());
    }
    framework::ClearLiveMenuExcept(framework::kNoRow);
    framework::ResetLiveMainMenuStatics();
    content::ResetLiveDiscDrive();
    content::InitializeLiveDiscQueue();
    VS::Core::Gte::Reset();
  }

  void ResetFrame() {
    VS::Render::FrameScratchpad().primitive_cursor = primitives.data() + 1;
    VS::Render::FrameScratchpad().ordering_table =
        ordering.data() + kSceneEntry;
    VS::Render::FrameScratchpad().overlay_ordering_table = ordering.data() + 2;
    ClearOTagR(ordering.data(), static_cast<int>(ordering.size()));
  }

  static std::vector<std::uint8_t> SceneFile(int scene) {
    const auto* data = content::DataStore::Get();
    REQUIRE(data != nullptr);
    const auto* entry = data->Find(std::format("SMALL/SCEN{:03}.ARM", scene));
    REQUIRE(entry != nullptr);
    const auto bytes = data->ReadAll(*entry);
    REQUIRE(bytes.has_value());
    return *bytes;
  }

  void LoadScene(int scene) {
    const auto file = SceneFile(scene);
    const auto length =
        static_cast<std::size_t>(map::kSceneArmFiles[scene].size);
    auto* buffer = memory::AllocateLiveFromHighEnd(length);
    REQUIRE(buffer != nullptr);
    std::memset(buffer, 0, length);
    REQUIRE(file.size() <= length);
    std::memcpy(buffer, file.data(), file.size());
    REQUIRE(VS::Field::IsValidMapScene(
        {static_cast<const std::byte*>(buffer), length}));
    VS::Battle::sceneBuffer = buffer;
    map::BindLiveMapScene(buffer, length);
    map::roomNamesTable = VS::Field::ResolveLiveSceneRoomData(buffer, length);
    REQUIRE(map::roomNamesTable != nullptr);
    map::currentScene = scene;
    map::currentSceneRow = scene;
    map::currentRoomIndex = 0;
    map::menuState = 1;
    map::backgroundBrightness = 32;
    map::quitState = 1;
    map::cameraDistance = 768;
    map::cameraAngles = {568, 2048, 0, 0};
    map::centerPoint = {};
    map::LiveMarkAllRoomsVisited(static_cast<int*>(buffer));
    VS::Menu::InitLiveTextBox(0, 0, 60, 224, 16, 1, 60, 224);
  }

  int Tick(std::uint32_t pressed = 0, int held = 0, int repeat = 0,
           bool framework_tick = false) {
    ResetFrame();
    VS::Input::buttonsPressed = pressed;
    VS::Input::previousButtons = held;
    VS::Input::buttonRepeat = repeat;
    if (framework_tick) framework::UpdateLiveScreen();
    return map::LiveUpdateMapMenu();
  }

  bool ReachInput(std::uint8_t& screen_step) {
    for (std::size_t tick = 0; tick < kTickBudget; ++tick) {
      content::UpdateLiveDiscQueue();
      ResetFrame();
      framework::UpdateLiveScreen();
      if (map::LiveUpdateScreen(&screen_step) != 0) return false;
      if (screen_step == 7 && map::menuState == 1) return true;
    }
    return false;
  }

  bool OpenChooser() {
    VS::State::roomVisitProgress.area_flags[0] = (1 << 1) | (1 << 11);
    if (Tick(0x20) != 0 || map::menuState != 2) return false;
    for (std::size_t tick = 0; tick < 40; ++tick) Tick(0, 0, 0, true);
    return map::menuState == 2;
  }

  bool ChooseOtherScene() {
    const int original = map::currentScene;
    if (!OpenChooser()) return false;
    Tick(0, original == 1 ? 0x4000 : 0x1000, original == 1 ? 0x4000 : 0x1000,
         true);
    Tick(0x20, 0, 0, true);
    for (std::size_t tick = 0; tick < 40; ++tick) {
      if (map::menuState == 4) return true;
      Tick(0, 0, 0, true);
    }
    return false;
  }
};

void CheckNoPendingRead() {
  CHECK(map::armFileBuff == nullptr);
  CHECK(map::sceneCdQueueSlot == nullptr);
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
  CHECK(VS::Battle::sceneBuffer == nullptr);
  CHECK(map::roomNamesTable == nullptr);
  CheckNoPendingRead();
  CHECK(VS::Menu::ReadLiveTextBox(0).text == nullptr);
}

void CheckFrameworkMapScreenDrained() {
  REQUIRE(framework::DrainLiveMapScreen());
  CHECK(memory::GameHeap().Empty());
  CHECK(map::currentMapRow == 23);
  CHECK(std::ranges::all_of(map::sceneRowIdMap,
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
  map::currentMapRow = 23;
  std::ranges::fill(map::sceneRowIdMap, -7);
  REQUIRE(VS::Save::MemoryCard::LiveMenuAssetPhase() ==
          VS::Save::MemoryCard::MenuAssetPhase::kIdle);
  framework::UpdateLiveMainMenu(kMapScreen);
  CHECK(VS::Menu::Framework::SessionState().submenu_states[kMapScreen] == 4);
  CHECK(
      static_cast<unsigned char>(
          VS::Menu::Framework::SessionState().submenu_states[kMapScreen - 1]) ==
      0xAA);
  CHECK(map::currentMapRow == 23);
  CHECK(std::ranges::all_of(map::sceneRowIdMap,
                            [](std::int32_t scene) { return scene == -7; }));
  CHECK(VS::Content::discRequestCounts.waiting != 0);
  CHECK(
      std::ranges::any_of(VS::Content::discRequestSlots, [](const auto& slot) {
        return slot.file.lba == Locate("MENU/MAPBG.BIN").lba &&
               slot.file.size == Locate("MENU/MAPBG.BIN").size &&
               slot.destination != nullptr &&
               memory::LivePayloadCapacity(slot.destination).has_value();
      }));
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
        map::menuState == 1) {
      return true;
    }
  }
  return false;
}

void OpenFrameworkAreaChooser(LiveWorld& world) {
  VS::State::roomVisitProgress.area_flags[0] = (1 << 1) | (1 << 11);
  world.ResetFrame();
  framework::UpdateLiveScreen();
  VS::Input::buttonsPressed = 0x20;
  framework::UpdateLiveMainMenu(kMapScreen);
  VS::Input::buttonsPressed = 0;
  REQUIRE(map::menuState == 2);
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
  VS::Input::buttonsPressed = 0x10;
  framework::UpdateLiveMainMenu(kMapScreen);
  VS::Input::buttonsPressed = 0;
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

void HideResetAndCancel(LiveWorld& world) {
  REQUIRE(world.Tick(0x100) == 0);
  CHECK(std::pair<int, int>{
            map::triggerHideUi,
            VS::Menu::Framework::SessionState().main_menu.hide_menu} ==
        std::pair{1, 1});
  REQUIRE(world.Tick(0, 0x800) == 0);
  CHECK(std::pair<int, int>{map::geomOffsetX, map::cameraDistance} ==
        std::pair{0, 768});
  REQUIRE(world.Tick(0x40) == 0);
  CHECK(map::menuState == 3);
  int result = 0;
  for (int tick = 0; tick < 8 && result == 0; ++tick) result = world.Tick();
  CHECK(result == 1);
  CheckNoSceneOwners();
}

void ExitScreen(LiveWorld& world, std::uint8_t& step) {
  VS::Input::buttonsPressed = 0x10;
  REQUIRE(map::LiveUpdateScreen(&step) == 0);
  VS::Input::buttonsPressed = 0;
  int result = 0;
  for (std::size_t tick = 0; tick < kTickBudget && result == 0; ++tick) {
    world.ResetFrame();
    framework::UpdateLiveScreen();
    result = map::LiveUpdateScreen(&step);
  }
  CHECK(result == 1);
  CHECK(step == 0);
}

bool ReachOwnedInput(LiveWorld& world, map::MapScreenInstance& screen) {
  for (std::size_t tick = 0; tick < kTickBudget; ++tick) {
    content::UpdateLiveDiscQueue();
    world.ResetFrame();
    framework::UpdateLiveScreen();
    if (map::LiveUpdateOwnedScreen(screen) != 0) return false;
    if (screen.step == 7 && map::menuState == 1) return true;
  }
  return false;
}

void ExitOwnedScreen(LiveWorld& world, map::MapScreenInstance& screen) {
  VS::Input::buttonsPressed = 0x10;
  REQUIRE(map::LiveUpdateOwnedScreen(screen) == 0);
  VS::Input::buttonsPressed = 0;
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
  std::vector<std::uint16_t> image(std::size_t{96} * 240, 0x1234);
  std::array<std::uint16_t, 256> clut{};
  clut.fill(0x4321);
  VS::Render::GamePages().Upload({672, 256, 96, 240}, image.data());
  VS::Render::GamePages().Upload({768, 227, 256, 1}, clut.data());
  screen.step = 3;
  return map::LiveUpdateOwnedScreen(screen) == 0 &&
         ReachOwnedInput(world, screen);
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
  map::chosenMap = 6543;
  map::mapLabelY = -321;

  UpdateOwnedMenuFrame(world, screen);
  CHECK(screen.menu.view.menu_frames != external_view.menu_frames);
  const auto published_view = map::ReadLiveMapView();
  auto owned_legacy_view = screen.menu.view;
  owned_legacy_view.legend_offset = published_view.legend_offset;
  CHECK(owned_legacy_view == published_view);
  CHECK(screen.menu.view.legend_offset != external_view.legend_offset);
  CHECK(screen.menu.view != external_view);
  CHECK(screen.menu.selected_map == map::chosenMap);
  CHECK(screen.menu.selected_map == owned_map);
  CHECK(screen.menu.label_y == map::mapLabelY);
  CHECK(screen.menu.label_y == owned_label_y);
}

void CheckRestoredDisplay() {
  CHECK(VS::Field::isFieldRenderingEnabled == 1);
  CHECK(VS::Battle::hudHidden == 0);
  CHECK(VS::Battle::hudSlideOffset == 0);
  CHECK(VS::Menu::Framework::SessionState().main_menu.hide_menu == 0);
}

void CheckRestoredPixels() {
  CHECK(VS::Render::GamePages().At(672, 256) == 0x1234);
  CHECK(VS::Render::GamePages().At(767, 495) == 0x1234);
  CHECK(VS::Render::GamePages().At(640, 256) == 0);
  CHECK(VS::Render::GamePages().At(768, 256) == 0);
  CHECK(VS::Render::GamePages().At(768, 227) == 0x4321);
}

void CompleteOwnedScreen(LiveWorld& world, map::MapScreenInstance& screen) {
  VS::Render::GamePages().Fill({640, 256, 160, 240}, 255, 0, 0);
  ExitOwnedScreen(world, screen);
  CHECK(VS::Menu::Framework::SessionState().control.current_menu == 6);
  CheckRestoredDisplay();
  CheckRestoredPixels();
  REQUIRE(map::ReleaseMapScreenInstance(screen));
  CHECK(screen.screen == map::MapScreenState{});
  CHECK(screen.resources.background == nullptr);
  CHECK(screen.scene_buffer == nullptr);
  CHECK(screen.menu.view == map::SceneMapView{});
  CHECK(screen.menu.selected_map == 0);
  CHECK(screen.menu.label_y == 0);
  CHECK(!screen.menu_state_initialized);
}

void CheckResetExports() {
  CHECK(map::ReadLiveMapView() == map::SceneMapView{});
  CHECK(map::currentMapRow == -1);
  CHECK(std::to_array<int>({map::chosenMap, map::mapLabelCount,
                            map::mapLabels[0].x, map::compassBounds[0].x}) ==
        std::array{0, 0, 0, 0});
  CheckNoSceneOwners();
}

void CheckPreservedData(
    const decltype(std::to_array(map::mapNames))& names,
    const decltype(VS::Render::FrameScratchpad().camera)& camera) {
  CHECK(std::to_array(map::mapNames) == names);
  CHECK(VS::State::stateFlags.map_paling[5] == 19);
  CHECK(std::memcmp(&VS::Render::FrameScratchpad().camera, &camera,
                    sizeof(camera)) == 0);
}

void CheckReleasedInitialRead(void* buffer, VS::Content::DiscQueueSlot* request,
                              std::uint64_t generation) {
  CHECK_FALSE(map::BoundLiveMapScene(buffer));
  CHECK_FALSE(memory::LivePayloadCapacity(buffer));
  CHECK(content::LiveDiscRequestGeneration(request) != generation);
}

VS::Content::DiscQueueSlot* RecycleRequest(VS::Content::DiscQueueSlot* request,
                                           void* destination) {
  const auto generation = content::LiveDiscRequestGeneration(request);
  const auto capacity = memory::LivePayloadCapacity(destination);
  REQUIRE(capacity.has_value());
  REQUIRE(content::CancelLiveDiscWrites(
      {static_cast<std::byte*>(destination), *capacity}));
  content::ReleaseLiveDiscRequest(request);
  const VS::Content::DiscFile other_file{86100, 2048};
  auto* replacement = content::AllocateLiveDiscRequest(&other_file);
  REQUIRE(replacement == request);
  REQUIRE(content::LiveDiscRequestGeneration(replacement) != generation);
  return replacement;
}

std::array<std::int32_t, 3> TransformOrigin() {
  const SVECTOR origin{};
  VECTOR translated{};
  LoadV0(&origin);
  Rtv0Tr();
  StoreLvnl(&translated);
  return {translated.vx, translated.vy, translated.vz};
}

void SetFieldView() {
  VS::Render::FrameScratchpad().view_matrix = {};
  for (int axis = 0; axis < 3; ++axis) {
    VS::Render::FrameScratchpad().view_matrix.m[axis][axis] = 4096;
  }
  VS::Render::FrameScratchpad().view_matrix.t[0] = 77;
  VS::Render::FrameScratchpad().view_matrix.t[1] = 88;
  VS::Render::FrameScratchpad().view_matrix.t[2] = 99;
  SetGeomOffset(171, 93);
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

void CheckSceneExtent(void* scene, std::size_t bytes) {
  const auto bound = map::BoundLiveMapScene(scene);
  if (bound) {
    CHECK(bound->size() == bytes);
  } else {
    FAIL("The loaded scene has no bound extent");
  }
}

void CheckPendingExtent(void* old, int initial) {
  CHECK(map::currentScene == (initial == 1 ? 11 : 1));
  CHECK(VS::Battle::sceneBuffer == old);
  CheckSceneExtent(old,
                   static_cast<std::size_t>(map::kSceneArmFiles[initial].size));
}

void KeepDrawingWhileReading(LiveWorld& world, void* old, std::size_t size,
                             void* staging) {
  REQUIRE(world.Tick(0x40) == 0);
  CHECK(map::menuState == 4);
  CHECK(map::armFileBuff == staging);
  const std::vector<std::byte> before(static_cast<std::byte*>(old),
                                      static_cast<std::byte*>(old) + size);
  map::LiveScaleRoomVertices(static_cast<VS::Field::MapScene*>(old), 2);
  CHECK(std::memcmp(before.data(), old, size) != 0);
  map::LiveSetRoomCenterTarget(static_cast<VS::Field::MapScene*>(old), 0);
  map::LiveAnimateCentering(static_cast<VS::Field::MapScene*>(old));
}

void CheckDrainedRead(void* old, void* staging,
                      VS::Content::DiscQueueSlot* request,
                      std::size_t staging_bytes, std::uint64_t refusals) {
  CheckNoSceneOwners();
  CHECK(content::LiveDiscRequestGeneration(request) == 0);
  CHECK_FALSE(memory::LivePayloadCapacity(old));
  CHECK_FALSE(memory::LivePayloadCapacity(staging));
  CHECK(memory::RefusedLiveHeapRequestCount() == refusals);
  const auto discarded =
      std::span{static_cast<std::byte*>(staging), staging_bytes};
  std::ranges::fill(discarded, kCancelledReadPoison);
  for (std::size_t tick = 0; tick < kTickBudget; ++tick) {
    content::UpdateLiveDiscQueue();
  }
  CHECK(std::ranges::all_of(discarded, [](std::byte value) {
    return value == kCancelledReadPoison;
  }));
  CHECK(memory::GameHeap().Empty());
}

void FailSwapAllocation(LiveWorld& world, void* staging) {
  const auto refusals = memory::RefusedLiveHeapRequestCount();
  for (int tick = 0; tick < 8 && VS::Battle::sceneBuffer != nullptr; ++tick) {
    REQUIRE(world.Tick() == 0);
  }
  REQUIRE(VS::Battle::sceneBuffer == nullptr);
  CHECK(map::menuState == 4);
  CHECK(map::armFileBuff == staging);
  CHECK(map::sceneCdQueueSlot == nullptr);
  CHECK(memory::LivePayloadCapacity(staging).has_value());
  CHECK(memory::RefusedLiveHeapRequestCount() > refusals);
}
}  // namespace

TEST_CASE("F02699 Live packets preserve untouched RGB and native chain heads",
          "[map-terminal][map-terminal-live][F02699]") {
  LiveWorld world;
  VS::Render::frameBuf = GENERATE(0, 1);
  auto& head = world.ordering[kSceneEntry + 2046];
  head = (head & kLinkMask) | 0x5A000000;
  const auto initial = head;
  map::LiveDarkenBackground();
  const auto* packets = world.primitives.data() + 1;
  CHECK(VS::Render::FrameScratchpad().primitive_cursor == packets + 19);
  CHECK(packets[0] == (0x02000000 | (initial & kLinkMask)));
  CHECK(std::to_array<std::uint32_t>(
            {packets[4] & kLinkMask, packets[12] & kLinkMask}) ==
        std::array{kUnwritten & kLinkMask, kUnwritten & kLinkMask});
  CHECK(std::pair<std::uint32_t, std::uint32_t>{packets[6], packets[14]} ==
        std::pair{0U, 0U});
  CHECK(
      std::to_array<std::uint32_t>({packets[9] & 0x1FF, packets[17] & 0x1FF}) ==
      std::array{VS::Render::frameBuf ? 0x105U : 0x100U,
                 VS::Render::frameBuf ? 0x108U : 0x103U});
  CHECK((head & 0xFF000000) == 0x5A000000);
  CHECK(nextPrim(&head) == packets + 16);
  CHECK(std::to_array<std::uint32_t>(
            {world.primitives.front(), world.primitives[20]}) ==
        std::array{kUnwritten, kUnwritten});
}

TEST_CASE("F02702 Live scanlines retain the second strip's prior CLUT",
          "[map-terminal][map-terminal-live][F02702]") {
  LiveWorld world;
  VS::Render::frameBuf = GENERATE(0, 1);
  map::menuFramesCounter = -1;
  map::LiveDrawPalingDistortion();
  const auto* packets = world.primitives.data() + 1;
  CHECK(VS::Render::FrameScratchpad().primitive_cursor == packets + 3827);
  CHECK(packets[4] == 0x66808080);
  CHECK(packets[5] == 3);
  CHECK(packets[6] == 0);
  CHECK(packets[12] == 0x66808080);
  CHECK(packets[14] == 0xDEAD0000);
  CHECK((packets[3813] >> 16) == 238);
  CHECK(world.primitives[3828] == kUnwritten);
}

TEST_CASE(
    "F02690 Live camera leaves the field's stored view and projection intact",
    "[map-terminal][map-terminal-live][F02690]") {
  LiveWorld world;
  map::cameraAngles = {0, 1024, 17, -19};
  map::cameraPos = {51, 52, 53, -1234};
  map::cameraDistance = 768;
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
  CHECK(TransformOrigin() == std::array{0, 0, 768});
  const auto offset = VS::Render::GetLiveProjectionScreenOffset();
  CHECK(std::pair<int, int>{offset.x, offset.y} == std::pair{160, 112});
}

TEST_CASE(
    "F02689 Live Paling uses original caption bytes and cold reset clears its "
    "borrow",
    "[map-terminal][map-terminal-live][F02689]") {
  LiveWorld world(true);
  map::currentScene = 1;
  VS::State::stateFlags.map_paling[1] = 1;
  VS::Menu::InitLiveTextBox(0, 0, 60, 224, 16, 1, 60, 224);
  map::LiveDrawFrame();
  const auto caption = map::LiveMapPalingText();
  REQUIRE(caption.size() == 30);
  CHECK(caption.back() == 0xE7);
  CHECK(std::ranges::equal(caption, OriginalPalingCaption()));
  CHECK(VS::Menu::ReadLiveTextBox(0).text ==
        reinterpret_cast<const char*>(caption.data()));
  REQUIRE(map::ResetMapTerminalModuleData());
  CHECK(map::LiveMapPalingText().data() == caption.data());
  CHECK(VS::State::stateFlags.map_paling[1] == 1);
  REQUIRE(map::ResetMapTerminalColdState());
  CHECK(VS::Menu::ReadLiveTextBox(0).text == nullptr);
}

TEST_CASE(
    "F04151 Live controller actions rotate pan reset and cancel without an "
    "output override",
    "[map-terminal][map-terminal-live][F04151]") {
  LiveWorld world(true);
  world.LoadScene(1);
  REQUIRE(world.Tick(0, 0x8001) == 0);
  CHECK(map::cameraAngles.vy == 1984);
  CHECK(map::menuCommandsState == 3);
  REQUIRE(world.Tick(0, 0x4002) == 0);
  CHECK(map::cameraDistance == 784);
  REQUIRE(world.Tick(0, 0x2000) == 0);
  CHECK(map::geomOffsetX == 4);
  HideResetAndCancel(world);
}

TEST_CASE(
    "F04149 Live screen restores its captured pixels HUD field and alternate "
    "destination",
    "[map-terminal][map-terminal-live][F04149]") {
  LiveWorld world(true);
  std::vector<std::uint16_t> image(std::size_t{96} * 240, 0x1234);
  std::array<std::uint16_t, 256> clut{};
  clut.fill(0x4321);
  VS::Render::GamePages().Upload({672, 256, 96, 240}, image.data());
  VS::Render::GamePages().Upload({768, 227, 256, 1}, clut.data());
  std::uint8_t step = 3;
  REQUIRE(map::LiveUpdateScreen(&step) == 0);
  REQUIRE(world.ReachInput(step));
  CHECK(VS::Field::isFieldRenderingEnabled == 0);
  CHECK(VS::Battle::hudHidden == 1);
  CHECK(VS::Battle::hudSlideOffset == 0x200000);
  VS::Render::GamePages().Fill({640, 256, 160, 240}, 255, 0, 0);
  ExitScreen(world, step);
  CHECK(VS::Menu::Framework::SessionState().control.current_menu == 6);
  CheckRestoredDisplay();
  CheckRestoredPixels();
  CHECK(memory::GameHeap().Empty());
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
  CHECK(TransformOrigin() == std::array{77, 88, 99});
  CHECK(memory::GameHeap().Empty());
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
  map::uiAnimationState = 9;

  map::LiveDrawControlsOwned(nullptr, first);
  const auto first_offset = first.legend_offset;
  map::LiveDrawControlsOwned(nullptr, second);
  const auto second_offset = second.legend_offset;
  map::LiveDrawControlsOwned(nullptr, second);

  CHECK(first.ui_animation_state == 1);
  CHECK(second.ui_animation_state == 1);
  CHECK(first_offset > -16);
  CHECK(second_offset > -64);
  CHECK(first.legend_offset == first_offset);
  CHECK(second.legend_offset > second_offset);
  CHECK(first.legend_offset != second.legend_offset);
  CHECK(map::uiAnimationState == 9);
}

TEST_CASE("Owned Map room stepping uses its view's current room",
          "[map-terminal-integration][map-terminal-framework][F04151]") {
  LiveWorld world(true);
  map::MapScreenInstance screen;
  REQUIRE(StartOwnedScreen(world, screen));
  auto* const scene = static_cast<VS::Field::MapScene*>(screen.scene_buffer);
  REQUIRE(scene != nullptr);
  REQUIRE(scene->room_count > 1);
  auto* const records = reinterpret_cast<VS::Field::MapRoomRecord*>(
      reinterpret_cast<std::byte*>(scene) + VS::Field::kMapSceneHeaderBytes);
  REQUIRE(screen.room_names != nullptr);
  records[0].visited = 1;
  records[1].visited = 1;
  screen.room_names[0].next = 0;
  screen.room_names[1].next = 1;
  screen.menu.view.current_room = 0;
  map::currentRoomIndex = 1;

  world.ResetFrame();
  framework::UpdateLiveScreen();
  VS::Input::buttonRepeat = static_cast<int>(map::MapButton::kR1);
  REQUIRE(map::LiveUpdateOwnedScreen(screen) == 0);

  CHECK(screen.menu.view.current_room == 0);
  CHECK(map::currentRoomIndex == 0);
  CompleteOwnedScreen(world, screen);
}

TEST_CASE(
    "Actual chooser cancellation preserves its scene and distinct destinations",
    "[map-terminal][map-terminal-live][F04151]") {
  LiveWorld world(true);
  world.LoadScene(1);
  auto* scene = VS::Battle::sceneBuffer;
  REQUIRE(world.Tick(0x100) == 0);
  REQUIRE(world.OpenChooser());
  CHECK(std::pair<int, int>{
            VS::Menu::Framework::SessionState().main_menu.hide_menu,
            map::triggerHideUi} == std::pair{0, 1});
  const bool triangle = GENERATE(false, true);
  REQUIRE(world.Tick(triangle ? 0x10U : 0x40U, 0, 0, true) == 0);
  for (std::size_t tick = 0; tick < 40 && map::menuState == 2; ++tick) {
    world.Tick(0, 0, 0, true);
  }
  CHECK(map::menuState == (triangle ? 3 : 1));
  CHECK(map::quitState == (triangle ? 2 : 1));
  CHECK(VS::Battle::sceneBuffer == scene);
  CheckNoPendingRead();
}

TEST_CASE(
    "Map module reload drains queued initial reads and preserves immutable or "
    "external state",
    "[map-terminal][map-terminal-live][F04149][F04151]") {
  LiveWorld world(true);
  REQUIRE(map::LiveLoadSceneMap() == 0);
  REQUIRE(VS::Battle::sceneBuffer != nullptr);
  auto* request = map::sceneCdQueueSlot;
  REQUIRE(request != nullptr);
  const auto generation = content::LiveDiscRequestGeneration(request);
  auto* buffer = VS::Battle::sceneBuffer;
  VS::Menu::InitLiveTextBox(0, 0, 60, 224, 16, 1, 60, 224);
  VS::Menu::SetLiveTextBoxText(0, static_cast<char*>(buffer));
  const auto names = std::to_array(map::mapNames);
  map::chosenMap = 27;
  map::cameraDistance = 512;
  map::mapLabelCount = 8;
  map::mapLabels[0].x = 123;
  map::compassBounds[0].x = 456;
  VS::State::stateFlags.map_paling[5] = 19;
  const auto field_camera = VS::Render::FrameScratchpad().camera;
  REQUIRE(map::ResetMapTerminalModuleData());
  CheckResetExports();
  CheckReleasedInitialRead(buffer, request, generation);
  CheckPreservedData(names, field_camera);
  REQUIRE(map::ResetMapTerminalModuleData());
  CHECK(memory::GameHeap().Empty());
}

TEST_CASE("Map background drainage cannot release a recycled queue slot",
          "[map-terminal][map-terminal-live][F04149]") {
  LiveWorld world(true);
  REQUIRE(map::LiveLoadBackground(1) == 0);
  auto* request = &VS::Content::discRequestSlots[0];
  REQUIRE(request->destination != nullptr);
  auto* destination = request->destination;
  auto* replacement = RecycleRequest(request, destination);
  REQUIRE(map::DrainMapTerminalLive());
  CHECK(replacement->state == VS::Content::DiscRequestState::kAllocated);
  CHECK_FALSE(memory::LivePayloadCapacity(destination));
  content::ReleaseLiveDiscRequest(replacement);
}

TEST_CASE(
    "Map reads retain the loaded extent across both size directions and "
    "external cancellation",
    "[map-terminal][map-terminal-live][F04151]") {
  LiveWorld world(true);
  const int initial = GENERATE(1, 11);
  world.LoadScene(initial);
  auto* old = VS::Battle::sceneBuffer;
  const auto old_size =
      static_cast<std::size_t>(map::kSceneArmFiles[initial].size);
  REQUIRE(world.ChooseOtherScene());
  CheckPendingExtent(old, initial);
  REQUIRE(map::armFileBuff != nullptr);
  auto* staging = map::armFileBuff;
  auto* request = map::sceneCdQueueSlot;
  REQUIRE(request != nullptr);
  KeepDrawingWhileReading(world, old, old_size, staging);
  content::UpdateLiveDiscQueue();
  REQUIRE(request->state != VS::Content::DiscRequestState::kLoaded);
  const auto failures = memory::RefusedLiveHeapRequestCount();
  const auto staging_bytes =
      static_cast<std::size_t>(map::kSceneArmFiles[map::currentScene].size);
  REQUIRE(map::DrainMapTerminalLive());
  CheckDrainedRead(old, staging, request, staging_bytes, failures);
}

TEST_CASE(
    "Map abandonment restores the captured projection and field camera before "
    "heap reset",
    "[map-terminal][map-terminal-live][F04149][F02690]") {
  LiveWorld world(true);
  SetFieldView();
  std::uint8_t step = 3;
  REQUIRE(map::LiveUpdateScreen(&step) == 0);
  REQUIRE(world.ReachInput(step));
  SetGeomOffset(17, 19);
  REQUIRE(map::ResetMapTerminalModuleData());
  const auto projection = VS::Render::GetLiveProjectionScreenOffset();
  CHECK(std::pair<int, int>{projection.x, projection.y} == std::pair{171, 93});
  CHECK(TransformOrigin() == std::array{77, 88, 99});
  CheckRestoredDisplay();
  CHECK(map::LiveMapScreenState() == map::MapScreenState{});
  CHECK(memory::GameHeap().Empty());
}

TEST_CASE(
    "Map async swap completes through production queue and installs its own "
    "extent",
    "[map-terminal][map-terminal-live][F04151]") {
  LiveWorld world(true);
  world.LoadScene(11);
  REQUIRE(world.ChooseOtherScene());
  auto* staging = map::armFileBuff;
  for (std::size_t tick = 0; tick < kTickBudget && map::menuState != 1;
       ++tick) {
    content::UpdateLiveDiscQueue();
    world.Tick(0, 0, 0, true);
  }
  REQUIRE(std::pair<int, int>{map::menuState, map::currentScene} ==
          std::pair{1, 1});
  CheckNoPendingRead();
  CheckSceneExtent(VS::Battle::sceneBuffer, 8192);
  CHECK(VS::Menu::ReadLiveTextBox(0).text != nullptr);
  CHECK_FALSE(memory::LivePayloadCapacity(staging));
  CHECK(map::geomOffsetX == 0);
}

TEST_CASE(
    "A completed map read survives allocation refusal for retry or drainage",
    "[map-terminal][map-terminal-live][F04151]") {
  LiveWorld world(true);
  world.LoadScene(11);
  REQUIRE(world.ChooseOtherScene());
  auto* request = map::sceneCdQueueSlot;
  REQUIRE(request != nullptr);
  for (std::size_t tick = 0;
       tick < kTickBudget &&
       request->state != VS::Content::DiscRequestState::kLoaded;
       ++tick) {
    content::UpdateLiveDiscQueue();
  }
  REQUIRE(request->state == VS::Content::DiscRequestState::kLoaded);
  HeapBlocker blocker;
  FailSwapAllocation(world, map::armFileBuff);
  if (GENERATE(false, true)) {
    blocker.Release();
    REQUIRE(world.Tick() == 0);
    CHECK(map::menuState == 5);
    CheckSceneExtent(VS::Battle::sceneBuffer, 8192);
  } else {
    REQUIRE(map::DrainMapTerminalLive());
    CheckNoSceneOwners();
    CHECK(memory::LivePayloadCapacity(blocker.payload).has_value());
  }
}

TEST_CASE("Map refuses a foreign scene and does not report completed quit",
          "[map-terminal][map-terminal-live][F04151]") {
  LiveWorld world;
  std::array<std::byte, 64> foreign{};
  VS::Battle::sceneBuffer = foreign.data();
  map::BindLiveMapScene(foreign.data(), foreign.size());
  map::currentScene = 1;
  map::menuState = 3;
  map::backgroundBrightness = 128;
  map::quitState = 2;
  const auto refusals = map::MapTerminalLiveRefusalCount();
  CHECK(map::LiveUpdateMapMenu() == 0);
  CHECK(map::MapTerminalLiveRefusalCount() > refusals);
  CHECK(VS::Battle::sceneBuffer == foreign.data());
  CHECK_FALSE(map::ResetMapTerminalModuleData());
  map::ForgetLiveMapScene(foreign.data());
  VS::Battle::sceneBuffer = nullptr;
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

struct InitialRead {
  void* buffer;
  VS::Content::DiscQueueSlot* request;
  std::uint64_t generation;

  static InitialRead Begin() {
    REQUIRE(map::LiveLoadSceneMap() == 0);
    REQUIRE(VS::Battle::sceneBuffer != nullptr);
    REQUIRE(map::sceneCdQueueSlot != nullptr);
    return {VS::Battle::sceneBuffer, map::sceneCdQueueSlot,
            content::LiveDiscRequestGeneration(map::sceneCdQueueSlot)};
  }
  void CheckReleased() const {
    CheckNoSceneOwners();
    CheckReleasedInitialRead(buffer, request, generation);
  }
};

void BeginVisibleMapSwap(LiveWorld& world) {
  std::uint8_t phase = 3;
  REQUIRE(map::LiveUpdateScreen(&phase) == 0);
  REQUIRE(world.ReachInput(phase));
  REQUIRE(world.ChooseOtherScene());
  REQUIRE(VS::Battle::sceneBuffer != nullptr);
  REQUIRE(map::armFileBuff != nullptr);
  REQUIRE(map::sceneCdQueueSlot != nullptr);
}

struct FullDiscQueue {
  std::array<VS::Content::DiscQueueSlot*, 32> requests{};
  std::array<std::uint64_t, 32> generations{};

  FullDiscQueue() {
    for (std::size_t index = 0; index < requests.size(); ++index) {
      auto* request = content::AllocateLiveDiscRequest(&map::kSceneArmFiles[1]);
      REQUIRE(request != nullptr);
      requests[index] = request;
      generations[index] = content::LiveDiscRequestGeneration(request);
    }
  }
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
  world.LoadScene(1);
  MapModuleEntry(0x801042B0, &map::LiveDrawFrame)();
  CHECK(VS::Render::FrameScratchpad().primitive_cursor !=
        world.primitives.data() + 1);
  world.ResetFrame();
  MapModuleEntry(0x8010625C, &map::LiveDarkenBackground)();
  CHECK(VS::Render::FrameScratchpad().primitive_cursor ==
        world.primitives.data() + 20);
  world.ResetFrame();
  MapModuleEntry(0x801066E0, &map::LiveDrawPalingDistortion)();
  CHECK(VS::Render::FrameScratchpad().primitive_cursor ==
        world.primitives.data() + 3828);
}
}  // namespace

TEST_CASE("Original map drawing entries execute the native frame and camera",
          "[map-terminal-integration][map-terminal-module]"
          "[F02689][F02690][F02699][F02702]") {
  LiveWorld world(true);
  CheckMapFrameEntries(world);
  map::cameraAngles = {0, 1024, 0, 0};
  map::cameraDistance = 768;
  MapModuleEntry(0x80104384, &map::LiveApplyCamera)();
  CHECK(TransformOrigin() == std::array{0, 0, 768});
}

TEST_CASE("Original map controller entries consume native loading and input",
          "[map-terminal-integration][map-terminal-module]"
          "[F04149][F04151]") {
  LiveWorld world(true);
  std::array<std::uint8_t, 2> phase{3, 0xAA};
  CHECK(MapModuleEntry(0x801030F4, &map::LiveUpdateScreen)(phase.data()) == 0);
  CHECK(phase == std::array<std::uint8_t, 2>{4, 0xAA});
  REQUIRE(world.ReachInput(phase[0]));
  VS::Input::previousButtons = 0x4002;
  world.ResetFrame();
  CHECK(MapModuleEntry(0x80103684, &map::LiveUpdateMapMenu)() == 0);
  CHECK(map::cameraDistance == 784);
}

TEST_CASE("Production framework dispatch owns Map and builds rows on Context",
          "[map-terminal-integration][map-terminal-framework][F04149]") {
  LiveWorld world(true);
  const menu_session_tests::SavedMenuState saved_menu;
  const game_clear_live_tests::SavedGlobals<map::currentMapRow,
                                            map::sceneRowIdMap>
      saved;
  auto* const legacy_room_names =
      reinterpret_cast<VS::Field::MapRoomName*>(std::uintptr_t{1});
  map::roomNamesTable = legacy_room_names;
  StartFrameworkMapScreen();
  REQUIRE(AdvanceFrameworkMapToInput(world));
  CHECK(map::roomNamesTable == legacy_room_names);
  CHECK(VS::Menu::ReadLiveTextBox(0).text != nullptr);
  map::roomNamesTable = nullptr;
  OpenFrameworkAreaChooser(world);
  CheckFrameworkMapScreenDrained();
}

TEST_CASE("Owned Map room drawing uses its screen geometry offsets",
          "[map-terminal-integration][map-terminal-framework]"
          "[map-drawing-live]") {
  LiveWorld world(true);
  map::MapScreenInstance screen;
  REQUIRE(StartOwnedScreen(world, screen));
  const game_clear_live_tests::SavedGlobals<map::geomOffsetX, map::geomOffsetY>
      saved;
  auto* const scene = static_cast<VS::Field::MapScene*>(screen.scene_buffer);
  REQUIRE(scene != nullptr);
  map::LiveMarkAllRoomsVisited(static_cast<int*>(screen.scene_buffer));
  const auto draw = [&](std::int32_t legacy_x, std::int32_t legacy_y,
                        std::int32_t geometry_x, std::int32_t geometry_y) {
    map::geomOffsetX = legacy_x;
    map::geomOffsetY = legacy_y;
    world.ResetFrame();
    auto view = screen.menu.view;
    view.geometry_offset_x = geometry_x;
    view.geometry_offset_y = geometry_y;
    auto* const legacy_scene_buffer = VS::Battle::sceneBuffer;
    std::array<std::byte, 8> unrelated_scene{};
    VS::Battle::sceneBuffer = unrelated_scene.data();
    map::LiveDrawVisitedRoomsOwned(scene, view);
    VS::Battle::sceneBuffer = legacy_scene_buffer;
    const auto* const begin = world.primitives.data() + 1;
    const auto* const end = static_cast<const std::uint32_t*>(
        VS::Render::FrameScratchpad().primitive_cursor);
    return std::vector<std::uint32_t>(begin, end);
  };

  const auto first = draw(120, -90, 0, 0);
  const auto same_view = draw(-120, 90, 0, 0);
  const auto moved_view = draw(-120, 90, 16, 0);
  REQUIRE_FALSE(first.empty());
  CHECK(same_view == first);
  CHECK(moved_view != first);
  CompleteOwnedScreen(world, screen);
}

namespace {
bool OwnedSceneReadDrainsWithScreen() {
  map::MapScreenInstance screen;
  void* const legacy_scene_buffer = VS::Battle::sceneBuffer;
  const int result = map::LiveLoadSceneMapOwned(nullptr, screen);
  const auto* const request = screen.initial_scene_read.request;
  const std::int32_t scene = screen.menu.view.current_scene;
  const bool alias_unchanged_during_load =
      VS::Battle::sceneBuffer == legacy_scene_buffer;
  const bool request_matches =
      request != nullptr &&
      screen.initial_scene_read.destination == screen.scene_buffer &&
      screen.initial_scene_read.generation ==
          content::LiveDiscRequestGeneration(request) &&
      map::sceneCdQueueSlot == nullptr;
  const auto file =
      request != nullptr ? request->file : VS::Content::DiscFile{};
  map::currentScene = -1;
  const int resumed = map::LiveLoadSceneMapOwned(nullptr, screen);
  const bool view_survived_global_poison =
      resumed == 0 && screen.menu.view.current_scene == scene &&
      map::currentScene == scene;
  const bool released = map::ReleaseMapScreenInstance(screen);
  return result == 0 && request_matches && view_survived_global_poison &&
         alias_unchanged_during_load && released &&
         memory::GameHeap().Empty() && screen.scene_buffer == nullptr &&
         VS::Battle::sceneBuffer == legacy_scene_buffer &&
         map::sceneCdQueueSlot == nullptr && !HasPendingRead(file);
}
}  // namespace

TEST_CASE("Owned Map keeps the initial scene read on its screen instance",
          "[map-terminal-integration][map-terminal-framework][F04149]") {
  LiveWorld world(true);
  CHECK(OwnedSceneReadDrainsWithScreen());
}

TEST_CASE("Releasing a loaded owned Map frees its screen scene buffer",
          "[map-terminal-integration][map-terminal-framework][F04149]") {
  LiveWorld world(true);
  map::MapScreenInstance screen;
  void* const legacy_scene_buffer = VS::Battle::sceneBuffer;
  REQUIRE(StartOwnedScreen(world, screen));
  void* const scene_buffer = screen.scene_buffer;
  REQUIRE(scene_buffer != nullptr);
  const bool alias_unchanged_after_load =
      VS::Battle::sceneBuffer == legacy_scene_buffer;

  REQUIRE(map::ReleaseMapScreenInstance(screen));
  CHECK(screen.scene_buffer == nullptr);
  CHECK((alias_unchanged_after_load &&
         VS::Battle::sceneBuffer == legacy_scene_buffer));
  CHECK_FALSE(memory::LivePayloadCapacity(scene_buffer));
  CHECK(memory::GameHeap().Empty());
}

TEST_CASE("Draining the owned Map cancels its pending background request",
          "[map-terminal-integration][map-terminal-framework][F04149]") {
  LiveWorld world(true);
  const menu_session_tests::SavedMenuState saved_menu;
  const game_clear_live_tests::SavedGlobals<map::currentMapRow,
                                            map::sceneRowIdMap>
      saved;
  StartFrameworkMapScreen();
  const auto background_file = Locate("MENU/MAPBG.BIN");
  REQUIRE(HasPendingRead(background_file));
  CheckFrameworkMapScreenDrained();
  CHECK_FALSE(HasPendingRead(background_file));
  CheckNoPendingRead();
}

TEST_CASE("Framework Map Triangle exit drains its Context-owned screen",
          "[map-terminal-integration][map-terminal-framework][F04149]") {
  LiveWorld world(true);
  const menu_session_tests::SavedMenuState saved_menu;
  const game_clear_live_tests::SavedGlobals<map::currentMapRow,
                                            map::sceneRowIdMap>
      saved;
  StartFrameworkMapScreen();
  REQUIRE(AdvanceFrameworkMapToInput(world));
  REQUIRE(ExitFrameworkMapThroughTriangle(world));
  CHECK(VS::Menu::Framework::SessionState().control.current_menu ==
        kMenuReturnTransition);
  CHECK(VS::Menu::Framework::SessionState().submenu_states[kMapScreen] == 0);
  CHECK(VS::Menu::Framework::SessionState().main_menu.sub_menu_row_count == 0);
  CHECK(memory::GameHeap().Empty());
  CHECK(map::currentMapRow == 23);
  CHECK(std::ranges::all_of(map::sceneRowIdMap,
                            [](std::int32_t scene) { return scene == -7; }));
}

TEST_CASE("Only completed MENU5 drains map reads and restores its module state",
          "[map-terminal-integration][map-terminal-boundary-prehook]"
          "[F04149][F04151]") {
  LiveWorld world(true);
  const bool map_reload = GENERATE(false, true);
  const auto owner = InitialRead::Begin();
  map::chosenMap = 27;
  map::cameraDistance = 512;
  const auto names = std::to_array(map::mapNames);
  VS::State::stateFlags.map_paling[5] = 19;
  const auto camera = VS::Render::FrameScratchpad().camera;
  const VS::Content::DiscFile file =
      map_reload ? VS::Content::DiscFile{Locate("MENU/MENU5.PRG").lba,
                                         Locate("MENU/MENU5.PRG").size}
                 : LocateAs<VS::Content::DiscFile>("MENU/MENU4.PRG");
  menu_overlay_tests::Load overlay(kMapScreen, file);
  CHECK(overlay.Poll() == 0);
  CHECK(memory::LivePayloadCapacity(owner.buffer).has_value());
  CHECK(map::chosenMap == 27);
  CHECK(overlay.Complete() != 0);
  if (!map_reload) {
    CHECK(memory::LivePayloadCapacity(owner.buffer).has_value());
    CHECK(content::LiveDiscRequestGeneration(owner.request) ==
          owner.generation);
    CHECK(map::chosenMap == 27);
    return;
  }
  owner.CheckReleased();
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
  const auto owner = InitialRead::Begin();
  auto* foreign = memory::AllocateLiveFromLowEnd(64);
  REQUIRE(foreign != nullptr);
  CHECK(VS::Boot::RunLiveSessionLoop([] { return 7; }, [] { return 9; }) == 7);
  owner.CheckReleased();
  CHECK(memory::LivePayloadCapacity(foreign).has_value());
  memory::FreeLiveFromLowEnd(foreign);
}

TEST_CASE("Stopped-frame heap reset drains map ownership and permits reentry",
          "[map-terminal-integration][map-terminal-heap][F04149][F04151]") {
  const game_clear_live_tests::SavedModuleData saved_module;
  LiveWorld world(true);
  const auto owner = InitialRead::Begin();
  VS::Boot::ResetLiveSessionHeap();
  owner.CheckReleased();
  CHECK(memory::GameHeap().Empty());
  const auto next = InitialRead::Begin();
  CHECK(memory::LivePayloadCapacity(next.buffer).has_value());
  CHECK(content::LiveDiscRequestGeneration(next.request) != 0);
}

TEST_CASE(
    "Map cleanup refuses a live foreign alias without freeing either owner",
    "[map-terminal-integration][map-terminal-ownership][F04151]") {
  LiveWorld world(true);
  world.LoadScene(1);
  auto* owner = VS::Battle::sceneBuffer;
  auto* foreign = memory::AllocateLiveFromLowEnd(64);
  REQUIRE(foreign != nullptr);
  VS::Battle::sceneBuffer = foreign;
  VS::Menu::SetLiveTextBoxText(0, static_cast<char*>(foreign));
  CHECK_FALSE(map::DrainMapTerminalLive());
  CHECK(memory::LivePayloadCapacity(foreign).has_value());
  CHECK(memory::LivePayloadCapacity(owner).has_value());
  CHECK(VS::Menu::ReadLiveTextBox(0).text == static_cast<char*>(foreign));
  // Preserve a failed pre-hook observation while allowing safe fixture cleanup.
  VS::Battle::sceneBuffer = owner;
  REQUIRE(map::DrainMapTerminalLive());
  VS::Menu::SetLiveTextBoxText(0, nullptr);
  if (memory::LivePayloadCapacity(foreign)) {
    memory::FreeLiveFromLowEnd(foreign);
  }
}

TEST_CASE("Map initial-read cleanup clears its borrow even after alias loss",
          "[map-terminal-integration][map-terminal-ownership][F04151]") {
  LiveWorld world(true);
  const auto owner = InitialRead::Begin();
  VS::Menu::SetLiveTextBoxText(0, static_cast<char*>(owner.buffer));
  VS::Battle::sceneBuffer = nullptr;
  REQUIRE(map::DrainMapTerminalLive());
  owner.CheckReleased();
}

TEST_CASE("Map completed-scene release cancels writes into its storage",
          "[map-terminal-integration][map-terminal-ownership][F04151]") {
  LiveWorld world(true);
  world.LoadScene(1);
  auto* owner = VS::Battle::sceneBuffer;
  auto* request = content::AllocateLiveDiscRequest(&map::kSceneArmFiles[1]);
  REQUIRE(request != nullptr);
  const auto generation = content::LiveDiscRequestGeneration(request);
  content::EnqueueLiveDiscRequest(request, owner);
  REQUIRE(map::DrainMapTerminalLive());
  CHECK_FALSE(map::BoundLiveMapScene(owner));
  CHECK_FALSE(memory::LivePayloadCapacity(owner));
  CHECK(request->state == VS::Content::DiscRequestState::kError);
  CHECK(request->destination == nullptr);
  CHECK(content::LiveDiscRequestGeneration(request) == generation);
  const auto discarded = std::span{static_cast<std::byte*>(owner), 8192};
  std::ranges::fill(discarded, kCancelledReadPoison);
  for (std::size_t tick = 0; tick < kTickBudget; ++tick) {
    content::UpdateLiveDiscQueue();
  }
  CHECK(std::ranges::all_of(discarded, [](std::byte value) {
    return value == kCancelledReadPoison;
  }));
  content::ReleaseLiveDiscRequest(request);
}

TEST_CASE("Full production queue still completes both map size transitions",
          "[map-terminal-integration][map-terminal-queue][F04151]") {
  LiveWorld world(true);
  world.LoadScene(1);
  FullDiscQueue busy;
  for (int destination : {11, 1}) {
    REQUIRE(world.ChooseOtherScene());
    auto* request = map::sceneCdQueueSlot;
    REQUIRE(request != nullptr);
    CHECK(std::ranges::find(busy.requests, request) == busy.requests.end());
    CHECK(request->state == VS::Content::DiscRequestState::kLoaded);
    for (std::size_t tick = 0; tick < kTickBudget && map::menuState != 1;
         ++tick) {
      world.Tick();
    }
    CHECK(map::menuState == 1);
    CHECK(map::currentScene == destination);
    CHECK(content::LiveDiscRequestGeneration(request) == 0);
    CheckSceneExtent(VS::Battle::sceneBuffer, destination == 1 ? 8192 : 2048);
    busy.CheckPreserved();
  }
}

TEST_CASE("Actual heap replacement drains a visible map and its pending swap",
          "[map-terminal-integration][map-terminal-heap][F04149][F04151]") {
  const game_clear_live_tests::SavedModuleData saved_module;
  LiveWorld world(true);
  SetFieldView();
  BeginVisibleMapSwap(world);
  auto* scene = VS::Battle::sceneBuffer;
  auto* staging = map::armFileBuff;
  auto* request = map::sceneCdQueueSlot;
  const auto refusals = memory::RefusedLiveHeapRequestCount();
  VS::Boot::ResetLiveSessionHeap();
  CheckDrainedRead(scene, staging, request, 2048, refusals);
  CHECK(VS::Field::isFieldRenderingEnabled == 1);
  CHECK(VS::Battle::hudHidden == 0);
  const auto projection = VS::Render::GetLiveProjectionScreenOffset();
  CHECK(std::pair<int, int>{projection.x, projection.y} == std::pair{171, 93});
  CHECK(TransformOrigin() == std::array{77, 88, 99});
}

TEST_CASE(
    "Room runtime initialization drains map before replacing room records",
    "[map-terminal-integration][map-terminal-room][F04151]") {
  const game_clear_live_tests::SavedModuleData saved_module;
  LiveWorld world(true);
  const RestoreRoomRuntime saved_room;
  REQUIRE(VS::Field::pendingGimmickAnimationCount == 0);
  world.LoadScene(1);
  auto* scene = VS::Battle::sceneBuffer;
  VS::Menu::SetLiveTextBoxText(0, reinterpret_cast<char*>(map::roomNamesTable));
  VS::Field::LiveInitializeRoomRuntimeState();
  CheckNoSceneOwners();
  CHECK_FALSE(map::BoundLiveMapScene(scene));
  CHECK_FALSE(memory::LivePayloadCapacity(scene));
  CHECK(VS::Field::roomData.minimap_scene == nullptr);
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
  world.LoadScene(1);
  VS::State::stateFlags.map_paling[1] = 1;
  MapModuleEntry(0x801042B0, &map::LiveDrawFrame)();
  const auto caption = map::LiveMapPalingText();
  REQUIRE_FALSE(caption.empty());
  const std::vector<std::uint8_t> original(caption.begin(), caption.end());
  auto* borrow = VS::Menu::ReadLiveTextBox(0).text;
  CHECK(borrow == reinterpret_cast<const char*>(caption.data()));
  VS::Boot::ResetMenu5Statics();
  CHECK(VS::Menu::ReadLiveTextBox(0).text == borrow);
  CHECK(std::ranges::equal(caption, original));
  CHECK(VS::Boot::RunLiveSessionLoop([] { return 7; }, [] { return 9; }) == 7);
  CHECK(VS::Menu::ReadLiveTextBox(0).text == nullptr);
  const content::DataStore::ScopedOverride unavailable;
  CHECK(map::LiveMapPalingText().empty());
}

TEST_CASE("Normal map exit leaves the stored view for the next field draw",
          "[map-terminal-integration][map-terminal-field][F02690][F04149]") {
  LiveWorld world(true);
  SetFieldView();
  std::uint8_t phase = 3;
  REQUIRE(map::LiveUpdateScreen(&phase) == 0);
  REQUIRE(world.ReachInput(phase));
  ExitScreen(world, phase);
  CHECK(VS::Field::isFieldRenderingEnabled == 1);
  std::uint32_t empty_geometry = 0;
  VS::Field::roomData.header.geometry_length = sizeof(empty_geometry);
  world.ResetFrame();
  REQUIRE(VS::Render::ValidateLiveRoomGeometry(&empty_geometry,
                                               sizeof(empty_geometry)));
  VS::Field::LiveDrawRoomGeometry(&empty_geometry);
  CHECK(TransformOrigin() == std::array{77, 88, 99});
}
