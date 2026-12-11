#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Battle/Actor.hpp"
#include "Battle/Ai/FrameUpdateLive.hpp"
#include "Battle/Ai/RoomAiMap.hpp"
#include "Battle/Ai/TileHeightSampling.hpp"
#include "Content/RoomNavigation.hpp"
#include "Core/Math/Distance.hpp"
#include "Field/Gimmicks.hpp"
#include "TestSupport/RoomInstances.hpp"

namespace {
using VS::Battle::Ai::BuildRoomAiMap;
using VS::Battle::Ai::RoomAiGrid;
using VS::Battle::Ai::RoomAiSource;
using VS::Content::RoomTrapAiMark;
using VS::Core::Math::TileCoordinate;

constexpr int kFlatFloor = 128;

// Catch2's REQUIRE throws, but clang-tidy cannot see that; the explicit throw
// lets bugprone-unchecked-optional-access prove the access below.
template <typename T>
const T& Required(const std::optional<T>& value) {
  REQUIRE(value);
  if (!value) {
    throw std::logic_error("REQUIRE did not stop the test");
  }
  return *value;
}

RoomAiSource FlatRoom(int width, int height) {
  RoomAiSource source;
  source.collision_extent = VS::Battle::Ai::RoomCollisionExtent{width, height};
  source.collision_cell =
      [width, height](TileCoordinate tile) -> std::optional<std::uint32_t> {
    if (tile.x >= width || tile.z >= height) return std::nullopt;
    return 0u;
  };
  source.floor_height = [](int, int) { return kFlatFloor; };
  // std::function keeps its small target inline; NRVO or the move rebinds it.
  // NOLINTNEXTLINE(clang-analyzer-core.StackAddressEscape)
  return source;
}

VS::Content::RoomAiRoute OneEndRoute(std::uint32_t from_area,
                                     std::uint32_t to_area,
                                     VS::Content::RoomTile tile) {
  VS::Content::RoomAiRoute route;
  route.from_area = from_area;
  route.to_area = to_area;
  route.first.tile = tile;
  return route;
}

class RecordingRuntime final : public VS::Battle::Ai::RoomAiRuntime {
 public:
  explicit RecordingRuntime(RoomAiSource source) : source_(std::move(source)) {}
  [[nodiscard]] RoomAiSource CurrentRoom() const override { return source_; }
  void PublishRoomAiMap(const RoomAiGrid& grid) override {
    calls.emplace_back("publish");
    published = grid;
    state_ = std::make_unique<VS::Battle::Ai::RoomAiState>();
    state_->collision_extent[0] =
        static_cast<char>(grid.settings.collision_extent[0]);
    state_->collision_extent[1] =
        static_cast<char>(grid.settings.collision_extent[1]);
    for (std::size_t z = 0; z < grid.flags.size(); ++z) {
      std::copy(grid.flags[z].begin(), grid.flags[z].end(), flags_[z]);
      std::copy(grid.heights[z].begin(), grid.heights[z].end(), heights_[z]);
    }
    ++generation_;
  }
  [[nodiscard]] VS::Battle::Ai::RoomAiState* PublishedState() const override {
    return state_.get();
  }
  [[nodiscard]] VS::Field::TerrainCells* TileFlags() const override {
    return published ? &flags_ : nullptr;
  }
  [[nodiscard]] VS::Field::TerrainCells* TerrainHeights() const override {
    return published ? &heights_ : nullptr;
  }
  [[nodiscard]] const VS::Battle::Ai::RoomAiTables* NavigationTables()
      const override {
    if (!published) return nullptr;
    const auto& tables = published->navigation;
    return tables ? &*tables : nullptr;
  }
  [[nodiscard]] std::uint64_t RoomGeneration() const override {
    return generation_;
  }
  [[nodiscard]] std::optional<VS::Battle::Ai::RoomAiSettings>
  PublishedSettings() const override {
    if (!published) return std::nullopt;
    return published->settings;
  }
  void RefreshDerivedRoomState() override { calls.emplace_back("refresh"); }
  void FreeActorAiStates() override { calls.emplace_back("free-actors"); }
  void ReleaseRoomAiMap() override {
    calls.emplace_back("release");
    published.reset();
    state_.reset();
    ++generation_;
  }

  std::vector<std::string> calls;
  std::optional<RoomAiGrid> published;

 private:
  RoomAiSource source_;
  std::unique_ptr<VS::Battle::Ai::RoomAiState> state_;
  mutable VS::Field::TerrainCells flags_{};
  mutable VS::Field::TerrainCells heights_{};
  std::uint64_t generation_ = 1;
};

void CheckNavigationCapture(const VS::Battle::Ai::FrameContext& frame,
                            std::uint16_t flags, std::uint16_t height,
                            std::array<std::uint16_t, 2> route,
                            std::uint8_t region) {
  CHECK(frame.roomBounds == 0x0302);
  CHECK(Required(frame.tileFlags)[1][1] == flags);
  CHECK(Required(frame.heightMap)[1][1] == height);
  CHECK(Required(frame.area_routes)[0] == route);
  CHECK(Required(frame.terrainRegions)[0] == region);
}

void CheckEmptyNavigationCapture(const VS::Battle::Ai::FrameContext& frame) {
  CHECK_FALSE(frame.tileFlags);
  CHECK_FALSE(frame.heightMap);
  CHECK_FALSE(frame.area_routes);
  CHECK_FALSE(frame.terrainRegions);
  CHECK(frame.roomBounds == 0);
}
}  // namespace

TEST_CASE("Room captures resolve only through their supplied owner",
          "[ai][room][room-owner-capture][issue-540]") {
  RecordingRuntime first({});
  RecordingRuntime second({});
  first.PublishRoomAiMap({});
  second.PublishRoomAiMap({});
  auto* first_state = first.PublishedState();
  auto* second_state = second.PublishedState();
  VS::Battle::Ai::FrameContext first_frame;
  VS::Battle::Ai::FrameContext second_frame;
  VS::Battle::Ai::CaptureFrameRoomBinding(first_frame, first);
  VS::Battle::Ai::CaptureFrameRoomBinding(second_frame, second);
  CHECK(first_frame.RoomForMutation() == first_state);
  CHECK(second_frame.RoomForMutation() == second_state);
  first.ReleaseRoomAiMap();
  CHECK_FALSE(first_frame.RoomBindingIsCurrent());
  CHECK(first_frame.RoomForMutation() == nullptr);
  CHECK(second_frame.RoomForMutation() == second_state);
}

TEST_CASE("Actor mutation bindings retain the captured room owner",
          "[ai][room][room-owner-bindings][issue-540]") {
  RecordingRuntime room({});
  room.PublishRoomAiMap({});
  VS::Battle::Ai::FrameContext frame;
  VS::Battle::Ai::CaptureFrameRoomBinding(frame, room);
  VS::Battle::Actor actor{};
  VS::Battle::Ai::ActorAiState state{};
  VS::Battle::Ai::FrameRosterSnapshot roster;
  roster.bindings[0].actor = &actor;
  frame.roster = roster;
  const VS::Battle::Ai::FrameActorBinding ai_binding(frame, &state);
  const VS::Battle::Ai::FrameBattleActorBinding actor_binding(frame, 0);
  CHECK(ai_binding.Get() == &state);
  CHECK(actor_binding.Get() == &actor);
  room.ReleaseRoomAiMap();
  CHECK(ai_binding.Get() == nullptr);
  CHECK(actor_binding.Get() == nullptr);
}

TEST_CASE("Room navigation captures read the supplied owner's maps and tables",
          "[ai][room][room-navigation-owner][issue-540]") {
  RecordingRuntime first({});
  RecordingRuntime second({});
  RoomAiGrid grid;
  grid.settings.collision_extent = {2, 3};
  grid.flags[1][1] = 0x24;
  grid.heights[1][1] = 3;
  auto& navigation = grid.navigation.emplace();
  navigation.routes[0] = 0x12345678;
  navigation.blocked_directions = {1, 2, 3, 4, 5, 6};
  first.PublishRoomAiMap(grid);
  grid.flags[1][1] = 0x81;
  grid.heights[1][1] = 7;
  navigation.routes[0] = 0xABCD9876;
  navigation.blocked_directions[0] = 9;
  second.PublishRoomAiMap(grid);

  VS::Battle::Ai::FrameContext first_frame;
  VS::Battle::Ai::FrameContext second_frame;
  VS::Battle::Ai::CaptureFrameRoomNavigationInputs(first_frame, first);
  VS::Battle::Ai::CaptureFrameRoomNavigationInputs(second_frame, second);
  CheckNavigationCapture(first_frame, 0x24, 3, {0x5678, 0x1234}, 1);
  CheckNavigationCapture(second_frame, 0x81, 7, {0x9876, 0xABCD}, 9);

  if (auto* flags = second.TileFlags()) {
    (*flags)[1][1] = 0x42;
  } else {
    FAIL("The second owner lost its published map");
  }
  CHECK(Required(second_frame.tileFlags)[1][1] == 0x81);
  VS::Battle::Ai::RefreshFrameTileFlags(second_frame, second);
  CHECK(Required(second_frame.tileFlags)[1][1] == 0x42);
  CHECK(Required(second_frame.heightMap)[1][1] == 7);

  first.ReleaseRoomAiMap();
  CHECK_FALSE(first_frame.RoomBindingIsCurrent());
  CheckNavigationCapture(first_frame, 0x24, 3, {0x5678, 0x1234}, 1);
  CHECK(second_frame.RoomBindingIsCurrent());
  VS::Battle::Ai::CaptureFrameRoomNavigationInputs(first_frame, first);
  CheckEmptyNavigationCapture(first_frame);
}

TEST_CASE("Room AI collision flags gather the original bit fields",
          "[ai][room]") {
  CHECK(VS::Battle::Ai::DecodeCollisionFlags(0xFFFFFFFFu) == 0x387F);
  for (unsigned bit = 0; bit < 32; ++bit) {
    const std::uint32_t input = 1u << bit;
    const unsigned expected = ((input >> 23) & 0x1F) | ((input >> 12) & 0x20) |
                              ((input >> 22) & 0x40) | ((input >> 20) & 0x800) |
                              ((input >> 18) & 0x1000) |
                              ((input >> 16) & 0x2000);
    CHECK(VS::Battle::Ai::DecodeCollisionFlags(input) == expected);
  }
}

RoomAiGrid TriggeredRoom() {
  RoomAiSource source = FlatRoom(2, 3);
  source.collision_cell =
      [](TileCoordinate tile) -> std::optional<std::uint32_t> {
    if (tile.x >= 2 || tile.z >= 3) return std::nullopt;
    return tile.x == 1 && tile.z == 2 ? (1u << 17) : 0u;
  };
  source.trap_ai_mark = [](TileCoordinate tile) {
    if (tile.x == 1 && tile.z == 0) return RoomTrapAiMark::kFlag100;
    if (tile.x == 0 && tile.z == 1) return RoomTrapAiMark::kFlag200;
    return RoomTrapAiMark::kNone;
  };
  source.environment_parameter = 3;
  return Required(BuildRoomAiMap(source));
}

TEST_CASE("Room AI maps take settings only from the source they are given",
          "[ai][room]") {
  const RoomAiGrid grid = TriggeredRoom();
  CHECK(grid.settings.max_tile_x == 2);
  CHECK(grid.settings.max_tile_z == 3);
  CHECK(grid.settings.min_tile_x == 0);
  CHECK(grid.settings.collision_extent == std::array<std::uint8_t, 2>{2, 3});
  CHECK(grid.settings.default_action_delay == 150);
  CHECK(grid.settings.flight_ceiling == -192);
}

TEST_CASE("Room AI maps take tiles only from the source they are given",
          "[ai][room]") {
  const RoomAiGrid grid = TriggeredRoom();
  CHECK(grid.flags[0][0] == 0);
  CHECK(grid.flags[2][1] == 0x20);
  CHECK(grid.flags[2][0] == 0);
  CHECK(grid.flags[0][2] == VS::Battle::Ai::kBlockedTileFlag);
  CHECK(grid.flags[31][31] == VS::Battle::Ai::kBlockedTileFlag);
  CHECK(grid.heights[0][0] == kFlatFloor >> 6);
  CHECK(grid.heights[0][2] == 0);
}

TEST_CASE("Room AI maps add each trap tile's AI mark", "[ai][room]") {
  const RoomAiGrid grid = TriggeredRoom();
  CHECK(grid.flags[0][1] == 0x100);
  CHECK(grid.flags[1][0] == 0x200);
  CHECK(grid.flags[1][1] == 0);
}

TEST_CASE("Room AI maps read settings from the room's AI record",
          "[ai][room]") {
  RoomAiSource source = FlatRoom(2, 3);
  VS::Content::RoomAiNavigation& ai = source.ai.emplace();
  ai.allows_non_spell_actions = true;
  ai.default_action_delay = 99;
  ai.engagement_limit = 2;
  ai.bounds = {.min = {.x = 2, .z = 3}, .max = {.x = 9, .z = 10}};
  const std::optional<RoomAiGrid> grid = BuildRoomAiMap(source);
  const VS::Battle::Ai::RoomAiSettings& settings = Required(grid).settings;
  CHECK(std::array<std::uint8_t, 4>{settings.min_tile_x, settings.min_tile_z,
                                    settings.max_tile_x, settings.max_tile_z} ==
        std::array<std::uint8_t, 4>{2, 3, 9, 10});
  CHECK(settings.collision_extent == std::array<std::uint8_t, 2>{2, 3});
  CHECK(settings.default_action_delay == 99);
  CHECK(settings.allows_non_spell_actions);
  CHECK(settings.engagement_limit == 2);
  CHECK(Required(grid).navigation);
  CHECK_FALSE(Required(BuildRoomAiMap(FlatRoom(2, 3))).navigation);
}

TEST_CASE("Room AI maps reject grids and AI settings the runtime cannot hold",
          "[ai][room]") {
  CHECK_FALSE(BuildRoomAiMap(FlatRoom(33, 1)));
  CHECK_FALSE(BuildRoomAiMap(FlatRoom(1, -1)));
  RoomAiSource source = FlatRoom(2, 3);
  VS::Content::RoomAiNavigation& ai = source.ai.emplace();
  ai.bounds.max = {.x = 255, .z = 255};
  ai.default_action_delay = 255;
  ai.engagement_limit = 255;
  CHECK(BuildRoomAiMap(source));
  ai.bounds.max.x = 256;
  CHECK_FALSE(BuildRoomAiMap(source));
  ai.bounds.max.x = 255;
  ai.bounds.min.z = -1;
  CHECK_FALSE(BuildRoomAiMap(source));
  ai.bounds.min.z = 0;
  ai.default_action_delay = 256;
  CHECK_FALSE(BuildRoomAiMap(source));
  ai.default_action_delay = 255;
  ai.engagement_limit = 256;
  CHECK_FALSE(BuildRoomAiMap(source));
  ai.engagement_limit = 255;
  ai.routes.push_back(OneEndRoute(16, 0, {.x = 1, .z = 0}));
  CHECK_FALSE(BuildRoomAiMap(source));
}

TEST_CASE("Room AI tables pack the record's routes, waypoints and links",
          "[ai][room]") {
  VS::Content::RoomAiNavigation ai;
  VS::Content::RoomAiRoute& route =
      ai.routes.emplace_back(OneEndRoute(1, 2, {.x = 3, .z = 7}));
  route.first.step_kind = 1;
  route.first.step_length = 2;
  route.second =
      VS::Content::RoomAiRouteEnd{.tile = {.x = 4, .z = 6}, .platform_gate = 2};
  ai.patrol_routes = {{}, {std::nullopt, VS::Content::RoomTile{5, 9}}};
  ai.room_waypoints = {VS::Content::RoomTile{31, 31}};
  ai.platform_links.push_back(
      {.platform = 3, .link = 1, .ground = {1, 2}, .deck = {3, 4}});
  ai.blocked_directions = {0x12, 0x34};
  const auto built = VS::Battle::Ai::BuildRoomAiTables(ai);
  REQUIRE(built);
  const VS::Battle::Ai::RoomAiTables& tables = *built;
  // First end: z 7 | x 3 << 5 | kind 1 << 11 | length 2 - 1 << 13; second:
  // z 6 | x 4 << 5 | gate 0x400 | selector 2 << 13.
  CHECK(tables.routes[(1 * 16) + 2] == 0x44862867u);
  CHECK(std::count(tables.routes.begin(), tables.routes.end(), 0u) == 255);
  CHECK(tables.patrol_routes[VS::Battle::Ai::kPatrolWaypointsPerRow + 1] ==
        (0x8000 | 5 | (9 << 5)));
  CHECK(
      std::count(tables.patrol_routes.begin(), tables.patrol_routes.end(), 0) ==
      static_cast<std::ptrdiff_t>(tables.patrol_routes.size() - 1));
  CHECK(
      std::array<std::uint16_t, 2>{tables.waypoints[0], tables.waypoints[1]} ==
      std::array<std::uint16_t, 2>{0x83FF, 0});
  // Platform 3, link 1: ground end 14 and deck end 15; end 13 stays empty.
  CHECK(std::array<std::uint8_t, 6>{
            tables.gate_ends[13].x, tables.gate_ends[13].z,
            tables.gate_ends[14].x, tables.gate_ends[14].z,
            tables.gate_ends[15].x, tables.gate_ends[15].z} ==
        std::array<std::uint8_t, 6>{0, 0, 1, 2, 3, 4});
  CHECK(tables.blocked_directions == std::vector<std::uint8_t>{0x12, 0x34});
}

TEST_CASE("Room AI tables refuse records the runtime cannot hold",
          "[ai][room]") {
  VS::Content::RoomAiNavigation ai;
  ai.routes.push_back(OneEndRoute(15, 15, {.x = 1, .z = 0}));
  ai.patrol_routes.resize(VS::Battle::Ai::kRoomPatrolRows);
  ai.patrol_routes[0].resize(VS::Battle::Ai::kPatrolWaypointsPerRow);
  ai.room_waypoints.assign(VS::Battle::Ai::kRoomWaypointCount,
                           VS::Content::RoomTile{31, 31});
  ai.platform_links.push_back(
      {.platform = 3, .link = 1, .ground = {31, 31}, .deck = {0, 0}});
  REQUIRE(VS::Battle::Ai::BuildRoomAiTables(ai));

  auto refused = ai;
  SECTION("an area past 15") { refused.routes[0].to_area = 16; }
  SECTION("an end that reads as none") { refused.routes[0].first.tile.x = 0; }
  SECTION("an end tile past 5 bits") { refused.routes[0].first.tile.z = 32; }
  SECTION("a fifth patrol row") { refused.patrol_routes.emplace_back(); }
  SECTION("a ninth patrol slot") { refused.patrol_routes[0].emplace_back(); }
  SECTION("a ninth room waypoint") { refused.room_waypoints.emplace_back(); }
  SECTION("a waypoint off the grid") {
    refused.room_waypoints[0] = VS::Content::RoomTile{32, 0};
  }
  SECTION("a third platform link") { refused.platform_links[0].link = 2; }
  SECTION("a fifth platform") { refused.platform_links[0].platform = 4; }
  SECTION("a link tile off the grid") { refused.platform_links[0].deck.z = 32; }
  CHECK_FALSE(VS::Battle::Ai::BuildRoomAiTables(refused));
}

TEST_CASE("Tile heights keep the highest sample unless floor is missing",
          "[ai][room]") {
  std::array<int, VS::Battle::Ai::kTileSampleCount> samples{};
  samples.fill(128);
  samples[5] = 192;
  CHECK(VS::Battle::Ai::SelectTileHeight(samples, 128) == 192);
  samples.fill(static_cast<int>(0x80000080u));
  samples[0] = 256;
  CHECK(VS::Battle::Ai::SelectTileHeight(samples, 128) == samples[10]);
  samples.fill(128);
  samples[15] = static_cast<int>(0x80000080u);
  CHECK(VS::Battle::Ai::SelectTileHeight(samples, 64) == 128);
}

TEST_CASE("Tile height sampling queries the tile's center and lattice",
          "[ai][room]") {
  std::vector<std::pair<int, int>> queries;
  const VS::Battle::Ai::FloorHeightQuery floor = [&queries](int x, int z) {
    queries.emplace_back(x, z);
    return x == 2 * 128 + 96 && z == 3 * 128 + 32 ? 300 : 100;
  };
  CHECK(VS::Battle::Ai::SampleAiTileGroundHeight(floor, TileCoordinate{2, 3}) ==
        300);
  REQUIRE(queries.size() == 17);
  CHECK(queries[0] == std::pair{2 * 128 + 64, 3 * 128 + 64});
  CHECK(queries[1] == std::pair{2 * 128, 3 * 128});
  CHECK(queries[2] == std::pair{2 * 128, 3 * 128 + 32});
  CHECK(queries[5] == std::pair{2 * 128 + 32, 3 * 128});
  CHECK(queries[16] == std::pair{2 * 128 + 96, 3 * 128 + 96});
}

TEST_CASE("Room AI lifecycle publishes and releases through its runtime",
          "[ai][room]") {
  RecordingRuntime runtime(FlatRoom(4, 4));
  VS::Battle::Ai::InitializeRoomAiMap(runtime);
  CHECK(runtime.calls == std::vector<std::string>{"publish", "refresh"});
  const RoomAiGrid& published = Required(runtime.published);
  CHECK(published.settings.max_tile_x == 4);
  CHECK(published.flags[3][3] == 0);
  CHECK(published.flags[4][4] == VS::Battle::Ai::kBlockedTileFlag);
  runtime.calls.clear();
  VS::Battle::Ai::FreeRoomAiState(runtime);
  CHECK(runtime.calls == std::vector<std::string>{"free-actors", "release"});
}

TEST_CASE("Room navigation entry builds and publishes the room AI map",
          "[ai][room][room-navigation]") {
  RecordingRuntime runtime(FlatRoom(3, 5));
  VS::Battle::Ai::InitializeRoomNavigation(runtime);
  CHECK(runtime.calls == std::vector<std::string>{"publish", "refresh"});
  const RoomAiGrid& published = Required(runtime.published);
  CHECK(published.settings.max_tile_x == 3);
  CHECK(published.settings.max_tile_z == 5);
  CHECK(published.flags[4][2] == 0);
  CHECK(published.flags[5][2] == VS::Battle::Ai::kBlockedTileFlag);
}

TEST_CASE("The battle runtime reads the current room's typed AI record",
          "[ai][room]") {
  VS::Content::RoomDefinition definition = VS::test_support::CollisionRoom(
      VS::test_support::FlatCollision(2, 3, 0, 0, 0));
  VS::Content::RoomAiNavigation& ai = definition.navigation.ai.emplace();
  ai.default_action_delay = 40;
  ai.room_waypoints = {VS::Content::RoomTile{1, 2}};
  const VS::test_support::ScopedRoomInstance room{std::move(definition)};
  const RoomAiSource source =
      VS::Battle::Ai::BattleRoomAiRuntime().CurrentRoom();
  const VS::Battle::Ai::RoomCollisionExtent& extent =
      Required(source.collision_extent);
  CHECK(extent.width == 2);
  CHECK(extent.height == 3);
  CHECK(source.ai == room.Room().navigation.ai);
  CHECK_FALSE(source.environment_parameter);
  const std::optional<RoomAiGrid> grid = BuildRoomAiMap(source);
  CHECK(Required(grid).settings.default_action_delay == 40);
  CHECK(Required(Required(grid).navigation).waypoints[0] ==
        (0x8000 | 1 | (2 << 5)));
}
