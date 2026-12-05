// Hand-maintained tests for the typed actor terrain collision rules
// (PROMOTION_PLAN rows 21 and 23, #276; the absent probe cell is #288).
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Actors/ActorRecord.hpp"
#include "Actors/ActorSpawningLive.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/FrameUpdateLive.hpp"
#include "Battle/Damage.hpp"
#include "Content/ModuleData.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/RoomNavigation.hpp"
#include "Field/ActorCollision.hpp"
#include "Field/ActorCollisionLive.hpp"
#include "Field/Collision.hpp"
#include "Field/CollisionMap.hpp"
#include "Field/CollisionMapLive.hpp"
#include "Field/GimmickPlacementLive.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/InteractionTargetLive.hpp"
#include "Field/LoadedRoom.hpp"
#include "Field/Room.hpp"
#include "Legacy/Psx.hpp"
#include "TestSupport/RoomInstances.hpp"

using VS::Core::Gte::SVECTOR;

namespace {
using VS::Field::ActorCollisionHost;
using VS::Field::CollisionActor;
using VS::Field::CollisionCellRef;
using VS::Field::CollisionCellSource;
using VS::Field::CollisionProbe;
using VS::Field::CollisionSamples;
using VS::Field::GimmickSupport;
using VS::Field::GimmickTile;
using VS::Field::MotionVector;
using VS::Field::PlatformContact;
using VS::Field::PlatformContactHeight;
using VS::Field::PlatformProbe;
using VS::Field::SupportSample;
using VS::Field::TerrainMotion;
using VS::Field::TerrainMotionResult;

constexpr int kTileSize = 128;
constexpr int kTiles = 4;
constexpr std::uint32_t kAttributeBit = 1U << 5;
constexpr std::uint32_t kBlockedBit = 1U << 17;

// A height as the room tables hold it: 15 bits, the top bit clear.
constexpr std::int16_t Height(int value) {
  return static_cast<std::int16_t>(value & 0x7FFF);
}

constexpr std::size_t TileIndex(int tile_x, int tile_z) {
  return (static_cast<std::size_t>(tile_z) * std::size_t{kTiles}) +
         static_cast<std::size_t>(tile_x);
}

struct FakeTile {
  bool present = true;
  bool stale = false;
  std::uint32_t word = 0;
  std::int16_t floor = 0;
  std::int16_t smooth = 0;
  std::int16_t ceiling = Height(-1024);
  GimmickSupport gimmick{};
  std::int32_t gimmick_below = 0;
  PlatformContactHeight platform{};
};

// A 4x4 tile room with an actor table, gimmick tiles and visible platforms.
class FakeCollisionHost final : public ActorCollisionHost {
 public:
  std::array<FakeTile, static_cast<std::size_t>(kTiles* kTiles)> tiles{};
  std::array<std::optional<CollisionActor>, VS::Field::kCollisionActorSlots>
      actors{};
  std::map<std::uint8_t, GimmickTile> gimmick_tiles;
  std::map<std::int32_t, PlatformContact> visible;
  std::array<std::uint8_t, 32> surface_ids{};
  std::vector<CollisionActor> stored;
  std::vector<std::pair<std::int32_t, std::int32_t>> contacts;
  CollisionSamples samples;
  CollisionProbe probe;

  FakeTile& Tile(int tile_x, int tile_z) {
    return tiles.at(TileIndex(tile_x, tile_z));
  }
  void SetFloor(int tile_x, int tile_z, int height) {
    Tile(tile_x, tile_z).floor = Height(height);
    Tile(tile_x, tile_z).smooth = Height(height);
  }
  void Place(const CollisionActor& actor) {
    actors.at(static_cast<std::size_t>(actor.table_index)) = actor;
  }

  [[nodiscard]] std::optional<CollisionCellRef> CellAt(
      std::int16_t world_x, std::int16_t world_z,
      std::int32_t /*layer*/) const override {
    const std::optional<std::size_t> index = Index(world_x, world_z);
    if (!index || !tiles.at(*index).present) return std::nullopt;
    return CollisionCellRef{.source = CollisionCellSource::kRoom,
                            .index = *index};
  }
  [[nodiscard]] std::optional<std::uint32_t> CellWord(
      CollisionCellRef cell) const override {
    const FakeTile& tile = tiles.at(cell.index);
    if (tile.stale) return std::nullopt;
    return tile.word;
  }
  [[nodiscard]] std::int16_t FloorHeight(std::int32_t world_x,
                                         std::int32_t world_z) const override {
    const FakeTile* tile = At(world_x, world_z);
    return tile == nullptr ? std::int16_t{-1} : tile->floor;
  }
  [[nodiscard]] std::int16_t InterpolatedFloorHeight(
      std::int32_t world_x, std::int32_t world_z) const override {
    const FakeTile* tile = At(world_x, world_z);
    return tile == nullptr ? std::int16_t{-1} : tile->smooth;
  }
  [[nodiscard]] std::int16_t CeilingHeight(
      std::int32_t world_x, std::int32_t world_z) const override {
    const FakeTile* tile = At(world_x, world_z);
    return tile == nullptr ? Height(-1024) : tile->ceiling;
  }
  GimmickSupport SupportingGimmick(std::int32_t tile_x,
                                   std::int32_t tile_z) override {
    const FakeTile* tile = At(tile_x * kTileSize, tile_z * kTileSize);
    return tile == nullptr ? GimmickSupport{} : tile->gimmick;
  }
  [[nodiscard]] std::int32_t GimmickSupportBelow(
      std::int32_t tile_x, std::int32_t tile_z,
      std::int32_t /*reference_height*/) const override {
    const FakeTile* tile = At(tile_x * kTileSize, tile_z * kTileSize);
    return tile == nullptr ? 0 : tile->gimmick_below;
  }
  PlatformContactHeight PlatformContactAt(PlatformProbe at) override {
    const FakeTile* tile = At(at.x, at.z);
    return tile == nullptr ? PlatformContactHeight{} : tile->platform;
  }
  [[nodiscard]] std::optional<PlatformContact> VisiblePlatform(
      std::int32_t support_layer) const override {
    const auto found = visible.find(support_layer);
    if (found == visible.end()) return std::nullopt;
    return found->second;
  }
  [[nodiscard]] std::uint8_t TileSurfaceId(
      std::uint32_t surface) const override {
    return surface_ids.at(surface);
  }
  [[nodiscard]] std::optional<CollisionActor> Actor(
      std::size_t index) const override {
    return actors.at(index);
  }
  void StoreActor(const CollisionActor& actor) override {
    stored.push_back(actor);
    if (actor.table_index >= 0) {
      actors.at(static_cast<std::size_t>(actor.table_index)) = actor;
    }
  }
  [[nodiscard]] std::optional<GimmickTile> SupportGimmickTile(
      std::uint8_t slot) const override {
    const auto found = gimmick_tiles.find(slot);
    if (found == gimmick_tiles.end()) return std::nullopt;
    return found->second;
  }
  void UpdatePlatformContact(std::int32_t actor_index,
                             std::int32_t mode) override {
    contacts.emplace_back(actor_index, mode);
  }
  CollisionSamples& Samples() override { return samples; }
  CollisionProbe& Probe() override { return probe; }

 private:
  [[nodiscard]] static std::optional<std::size_t> Index(std::int32_t world_x,
                                                        std::int32_t world_z) {
    if (world_x < 0 || world_z < 0) return std::nullopt;
    const std::int32_t tile_x = world_x / kTileSize;
    const std::int32_t tile_z = world_z / kTileSize;
    if (tile_x >= kTiles || tile_z >= kTiles) return std::nullopt;
    return TileIndex(tile_x, tile_z);
  }
  [[nodiscard]] const FakeTile* At(std::int32_t world_x,
                                   std::int32_t world_z) const {
    const std::optional<std::size_t> index = Index(world_x, world_z);
    if (!index || !tiles.at(*index).present) return nullptr;
    return &tiles.at(*index);
  }
};

CollisionActor Mover(std::int16_t x, std::int16_t y, std::int16_t z) {
  CollisionActor actor;
  actor.table_index = 0;
  actor.position = {.x = x, .y = y, .z = z};
  actor.collision_radius = 32;
  actor.occupancy_radius = 32;
  actor.occupancy_height = 128;
  actor.model_id = 1;
  return actor;
}

CollisionCellRef Room(int tile_x, int tile_z) {
  return {.source = CollisionCellSource::kRoom,
          .index = TileIndex(tile_x, tile_z)};
}
}  // namespace

TEST_CASE("Collision diagonal reach is the radius at 45 degrees",
          "[field-actor-collision][field]") {
  CHECK(VS::Field::CollisionDiagonalReach(32) == 22);
  CHECK(VS::Field::CollisionDiagonalReach(100) == 70);
  CHECK(VS::Field::CollisionDiagonalReach(0) == 0);
}

TEST_CASE("Support samples keep the last cell they found",
          "[field-actor-collision][field]") {
  FakeCollisionHost host;
  host.SetFloor(1, 1, -64);
  host.Tile(1, 2).present = false;
  const MotionVector origin{.x = 192, .y = 0, .z = 192};

  CHECK(VS::Field::SampleActorSupportHeight(
            host, origin, 0, 0, SupportSample::kInterpolated) == -64);
  REQUIRE(host.probe.cell == Room(1, 1));

  CHECK(VS::Field::SampleActorSupportHeight(host, origin, 0, kTileSize,
                                            SupportSample::kInterpolated) ==
        VS::Field::kNoSupportHeight);
  CHECK(host.probe.cell == Room(1, 1));
  CHECK(VS::Field::SampleActorSupportHeight(
            host, origin, 0, kTileSize, SupportSample::kShadow) == origin.y);
  CHECK(host.probe.cell == Room(1, 1));
}

namespace {
// A support sample under the centre of tile (1, 1).
struct SupportSampleFixture {
  FakeCollisionHost host;
  MotionVector origin{.x = 192, .y = 0, .z = 192};
  FakeTile& tile = host.Tile(1, 1);

  std::int32_t Sample(SupportSample mode) {
    return VS::Field::SampleActorSupportHeight(host, origin, 0, 0, mode);
  }
};
}  // namespace

TEST_CASE(
    "A blocked support cell reads its fixed height unless "
    "shadowless",
    "[field-actor-collision][field]") {
  SupportSampleFixture fixture;
  fixture.tile.word = kBlockedBit | 3U;
  CHECK(fixture.Sample(SupportSample::kInterpolated) ==
        VS::Field::kBlockedSupportHeight);
  CHECK(fixture.Sample(SupportSample::kShadow) ==
        VS::Field::kBlockedSupportHeight);
  fixture.host.surface_ids.at(3) = 0x14;
  CHECK(fixture.Sample(SupportSample::kShadow) == 0);
  CHECK(fixture.Sample(SupportSample::kInterpolated) ==
        VS::Field::kBlockedSupportHeight);
}

TEST_CASE(
    "A resting gimmick replaces the support floor and below-reference asks "
    "lower",
    "[field-actor-collision][field]") {
  SupportSampleFixture fixture;
  fixture.tile.gimmick = {.height = -128, .gimmick_index = 4};
  fixture.tile.gimmick_below = -64;
  CHECK(fixture.Sample(SupportSample::kInterpolated) == -128);
  CHECK(fixture.Sample(SupportSample::kNoPlatforms) == -128);
  CHECK(fixture.Sample(SupportSample::kBelowReference) == -64);
}

TEST_CASE(
    "A platform above the floor supports all but the "
    "platformless samples",
    "[field-actor-collision][field]") {
  SupportSampleFixture fixture;
  fixture.tile.platform = {.height = -32, .supporting_layer = 3};
  CHECK(fixture.Sample(SupportSample::kFloor) == -32);
  CHECK(fixture.Sample(SupportSample::kInterpolated) == -32);
  CHECK(fixture.Sample(SupportSample::kShadow) == -32);
  CHECK(fixture.Sample(SupportSample::kNoPlatforms) == 0);
  CHECK(fixture.Sample(SupportSample::kBelowReference) == 0);
}

TEST_CASE("A shadow sample ignores a platform far above the origin",
          "[field-actor-collision][field]") {
  SupportSampleFixture fixture;
  fixture.tile.platform = {.height = -100, .supporting_layer = 3};
  CHECK(fixture.Sample(SupportSample::kInterpolated) == -100);
  CHECK(fixture.Sample(SupportSample::kShadow) == 0);
}

TEST_CASE("The floor support sample reads the unsmoothed height",
          "[field-actor-collision][field]") {
  SupportSampleFixture fixture;
  fixture.tile.floor = Height(-16);
  fixture.tile.smooth = Height(-24);
  CHECK(fixture.Sample(SupportSample::kFloor) == -16);
  CHECK(fixture.Sample(SupportSample::kInterpolated) == -24);
}

TEST_CASE("A floor with its top bit set has no support",
          "[field-actor-collision][field]") {
  SupportSampleFixture fixture;
  fixture.tile.floor = -1;
  fixture.tile.smooth = -1;
  CHECK(fixture.Sample(SupportSample::kFloor) == VS::Field::kNoSupportHeight);
  CHECK(fixture.Sample(SupportSample::kShadow) == fixture.origin.y);
}

namespace {
template <typename Value>
constexpr std::array<Value, 8> EverySectorHolds(Value value) {
  std::array<Value, 8> values{};
  values.fill(value);
  return values;
}

constexpr auto kLevelPerimeter = EverySectorHolds<std::int16_t>(-200);
constexpr auto kEverySector = EverySectorHolds<std::uint8_t>(1);

// A wide actor over level ground 200 below it, every cell with attribute
// bit 5 set.
struct PerimeterFixture {
  FakeCollisionHost host;
  CollisionActor actor = Mover(192, 0, 192);

  PerimeterFixture() {
    for (FakeTile& tile : host.tiles) {
      tile.word = kAttributeBit;
      tile.floor = Height(-200);
    }
    actor.collision_radius = 100;
  }
  void Sample() {
    VS::Field::SampleActorCollisionPerimeter(
        host, actor, VS::Field::CollisionDiagonalReach(100));
  }
};
}  // namespace

TEST_CASE(
    "Perimeter samples read an absent centre cell as attribute "
    "clear",
    "[field-actor-collision][field][issue-288]") {
  PerimeterFixture fixture;
  fixture.host.Tile(1, 1).present = false;
  fixture.Sample();
  CHECK(fixture.host.samples.center_attribute == 0);
  CHECK(fixture.host.samples.blocked == kEverySector);
  CHECK(fixture.actor.wall_contact);
  CHECK(fixture.host.samples.heights == kLevelPerimeter);
}

TEST_CASE(
    "Perimeter samples read a stale centre cell as attribute "
    "clear",
    "[field-actor-collision][field][issue-288]") {
  PerimeterFixture fixture;
  fixture.host.Tile(1, 1).stale = true;
  fixture.Sample();
  CHECK(fixture.host.samples.center_attribute == 0);
  CHECK(fixture.actor.wall_contact);
  CHECK(fixture.host.samples.heights == kLevelPerimeter);
}

TEST_CASE(
    "A centre cell with the attribute lets the perimeter sectors "
    "pass",
    "[field-actor-collision][field]") {
  PerimeterFixture fixture;
  fixture.Sample();
  CHECK(fixture.host.samples.center_attribute == 1);
  CHECK(fixture.host.samples.attributes == kEverySector);
  CHECK(fixture.host.samples.blocked == std::array<std::uint8_t, 8>{});
  CHECK_FALSE(fixture.actor.wall_contact);
  CHECK(fixture.host.samples.heights == kLevelPerimeter);
}

TEST_CASE("Perimeter samples skip walls for bypassing and hanging actors",
          "[field-actor-collision][field]") {
  FakeCollisionHost host;
  for (FakeTile& tile : host.tiles) tile.floor = Height(-200);
  CollisionActor actor = Mover(192, 40, 192);
  host.samples.blocked.fill(1);
  SECTION("Bypassing terrain zeroes the heights") {
    actor.bypass_terrain_collision = true;
    VS::Field::SampleActorCollisionPerimeter(host, actor, 22);
    CHECK(host.samples.heights == std::array<std::int16_t, 8>{});
  }
  SECTION("Hanging holds every sector at the actor's height") {
    actor.locomotion_state = 2;
    VS::Field::SampleActorCollisionPerimeter(host, actor, 22);
    CHECK(host.samples.heights ==
          std::array<std::int16_t, 8>{40, 40, 40, 40, 40, 40, 40, 40});
  }
  CHECK(host.samples.blocked == std::array<std::uint8_t, 8>{});
  CHECK_FALSE(actor.wall_contact);
}

TEST_CASE("Turn sectors past the eight heights land on the blocked flags",
          "[field-actor-collision][field]") {
  // A ledge 200 up along -Z (sectors 7, 0 and 1) with level ground elsewhere.
  constexpr std::int16_t kY = 0x0302;
  FakeCollisionHost host;
  for (int tile_z = 0; tile_z < kTiles; ++tile_z) {
    for (int tile_x = 0; tile_x < kTiles; ++tile_x) {
      host.SetFloor(tile_x, tile_z, tile_z == 0 ? kY - 200 : kY);
    }
  }
  CollisionActor actor = Mover(128, kY, 128);
  actor.movement_mode = 1;
  actor.turn_distance = 1;

  SECTION("A turn toward sector 0 lowers its height to the actor's") {
    actor.turn_direction = 0;
    VS::Field::SampleActorCollisionPerimeter(host, actor, 22);
    CHECK(host.samples.heights.at(0) == kY);
    CHECK(host.samples.blocked ==
          std::array<std::uint8_t, 8>{1, 1, 0, 0, 0, 0, 0, 1});
  }
  SECTION("A turn that rounds to sector 8 writes the first two flags") {
    actor.turn_direction = 4096;
    VS::Field::SampleActorCollisionPerimeter(host, actor, 22);
    CHECK(host.samples.heights.at(0) == kY - 200);
    CHECK(host.samples.blocked ==
          std::array<std::uint8_t, 8>{0x02, 0x03, 0, 0, 0, 0, 0, 1});
  }
  CHECK_FALSE(actor.wall_contact);
}

TEST_CASE("Wall repulsion pushes away from the marked sectors",
          "[field-actor-collision][field]") {
  CollisionSamples samples;
  CollisionActor actor = Mover(0, 0, 0);
  actor.platform_offset_x = 5;
  actor.platform_offset_z = -5;
  MotionVector motion{.x = -10, .y = 3, .z = 5};

  SECTION("Without wall contact the motion is kept") {
    samples.blocked.at(0) = 1;
    VS::Field::ApplyActorWallRepulsion(samples, actor, motion);
    CHECK(motion == MotionVector{.x = -10, .y = 3, .z = 5});
    CHECK(actor.platform_offset_x == 5);
  }
  SECTION("Pushes add up, clamp and stop motion into the wall") {
    actor.wall_contact = true;
    samples.blocked.at(0) = 1;
    samples.blocked.at(1) = 1;
    samples.blocked.at(2) = 1;
    VS::Field::ApplyActorWallRepulsion(samples, actor, motion);
    CHECK(motion == MotionVector{.x = 16, .y = 3, .z = 21});
    CHECK(actor.platform_offset_x == 0);
    CHECK(actor.platform_offset_z == 0);
  }
}

TEST_CASE("Terrain probes refuse what the actor cannot stand on",
          "[field-actor-collision][field]") {
  FakeCollisionHost host;
  host.samples.search_floor = -0xC0;
  host.samples.search_ceiling = -0x100;
  const CollisionActor mover = Mover(192, 0, 192);
  MotionVector probe{.x = 192, .y = 99, .z = 192};
  FakeTile& tile = host.Tile(1, 1);

  SECTION("A missing cell") {
    tile.present = false;
    CHECK(VS::Field::ClassifyActorTerrainProbe(host, mover, probe, 0) ==
          VS::Field::kRefusedProbe);
  }
  SECTION("A low ceiling") {
    tile.ceiling = Height(-150);
    CHECK(VS::Field::ClassifyActorTerrainProbe(host, mover, probe, 0) ==
          VS::Field::kRefusedProbe);
  }
  SECTION("A rise past the probe reach") {
    host.SetFloor(1, 1, -400);
    CHECK(VS::Field::ClassifyActorTerrainProbe(host, mover, probe, 0) ==
          VS::Field::kRefusedProbe);
  }
  SECTION("A rise past the search ceiling") {
    host.SetFloor(1, 1, -300);
    CHECK(VS::Field::ClassifyActorTerrainProbe(host, mover, probe, 0) ==
          VS::Field::kRefusedProbe);
  }
  SECTION("An occupied position") {
    CollisionActor other = Mover(200, 0, 200);
    other.table_index = 5;
    host.actors.at(5) = other;
    CHECK(VS::Field::ClassifyActorTerrainProbe(host, mover, probe, 0) ==
          VS::Field::kRefusedProbe);
  }
  CHECK(probe.y == 99);
}

namespace {
// A probe at the mover's own position over tile (1, 1).
struct TerrainProbeFixture {
  FakeCollisionHost host;
  CollisionActor mover = Mover(192, 0, 192);
  MotionVector probe{.x = 192, .y = 0, .z = 192};
  FakeTile& tile = host.Tile(1, 1);

  TerrainProbeFixture() {
    host.samples.search_floor = -0xC0;
    host.samples.search_ceiling = -0x100;
  }
  std::int32_t Classify() {
    return VS::Field::ClassifyActorTerrainProbe(host, mover, probe, 0);
  }
};
}  // namespace

TEST_CASE("Terrain probes on level ground and drops climb nothing",
          "[field-actor-collision][field]") {
  TerrainProbeFixture fixture;
  CHECK(fixture.Classify() == 0);
  fixture.host.SetFloor(1, 1, 64);
  CHECK(fixture.Classify() == 0);
  CHECK(fixture.probe.y == 64);
  CHECK(fixture.probe.w == 0);
}

TEST_CASE("Terrain probe rises climb in started 64-unit steps",
          "[field-actor-collision][field]") {
  TerrainProbeFixture fixture;
  fixture.host.SetFloor(1, 1, -64);
  CHECK(fixture.Classify() == 1);
  fixture.host.SetFloor(1, 1, -100);
  CHECK(fixture.Classify() == 2);
  CHECK(fixture.probe.y == -100);
}

TEST_CASE(
    "A terrain probe's support word holds the platform layer and "
    "gimmick slot",
    "[field-actor-collision][field]") {
  TerrainProbeFixture fixture;
  fixture.tile.gimmick = {.height = -120, .gimmick_index = 4};
  fixture.tile.platform = {.height = -150, .supporting_layer = 3};
  CHECK(fixture.Classify() == 3);
  CHECK(fixture.probe.y == -150);
  CHECK(fixture.probe.w == 0x0403);
}

TEST_CASE(
    "A terrain probe reads a blocked cell's fixed height and bypassing "
    "skips the probe",
    "[field-actor-collision][field]") {
  TerrainProbeFixture fixture;
  fixture.tile.word = kBlockedBit;
  CHECK(fixture.Classify() == 0);
  CHECK(fixture.probe.y == VS::Field::kBlockedSupportHeight);
  fixture.mover.bypass_terrain_collision = true;
  fixture.tile.present = false;
  CHECK(fixture.Classify() == 0);
}

TEST_CASE("Occupancy ignores intangible, excluded and non-leader movers",
          "[field-actor-collision][field]") {
  FakeCollisionHost host;
  CollisionActor mover = Mover(200, 0, 200);
  mover.table_index = 3;
  CollisionActor other = Mover(230, 0, 200);
  other.table_index = 4;
  host.actors.at(4) = other;
  const MotionVector at{.x = 230, .y = 0, .z = 200};

  CHECK_FALSE(VS::Field::IsActorPositionUnoccupied(host, mover, at));
  SECTION("Another actor slot moves through") {
    mover.slot = 1;
    CHECK(VS::Field::IsActorPositionUnoccupied(host, mover, at));
  }
  SECTION("A skipped or detached actor is no obstacle") {
    other.skipped = true;
    host.Place(other);
    CHECK(VS::Field::IsActorPositionUnoccupied(host, mover, at));
    other.skipped = false;
    other.attach_bone = 0xFC;
    host.Place(other);
    CHECK(VS::Field::IsActorPositionUnoccupied(host, mover, at));
  }
  SECTION("An actor the move already overlaps is excluded") {
    host.samples.excluded.at(4) = true;
    CHECK(VS::Field::IsActorPositionUnoccupied(host, mover, at));
  }
  SECTION("An actor out of height reach is no obstacle") {
    other.position.y = 300;
    host.Place(other);
    CHECK(VS::Field::IsActorPositionUnoccupied(host, mover, at));
  }
}

TEST_CASE("Overlapping actors may only be separated, not approached",
          "[field-actor-collision][field]") {
  FakeCollisionHost host;
  CollisionActor mover = Mover(200, 0, 200);
  mover.table_index = 3;
  CollisionActor other = Mover(230, 0, 200);
  other.table_index = 4;
  host.actors.at(4) = other;

  CHECK_FALSE(VS::Field::CanActorSeparateFromOverlaps(
      host, mover, MotionVector{.x = 8, .y = 0, .z = 0}));
  CHECK(host.samples.excluded.at(4));

  host.samples.excluded.fill(false);
  CHECK(VS::Field::CanActorSeparateFromOverlaps(
      host, mover, MotionVector{.x = -8, .y = 0, .z = 0}));
  CHECK(host.samples.excluded.at(4));
  // The mover's own slot is tested with its in-flight values.
  CHECK(host.samples.excluded.at(3));

  mover.ignored_by_collision = true;
  CHECK(VS::Field::CanActorSeparateFromOverlaps(
      host, mover, MotionVector{.x = 8, .y = 0, .z = 0}));
  CHECK_FALSE(host.samples.excluded.at(4));
}

namespace {
// Actor 5 stands on tile (3, 4) at height 0.
struct OccupiedTileFixture {
  FakeCollisionHost host;
  CollisionActor standing = Mover(0, 0, 0);

  OccupiedTileFixture() {
    standing.table_index = 5;
    standing.tile_x = 3;
    standing.tile_z = 4;
    host.Place(standing);
  }
  std::optional<std::size_t> Find(int tile_x, int tile_z, int height,
                                  int mode) {
    return VS::Field::FindActorOccupyingTile(host, {.tile_x = tile_x,
                                                    .tile_z = tile_z,
                                                    .minimum_height = height,
                                                    .mode = mode});
  }
};
}  // namespace

TEST_CASE("Occupied tile search finds an actor within height reach",
          "[field-actor-collision][field]") {
  OccupiedTileFixture fixture;
  CHECK(fixture.Find(3, 4, 100, 0) == 5U);
  CHECK(fixture.Find(3, 4, 300, 0) == std::nullopt);
  CHECK(fixture.Find(3, 4, 100, 6) == std::nullopt);
}

TEST_CASE("Hanging, held and hidden actors do not occupy their tile",
          "[field-actor-collision][field]") {
  OccupiedTileFixture fixture;
  fixture.standing.locomotion_state = 2;
  fixture.host.Place(fixture.standing);
  CHECK(fixture.Find(3, 4, 100, 0) == std::nullopt);
  fixture.standing.locomotion_state = 0;
  fixture.standing.motion_locked = true;
  fixture.host.Place(fixture.standing);
  CHECK(fixture.Find(3, 4, 100, 0) == std::nullopt);
  fixture.standing.motion_locked = false;
  fixture.standing.model_id = 0x7F;
  fixture.host.Place(fixture.standing);
  CHECK(fixture.Find(3, 4, 100, 0) == std::nullopt);
}

TEST_CASE(
    "Occupied tile search mode 1 matches a moving actor by its "
    "route target",
    "[field-actor-collision][field]") {
  OccupiedTileFixture fixture;
  fixture.standing.movement_mode = 1;
  fixture.standing.route_target = {.x = 7, .y = 8};
  fixture.host.Place(fixture.standing);
  CHECK(fixture.Find(7, 8, 0, 1) == 5U);
  CHECK(fixture.Find(3, 4, 0, 1) == std::nullopt);
  CHECK(fixture.Find(3, 4, 0, 0) == 5U);
}

TEST_CASE("The leader occupies its support gimmick's tile",
          "[field-actor-collision][field]") {
  OccupiedTileFixture fixture;
  CollisionActor leader = Mover(0, 0, 0);
  leader.support_gimmick = 2;
  leader.tile_x = 1;
  leader.tile_z = 1;
  fixture.host.Place(leader);
  fixture.host.gimmick_tiles[2] = GimmickTile{.x = 6, .z = 9};
  CHECK(fixture.Find(6, 9, 0, 0) == 0U);
  CHECK(fixture.Find(1, 1, 0, 0) == std::nullopt);
  fixture.host.gimmick_tiles.clear();
  CHECK(fixture.Find(6, 9, 0, 0) == std::nullopt);
}

TEST_CASE("Platforms reaching an actor obstruct and drop a hanging actor",
          "[field-actor-collision][field]") {
  FakeCollisionHost host;
  CollisionActor hanging = Mover(100, 0, 100);
  hanging.table_index = 2;
  hanging.locomotion_state = 2;
  hanging.support_layer = 0;
  hanging.platform_offset_x = 4;
  host.actors.at(2) = hanging;

  CHECK_FALSE(VS::Field::CheckPlatformActorObstruction(
      host, 3, MotionVector{.x = 110, .y = 10, .z = 100}));
  CHECK(host.stored.empty());

  CHECK(VS::Field::CheckPlatformActorObstruction(
      host, 3, MotionVector{.x = 110, .y = -10, .z = 100}));
  REQUIRE(host.stored.size() == 1);
  const CollisionActor& dropped = host.stored.front();
  CHECK(dropped.movement_mode == 3);
  CHECK(dropped.locomotion_state == 0);
  CHECK(dropped.root_motion == MotionVector{.x = 0, .y = 3, .z = 0});
  CHECK(dropped.platform_offset_x == 0);
  CHECK(host.contacts ==
        std::vector<std::pair<std::int32_t, std::int32_t>>{{2, 2}});
}

namespace {
// A level-floor mover at the centre of tile (1, 1).
struct TerrainMotionFixture {
  FakeCollisionHost host;
  CollisionActor actor = Mover(192, 0, 192);
  MotionVector motion{.x = 16, .y = 0, .z = 0};

  TerrainMotionResult Resolve() {
    return VS::Field::ResolveActorTerrainMotion(host, actor, motion, false);
  }
};
}  // namespace

TEST_CASE("Terrain motion takes an open step along X",
          "[field-actor-collision][field]") {
  TerrainMotionFixture fixture;
  CHECK(fixture.Resolve() ==
        TerrainMotionResult{.motion = TerrainMotion::kAlongX, .climb = 0});
  CHECK(fixture.motion == MotionVector{.x = 16, .y = 0, .z = 0});
  CHECK(fixture.host.probe.position ==
        MotionVector{.x = 240, .y = 0, .z = 192});
  CHECK(fixture.host.probe.direction == 6);
  CHECK(fixture.host.probe.cell == Room(1, 1));
  CHECK_FALSE(fixture.actor.on_ledge);
}

TEST_CASE("Terrain motion takes an open diagonal step",
          "[field-actor-collision][field]") {
  TerrainMotionFixture fixture;
  fixture.motion = {.x = 16, .y = 0, .z = 16};
  CHECK(fixture.Resolve() ==
        TerrainMotionResult{.motion = TerrainMotion::kAccepted, .climb = 0});
  CHECK(fixture.motion == MotionVector{.x = 16, .y = 0, .z = 16});
  CHECK(fixture.host.probe.direction == 5);
  CHECK_FALSE(fixture.actor.on_ledge);
}

TEST_CASE("Terrain motion into missing cells is blocked",
          "[field-actor-collision][field]") {
  FakeCollisionHost host;
  for (int tile_z = 0; tile_z < kTiles; ++tile_z) {
    host.Tile(2, tile_z).present = false;
  }
  CollisionActor actor = Mover(220, 0, 192);
  MotionVector motion{.x = 16, .y = 0, .z = 0};
  CHECK(VS::Field::ResolveActorTerrainMotion(host, actor, motion, false) ==
        TerrainMotionResult{.motion = TerrainMotion::kBlocked,
                            .climb = std::nullopt});
  CHECK(motion == MotionVector{.x = 16, .y = 0, .z = 0});
}

TEST_CASE("Terrain motion approaching an overlapped actor is blocked first",
          "[field-actor-collision][field]") {
  FakeCollisionHost host;
  CollisionActor actor = Mover(200, 0, 200);
  actor.table_index = 3;
  CollisionActor other = Mover(230, 0, 200);
  other.table_index = 4;
  host.actors.at(4) = other;
  host.probe.direction = 9;
  MotionVector motion{.x = 8, .y = 0, .z = 0};
  CHECK(VS::Field::ResolveActorTerrainMotion(host, actor, motion, false) ==
        TerrainMotionResult{.motion = TerrainMotion::kBlocked,
                            .climb = std::nullopt});
  CHECK(host.probe.direction == 9);
}

namespace {
// A mover on a ledge stepping +X.
struct LedgeSlideFixture : TerrainMotionFixture {
  LedgeSlideFixture() { actor.on_ledge = true; }
};
}  // namespace

TEST_CASE("Facing back along -X, a +X step slides along the ledge",
          "[field-actor-collision][field]") {
  LedgeSlideFixture fixture;
  fixture.actor.terrain_facing = 2;
  CHECK(fixture.Resolve() ==
        TerrainMotionResult{.motion = TerrainMotion::kAccepted, .climb = 0});
  CHECK(fixture.motion == MotionVector{.x = 8, .y = 0, .z = -8});
  CHECK(fixture.actor.terrain_facing == 7);
  CHECK(fixture.actor.on_ledge);
  CHECK(fixture.actor.was_on_ledge);
}

TEST_CASE("Facing +X on a ledge, the step is taken",
          "[field-actor-collision][field]") {
  LedgeSlideFixture fixture;
  fixture.actor.terrain_facing = 6;
  CHECK(fixture.Resolve() ==
        TerrainMotionResult{.motion = TerrainMotion::kAlongX, .climb = 0});
  CHECK(fixture.motion == MotionVector{.x = 16, .y = 0, .z = 0});
  CHECK_FALSE(fixture.actor.on_ledge);
  CHECK(fixture.actor.was_on_ledge);
}

TEST_CASE("A moving actor never slides on a ledge",
          "[field-actor-collision][field]") {
  LedgeSlideFixture fixture;
  fixture.actor.terrain_facing = 2;
  fixture.actor.movement_mode = 1;
  CHECK(fixture.Resolve().motion == TerrainMotion::kBlocked);
  CHECK(fixture.actor.was_on_ledge);
}

TEST_CASE("Probe-only motion keeps the actor's own cell",
          "[field-actor-collision][field]") {
  FakeCollisionHost host;
  CollisionActor actor = Mover(192, 0, 192);
  actor.tile_layer = 0;
  host.SetFloor(1, 1, -100);
  MotionVector motion{.x = 16, .y = 0, .z = 0};
  CHECK(VS::Field::ResolveActorTerrainMotion(host, actor, motion, true) ==
        TerrainMotionResult{.motion = TerrainMotion::kAccepted, .climb = 1});
  CHECK(host.probe.position == MotionVector{.x = 208, .y = -100, .z = 192});
  CHECK(host.probe.cell == Room(1, 1));

  // With no cell under the actor it bypasses terrain, so the probe passes
  // and no cell is kept (the original kept a NULL probe tile, #288).
  host.Tile(1, 1).present = false;
  CHECK(VS::Field::ResolveActorTerrainMotion(host, actor, motion, true) ==
        TerrainMotionResult{.motion = TerrainMotion::kAccepted, .climb = 0});
  CHECK(actor.bypass_terrain_collision);
  CHECK(host.probe.cell == std::nullopt);
}

TEST_CASE("Ledge offsets refuse an invisible platform before any change",
          "[field-actor-collision][field][issue-257]") {
  FakeCollisionHost host;
  CollisionActor actor = Mover(192, 0, 192);
  actor.support_layer = 3;
  actor.move_facing = 777;
  host.probe.direction = 4;
  MotionVector offset{.x = 1, .y = 2, .z = 3};
  CHECK_FALSE(VS::Field::CalcActorLedgeOffset(host, actor, offset));
  CHECK(actor.move_facing == 777);
  CHECK(offset == MotionVector{.x = 1, .y = 2, .z = 3});
  CHECK(actor.position == MotionVector{.x = 192, .y = 0, .z = 192});
}

namespace {
// A level-floor mover at the centre of tile (1, 1) and its ledge offset.
struct LedgeOffsetFixture {
  FakeCollisionHost host;
  CollisionActor actor = Mover(192, 0, 192);
  MotionVector offset{};

  bool Calc() { return VS::Field::CalcActorLedgeOffset(host, actor, offset); }
  void UseVisiblePlatformLedge() {
    actor.support_layer = 3;
    host.visible[3] = PlatformContact{.x = 200, .height = -64, .z = 300};
    host.probe.direction = 2;
  }
  void CheckActorStayed() const {
    CHECK(actor.position == MotionVector{.x = 192, .y = 0, .z = 192});
    CHECK_FALSE(actor.wall_contact);
  }
};
}  // namespace

TEST_CASE("Ledge offsets lift the actor onto its tile edge",
          "[field-actor-collision][field]") {
  LedgeOffsetFixture fixture;
  fixture.host.probe.direction = 4;
  CHECK(fixture.Calc());
  CHECK(fixture.offset == MotionVector{.x = 0, .y = 8, .z = 31});
  CHECK(fixture.actor.move_facing == 2048);
  fixture.CheckActorStayed();
}

TEST_CASE("Ledge offsets lift a tile edge from a gimmick further",
          "[field-actor-collision][field]") {
  LedgeOffsetFixture fixture;
  fixture.host.probe.direction = 4;
  fixture.actor.support_gimmick = 1;
  CHECK(fixture.Calc());
  CHECK(fixture.offset.y == 20);
  fixture.CheckActorStayed();
}

TEST_CASE("Ledge offsets measure a platform edge from its centre",
          "[field-actor-collision][field]") {
  LedgeOffsetFixture fixture;
  fixture.UseVisiblePlatformLedge();
  CHECK(fixture.Calc());
  CHECK(fixture.offset == MotionVector{.x = 105, .y = 0, .z = 0});
  CHECK(fixture.actor.move_facing == 1024);
  CHECK(fixture.actor.support_layer == 3);
  fixture.CheckActorStayed();
}

TEST_CASE("A wall at the edge refuses the ledge offset",
          "[field-actor-collision][field]") {
  LedgeOffsetFixture fixture;
  fixture.UseVisiblePlatformLedge();
  fixture.host.SetFloor(2, 1, -200);
  CHECK_FALSE(fixture.Calc());
  CHECK(fixture.offset.x == 105);
  CHECK(fixture.actor.move_facing == 1024);
  fixture.CheckActorStayed();
}

namespace {
// Saves the source bindings; each query owns its probe and samples.
struct LiveCollisionFixture {
  VS::Field::RoomDataRecord saved_room = VS::Field::roomData;
  decltype(VS::Actors::actorRecords) saved_records = VS::Actors::actorRecords;

  LiveCollisionFixture() {
    VS::Field::roomData = {};
    std::fill(std::begin(VS::Actors::actorRecords),
              std::end(VS::Actors::actorRecords), nullptr);
  }
  ~LiveCollisionFixture() {
    VS::Field::roomData = saved_room;
    std::copy(saved_records.begin(), saved_records.end(),
              std::begin(VS::Actors::actorRecords));
  }
  LiveCollisionFixture(const LiveCollisionFixture&) = delete;
  LiveCollisionFixture& operator=(const LiveCollisionFixture&) = delete;
  LiveCollisionFixture(LiveCollisionFixture&&) = delete;
  LiveCollisionFixture& operator=(LiveCollisionFixture&&) = delete;
};

// A 2x1 room whose floor and ceiling samples all hold code 1.
struct OwnedRoomCollisionFixture : LiveCollisionFixture {
  decltype(VS::Field::gimmickInstances) saved_gimmicks =
      VS::Field::gimmickInstances;
  VS::test_support::ScopedRoomInstance room{VS::test_support::CollisionRoom(
      VS::test_support::FlatCollision(2, 1, 0, 1, 1))};

  OwnedRoomCollisionFixture() { VS::Field::gimmickInstances.fill(nullptr); }
  ~OwnedRoomCollisionFixture() { VS::Field::gimmickInstances = saved_gimmicks; }
  OwnedRoomCollisionFixture(const OwnedRoomCollisionFixture&) = delete;
  OwnedRoomCollisionFixture& operator=(const OwnedRoomCollisionFixture&) =
      delete;
  OwnedRoomCollisionFixture(OwnedRoomCollisionFixture&&) = delete;
  OwnedRoomCollisionFixture& operator=(OwnedRoomCollisionFixture&&) = delete;

  // Sets every floor and ceiling sample to code and rebuilds the heights.
  void SetSamples(std::uint8_t code) const {
    room.Room().navigation.collision =
        VS::test_support::FlatCollision(2, 1, 0, code, code);
    room.RebuildHeights();
  }
};

struct OwnedCollisionActorFixture : LiveCollisionFixture {
  static constexpr std::size_t kSlot = 2;
  decltype(VS::Battle::actors) saved_actors = VS::Battle::actors;
  VS::Battle::Actor actor{};
  VS::Battle::ActorStats stats{};
  VS::Actors::ActorRecord model{};

  OwnedCollisionActorFixture() {
    VS::Actors::ResetLiveActorHandles();
    VS::Battle::actors.fill(nullptr);
    VS::Actors::actorRecords[kSlot] = &model;
    actor.id = kSlot;
    actor.stats = &stats;
    actor.model = &model.instance;
    stats.actor_id = kSlot;
    Install();
  }
  ~OwnedCollisionActorFixture() {
    VS::Actors::InvalidateLiveActorHandle(kSlot, &actor);
    VS::Battle::actors = saved_actors;
  }
  void Install(
      VS::Actors::ActorShape shape = VS::Actors::ActorShape::kEquipped) {
    const auto identity =
        VS::Actors::InstallLiveActorInstance(kSlot, &actor, shape);
    if (identity == VS::Actors::SpawnedActor::kNone) {
      FAIL("install collision actor");
    }
  }
};
}  // namespace

TEST_CASE(
    "Interleaved live collision contexts retain all seventeen actor slots",
    "[field-actor-collision][field][query-context][issue-57]") {
  const LiveCollisionFixture fixture;
  VS::Actors::ActorRecord first_actor{};
  first_actor.instance.current_tile_x = 1;
  VS::Actors::actorRecords.back() = &first_actor;
  auto first = VS::Field::CaptureLiveActorCollisionContext();
  const auto first_models = VS::Battle::Ai::CaptureLiveFrameModelInputs();
  VS::Actors::ActorRecord second_actor{};
  VS::Actors::actorRecords.back() = &second_actor;
  auto second = VS::Field::CaptureLiveActorCollisionContext();
  const auto second_models = VS::Battle::Ai::CaptureLiveFrameModelInputs();
  first_actor.instance.current_tile_x = 2;
  CHECK(VS::Field::LiveFindActorOccupyingTile(first, 2, 0, 0, 0) ==
        &first_actor);
  CHECK(VS::Field::LiveFindActorOccupyingTile(second, 0, 0, 0, 0) ==
        &second_actor);
  CHECK(VS::Field::LiveFindActorOccupyingTile(first, 0, 0, 0, 0) == nullptr);
  CHECK(VS::Field::LiveFindActorOccupyingTile(second, 2, 0, 0, 0) == nullptr);
  if (!first_models.back() || !second_models.back()) {
    FAIL("navigation capture must retain the seventeenth model slot");
  }
  CHECK(first_models.back()->current_tile.x == 1);
  CHECK(second_models.back()->current_tile.x == 0);
}

TEST_CASE(
    "Collision contexts own room heights and cells across source replacement",
    "[field-actor-collision][field][query-context][issue-57]") {
  OwnedRoomCollisionFixture fixture;
  auto first = VS::Field::CaptureLiveActorCollisionContext();
  fixture.SetSamples(3);
  fixture.room.Cells()[0].no_gimmick = true;
  constexpr std::uint32_t kRejectedGimmickCell = 1U << 20;
  auto second = VS::Field::CaptureLiveActorCollisionContext();
  fixture.SetSamples(7);
  VS::Field::ClearCurrentRoom();
  CHECK(VS::Field::LiveSampleSupportHeightAt(first, 64, 0, 64, 0, 0, 1) == -16);
  CHECK(VS::Field::LiveSampleSupportHeightAt(second, 64, 0, 64, 0, 0, 1) ==
        -48);
  CHECK(first.ProbeCellWord() == 0);
  CHECK(second.ProbeCellWord() == kRejectedGimmickCell);
  VS::Field::InvalidateLiveInteractionTargets();
  CHECK(VS::Field::SampleActorSupportHeight(first, {.x = 64, .z = 64}, 0, 0,
                                            SupportSample::kInterpolated) ==
        -16);
  auto next_room = VS::Field::CaptureLiveActorCollisionContext();
  CHECK(next_room.Probe() == CollisionProbe{});
  CHECK(next_room.Samples() == CollisionSamples{});
}

TEST_CASE("Refreshing moved gimmicks preserves operation-local collision work",
          "[field-actor-collision][field][query-context][issue-57]") {
  OwnedRoomCollisionFixture fixture;
  auto queries = VS::Field::CaptureLiveActorCollisionContext();
  CHECK(VS::Field::LiveSampleSupportHeightAt(queries, 64, 0, 64, 0, 0, 1) ==
        -16);
  queries.Probe().direction = 4;
  queries.Samples().blocked[2] = 1;
  VS::Field::GimmickInstance object{};
  object.position_x = object.position_z = 64;
  object.position_y = -128;
  VS::Field::gimmickInstances[3] = &object;
  queries.RefreshRoomInputs(VS::Field::CaptureLiveCollisionRoomInputs());
  CHECK(queries.Probe().direction == 4);
  CHECK(queries.Probe().cell ==
        CollisionCellRef{CollisionCellSource::kRoom, 0});
  CHECK(queries.Samples().blocked[2] == 1);
  CHECK(VS::Field::LiveSampleSupportHeightAt(queries, 64, 0, 64, 0, 0, 1) ==
        -256);
  CHECK(queries.SupportingGimmickIndex() == 3);
}

TEST_CASE("A replaced collision actor cannot receive an old context's stores",
          "[field-actor-collision][field][query-context][issue-57]") {
  OwnedCollisionActorFixture fixture;
  auto first = VS::Field::CaptureLiveActorCollisionContext();
  auto captured = first.Actor(OwnedCollisionActorFixture::kSlot);
  if (!captured) FAIL("captured collision actor");
  VS::Actors::InvalidateLiveActorHandle(OwnedCollisionActorFixture::kSlot,
                                        &fixture.actor);
  VS::Battle::actors[OwnedCollisionActorFixture::kSlot] = nullptr;
  fixture.model.platform_offset_x = 4;
  fixture.Install();
  auto second = VS::Field::CaptureLiveActorCollisionContext();
  captured->platform_offset_x = 9;
  first.StoreActor(*captured);
  CHECK(first.BoundRecord(OwnedCollisionActorFixture::kSlot) == nullptr);
  CHECK(fixture.model.platform_offset_x == 4);
  CHECK(second.BoundRecord(OwnedCollisionActorFixture::kSlot) ==
        &fixture.model);
  VS::Field::InvalidateLiveInteractionTargets();
  CHECK_FALSE(second.IsCurrentActor(&fixture.model));
  second.StoreActor(*captured);
  CHECK(fixture.model.platform_offset_x == 4);
}

TEST_CASE(
    "Collision capture uses published components instead of foreign mirrors",
    "[field-actor-collision][field][query-context][issue-57]") {
  OwnedCollisionActorFixture fixture;
  fixture.model.platform_offset_x = 4;
  fixture.model.occupancy_radius = 123;
  const LiveCollisionFixture restore_bindings;
  VS::Actors::ActorRecord foreign{};
  foreign.platform_offset_x = 8;
  foreign.occupancy_radius = 999;
  VS::Actors::actorRecords[OwnedCollisionActorFixture::kSlot] = &foreign;
  auto queries = VS::Field::CaptureLiveActorCollisionContext();
  const auto captured = queries.Actor(OwnedCollisionActorFixture::kSlot);
  if (!captured) FAIL("published actor must have collision inputs");
  CHECK(captured->platform_offset_x == 4);
  CHECK(queries.BoundRecord(OwnedCollisionActorFixture::kSlot) ==
        &fixture.model);
  const auto models = VS::Battle::Ai::CaptureLiveFrameModelInputs();
  const auto& model = models[OwnedCollisionActorFixture::kSlot];
  if (!model) FAIL("published actor must have navigation model inputs");
  CHECK(model->occupancy_radius == 123);
}

TEST_CASE("Collision and model capture retain native owners across mirrors",
          "[field-actor-collision][query-source-producers][issue-57]") {
  OwnedCollisionActorFixture fixture;
  constexpr auto kSlot = OwnedCollisionActorFixture::kSlot;
  fixture.model.platform_offset_x = 4;
  fixture.model.occupancy_radius = 123;
  auto before_mirror = VS::Field::CaptureLiveActorCollisionContext();
  VS::Actors::ActorRecord foreign_model{};
  foreign_model.platform_offset_x = 8;
  foreign_model.occupancy_radius = 999;
  VS::Battle::Actor foreign_actor = fixture.actor;
  foreign_actor.model = &foreign_model.instance;
  VS::Battle::actors[kSlot] = &foreign_actor;
  VS::Actors::actorRecords[kSlot] = &foreign_model;
  auto after_mirror = VS::Field::CaptureLiveActorCollisionContext();
  auto* queries = &before_mirror;
  SECTION("The mirror changes after capture") {}
  SECTION("The mirror changes before capture") { queries = &after_mirror; }
  const auto model = VS::Battle::Ai::CaptureLiveFrameModelInputs()[kSlot];
  auto* bound = queries->BoundRecord(kSlot);
  auto captured = queries->Actor(kSlot);
  if (!captured) FAIL("native actor must have collision inputs");
  captured->platform_offset_x = 9;
  queries->StoreActor(*captured);
  VS::Battle::actors[kSlot] = &fixture.actor;
  CHECK(bound == &fixture.model);
  CHECK(fixture.model.platform_offset_x == 9);
  CHECK(foreign_model.platform_offset_x == 8);
  if (!model) FAIL("native actor must have navigation model inputs");
  CHECK(model->occupancy_radius == 123);
}

TEST_CASE("Missing owned models never borrow a foreign slot for navigation",
          "[field-actor-collision][frame-model][issue-57]") {
  OwnedCollisionActorFixture fixture;
  VS::Actors::InvalidateLiveActorHandle(OwnedCollisionActorFixture::kSlot,
                                        &fixture.actor);
  VS::Battle::actors[OwnedCollisionActorFixture::kSlot] = nullptr;
  fixture.actor.model = nullptr;
  fixture.Install();
  VS::Actors::actorRecords[OwnedCollisionActorFixture::kSlot] = &fixture.model;
  const auto models = VS::Battle::Ai::CaptureLiveFrameModelInputs();
  CHECK_FALSE(models[OwnedCollisionActorFixture::kSlot]);
  const auto collision = VS::Field::CaptureLiveActorCollisionContext();
  CHECK_FALSE(collision.Actor(OwnedCollisionActorFixture::kSlot));
}

TEST_CASE("Actor occupancy does not consume malformed room sections",
          "[field-actor-collision][field][query-context][issue-57]") {
  const LiveCollisionFixture fixture;
  VS::Actors::ActorRecord actor{};
  VS::Actors::actorRecords[2] = &actor;
  // Heights refused (a 1x1 grid with no samples) and three cells for it.
  VS::Content::RoomDefinition malformed;
  malformed.navigation.collision = VS::test_support::UnsampledCollision(1, 1);
  malformed.navigation.tiles.resize(3);
  const VS::test_support::ScopedRoomInstance room{std::move(malformed)};
  auto inputs = VS::Field::CaptureLiveCollisionRoomInputs();
  CHECK_FALSE(inputs.heights);
  CHECK_FALSE(inputs.cells);
  auto queries = VS::Field::CaptureLiveActorCollisionContext();
  CHECK(VS::Field::LiveFindActorOccupyingTile(queries, 0, 0, 0, 0) == &actor);
}

TEST_CASE("Collision capture binds the owner's secondary model slot",
          "[field-actor-collision][field][query-context][issue-57]") {
  VS::Actors::ActorRecord second_body{};
  second_body.platform_offset_x = 12;
  second_body.occupancy_radius = 321;
  OwnedCollisionActorFixture fixture;
  VS::Actors::InvalidateLiveActorHandle(OwnedCollisionActorFixture::kSlot,
                                        &fixture.actor);
  VS::Battle::actors[OwnedCollisionActorFixture::kSlot] = nullptr;
  fixture.actor.second_body = &second_body;
  fixture.Install(VS::Actors::ActorShape::kSecondaryBody);
  constexpr std::size_t kSecondSlot = OwnedCollisionActorFixture::kSlot + 4;
  VS::Actors::actorRecords[kSecondSlot] = &second_body;
  const LiveCollisionFixture restore_bindings;
  VS::Actors::ActorRecord foreign{};
  VS::Actors::actorRecords[kSecondSlot] = &foreign;
  auto queries = VS::Field::CaptureLiveActorCollisionContext();
  const auto captured = queries.Actor(kSecondSlot);
  if (!captured) FAIL("secondary body must have collision inputs");
  CHECK(captured->platform_offset_x == 12);
  CHECK(queries.BoundRecord(kSecondSlot) == &second_body);
  const auto models = VS::Battle::Ai::CaptureLiveFrameModelInputs();
  const auto& model = models[kSecondSlot];
  if (!model) FAIL("secondary body must have navigation model inputs");
  CHECK(model->occupancy_radius == 321);
}

TEST_CASE("Room support capture retains a published gimmick component",
          "[field-actor-collision][field][query-context][issue-57]") {
  VS::Field::GimmickInstance object{};
  object.position_y = -128;
  const OwnedRoomCollisionFixture room;
  OwnedCollisionActorFixture fixture;
  VS::Actors::InvalidateLiveActorHandle(OwnedCollisionActorFixture::kSlot,
                                        &fixture.actor);
  VS::Battle::actors[OwnedCollisionActorFixture::kSlot] = nullptr;
  fixture.actor.model = reinterpret_cast<VS::Actors::ModelInstance*>(&object);
  fixture.Install(VS::Actors::ActorShape::kAuxiliary);
  VS::Field::gimmickInstances[OwnedCollisionActorFixture::kSlot] = &object;
  const OwnedRoomCollisionFixture restore_bindings;
  VS::Field::GimmickInstance foreign{};
  foreign.position_y = -384;
  VS::Field::gimmickInstances[OwnedCollisionActorFixture::kSlot] = &foreign;
  const auto inputs = VS::Field::CaptureLiveCollisionRoomInputs();
  CHECK(VS::Field::GimmickSupportHeight(inputs.gimmicks, 0, 0) ==
        GimmickSupport{.height = -256, .gimmick_index = 2});
}

TEST_CASE("Stack drop commits to the collision context's published body",
          "[field-actor-collision][field][query-context][issue-57]") {
  std::array<VS::Field::GimmickInstance, 2> objects{};
  const OwnedRoomCollisionFixture room;
  OwnedCollisionActorFixture fixture;
  for (auto& object : objects) {
    object.parent = 255;
    object.object_info.carrier = 255;
  }
  objects[0].position_y = 256;
  objects[1].position_y = 128;
  objects[1].object_info.stack_state = 2;
  VS::Field::gimmickInstances[3] = &objects[0];
  VS::Field::gimmickInstances[1] = &objects[1];
  fixture.model.instance.slot = OwnedCollisionActorFixture::kSlot;
  fixture.model.instance.position.vy = 256;
  const LiveCollisionFixture restore_bindings;
  VS::Actors::ActorRecord foreign{};
  VS::Actors::actorRecords[OwnedCollisionActorFixture::kSlot] = &foreign;
  CHECK(VS::Field::DropLiveUnsupportedGimmickStack(3));
  CHECK(fixture.model.instance.movement_mode == 3);
  CHECK(foreign.instance.movement_mode == 0);
}

TEST_CASE(
    "Platform searches keep depth and support results within their context",
    "[field-actor-collision][field][query-context][issue-57]") {
  VS::Field::CollisionRoomInputs room;
  room.platforms = VS::Field::MovingPlatformQueryInputs{
      .platforms = {{.x = 64 * 4096, .y = 64 * 4096, .z = 64 * 4096}},
      .bounce_offsets = {0}};
  room.platform_cells = std::vector<VS::Content::RoomTileCell>(1);
  const VS::Field::CollisionActorBindings bindings{
      .room_generation = VS::Field::LiveInteractionTargetDomain().generation};
  VS::Field::ActorCollisionContext first(room, bindings);
  VS::Field::ActorCollisionContext second(std::move(room), bindings);
  first.SetContactSearchDepth(65568);
  second.SetContactSearchDepth(128);
  CHECK(first.QueryPlatformContact({64, 0, 64}, 3).height == 0);
  CHECK(second.QueryPlatformContact({64, 0, 64}, 3).height == 32);
  CHECK(second.QueryPlatformContact({64, 0, 64}, 0) ==
        PlatformContactHeight{.height = -64, .supporting_layer = 2});
  CHECK(first.SupportingPlatform() == PlatformContactHeight{});
}

TEST_CASE(
    "A platform lookup does not consume another platform's invalid bounce",
    "[field-actor-collision][field][query-context][issue-57]") {
  VS::Field::CollisionRoomInputs room;
  room.platforms = VS::Field::MovingPlatformQueryInputs{
      .platforms = {{.y = 64 * 4096}, {.bounce_frame = 2}},
      .bounce_offsets = {0}};
  VS::Field::ActorCollisionContext queries(
      std::move(room),
      {.room_generation = VS::Field::LiveInteractionTargetDomain().generation});
  const auto contact = queries.VisiblePlatform(2);
  if (!contact) FAIL("valid platform must remain queryable");
  CHECK(contact->height == -64);
  CHECK_FALSE(queries.VisiblePlatform(3));
}

TEST_CASE("Collision contexts keep probe work across related samples only",
          "[field-actor-collision][field][live-binding][query-context]") {
  const LiveCollisionFixture fixture;
  auto first = VS::Field::CaptureLiveActorCollisionContext();
  first.Probe().position = {.x = 11, .y = 22, .z = 33, .w = 44};
  first.Probe().direction = 5;
  first.Probe().cell = Room(1, 2);
  auto second = VS::Field::CaptureLiveActorCollisionContext();

  CHECK(VS::Field::LiveSampleSupportHeightAt(first, 0, 0, 0, 0, 0, 1) ==
        VS::Field::kNoSupportHeight);
  CHECK(VS::Field::LiveSampleSupportHeightAt(second, 0, 0, 0, 0, 0, 1) ==
        VS::Field::kNoSupportHeight);
  CHECK(first.Probe().position ==
        MotionVector{.x = 11, .y = 22, .z = 33, .w = 44});
  CHECK(first.Probe().direction == 5);
  CHECK(first.Probe().cell == Room(1, 2));
  CHECK(second.Probe() == CollisionProbe{});
}

TEST_CASE("The probe cell word reads a missing or stale cell as absent",
          "[field-actor-collision][field][live-binding][issue-288]") {
  const LiveCollisionFixture fixture;
  auto queries = VS::Field::CaptureLiveActorCollisionContext();
  queries.Probe().cell = std::nullopt;
  CHECK(queries.ProbeCellWord() == VS::Field::kAbsentCellWord);
  queries.Probe().cell = Room(3, 3);
  CHECK(queries.ProbeCellWord() == VS::Field::kAbsentCellWord);
  CHECK(((VS::Field::kAbsentCellWord >> 5) & 1U) == 0);
  CHECK(((VS::Field::kAbsentCellWord >> 20) & 1U) == 0);
}

TEST_CASE("Wall repulsion of an actor's own root motion keeps the push",
          "[field-actor-collision][field][live-binding]") {
  const LiveCollisionFixture fixture;
  VS::Actors::ActorRecord record{};
  record.wall_contact = 1;
  record.platform_offset_x = 4;
  record.instance.root_motion = SVECTOR{10, 5, 7, 9};
  auto queries = VS::Field::CaptureLiveActorCollisionContext();
  queries.Samples().blocked = {0, 0, 0, 0, 0, 0, 1, 0};
  auto interleaved = VS::Field::CaptureLiveActorCollisionContext();
  interleaved.Samples().blocked[6] = 0;

  VS::Field::LiveApplyActorWallRepulsion(queries, &record,
                                         &record.instance.root_motion);
  CHECK(record.instance.root_motion.vx == -16);
  CHECK(record.instance.root_motion.vy == 5);
  CHECK(record.instance.root_motion.vz == 7);
  CHECK(record.instance.root_motion.pad == 9);
  CHECK(record.platform_offset_x == 0);
}

TEST_CASE("Terrain motion blocked by an overlap leaves the result unwritten",
          "[field-actor-collision][field][live-binding]") {
  const LiveCollisionFixture fixture;
  VS::Actors::ActorRecord mover{};
  mover.instance.position = SVECTOR{200, 0, 200, 0};
  mover.occupancy_radius = 32;
  mover.occupancy_height = 128;
  VS::Actors::ActorRecord other = mover;
  other.instance.position.vx = 230;
  VS::Actors::actorRecords[2] = &other;
  SVECTOR motion{8, 0, 0, 0};
  int result = 77;
  auto queries = VS::Field::CaptureLiveActorCollisionContext();

  CHECK(VS::Field::LiveResolveActorTerrainMotion(queries, &mover, &motion,
                                                 &result, 0) ==
        static_cast<int>(TerrainMotion::kBlocked));
  CHECK(result == 77);
  CHECK(motion.vx == 8);
}

TEST_CASE("Row 21 and 23 actor collision module entries are retired",
          "[field-actor-collision][field][redirect-binding]") {
  const auto symbols = VS::Content::ModuleSymbols();
  constexpr std::array<std::uint32_t, 20> kRetired{
      0x800A3C34U, 0x800A4494U, 0x800A46A4U, 0x800A6798U, 0x800A69B4U,
      0x800A6EE8U, 0x800A70DCU, 0x800A7524U, 0x800A76BCU, 0x800A8B34U,
      0x800A8E84U, 0x800A8FD4U, 0x800A9530U, 0x800F49F0U, 0x800F49F4U,
      0x800F49F8U, 0x800F49F9U, 0x800F4B00U, 0x800F4B08U, 0x800F4B0AU};
  for (const std::uint32_t address : kRetired) {
    CAPTURE(address);
    CHECK(VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                            address) == nullptr);
  }
}
