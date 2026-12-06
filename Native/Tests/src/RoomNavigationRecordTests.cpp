#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"
#include "Content/MpdFields.hpp"
#include "Content/MpdFile.hpp"
#include "Content/RoomGeometry.hpp"
#include "Content/RoomGeometryLayout.hpp"
#include "Content/RoomNavigation.hpp"
#include "Content/RoomReferences.hpp"
#include "Field/RoomRendering.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/MpdRooms.hpp"

// The navigation records on a synthetic room (#198): encode and decode,
// provenance, the authored form, refusals and content past the MPD's limits.
namespace {

namespace content = VS::Content;
using Bytes = std::vector<std::byte>;
using Catch::Matchers::ContainsSubstring;
using content::MpdRoomSection;
using content::RoomNavigation;
using content::RoomTile;
using content::RoomTileCell;
using VS::test_support::Engaged;
using VS::test_support::ErrorOf;
using VS::test_support::JsonFixture;
using VS::test_support::Reparsed;
using VS::test_support::Required;

constexpr std::size_t kSampleGroups = 3;
constexpr std::uint32_t kSampleColumns = 3;
constexpr std::uint32_t kSampleRows = 2;
constexpr std::int32_t kFixedOne = 4096;
constexpr std::int64_t kIronKey = 459;
constexpr std::size_t kSamplesPerTile = 16;
constexpr std::size_t kLockRecordBytes = 0x14;

// A room file whose geometry holds kSampleGroups one-quad groups.
content::MpdFile SampleFile() {
  content::RoomGeometryLayout layout;
  layout.groups.assign(kSampleGroups, {.triangles = 0, .quads = 1});
  Bytes geometry(content::RoomGeometryBytes(layout));
  content::mpd::PutU32(geometry, 0, kSampleGroups);
  for (std::uint32_t group = 0; group < kSampleGroups; ++group) {
    const std::size_t block =
        Required(content::RoomGeometryBlockOffset(layout, group));
    content::mpd::PutU32(geometry,
                         content::RoomGeometryGroupOffset(group) +
                             content::kRoomGeometryBlockOffsetAt,
                         static_cast<std::uint32_t>(block));
    content::mpd::PutU32(geometry, block + 4, 1);
  }
  content::MpdFile file;
  file.room.emplace();
  (*file.room)[static_cast<std::size_t>(MpdRoomSection::kGeometry)] =
      std::move(geometry);
  return file;
}

content::RoomCollision SampleCollision() {
  content::RoomCollision collision{.columns = kSampleColumns,
                                   .rows = kSampleRows,
                                   .height_origin = -16,
                                   .floor = {},
                                   .ceiling = {}};
  const std::size_t samples = kSamplesPerTile * kSampleColumns * kSampleRows;
  for (std::size_t at = 0; at < samples; ++at) {
    collision.floor.push_back(static_cast<std::uint8_t>(8 + (at % 7)));
    collision.ceiling.push_back(at % 5 == 0 ? 0x9F : 0x20);
  }
  collision.floor[5] = 0x83;  // no surface
  return collision;
}

std::vector<RoomTileCell> SampleTiles() {
  std::vector<RoomTileCell> tiles(std::size_t{kSampleColumns} * kSampleRows);
  tiles[0] = {.surface_kind = 6, .ai_area = 1, .ai_no_flight = true};
  tiles[1] = {.passability = content::RoomPassability::kClosed,
              .event_trigger = true,
              .door = true,
              .ai_no_walk = true,
              .ai_flight_detour_stop = true,
              .ai_walk_detour_stop = true};
  tiles[2] = {.slope = true, .room_trigger = true, .ai_area = 2};
  tiles[3] = {.room_trigger = true, .occludes_view = true, .no_gimmick = true};
  tiles[4] = {.blocks_sphere = true,
              .passability = content::RoomPassability::kClosedBelowSum,
              .room_trigger = true,
              .pit = true,
              .sphere_floor = true};
  tiles[5] = {.occludes_view = true, .ai_target_exposed = true};
  return tiles;
}

content::RoomAiNavigation SampleAi() {
  content::RoomAiNavigation ai;
  ai.allows_non_spell_actions = true;
  ai.default_action_delay = 100;
  ai.engagement_limit = 2;
  ai.bounds = {.min = {.x = 0, .z = 0}, .max = {.x = 2, .z = 1}};
  content::RoomAiRoute walk;
  walk.from_area = 0;
  walk.to_area = 1;
  walk.first.tile = {.x = 2, .z = 1};
  walk.first.step_kind = 1;
  walk.second = content::RoomAiRouteEnd{};
  walk.second->tile = {.x = 1, .z = 0};
  walk.second->step_kind = 2;
  walk.second->step_length = 3;
  content::RoomAiRoute gate;
  gate.from_area = 1;
  gate.to_area = 0;
  gate.first.tile = {.x = 1, .z = 1};
  gate.first.platform_gate = 2;
  ai.routes = {walk, gate};
  ai.patrol_routes = {
      {RoomTile{.x = 0, .z = 1}, std::nullopt, RoomTile{.x = 2, .z = 0}}};
  ai.room_waypoints = {RoomTile{.x = 1, .z = 1}};
  ai.platform_links = {{.platform = 0,
                        .link = 0,
                        .ground = {.x = 0, .z = 1},
                        .deck = {.x = 1, .z = 1}}};
  ai.blocked_directions = {0x00, 0x81, 0xFF, 0x10, 0x0F, 0x40};
  return ai;
}

std::vector<content::RoomFloorTrigger> SampleFloorTriggers() {
  using content::RoomFloorTriggerKind;
  using content::RoomTrapAiMark;
  return {{.tile = {.x = 2, .z = 0},
           .layer = 0,
           .kind = RoomFloorTriggerKind::kTrap,
           .trap_kind = 3,
           .ai_mark = RoomTrapAiMark::kFlag200,
           .disabled = true,
           .save_point_id = 0},
          {.tile = {.x = 1, .z = 1},
           .layer = 0,
           .kind = RoomFloorTriggerKind::kTrap,
           .trap_kind = 12,
           .ai_mark = RoomTrapAiMark::kNone,
           .disabled = false,
           .save_point_id = 0},
          {.tile = {.x = 0, .z = 1},
           .layer = 0,
           .kind = RoomFloorTriggerKind::kSavePoint,
           .trap_kind = 0,
           .ai_mark = RoomTrapAiMark::kNone,
           .disabled = false,
           .save_point_id = 7}};
}

std::vector<content::RoomLockTrigger> SampleLocks() {
  return {{.tile = {.x = 0, .z = 0},
           .layer = 0,
           .companion = content::RoomDoorCompanion::kPlusX,
           .lock = content::RoomLockKind::kItem,
           .item = kIronKey,
           .open_effect = 1,
           .linked_lock = 1,
           .enabled = true},
          {.tile = {.x = 1, .z = 0},
           .layer = 0,
           .companion = content::RoomDoorCompanion::kNone,
           .lock = content::RoomLockKind::kNone,
           .item = 0,
           .open_effect = 0,
           .linked_lock = 0,
           .enabled = false}};
}

content::RoomMovingPlatform SamplePlatform() {
  content::RoomMovingPlatform platform;
  platform.group = 1;
  platform.needs_rider = true;
  platform.freeze_tint = true;
  platform.dock_waypoint = 1;
  platform.waypoints = {{.x = 100 * kFixedOne,
                         .y = -10 * kFixedOne,
                         .z = 200 * kFixedOne,
                         .wait_ticks = 60},
                        {.x = (300 * kFixedOne) + 2048,
                         .y = -10 * kFixedOne,
                         .z = 200 * kFixedOne,
                         .wait_ticks = 30}};
  platform.travel_ticks = {64, 40};
  platform.deck_cell = {.surface_kind = 2};
  return platform;
}

RoomNavigation SampleNavigation() {
  RoomNavigation navigation;
  navigation.collision = SampleCollision();
  navigation.tiles = SampleTiles();
  navigation.camera_bounds = content::RoomCameraBounds{.min = {.x = 0, .z = 0},
                                                       .max = {.x = 2, .z = 1}};
  navigation.ai = SampleAi();
  navigation.floor_triggers = SampleFloorTriggers();
  navigation.lock_triggers = SampleLocks();
  navigation.view_occlusion = {{.tile = {.x = 1, .z = 1},
                                .layer = 0,
                                .facing = 5,
                                .far_camera = true,
                                .hide_groups = {0, 2}},
                               {.tile = {.x = 2, .z = 1},
                                .layer = 1,
                                .facing = 0,
                                .far_camera = false,
                                .hide_groups = {1, 0, 2, 1, 0}}};
  navigation.platforms = {SamplePlatform()};
  return navigation;
}

content::RoomReferences SampleReferences() {
  content::RoomReferences references;
  REQUIRE(
      Required(references.Add("item", kIronKey, "key.iron-key").transform([] {
        return true;
      })));
  // The sample traps' actions (kinds 3 and 12) and the two actions either
  // side of the trap actions 6 to 21.
  using Action = std::pair<std::int64_t, std::string_view>;
  constexpr std::array<Action, 4> kActions{{{5, "action.bite-3"},
                                            {9, "action.gust"},
                                            {18, "action.heal-panel"},
                                            {22, "action.heavy-shot"}}};
  for (const auto& [number, id] : kActions) {
    REQUIRE(Required(
        references.Add(content::kRoomActionDomain, number, std::string(id))
            .transform([] { return true; })));
  }
  return references;
}

content::MpdFile Encoded(const RoomNavigation& navigation) {
  content::MpdFile file = SampleFile();
  const auto encoded = content::EncodeRoomNavigation(navigation, nullptr, file);
  INFO(ErrorOf(encoded));
  REQUIRE(encoded.has_value());
  return file;
}

Bytes& Section(content::MpdFile& file, MpdRoomSection section) {
  return VS::test_support::RoomSection(file, section);
}

std::string DecodeError(const content::MpdFile& file) {
  return ErrorOf(content::DecodeRoomNavigation(file));
}

std::string ValidateError(const RoomNavigation& navigation) {
  return ErrorOf(content::ValidateRoomNavigation(navigation, kSampleGroups));
}

std::string EncodeError(const RoomNavigation& navigation) {
  content::MpdFile file = SampleFile();
  return ErrorOf(content::EncodeRoomNavigation(navigation, nullptr, file));
}

TEST_CASE("Navigation records encode and decode back",
          "[content-tables][mpd][room-nav]") {
  const RoomNavigation sample = SampleNavigation();
  REQUIRE(ErrorOf(content::ValidateRoomNavigation(sample, kSampleGroups)) ==
          "");
  const auto decoded = content::DecodeRoomNavigation(Encoded(sample));
  INFO(ErrorOf(decoded));
  REQUIRE(decoded.has_value());
  CHECK(decoded->records == sample);
  CHECK(decoded->import == content::RoomNavigationImport{});
}

// The sample's two lock records.
void CheckLockLayout(const Bytes& locks) {
  REQUIRE(locks.size() == 2 * kLockRecordBytes);
  CHECK(content::mpd::S16(locks, 6) == 5);  // kind 4 + companion +x
  CHECK(content::mpd::U8(locks, 8) == 1);   // item lock
  CHECK(content::mpd::S8(locks, 10) == -25);
  CHECK(content::mpd::S16(locks, 12) == kIronKey);
  CHECK(content::mpd::S16(locks, 16) == 1);
  CHECK(content::mpd::S8(locks, kLockRecordBytes + 10) == 0);  // disabled
}

TEST_CASE("Navigation sections hold the documented layout",
          "[content-tables][mpd][room-nav]") {
  content::MpdFile file = Encoded(SampleNavigation());
  CheckLockLayout(Section(file, MpdRoomSection::kLockTriggers));
  const Bytes& views = Section(file, MpdRoomSection::kViewTriggers);
  CHECK(views.size() == 4 + 4 + 4 + 8);
  const Bytes& platforms = Section(file, MpdRoomSection::kMovingPlatforms);
  REQUIRE(platforms.size() == 0xB8);
  CHECK(content::mpd::U32(platforms, 0xA8) == 100U * kFixedOne);
  const Bytes& ai = Section(file, MpdRoomSection::kAiNavigation);
  CHECK(ai.size() == 0x498 + 8);
  CHECK(Section(file, MpdRoomSection::kSection7) == Bytes(256));
  CHECK(Section(file, MpdRoomSection::kZoneBounds).size() == 8);
}

// The sample encoded, with what the authored form does not keep poked in.
content::MpdFile NonCanonicalFile() {
  content::MpdFile file = Encoded(SampleNavigation());
  Section(file, MpdRoomSection::kTileCells)[13] |= std::byte{0x80};
  Section(file, MpdRoomSection::kLockTriggers)[10] = std::byte{1};
  content::mpd::PutU16(Section(file, MpdRoomSection::kFloorTriggers), 0xC + 8,
                       7);
  Bytes& ai = Section(file, MpdRoomSection::kAiNavigation);
  ai[0x474] = std::byte{0xFF};
  ai[0x455] |= std::byte{0xFC};
  ai.insert(ai.end(), 4, std::byte{1});
  Section(file, MpdRoomSection::kSection7)[0] = std::byte{1};
  Bytes& platform = Section(file, MpdRoomSection::kMovingPlatforms);
  platform[1] = (platform[1] & std::byte{0xCF}) | std::byte{0x10};
  platform[0x38] = std::byte{0xAB};
  return file;
}

TEST_CASE("Navigation provenance rebuilds non-canonical sections exactly",
          "[content-tables][mpd][room-nav]") {
  const content::MpdFile original = NonCanonicalFile();
  const auto decoded = content::DecodeRoomNavigation(original);
  INFO(ErrorOf(decoded));
  REQUIRE(decoded.has_value());
  CHECK(decoded->records == SampleNavigation());
  CHECK(decoded->import.cell_bits ==
        std::vector<content::RoomNavigationCellBits>{
            {.cell = 3, .bits = 0x8000}});
  CHECK(decoded->import.lock_activations ==
        std::vector<content::RoomNavigationRecordValue>{
            {.record = 0, .value = 1}});
  CHECK(decoded->import.floor_switches ==
        std::vector<content::RoomNavigationRecordValue>{
            {.record = 1, .value = 7}});
  CHECK(decoded->import.gate_end_reserved.size() == 16);
  content::MpdFile rebuilt = SampleFile();
  REQUIRE(Required(
      content::EncodeRoomNavigation(decoded->records, &decoded->import, rebuilt)
          .transform([] { return true; })));
  CHECK(rebuilt.room == original.room);
}

TEST_CASE("Navigation keeps a non-canonical collision map as provenance",
          "[content-tables][mpd][room-nav]") {
  content::MpdFile original = Encoded(SampleNavigation());
  content::mpd::PutU16(Section(original, MpdRoomSection::kCollisionMap), 6, 99);
  const auto decoded = Required(content::DecodeRoomNavigation(original));
  CHECK(decoded.records == SampleNavigation());
  REQUIRE(decoded.import.collision.has_value());
  content::MpdFile rebuilt = SampleFile();
  REQUIRE(Required(
      content::EncodeRoomNavigation(decoded.records, &decoded.import, rebuilt)
          .transform([] { return true; })));
  CHECK(rebuilt.room == original.room);
}

TEST_CASE("Placeholder rooms have no navigation",
          "[content-tables][mpd][room-nav]") {
  content::MpdFile placeholder;
  const auto decoded = Required(content::DecodeRoomNavigation(placeholder));
  CHECK(decoded.records == RoomNavigation{});
  REQUIRE(Required(
      content::EncodeRoomNavigation(RoomNavigation{}, nullptr, placeholder)
          .transform([] { return true; })));
  CHECK_FALSE(placeholder.room.has_value());
  RoomNavigation bounds_only;
  bounds_only.camera_bounds = content::RoomCameraBounds{};
  REQUIRE(
      Required(content::EncodeRoomNavigation(bounds_only, nullptr, placeholder)
                   .transform([] { return true; })));
  REQUIRE(placeholder.room.has_value());
  CHECK(Section(placeholder, MpdRoomSection::kZoneBounds) == Bytes(8));
  CHECK(Section(placeholder, MpdRoomSection::kSection7).empty());
}

// The room fixture `name` in Native/Tests/data/rooms.
content::JsonDocument Fixture(std::string_view name) {
  return JsonFixture(std::format("rooms/{}", name));
}

std::expected<RoomNavigation, std::string> Read(
    const content::JsonDocument& json, const RoomNavigation& navigation) {
  const auto files = Required(content::RoomNavigationFiles(navigation));
  return content::RoomNavigationOf(json, SampleReferences(),
                                   content::FileListReader(files),
                                   kSampleGroups, "navigation");
}

TEST_CASE("The navigation form writes and reads the sample",
          "[content-tables][mpd][room-nav]") {
  const RoomNavigation sample = SampleNavigation();
  const content::JsonDocument json =
      Required(content::RoomNavigationJson(sample, SampleReferences()));
  INFO(content::FormatJsonText(json));
  CHECK(json == Fixture("room-navigation.json"));
  const auto files = Required(content::RoomNavigationFiles(sample));
  REQUIRE(files.size() == 2);
  CHECK(files[0].name == content::kRoomCollisionFloorFile);
  CHECK(files[1].name == content::kRoomCollisionCeilingFile);
  const auto read = Read(Reparsed(json), sample);
  INFO(ErrorOf(read));
  REQUIRE(read.has_value());
  CHECK(*read == sample);
}

// The facing a record matches is CameraViewDirection of the camera's yaw, so
// a record written for the facing at an eighth's yaw names that yaw.
TEST_CASE("A view occlusion camera yaw is the yaw the game matches it at",
          "[content-tables][mpd][room-nav]") {
  constexpr int kEighthOfTurn = 512;
  for (std::uint32_t eighth = 0; eighth < content::kRoomCameraEighths;
       ++eighth) {
    CAPTURE(eighth);
    RoomNavigation navigation = SampleNavigation();
    navigation.view_occlusion[0].facing =
        static_cast<std::uint32_t>(VS::Field::CameraViewDirection(
            static_cast<int>(eighth) * kEighthOfTurn));
    const content::JsonDocument json = Reparsed(
        Required(content::RoomNavigationJson(navigation, SampleReferences())));
    CHECK(json["view_occlusion"][0]["camera_yaw"] ==
          content::RoomCameraYaw(eighth));
    CHECK(Required(Read(json, navigation)) == navigation);
  }
}

TEST_CASE("The navigation import form writes and reads provenance",
          "[content-tables][mpd][room-nav]") {
  const auto decoded =
      Required(content::DecodeRoomNavigation(NonCanonicalFile()));
  const content::JsonDocument json =
      content::RoomNavigationImportJson(decoded.import);
  INFO(content::FormatJsonText(json));
  CHECK(json == Fixture("room-navigation-import.json"));
  const auto read =
      content::RoomNavigationImportOf(Reparsed(json), "import.navigation");
  INFO(ErrorOf(read));
  REQUIRE(read.has_value());
  CHECK(*read == decoded.import);
  const auto empty = content::RoomNavigationImportOf(
      content::RoomNavigationImportJson({}), "import.navigation");
  CHECK(Required(empty) == content::RoomNavigationImport{});
}

TEST_CASE("Navigation content past the MPD's limits stays authorable",
          "[content-tables][mpd][room-nav]") {
  RoomNavigation navigation = SampleNavigation();
  Engaged(navigation.ai).engagement_limit = 8;
  REQUIRE(ValidateError(navigation).empty());
  const content::JsonDocument json =
      Required(content::RoomNavigationJson(navigation, SampleReferences()));
  CHECK(Required(Read(Reparsed(json), navigation)) == navigation);
  CHECK(EncodeError(navigation) ==
        "ai: engagement limit 8 does not fit the MPD's 3 bits");
  navigation = SampleNavigation();
  navigation.view_occlusion[0].hide_groups = {200};
  constexpr std::size_t kManyGroups = 201;
  CHECK(ErrorOf(content::ValidateRoomNavigation(navigation, kManyGroups))
            .empty());
  CHECK(EncodeError(navigation) ==
        "view_occlusion record 0: group 200 is outside 0 to 127");
}

TEST_CASE("Navigation validation refuses what the runtime does not hold",
          "[content-tables][mpd][room-nav]") {
  RoomNavigation navigation = SampleNavigation();
  constexpr std::uint32_t kWide = 40;
  content::RoomCollision& collision = Engaged(navigation.collision);
  collision.columns = kWide;
  collision.rows = kWide;
  const std::size_t tiles = std::size_t{kWide} * kWide;
  collision.floor.assign(tiles * kSamplesPerTile, 0x10);
  collision.ceiling.assign(tiles * kSamplesPerTile, 0x9F);
  navigation.tiles.assign(tiles,
                          RoomTileCell{.room_trigger = true, .ai_area = 3});
  Engaged(navigation.ai).blocked_directions.assign(tiles, 0x01);
  const std::string grid =
      "collision: the grid is 40x40; the runtime holds 1 to 32 tiles a side";
  CHECK(ValidateError(navigation) == grid);
  CHECK(EncodeError(navigation) == grid);
  navigation = SampleNavigation();
  Engaged(navigation.ai).routes[0].from_area = 20;
  CHECK(ValidateError(navigation) ==
        "ai route 20->1: the AI tables hold areas 0 to 15");
  navigation = SampleNavigation();
  navigation.platforms.assign(5, SamplePlatform());
  CHECK(ValidateError(navigation) ==
        "platforms: 5 platforms; the runtime holds 4");
  const content::JsonDocument json = Required(
      content::RoomNavigationJson(SampleNavigation(), SampleReferences()));
  content::JsonDocument wide = Reparsed(json);
  const content::JsonDocument platform = wide["platforms"][0];
  for (int copy = 0; copy < 4; ++copy) wide["platforms"].push_back(platform);
  CHECK_THAT(ErrorOf(Read(wide, SampleNavigation())),
             ContainsSubstring("platforms: 5 platforms; the runtime holds 4"));
}

TEST_CASE("The navigation encoder refuses what the MPD cannot hold",
          "[content-tables][mpd][room-nav]") {
  RoomNavigation navigation = SampleNavigation();
  navigation.platforms[0].waypoints.resize(5);
  navigation.platforms[0].travel_ticks.resize(8);
  CHECK(EncodeError(navigation) ==
        "platforms record 0: 5 waypoints and 8 travel ticks; the runtime holds "
        "2 to 4 waypoints and twice as many segments as waypoint gaps");
  navigation = SampleNavigation();
  Engaged(navigation.ai).routes[0].first.tile = {.x = 0, .z = 1};
  Engaged(navigation.ai).routes[0].first.step_kind = 0;
  CHECK(EncodeError(navigation) ==
        "ai route 0->1: an endpoint at x 0 with step kind 0 reads as none in "
        "the route word");
  navigation = SampleNavigation();
  Engaged(navigation.ai).patrol_routes.resize(5);
  CHECK(EncodeError(navigation) == "ai: 5 patrol routes; the AI tables hold 4");
  navigation = SampleNavigation();
  navigation.view_occlusion[0].hide_groups = {200};
  CHECK(EncodeError(navigation) ==
        "view_occlusion record 0: group 200 is outside 0 to 127");
  navigation = SampleNavigation();
  navigation.platforms[0].deck_cell.door = true;
  CHECK(EncodeError(navigation) ==
        "platforms record 0: the deck cell's door bit is the live docked "
        "bit, not content");
  CHECK(ValidateError(navigation) ==
        "navigation.platforms 0: the deck cell's door bit is the live docked "
        "bit, not content");
}

TEST_CASE("Navigation decoding refuses malformed grids and AI",
          "[content-tables][mpd][room-nav]") {
  content::MpdFile file = Encoded(SampleNavigation());
  content::mpd::PutU16(Section(file, MpdRoomSection::kCollisionMap), 0, 33);
  CHECK(DecodeError(file) ==
        "collision_map: the grid is 33x2; the MPD holds 1 to 32 tiles a side");
  file = Encoded(SampleNavigation());
  Section(file, MpdRoomSection::kTileCells).resize(20);
  CHECK(DecodeError(file) ==
        "tile_cells: 20 bytes; the collision grid needs 24");
  file = Encoded(SampleNavigation());
  Section(file, MpdRoomSection::kAiNavigation).resize(0x400);
  CHECK(DecodeError(file) ==
        "ai_navigation: 1024 bytes are shorter than the 0x498-byte header");
  file = Encoded(SampleNavigation());
  Section(file, MpdRoomSection::kAiNavigation)[0x450] |= std::byte{1};
  CHECK_THAT(DecodeError(file), ContainsSubstring("set the unread bits 0-19"));
  file = Encoded(SampleNavigation());
  Section(file, MpdRoomSection::kAiNavigation)[5] |= std::byte{0x80};
  CHECK(DecodeError(file) ==
        "ai_navigation route 0->1: the endpoint is closed (runtime state)");
  file = Encoded(SampleNavigation());
  Section(file, MpdRoomSection::kAiNavigation)[0x441] |= std::byte{0x40};
  CHECK(DecodeError(file) ==
        "ai_navigation room waypoints slot 0: 0xc021 sets unread bits");
}

TEST_CASE("Navigation decoding refuses malformed triggers and platforms",
          "[content-tables][mpd][room-nav]") {
  content::MpdFile file = Encoded(SampleNavigation());
  content::mpd::PutU16(Section(file, MpdRoomSection::kFloorTriggers), 6, 17);
  CHECK(DecodeError(file) ==
        "floor_triggers record 0: kind 17 is not a trap (0-15) or 16");
  file = Encoded(SampleNavigation());
  Section(file, MpdRoomSection::kFloorTriggers)[11] = std::byte{1};
  CHECK(DecodeError(file) ==
        "floor_triggers record 0: the marker fade is runtime state, not 0");
  file = Encoded(SampleNavigation());
  Section(file, MpdRoomSection::kLockTriggers)[8] = std::byte{4};
  CHECK(DecodeError(file) ==
        "lock_triggers record 0: lock state 4 is not 0 to 3");
  file = Encoded(SampleNavigation());
  content::mpd::PutU16(Section(file, MpdRoomSection::kLockTriggers), 16, 5);
  CHECK(DecodeError(file) ==
        "lock_triggers record 0: linked lock 5 is not -1 or one of the 2 "
        "locks");
  file = Encoded(SampleNavigation());
  Section(file, MpdRoomSection::kViewTriggers)[1] |= std::byte{0x80};
  CHECK(DecodeError(file) ==
        "view_triggers record 0: bit 15 is set or the 2 group ids run past "
        "the section");
  file = Encoded(SampleNavigation());
  Section(file, MpdRoomSection::kViewTriggers)[4] = std::byte{3};
  CHECK(DecodeError(file) ==
        "navigation.view_occlusion 0: group 3 is not one of the 3 geometry "
        "groups");
  file = Encoded(SampleNavigation());
  Section(file, MpdRoomSection::kMovingPlatforms)[1] &= std::byte{0xF3};
  CHECK(DecodeError(file) ==
        "moving_platforms record 0: the end waypoint is 0; a path needs 1 to "
        "3");
  file = Encoded(SampleNavigation());
  Section(file, MpdRoomSection::kMovingPlatforms)[0xA8] = std::byte{1};
  CHECK_THAT(DecodeError(file),
             ContainsSubstring("is not the initial state at waypoint 0"));
}

using NavigationEdit = void (*)(RoomNavigation&);

// An edit to the sample navigation and the error it must be refused with.
struct NavigationRefusal {
  NavigationEdit edit;
  std::string_view error;
};

constexpr std::array<NavigationRefusal, 9> kGridAndAiRefusals{{
    {[](RoomNavigation& navigation) { navigation.tiles.pop_back(); },
     "navigation.tiles: 5 cells; the 3x2 grid needs 6"},
    {[](RoomNavigation& navigation) {
       Engaged(navigation.collision).floor.pop_back();
     },
     "navigation.collision: a 3x2 grid needs 96 samples a layer, not 95 and "
     "96"},
    {[](RoomNavigation& navigation) {
       navigation = RoomNavigation{};
       navigation.tiles.resize(1);
     },
     "navigation.tiles: the room has no collision"},
    {[](RoomNavigation& navigation) {
       Engaged(navigation.camera_bounds).min.x = 3;
     },
     "navigation.camera_bounds: min (3, 0) is past max (2, 1)"},
    {[](RoomNavigation& navigation) {
       content::RoomAiRoute& route = Engaged(navigation.ai).routes[1];
       route.from_area = 0;
       route.to_area = 1;
     },
     "navigation.ai.routes 1: area 0 to 1 is routed twice"},
    {[](RoomNavigation& navigation) {
       Engaged(navigation.ai).routes[0].first.step_kind = 4;
     },
     "navigation.ai.routes 0: step kind 4 is not 0 to 3"},
    {[](RoomNavigation& navigation) {
       Engaged(navigation.ai).routes[1].first.step_length = 2;
     },
     "navigation.ai.routes 1: step length 2; walking ends step 1 or more "
     "tiles and gate ends 1"},
    {[](RoomNavigation& navigation) {
       Engaged(navigation.ai).blocked_directions.push_back(0);
     },
     "navigation.ai.blocked_directions: 7 tiles; the grid has 6"},
    {[](RoomNavigation& navigation) {
       Engaged(navigation.ai).platform_links[0].link = 2;
     },
     "navigation.ai.platform_links 0: link 2 of platform 0 is not 0 or 1 or "
     "is listed twice"},
}};

TEST_CASE("Navigation validation refuses inconsistent grids and AI",
          "[content-tables][mpd][room-nav]") {
  for (const NavigationRefusal& refusal : kGridAndAiRefusals) {
    RoomNavigation navigation = SampleNavigation();
    refusal.edit(navigation);
    CHECK(ValidateError(navigation) == refusal.error);
  }
}

// A trap or save point fires only from a tile whose cell sets room_trigger
// (Field/ChestInteractions.cpp TryAshleyTileTrap, #564).
TEST_CASE("Navigation validation refuses floor triggers that could not fire",
          "[content-tables][mpd][room-nav]") {
  RoomNavigation navigation = SampleNavigation();
  navigation.floor_triggers[1].tile = {.x = 2, .z = 1};
  CHECK(ValidateError(navigation) ==
        "navigation.floor_triggers 1: tile (2, 1) layer 0 has no room_trigger "
        "cell, so the trigger could never fire");
  navigation = SampleNavigation();
  navigation.tiles[3].room_trigger = false;
  CHECK(ValidateError(navigation) ==
        "navigation.floor_triggers 2: tile (0, 1) layer 0 has no room_trigger "
        "cell, so the trigger could never fire");
  // Layers from 2 up read the moving platform's deck cell, not the grid.
  navigation = SampleNavigation();
  navigation.floor_triggers[1].layer = 2;
  CHECK(ValidateError(navigation) ==
        "navigation.floor_triggers 1: tile (1, 1) layer 2 has no room_trigger "
        "cell, so the trigger could never fire");
  navigation.platforms[0].deck_cell.room_trigger = true;
  navigation.tiles[4].room_trigger = false;
  CHECK(ValidateError(navigation).empty());
  navigation.floor_triggers[1].layer = 3;
  CHECK(ValidateError(navigation) ==
        "navigation.floor_triggers 1: tile (1, 1) layer 3 has no room_trigger "
        "cell, so the trigger could never fire");
}

TEST_CASE("Navigation validation refuses inconsistent triggers and platforms",
          "[content-tables][mpd][room-nav]") {
  RoomNavigation navigation = SampleNavigation();
  navigation.floor_triggers[0].tile.x = 3;
  CHECK(ValidateError(navigation) ==
        "navigation.floor_triggers 0: tile (3, 0) is outside the grid");
  navigation = SampleNavigation();
  navigation.floor_triggers[2].save_point_id = 0;
  CHECK(ValidateError(navigation) ==
        "navigation.floor_triggers 2: save point id 0 is 0 or used twice");
  navigation = SampleNavigation();
  navigation.lock_triggers[0].item = 0;
  CHECK(ValidateError(navigation) ==
        "navigation.locks 0: an item lock names no item");
  navigation = SampleNavigation();
  navigation.lock_triggers[1].linked_lock.reset();
  CHECK(ValidateError(navigation) ==
        "navigation.locks 0: linked lock 1 is not another lock that links "
        "back");
  navigation = SampleNavigation();
  navigation.view_occlusion[0].facing = 8;
  CHECK(ValidateError(navigation) ==
        "navigation.view_occlusion 0: facing 8 is not 0 to 7");
  navigation = SampleNavigation();
  navigation.platforms[0].group = 3;
  CHECK(ValidateError(navigation) ==
        "navigation.platforms 0: group 3 is not one of the 3 geometry groups");
  navigation = SampleNavigation();
  navigation.platforms[0].travel_ticks.pop_back();
  CHECK(ValidateError(navigation) ==
        "navigation.platforms 0: 2 waypoints and 1 travel ticks; a path "
        "needs 2 or more waypoints and a forward and a backward segment per "
        "gap");
}

// The sample's JSON with `edit` applied, read back; the error.
template <typename Edit>
std::string ReadError(Edit edit) {
  const RoomNavigation sample = SampleNavigation();
  content::JsonDocument json = Reparsed(
      Required(content::RoomNavigationJson(sample, SampleReferences())));
  edit(json);
  return ErrorOf(Read(json, sample));
}

using JsonEdit = void (*)(content::JsonDocument&);

// An edit to the sample's JSON and the error reading it must give.
struct FormRefusal {
  JsonEdit edit;
  std::string_view error;
};

constexpr std::array<FormRefusal, 15> kFormRefusals{{
    {[](content::JsonDocument& json) { json["extra"] = 1; },
     "navigation has an unknown member 'extra'"},
    {[](content::JsonDocument& json) { json.erase("locks"); },
     "navigation.locks is missing"},
    {[](content::JsonDocument& json) {
       json["collision"]["floor_samples"] = "floor.png";
     },
     "navigation.collision.floor_samples must be \"collision.floor.png\""},
    {[](content::JsonDocument& json) {
       json["locks"][0]["item"] = "key.unknown";
     },
     "navigation.locks[0].item: unknown item id \"key.unknown\""},
    {[](content::JsonDocument& json) {
       json["view_occlusion"][0]["camera"] = "middle";
     },
     "navigation.view_occlusion[0].camera must be one of near, far, not "
     "\"middle\""},
    {[](content::JsonDocument& json) {
       json["view_occlusion"][0]["camera_yaw"] = 30;
     },
     "navigation.view_occlusion[0].camera_yaw must be a camera yaw: 0, 45, "
     "90, 135, 180, 225, 270 or 315"},
    // Schema 6's numbered view facing.
    {[](content::JsonDocument& json) {
       json["view_occlusion"][0]["facing"] = 5;
     },
     "navigation.view_occlusion[0] has an unknown member 'facing'"},
    {[](content::JsonDocument& json) {
       json["floor_triggers"][0].erase("trap");
     },
     "navigation.floor_triggers[0] must hold one of trap and save_point"},
    // Schema 1's numbered trap kind.
    {[](content::JsonDocument& json) {
       json["floor_triggers"][0]["trap"]["kind"] = 3;
     },
     "navigation.floor_triggers[0].trap has an unknown member 'kind'"},
    {[](content::JsonDocument& json) {
       json["floor_triggers"][0]["trap"]["action"] = "action.unknown";
     },
     "navigation.floor_triggers[0].trap.action: unknown action id "
     "\"action.unknown\""},
    {[](content::JsonDocument& json) {
       json["floor_triggers"][1]["trap"]["action"] = "action.heavy-shot";
     },
     "navigation.floor_triggers[1].trap.action: action.heavy-shot is action "
     "22, not one of the trap actions 6 to 21"},
    {[](content::JsonDocument& json) {
       json["floor_triggers"][1]["trap"]["action"] = "action.bite-3";
     },
     "navigation.floor_triggers[1].trap.action: action.bite-3 is action 5, "
     "not one of the trap actions 6 to 21"},
    {[](content::JsonDocument& json) {
       json["ai"]["routes"][1]["ends"][0]["step_length"] = 2;
     },
     "navigation.ai.routes[1].ends[0] has both step_length and "
     "platform_gate"},
    {[](content::JsonDocument& json) {
       json["platforms"][0]["waypoints"][0]["position"][0] = 0.1;
     },
     "navigation.platforms[0].waypoints[0].position[0] must be a world-unit "
     "position in whole 1/4096 steps"},
    {[](content::JsonDocument& json) { json["tiles"].erase(1); },
     "navigation.tiles must hold 2 rows"},
}};

TEST_CASE("The navigation form refuses what the schema forbids",
          "[content-tables][mpd][room-nav]") {
  for (const FormRefusal& refusal : kFormRefusals) {
    CHECK(ReadError(refusal.edit) == refusal.error);
  }
  CHECK(ReadError([](content::JsonDocument& json) {
          json["tiles"][0][0]["passability"] = "half";
        }).starts_with("navigation.tiles[0][0].passability must be one of"));
}

TEST_CASE("A trap's action must be bound to be written",
          "[content-tables][mpd][room-nav]") {
  RoomNavigation navigation = SampleNavigation();
  navigation.floor_triggers[1].trap_kind = 0;
  CHECK(ErrorOf(content::RoomNavigationJson(navigation, SampleReferences())) ==
        "navigation.floor_triggers 1: no action id names action 6");
}

TEST_CASE("The navigation form refuses unreadable collision images",
          "[content-tables][mpd][room-nav]") {
  const RoomNavigation sample = SampleNavigation();
  const content::JsonDocument json =
      Required(content::RoomNavigationJson(sample, SampleReferences()));
  auto files = Required(content::RoomNavigationFiles(sample));
  files.pop_back();
  CHECK(ErrorOf(content::RoomNavigationOf(json, SampleReferences(),
                                          content::FileListReader(files),
                                          kSampleGroups, "navigation")) ==
        "navigation.collision.ceiling_samples: collision.ceiling.png is "
        "missing");
  RoomNavigation narrow = sample;
  content::RoomCollision& collision = Engaged(narrow.collision);
  collision.columns = 2;
  const std::size_t samples = std::size_t{2} * kSampleRows * kSamplesPerTile;
  collision.floor.resize(samples);
  collision.ceiling.resize(samples);
  files = Required(content::RoomNavigationFiles(narrow));
  CHECK(ErrorOf(content::RoomNavigationOf(json, SampleReferences(),
                                          content::FileListReader(files),
                                          kSampleGroups, "navigation")) ==
        "navigation.collision.floor_samples: the samples must be an 8-bit "
        "greyscale 12x8 PNG");
}

TEST_CASE("The navigation import form refuses malformed provenance",
          "[content-tables][mpd][room-nav]") {
  const auto decoded =
      Required(content::DecodeRoomNavigation(NonCanonicalFile()));
  content::JsonDocument json =
      Reparsed(content::RoomNavigationImportJson(decoded.import));
  json["ai_stale"] = "FF";
  CHECK(ErrorOf(content::RoomNavigationImportOf(json, "import")) ==
        "import.ai_stale must be lowercase hexadecimal bytes");
  json = Reparsed(content::RoomNavigationImportJson(decoded.import));
  json["extra"] = true;
  CHECK(ErrorOf(content::RoomNavigationImportOf(json, "import")) ==
        "import has an unknown member 'extra'");
}

}  // namespace
