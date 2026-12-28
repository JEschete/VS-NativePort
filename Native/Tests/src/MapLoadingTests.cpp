#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/DataStore.hpp"
#include "Content/NativeImage.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/AreaScene.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Map.hpp"
#include "Menu/MapLoading.hpp"
#include "Menu/MapLoadingLive.hpp"
#include "Menu/MapTerminalLive.hpp"
#include "Menu/MenuSessionRestore.hpp"
#include "Render/TextureInstance.hpp"
#include "State/Progress.hpp"

namespace {
namespace map = VS::Menu::map;
using map::AreaListCursor;

class FakeAreaMenu final : public map::AreaMenuHost {
 public:
  void ListAreas(std::span<const std::int32_t> listed) override {
    areas.assign(listed.begin(), listed.end());
  }
  void SetAreaCursor(AreaListCursor value) override {
    cursor = value;
    events.emplace_back("cursor");
  }
  std::uint8_t AreaCursorRow() override { return cursor.row; }
  std::uint8_t CursorMemorySetting() override { return setting; }
  void SetCursorMemorySetting(std::uint8_t value) override {
    setting = value;
    events.push_back("setting " + std::to_string(value));
  }
  void ShowAreaRows(std::int32_t row_info,
                    std::span<const std::int32_t> types) override {
    info = row_info;
    row_types.assign(types.begin(), types.end());
    shown_setting = setting;
    events.emplace_back("rows");
  }
  std::int32_t SelectedRow() override { return selected; }
  void ClearMenuExcept(std::int32_t row) override {
    events.push_back("clear " + std::to_string(row));
  }
  void FlyOutAndHoist(std::int32_t row, std::int32_t offset) override {
    events.push_back("flyout " + std::to_string(row) + " " +
                     std::to_string(offset));
  }

  std::vector<std::int32_t> areas;
  AreaListCursor cursor;
  std::uint8_t setting = 0;
  std::uint8_t shown_setting = 0;
  std::int32_t info = 0;
  std::vector<std::int32_t> row_types;
  std::int32_t selected = -1;
  std::vector<std::string> events;
};

TEST_CASE("The area cursor scrolls past eight rows", "[map-loading]") {
  CHECK(map::AreaListCursorOf(8, 7) == AreaListCursor{.row = 7});
  CHECK(map::AreaListCursorOf(20, 7) == AreaListCursor{.row = 7});
  // Within the last eight rows the list shows its last page.
  CHECK(map::AreaListCursorOf(20, 12) ==
        AreaListCursor{.row = 1, .first_row = 11});
  CHECK(map::AreaListCursorOf(20, 19) ==
        AreaListCursor{.row = 8, .first_row = 11});
  // Otherwise the row is centered on the fifth line.
  CHECK(map::AreaListCursorOf(20, 11) ==
        AreaListCursor{.row = 4, .first_row = 7});
  // Only bits 0-6 choose the row.
  CHECK(map::AreaListCursorOf(20, 0x80 | 11) ==
        AreaListCursor{.row = 4, .first_row = 7});
  CHECK(map::AreaListCursorOf(4, 0x80) == AreaListCursor{});
}

TEST_CASE("Configuring the area list marks the remembered row",
          "[map-loading]") {
  FakeAreaMenu host;
  host.setting = 0;
  std::int32_t current_row = -1;
  map::ConfigureAreaList(host, 4, 2, current_row);
  CHECK(current_row == 2);
  CHECK(host.row_types == std::vector<std::int32_t>{0, 0, 4, 0});
  CHECK(host.info == map::kAreaRowInfo);
  CHECK(host.cursor == AreaListCursor{.row = 2});
  CHECK(host.shown_setting == 1);
  CHECK(host.setting == 0);
  CHECK(host.events ==
        std::vector<std::string>{"cursor", "setting 1", "rows", "setting 0"});
  // The remembered row stays even when the cursor moves.
  map::ConfigureAreaList(host, 4, 3, current_row);
  CHECK(host.row_types == std::vector<std::int32_t>{0, 0, 4, 0});
}

TEST_CASE("The no-current-area flag and rows outside the list mark nothing",
          "[map-loading]") {
  FakeAreaMenu host;
  std::int32_t current_row = -1;
  map::ConfigureAreaList(host, 3, map::kNoCurrentAreaFlag, current_row);
  CHECK(current_row == map::kNoCurrentAreaFlag);
  CHECK(host.row_types == std::vector<std::int32_t>{0, 0, 0});
  CHECK(host.cursor == AreaListCursor{});
  current_row = 5;
  map::ConfigureAreaList(host, 3, 1, current_row);
  CHECK(host.row_types == std::vector<std::int32_t>{0, 0, 0});
  current_row = -4;
  map::ConfigureAreaList(host, 3, 1, current_row);
  CHECK(host.row_types == std::vector<std::int32_t>{0, 0, 0});
  CHECK(current_row == -4);
}

TEST_CASE("Polling the chooser clears on cancellation and flies out a choice",
          "[map-loading]") {
  FakeAreaMenu host;
  host.cursor = {.row = 3};
  host.selected = -1;
  CHECK(map::PollAreaSelection(host) == -1);
  CHECK(host.events.empty());
  host.selected = -2;
  CHECK(map::PollAreaSelection(host) == -2);
  CHECK(host.events == std::vector<std::string>{"clear 5"});
  host.events.clear();
  host.selected = 6;
  CHECK(map::PollAreaSelection(host) == 6);
  CHECK(host.events == std::vector<std::string>{"flyout 3 1"});
}

TEST_CASE("The area chooser lists visited scenes and marks the current one",
          "[map-loading]") {
  FakeAreaMenu host;
  map::AreaSelection selection{.step = 7, .selected = 9};
  std::array<std::int32_t, map::kSceneCount> rows{};
  std::int32_t current_row = -1;
  // Scene 0 is never listed.
  const map::AreaSelectionInput input{
      .visited_areas = 0x80000025U, .current_scene = 5, .current_scene_row = 5};
  CHECK(map::UpdateAreaSelection(host, selection, input, rows, current_row,
                                 1) == map::kAreaSelectionPending);
  CHECK(selection.step == 1);
  CHECK(selection.selected == 0);
  CHECK(host.areas == std::vector<std::int32_t>{2, 5, 31});
  CHECK(rows[0] == 2);
  CHECK(rows[1] == 5);
  CHECK(rows[2] == 31);
  CHECK(current_row == 1);
  CHECK(host.row_types == std::vector<std::int32_t>{0, 4, 0});
}

TEST_CASE("The area chooser marks nothing without a current scene row",
          "[map-loading]") {
  FakeAreaMenu host;
  map::AreaSelection selection;
  std::array<std::int32_t, map::kSceneCount> rows{};
  std::int32_t current_row = -1;
  const map::AreaSelectionInput input{
      .visited_areas = 0x6U, .current_scene = 2, .current_scene_row = 0};
  CHECK(map::UpdateAreaSelection(host, selection, input, rows, current_row,
                                 0) == map::kAreaSelectionPending);
  CHECK(current_row == map::kNoCurrentAreaFlag);
  CHECK(host.row_types == std::vector<std::int32_t>{0, 0});
  CHECK(host.cursor == AreaListCursor{});
}

TEST_CASE("The area chooser without visited areas stays on its first step",
          "[map-loading]") {
  FakeAreaMenu host;
  map::AreaSelection selection;
  std::array<std::int32_t, map::kSceneCount> rows{};
  rows.fill(-7);
  std::int32_t current_row = -1;
  const map::AreaSelectionInput input{.visited_areas = 1U};
  CHECK(map::UpdateAreaSelection(host, selection, input, rows, current_row,
                                 1) == map::kNoVisitedAreas);
  CHECK(selection.step == 0);
  CHECK(rows[0] == -7);
  CHECK(host.events.empty());
  CHECK(current_row == -1);
  // Too few scene rows for the visited scenes is refused.
  std::array<std::int32_t, 1> short_rows{};
  const map::AreaSelectionInput two{.visited_areas = 0x6U};
  CHECK(map::UpdateAreaSelection(host, selection, two, short_rows, current_row,
                                 1) == map::kNoVisitedAreas);
  CHECK(host.events.empty());
}

TEST_CASE("The area chooser returns a choice or a cancellation",
          "[map-loading]") {
  FakeAreaMenu host;
  map::AreaSelection selection{.step = 1};
  std::array<std::int32_t, map::kSceneCount> rows{};
  std::int32_t current_row = 0;
  const map::AreaSelectionInput input{.visited_areas = 0x6U};
  host.selected = -1;
  CHECK(map::UpdateAreaSelection(host, selection, input, rows, current_row,
                                 0) == map::kAreaSelectionPending);
  CHECK(selection.step == 1);
  host.selected = -3;
  CHECK(map::UpdateAreaSelection(host, selection, input, rows, current_row,
                                 0) == -3);
  CHECK(selection.selected == -3);
  CHECK(host.events == std::vector<std::string>{"clear 5"});
  host.selected = 1;
  CHECK(map::UpdateAreaSelection(host, selection, input, rows, current_row,
                                 0) == 1);
  selection.step = 2;
  CHECK(map::UpdateAreaSelection(host, selection, input, rows, current_row,
                                 0) == map::kAreaSelectionPending);
}

TEST_CASE("The area name row slides in with the given colour",
          "[map-loading]") {
  const map::AreaNameRow row = map::AreaNameRowOf(0x103);
  CHECK(
      row.placement ==
      map::MenuRowPlacement{
          .row = 10, .x = 320, .y = 34, .width = 0x8C, .background_width = 8});
  CHECK(row.state == VS::Menu::Framework::RowState::kSlideX);
  CHECK(row.target_x == 0xB4);
  CHECK(row.selected == 1);
  CHECK(row.font_color == 3);
}

class FakeMenuReady final : public map::MenuReadyHost {
 public:
  std::int32_t MenuRowsIdle() override {
    ++polls;
    return 1;
  }
  int polls = 0;
};

TEST_CASE("The menu-ready wrapper polls once", "[map-loading]") {
  FakeMenuReady host;
  map::PollMenuReady(host);
  CHECK(host.polls == 1);
}

class FakeBackground final : public map::BackgroundLoadHost {
 public:
  std::expected<VS::Content::NativeImage, std::string> LoadImage() override {
    if (missing) return std::unexpected("missing image");
    VS::Content::NativeImage image;
    image.width = 320;
    image.height = 240;
    image.indices.resize(static_cast<std::size_t>(image.width) * image.height,
                         5);
    image.palettes.emplace_back(256, 0x8123);
    if (truncated) image.indices.pop_back();
    return image;
  }
  void RefuseImage(std::string_view reason) override {
    refusals.emplace_back(reason);
  }
  bool BindBackground(const VS::Content::NativeImage& image) override {
    if (refused) {
      RefuseImage("texture refused");
      return false;
    }
    CHECK(image.indices.back() == 5);
    CHECK(image.palettes.front().at(5) == 0x8123);
    events.emplace_back("bind");
    return true;
  }
  void SetBackgroundPriority(std::int32_t order_offset,
                             std::int32_t brightness) override {
    events.push_back("priority " + std::to_string(order_offset) + " " +
                     std::to_string(brightness));
  }
  bool missing = false;
  bool truncated = false;
  bool refused = false;
  std::vector<std::string> refusals;
  std::vector<std::string> events;
};

TEST_CASE("The background read starts and waits", "[map-loading]") {
  FakeBackground host;
  map::MapBackgroundLoad load;
  REQUIRE(map::LoadBackground(host, load, true) == 0);
  CHECK_FALSE(load.image);
  REQUIRE(map::LoadBackground(host, load, false) == 0);
  CHECK(load.image.has_value());
  REQUIRE(map::LoadBackground(host, load, true) == 0);
  CHECK_FALSE(load.image);
  CHECK(host.events.empty());
}

TEST_CASE("The loaded background is shown then freed",
          "[map-loading][menu-images]") {
  FakeBackground host;
  map::MapBackgroundLoad load;
  REQUIRE(map::LoadBackground(host, load, true) == 0);
  REQUIRE(map::LoadBackground(host, load, false) == 0);
  REQUIRE(map::LoadBackground(host, load, false) == 0);
  CHECK(load.image.has_value());
  CHECK(map::LoadBackground(host, load, false) == 1);
  CHECK_FALSE(load.image);
  CHECK(map::LoadBackground(host, load, false) == 1);
  CHECK(host.events == std::vector<std::string>{"bind", "priority -4 128"});
}

TEST_CASE("A background step outside both does nothing", "[map-loading]") {
  FakeBackground host;
  map::MapBackgroundLoad load;
  CHECK(map::LoadBackground(host, load, false) == -1);
  CHECK(host.refusals.size() == 1);
  CHECK(host.events.empty());
  CHECK_FALSE(load.image);
}

TEST_CASE("Missing or truncated map art refuses before changing the display",
          "[map-loading][menu-images]") {
  FakeBackground host;
  map::MapBackgroundLoad load;
  REQUIRE(map::LoadBackground(host, load, true) == 0);
  SECTION("missing") { host.missing = true; }
  SECTION("short plane") {
    host.truncated = true;
    REQUIRE(map::LoadBackground(host, load, false) == 0);
  }
  SECTION("binding refused") {
    host.refused = true;
    REQUIRE(map::LoadBackground(host, load, false) == 0);
  }
  CHECK(map::LoadBackground(host, load, false) == -1);
  CHECK(host.refusals.size() == 1);
  CHECK(host.events.empty());
  CHECK_FALSE(load.image);
  CHECK(map::LoadBackground(host, load, true) == 0);
}

class FakeSceneMap final : public map::SceneMapHost {
 public:
  bool HasScene() override { return open; }
  std::uint16_t CameraYaw() override { return yaw; }
  std::int32_t CurrentSceneId() override { return scene; }
  bool BeginSceneLoad(std::int32_t load_scene) override {
    events.push_back("open " + std::to_string(load_scene));
    open = available;
    return available;
  }
  void RestoreRoomVisits() override { events.emplace_back("visits"); }
  void ScaleRooms(std::int32_t factor) override {
    events.push_back("scale " + std::to_string(factor));
  }
  std::int32_t InitialRoom() override { return 6; }
  void CenterOnRoom(std::int32_t room) override {
    events.push_back("center " + std::to_string(room));
  }
  void SetFogNear(std::int32_t near_distance) override {
    events.push_back("fog " + std::to_string(near_distance));
  }
  void SetFarColor(std::int32_t red, std::int32_t green,
                   std::int32_t blue) override {
    events.push_back("far " + std::to_string(red) + std::to_string(green) +
                     std::to_string(blue));
  }
  void ShowAreaName(std::int32_t name_scene, std::int32_t color) override {
    events.push_back("name " + std::to_string(name_scene) + " " +
                     std::to_string(color));
  }

  bool open = false;
  bool available = true;
  std::uint16_t yaw = 0;
  std::int32_t scene = 0;
  std::vector<std::string> events;
};

TEST_CASE("Opening the scene map resets the view and opens the area",
          "[map-loading]") {
  FakeSceneMap host;
  host.yaw = 0x900;
  host.scene = 3;
  std::array<std::uint8_t, map::kSceneCount> paling{};
  paling[3] = 7;
  map::SceneMapProgress progress{.map_paling = paling, .room_flags = 0x800001U};
  map::SceneMapView view;
  view.camera_position = {.x = 5, .y = 6, .z = 7, .pad = 8};
  view.current_room = 9;
  view.menu_state = 4;
  CHECK(map::LoadSceneMap(host, view, progress) == map::SceneMapLoad::kLoading);
  CHECK(paling[0] == 1);
  CHECK(progress.room_flags == 0xC00001U);
  // 0x800 - 0x900 wraps to the halfword 0xFF00.
  map::SceneMapView expected;
  expected.camera_angles = {.x = 568, .y = -256, .z = -256, .pad = 0};
  expected.current_scene = 3;
  expected.current_scene_row = 3;
  expected.background_brightness = 128;
  expected.geometry_offset_x = -384;
  expected.quit_state = 1;
  expected.camera_distance = 0x300;
  expected.menu_commands_state = 5;
  expected.is_paling = 7;
  CHECK(view == expected);
  CHECK(host.events == std::vector<std::string>{"open 3"});
}

TEST_CASE("Scenes past the area maps fall back and below zero are refused",
          "[map-loading]") {
  FakeSceneMap host;
  host.scene = map::kSceneCount;
  std::array<std::uint8_t, map::kSceneCount> paling{};
  map::SceneMapProgress progress{.map_paling = paling, .room_flags = 1U};
  map::SceneMapView view;
  CHECK(map::LoadSceneMap(host, view, progress) == map::SceneMapLoad::kLoading);
  CHECK(view.current_scene == 0);
  CHECK(progress.room_flags == 1U);
  CHECK(host.events == std::vector<std::string>{"open 0"});
  FakeSceneMap negative;
  negative.scene = -1;
  CHECK(map::LoadSceneMap(negative, view, progress) ==
        map::SceneMapLoad::kRefused);
  CHECK(negative.events.empty());
  map::SceneMapProgress none;
  CHECK(map::LoadSceneMap(negative, view, none) == map::SceneMapLoad::kRefused);
}

TEST_CASE("An area the catalog lacks is refused and stays closed",
          "[map-loading]") {
  FakeSceneMap host;
  host.scene = 5;
  host.available = false;
  std::array<std::uint8_t, map::kSceneCount> paling{};
  map::SceneMapProgress progress{.map_paling = paling};
  map::SceneMapView view;
  CHECK(map::LoadSceneMap(host, view, progress) == map::SceneMapLoad::kRefused);
  CHECK_FALSE(host.open);
  CHECK(host.events == std::vector<std::string>{"open 5"});
}

TEST_CASE("The open area prepares its rooms on the next call",
          "[map-loading]") {
  FakeSceneMap host;
  host.open = true;
  std::array<std::uint8_t, map::kSceneCount> paling{};
  map::SceneMapProgress progress{.map_paling = paling};
  map::SceneMapView view;
  view.current_room = 1;
  view.current_scene = 12;
  CHECK(map::LoadSceneMap(host, view, progress) == map::SceneMapLoad::kLoaded);
  CHECK(paling[0] == 1);
  CHECK(view.current_room == 6);
  CHECK(host.events == std::vector<std::string>{"visits", "scale 4", "center 6",
                                                "fog 768", "far 000",
                                                "name 12 1"});
}
struct LiveLoadingState {
  LiveLoadingState()
      : scene(map::AreaMap().current_scene),
        scene_row(map::AreaMap().current_scene_row),
        room(map::AreaMap().current_room_index),
        map_row(map::AreaMap().current_map_row),
        areas(VS::State::roomVisitProgress.area_flags[0]),
        rows(map::AreaMap().scene_row_id_map) {}
  LiveLoadingState(const LiveLoadingState&) = delete;
  LiveLoadingState& operator=(const LiveLoadingState&) = delete;
  LiveLoadingState(LiveLoadingState&&) = delete;
  LiveLoadingState& operator=(LiveLoadingState&&) = delete;
  ~LiveLoadingState() {
    map::AreaMap().current_scene = scene;
    map::AreaMap().current_scene_row = scene_row;
    map::AreaMap().current_room_index = room;
    map::AreaMap().current_map_row = map_row;
    VS::State::roomVisitProgress.area_flags[0] = areas;
    map::AreaMap().scene_row_id_map = rows;
  }

  int scene;
  int scene_row;
  int room;
  int map_row;
  int areas;
  std::array<std::int32_t, map::kSceneCount> rows;
};
TEST_CASE("The live chooser without visited areas lists nothing",
          "[map-loading-live]") {
  const LiveLoadingState saved;
  VS::State::roomVisitProgress.area_flags[0] = 1;
  map::AreaMap().scene_row_id_map[0] = 17;
  map::AreaMap().current_map_row = -1;
  CHECK(map::LiveUpdateAreaSelection(1) == map::kNoVisitedAreas);
  CHECK(map::AreaMap().scene_row_id_map[0] == 17);
  CHECK(map::AreaMap().current_map_row == -1);
}

TEST_CASE("The live area list refuses missing text and names",
          "[map-loading-live]") {
  const LiveLoadingState saved;
  map::AreaMap().current_map_row = -1;
  map::LiveConfigureAreaList({}, 1);
  map::LiveConfigureAreaList(std::array<std::int32_t, 1>{-1}, 1);
  CHECK(map::AreaMap().current_map_row == -1);
  map::LiveShowAreaName(-1, 1);
  map::LiveConfigureAreaList(std::array<std::int32_t, 1>{map::kSceneCount}, 0);
  CHECK(map::AreaMap().current_map_row == -1);
}

TEST_CASE("The live area refuses a scene outside the area maps",
          "[map-loading-live]") {
  CHECK_FALSE(map::OpenLiveAreaScene(-1).has_value());
  CHECK_FALSE(map::OpenLiveAreaScene(map::kSceneCount).has_value());
}

void CheckBoundMapArt(const map::MapBackgroundLoad& load) {
  const auto& bound = VS::Menu::Framework::SessionWorkspace().backdrop;
  if (!bound || !load.image) FAIL("missing area image");
  CHECK(bound->Image().indices == load.image->indices);
  CHECK(bound->Image().palettes == load.image->palettes);
}

void CheckMapArtReleased(map::MapScreenInstance& screen) {
  CHECK(map::LiveLoadBackgroundContext(nullptr, screen, 0) == 1);
  CHECK_FALSE(screen.background_load.image);
}

TEST_CASE("The live background waits for its read and frees its image once",
          "[map-loading-live][menu-images]") {
  const menu_session_tests::SavedWorkspace saved;
  const auto opened = VS::Content::DataStore::OpenShared(R"(Native\data)");
  if (!opened) FAIL(opened.error());
  map::MapScreenInstance screen;
  REQUIRE(map::LiveLoadBackgroundContext(nullptr, screen, 1) == 0);
  REQUIRE(map::LiveLoadBackgroundContext(nullptr, screen, 0) == 0);
  REQUIRE(screen.background_load.image);
  REQUIRE(map::LiveLoadBackgroundContext(nullptr, screen, 0) == 0);
  const auto bound = VS::Menu::Framework::SessionWorkspace().backdrop;
  CheckBoundMapArt(screen.background_load);
  CheckMapArtReleased(screen);
  CHECK(VS::Menu::Framework::SessionWorkspace().backdrop == bound);
  CheckMapArtReleased(screen);
}
}  // namespace
