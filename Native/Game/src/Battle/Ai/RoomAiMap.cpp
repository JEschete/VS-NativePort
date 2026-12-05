// Hand-maintained (tools/port/owned.csv).
#include "Battle/Ai/RoomAiMap.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <expected>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "Battle/Ai/TileHeightSampling.hpp"
#include "Content/RoomNavigation.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/Math/Distance.hpp"

namespace VS::Battle::Ai {
namespace {
constexpr int kHeightFractionBits = 6;
constexpr int kStoredHeightMask = 0x3FF;
constexpr unsigned kTrapFlag100 = 0x100;
constexpr unsigned kTrapFlag200 = 0x200;
constexpr std::uint32_t kRouteAreas = 16;
constexpr std::uint32_t kLinksPerPlatform = 2;
constexpr std::uint32_t kLinkedPlatforms = 4;
constexpr std::uint32_t kByteMax = 0xFF;
static_assert(std::size_t{kRouteAreas} * kRouteAreas == kRouteWordCount);
static_assert(std::size_t{kLinkedPlatforms} * kLinksPerPlatform * 2 ==
              kRouteGateEndCount);

bool ExtentFits(const RoomCollisionExtent& extent) {
  return extent.width >= 0 && extent.width <= kRoomGridSide &&
         extent.height >= 0 && extent.height <= kRoomGridSide;
}

bool FitsByte(std::int32_t value) {
  return value >= 0 && static_cast<std::uint32_t>(value) <= kByteMax;
}

bool OnGrid(const Content::RoomTile& tile) {
  return tile.x >= 0 && tile.x < kNavigationGridSide && tile.z >= 0 &&
         tile.z < kNavigationGridSide;
}

std::expected<void, std::string> FillSlots(
    const Content::RoomAiWaypointSlots& slots, std::span<std::uint16_t> words,
    std::string_view where) {
  if (slots.size() > words.size()) {
    return std::unexpected(std::format("ai {}: {} slots; the runtime holds {}",
                                       where, slots.size(), words.size()));
  }
  for (std::size_t slot = 0; slot < slots.size(); ++slot) {
    if (!slots[slot]) continue;
    const auto word = Content::RoomAiWaypointWord(*slots[slot]);
    if (!word) {
      return std::unexpected(
          std::format("ai {} slot {}: {}", where, slot, word.error()));
    }
    words[slot] = *word;
  }
  return {};
}

// Why the runtime settings cannot hold the record's, or nothing.
std::optional<std::string> SettingsRefusal(
    const Content::RoomAiNavigation& ai) {
  const Content::RoomCameraBounds& bounds = ai.bounds;
  if (!FitsByte(bounds.min.x) || !FitsByte(bounds.min.z) ||
      !FitsByte(bounds.max.x) || !FitsByte(bounds.max.z)) {
    return std::format("ai bounds ({}, {})-({}, {}) are outside 0 to 255",
                       bounds.min.x, bounds.min.z, bounds.max.x, bounds.max.z);
  }
  if (ai.default_action_delay > kByteMax || ai.engagement_limit > kByteMax) {
    return std::format("ai action delay {} or engagement limit {} is past 255",
                       ai.default_action_delay, ai.engagement_limit);
  }
  return std::nullopt;
}

std::uint16_t TileFlags(const RoomAiSource& source,
                        Core::Math::TileCoordinate tile, std::uint32_t cell) {
  unsigned flags = DecodeCollisionFlags(cell);
  const Content::RoomTrapAiMark mark = source.trap_ai_mark
                                           ? source.trap_ai_mark(tile)
                                           : Content::RoomTrapAiMark::kNone;
  if (mark == Content::RoomTrapAiMark::kFlag100) {
    flags |= kTrapFlag100;
  } else if (mark == Content::RoomTrapAiMark::kFlag200) {
    flags |= kTrapFlag200;
  }
  return static_cast<std::uint16_t>(flags);
}
}  // namespace

std::expected<RoomAiTables, std::string> BuildRoomAiTables(
    const Content::RoomAiNavigation& ai) {
  RoomAiTables tables;
  for (const Content::RoomAiRoute& route : ai.routes) {
    const auto word = Content::RoomAiRouteWord(route);
    if (!word) return std::unexpected(word.error());
    tables.routes[(route.from_area * kRouteAreas) + route.to_area] = *word;
  }
  if (ai.patrol_routes.size() > kRoomPatrolRows) {
    return std::unexpected(
        std::format("ai: {} patrol routes; the runtime holds {}",
                    ai.patrol_routes.size(), kRoomPatrolRows));
  }
  for (std::size_t row = 0; row < ai.patrol_routes.size(); ++row) {
    if (auto filled = FillSlots(
            ai.patrol_routes[row],
            std::span(tables.patrol_routes)
                .subspan(row * kPatrolWaypointsPerRow, kPatrolWaypointsPerRow),
            std::format("patrol route {}", row));
        !filled) {
      return std::unexpected(filled.error());
    }
  }
  if (auto filled =
          FillSlots(ai.room_waypoints, tables.waypoints, "room waypoints");
      !filled) {
    return std::unexpected(filled.error());
  }
  for (const Content::RoomAiPlatformLink& link : ai.platform_links) {
    if (link.link >= kLinksPerPlatform || link.platform >= kLinkedPlatforms ||
        !OnGrid(link.ground) || !OnGrid(link.deck)) {
      return std::unexpected(std::format(
          "ai platform link {}.{}: the runtime holds links 0 and 1 of "
          "platforms 0 to 3 with tiles on the 32-tile grid",
          link.platform, link.link));
    }
    const std::size_t end =
        static_cast<std::size_t>((link.platform * kLinksPerPlatform) +
                                 link.link) *
        2;
    tables.gate_ends[end] = {.x = static_cast<std::uint8_t>(link.ground.x),
                             .z = static_cast<std::uint8_t>(link.ground.z)};
    tables.gate_ends[end + 1] = {.x = static_cast<std::uint8_t>(link.deck.x),
                                 .z = static_cast<std::uint8_t>(link.deck.z)};
  }
  tables.blocked_directions = ai.blocked_directions;
  return tables;
}

std::uint16_t DecodeCollisionFlags(std::uint32_t cell) noexcept {
  struct Field {
    unsigned shift;
    unsigned output_mask;
  };
  static constexpr std::array<Field, 6> kFields{{{23, 0x1F},
                                                 {12, 0x20},
                                                 {22, 0x40},
                                                 {20, 0x800},
                                                 {18, 0x1000},
                                                 {16, 0x2000}}};
  unsigned flags = 0;
  for (const Field& field : kFields) {
    flags |= (cell >> field.shift) & field.output_mask;
  }
  return static_cast<std::uint16_t>(flags);
}

// decomp: BATTLE.PRG func_800E6F9C (src/BATTLE/BATTLE.PRG/7CD68.c:338), the
// map-building half.
std::optional<RoomAiGrid> BuildRoomAiMap(const RoomAiSource& source) {
  if (source.collision_extent && !ExtentFits(*source.collision_extent)) {
    VS::Core::Errorf("ai", "Invalid room AI collision extent: %dx%d",
                     source.collision_extent->width,
                     source.collision_extent->height);
    return std::nullopt;
  }
  std::optional<RoomAiTables> navigation;
  if (source.ai) {
    if (const auto refusal = SettingsRefusal(*source.ai)) {
      VS::Core::Errorf("ai", "Invalid room AI settings: %s", refusal->c_str());
      return std::nullopt;
    }
    auto tables = BuildRoomAiTables(*source.ai);
    if (!tables) {
      VS::Core::Errorf("ai", "Invalid room AI navigation: %s",
                       tables.error().c_str());
      return std::nullopt;
    }
    navigation = std::move(*tables);
  }
  std::optional<RoomAiGrid> result{std::in_place};
  RoomAiGrid& grid = *result;
  RoomAiSettings& settings = grid.settings;
  if (source.collision_extent) {
    settings.max_tile_x =
        static_cast<std::uint8_t>(source.collision_extent->width);
    settings.max_tile_z =
        static_cast<std::uint8_t>(source.collision_extent->height);
  }
  settings.collision_extent[0] = settings.max_tile_x;
  settings.collision_extent[1] = settings.max_tile_z;
  if (source.environment_parameter) {
    settings.flight_ceiling =
        -*source.environment_parameter * (1 << kHeightFractionBits);
  }
  for (int tile_z = 0; tile_z < kRoomGridSide; ++tile_z) {
    for (int tile_x = 0; tile_x < kRoomGridSide; ++tile_x) {
      const Core::Math::TileCoordinate tile{static_cast<std::uint8_t>(tile_x),
                                            static_cast<std::uint8_t>(tile_z)};
      std::uint16_t& flags = grid.flags[static_cast<std::size_t>(tile_z)]
                                       [static_cast<std::size_t>(tile_x)];
      const std::optional<std::uint32_t> cell =
          source.collision_cell ? source.collision_cell(tile) : std::nullopt;
      if (!cell) {
        flags = kBlockedTileFlag;
        continue;
      }
      flags = TileFlags(source, tile, *cell);
      grid.heights[static_cast<std::size_t>(tile_z)]
                  [static_cast<std::size_t>(tile_x)] =
          static_cast<std::uint16_t>(
              (SampleAiTileGroundHeight(source.floor_height, tile) >>
               kHeightFractionBits) &
              kStoredHeightMask);
    }
  }
  if (source.ai) {
    const Content::RoomAiNavigation& ai = *source.ai;
    settings.max_tile_x = static_cast<std::uint8_t>(ai.bounds.max.x);
    settings.max_tile_z = static_cast<std::uint8_t>(ai.bounds.max.z);
    settings.min_tile_x = static_cast<std::uint8_t>(ai.bounds.min.x);
    settings.min_tile_z = static_cast<std::uint8_t>(ai.bounds.min.z);
    settings.default_action_delay =
        static_cast<std::uint8_t>(ai.default_action_delay);
    settings.allows_non_spell_actions = ai.allows_non_spell_actions;
    settings.engagement_limit = static_cast<std::uint8_t>(ai.engagement_limit);
  }
  grid.navigation = std::move(navigation);
  return result;
}

// decomp: BATTLE.PRG func_800E6F9C (src/BATTLE/BATTLE.PRG/7CD68.c:338).
void InitializeRoomAiMap(RoomAiRuntime& runtime) {
  const std::optional<RoomAiGrid> grid = BuildRoomAiMap(runtime.CurrentRoom());
  if (!grid) {
    VS::Core::Errorf("ai", "Room AI initialization rejected the room");
    std::abort();
  }
  runtime.PublishRoomAiMap(*grid);
  // Actor creation can query terrain before the first AI update.
  runtime.RefreshDerivedRoomState();
}

// decomp: BATTLE.PRG func_800E6158 (src/BATTLE/BATTLE.PRG/7CD68.c:340).
void InitializeRoomNavigation(RoomAiRuntime& runtime) {
  InitializeRoomAiMap(runtime);
}

// decomp: BATTLE.PRG func_800E6F1C (src/BATTLE/BATTLE.PRG/6E4CCPrivate.h:80).
void FreeRoomAiState(RoomAiRuntime& runtime) {
  runtime.FreeActorAiStates();
  runtime.ReleaseRoomAiMap();
}
}  // namespace VS::Battle::Ai
