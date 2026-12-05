// Hand-maintained tests for the typed collision height sampler (#247).
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/ModuleData.hpp"
#include "Content/RoomNavigation.hpp"
#include "Content/RoomNavigationCodec.hpp"
#include "Field/CollisionMap.hpp"
#include "Field/CollisionSampling.hpp"
#include "Field/RoomLoading.hpp"
#include "TestSupport/RoomInstances.hpp"

namespace {
using VS::Content::RoomCollision;
using VS::Field::CollisionHeightMap;

// A 1x1 map: header, floor and ceiling descriptors, then two 4x4 patterns.
struct OneTileMap {
  static constexpr std::size_t kPatterns = 8 + 2 * 2;
  std::array<std::byte, kPatterns + std::size_t{2} * 16> bytes{};

  OneTileMap() {
    const std::array<std::int16_t, 4> header{1, 1, 0, 1};
    std::memcpy(bytes.data(), header.data(), sizeof header);
    const std::uint16_t ceiling = 0x1001;
    std::memcpy(bytes.data() + 10, &ceiling, sizeof ceiling);
    bytes[kPatterns + 5] = std::byte{0x83};
    bytes[kPatterns + 16] = std::byte{0x05};
  }
};

// OneTileMap's decoded samples as records: floor sample (1, 1) holds 0x83 and
// the ceiling's descriptor adds 8 to its pattern (5 at sample 0).
RoomCollision OneTileRecords() {
  RoomCollision collision = VS::test_support::FlatCollision(1, 1, 0, 0, 8);
  collision.floor[5] = 0x83;
  collision.ceiling[0] = 13;
  return collision;
}

// A 3x2 grid with a distinct sample at each place, some marked no surface.
RoomCollision MixedRecords() {
  RoomCollision collision = VS::test_support::FlatCollision(3, 2, -20, 0, 0);
  for (std::size_t index = 0; index < collision.floor.size(); ++index) {
    collision.floor[index] = static_cast<std::uint8_t>((index * 7) % 0x80);
    collision.ceiling[index] = static_cast<std::uint8_t>(
        ((index * 5) % 0x40) | (index % 9 == 0 ? 0x80 : 0));
  }
  return collision;
}

CollisionHeightMap Built(const RoomCollision& collision) {
  auto map = CollisionHeightMap::FromRecords(collision);
  if (!map) FAIL(map.error());
  return std::move(*map);
}

// The records as the room file stores them, after the loader replaces the
// pattern count with the tile count (ResolveCollisionCellCount).
std::vector<std::byte> LoadedBytes(const RoomCollision& collision) {
  auto bytes = VS::Content::room_navigation::CanonicalCollision(collision);
  if (!bytes) FAIL(bytes.error());
  REQUIRE(VS::Field::ResolveCollisionCellCount(*bytes));
  return std::move(*bytes);
}

void CheckSamples(const CollisionHeightMap& decoded,
                  std::span<const std::byte> source, int width, int height) {
  for (int z = -1; z <= height * 4; ++z) {
    for (std::uint32_t x = 0; x <= static_cast<std::uint32_t>(width * 4); ++x) {
      CHECK(decoded.Sample(x, z, VS::Field::kCollisionFloorLayer) ==
            VS::Field::SampleCollisionHeightCode(
                source, x, z, VS::Field::kCollisionFloorLayer));
      CHECK(decoded.Sample(x, z, VS::Field::kCollisionCeilingLayer) ==
            VS::Field::SampleCollisionHeightCode(
                source, x, z, VS::Field::kCollisionCeilingLayer));
    }
  }
}
}  // namespace

TEST_CASE("Collision samples decode floor and ceiling patterns from bytes",
          "[collision][room][collision-sampling]") {
  const OneTileMap map;
  using VS::Field::SampleCollisionHeightCode;
  CHECK(SampleCollisionHeightCode(map.bytes, 1, 1,
                                  VS::Field::kCollisionFloorLayer) == 0x83);
  CHECK(SampleCollisionHeightCode(map.bytes, 0, 0,
                                  VS::Field::kCollisionCeilingLayer) == 13);
  CHECK(SampleCollisionHeightCode(map.bytes, 4, 0, 0) ==
        VS::Field::kCollisionHeightInvalid);
  CHECK(SampleCollisionHeightCode(map.bytes, 0, 0, -1) ==
        VS::Field::kCollisionHeightInvalid);
  CHECK(SampleCollisionHeightCode(std::span(map.bytes).first(20), 0, 0, 1) ==
        VS::Field::kCollisionHeightInvalid);
}

TEST_CASE("The promoted collision sampler has no original module address",
          "[collision][room][collision-sampling]") {
  const auto symbols = VS::Content::ModuleSymbols();
  CHECK(VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                          0x80099514u) == nullptr);
}

TEST_CASE("Collision heights from records match the room file's samples",
          "[collision][collision-sampling][query-context][issue-57]") {
  const OneTileMap single;
  CheckSamples(Built(OneTileRecords()), single.bytes, 1, 1);
  const RoomCollision mixed = MixedRecords();
  const CollisionHeightMap decoded = Built(mixed);
  REQUIRE(decoded.Header().has_value());
  const VS::Field::CollisionMapHeader header =
      decoded.Header().value_or(VS::Field::CollisionMapHeader{});
  CHECK(header.width == 3);
  CHECK(header.height == 2);
  CHECK(header.height_origin == -20);
  CHECK(header.cell_count == 6);
  CheckSamples(decoded, LoadedBytes(mixed), 3, 2);
  CHECK(decoded.Sample(0, 0, 2) == VS::Field::kCollisionHeightInvalid);
}

TEST_CASE("Owned collision heights keep independent records",
          "[collision][collision-sampling][query-context][issue-57]") {
  RoomCollision source = OneTileRecords();
  const auto first = Built(source);
  source.floor[5] = 7;
  const auto second = Built(source);
  source = RoomCollision{};
  CHECK(first.Sample(1, 1, 0) == 0x83);
  CHECK(second.Sample(1, 1, 0) == 7);
  CHECK(first.Sample(0, 0, 1) == 13);
  CHECK(first.FloorHeight(32, 32) == -48);
  CHECK(second.FloorHeight(32, 32) == 32656);
  CHECK(first.SmoothFloorHeight(33, 31) == 32746);
  CHECK(first.CeilingHeight(0, 0) == 32560);
}

TEST_CASE("A room without collision has no heights",
          "[collision][collision-sampling][query-context][issue-57]") {
  const CollisionHeightMap absent;
  CHECK_FALSE(absent.Header().has_value());
  CHECK(absent.Sample(0, 0, 0) == VS::Field::kCollisionHeightInvalid);
  CHECK(absent.FloorHeight(0, 0) == VS::Field::kMissingFloorHeight);
  CHECK(absent.SmoothFloorHeight(0, 0) == VS::Field::kMissingFloorHeight);
  CHECK(absent.CeilingHeight(0, 0) == 0);
}

TEST_CASE("Collision heights refuse records the runtime grid cannot hold",
          "[collision][collision-sampling][query-context][issue-57]") {
  CHECK_FALSE(CollisionHeightMap::FromRecords(RoomCollision{}));
  RoomCollision short_floor = OneTileRecords();
  short_floor.floor.pop_back();
  CHECK_FALSE(CollisionHeightMap::FromRecords(short_floor));
  RoomCollision long_ceiling = OneTileRecords();
  long_ceiling.ceiling.push_back(0);
  CHECK_FALSE(CollisionHeightMap::FromRecords(long_ceiling));
  RoomCollision deep = OneTileRecords();
  deep.height_origin = INT16_MAX + 1;
  CHECK_FALSE(CollisionHeightMap::FromRecords(deep));
  RoomCollision wide = OneTileRecords();
  wide.columns = 0x10000;
  CHECK_FALSE(CollisionHeightMap::FromRecords(wide));
}
