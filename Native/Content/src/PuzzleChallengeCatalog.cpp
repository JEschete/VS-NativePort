#include "Content/PuzzleChallengeCatalog.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/ZoneTables.hpp"
#include "Platform/Paths.hpp"

namespace VS::Content {
namespace {
constexpr std::string_view kZonesTable = "zones";
constexpr std::int64_t kSigned16Minimum =
    // NOLINTNEXTLINE(whitespace/indent_namespace): wrapped constant.
    std::numeric_limits<std::int16_t>::min();
constexpr std::int64_t kSigned16Maximum =
    // NOLINTNEXTLINE(whitespace/indent_namespace): wrapped constant.
    std::numeric_limits<std::int16_t>::max();
constexpr std::array kChallengeColumns{
    ColumnSpec{
        .name = "id",
        .type = ColumnType::kId,
        .references = {},
        .description = "Stable identity: challenge.<zone id>.<room id>."},
    ColumnSpec{.name = "zone",
               .type = ColumnType::kReference,
               .references = kZonesTable,
               .description = "The zone containing the puzzle room."},
    ColumnSpec{
        .name = "room",
        .type = ColumnType::kId,
        .references = {},
        .description = "The room in the zone's room table (zone-rooms)."},
    ColumnSpec{.name = "par_seconds",
               .minimum = kSigned16Minimum,
               .maximum = kSigned16Maximum,
               .references = {},
               .description =
                   "The signed 16-bit par time, in seconds, used by the "
                   "puzzle rank calculation."},
    ColumnSpec{.name = "rank_cap",
               .minimum = kSigned16Minimum,
               .maximum = kSigned16Maximum,
               .references = {},
               .description =
                   "The signed 16-bit rank offset applied at or under par."},
};
constexpr std::array<std::string_view, 1> kChallengeKey{"id"};
constexpr TableSpec kChallengesSpec{
    .name = "puzzle-challenges",
    .description =
        "Par times and rank offsets for cube-puzzle rooms, named by stable "
        "zone and room ids.",
    .columns = kChallengeColumns,
    .key = kChallengeKey,
};

enum ChallengeColumn : std::size_t {
  kIdColumn,
  kZoneColumn,
  kRoomColumn,
  kParColumn,
  kRankCapColumn,
};

std::size_t ColumnOf(const TableSpec& spec, std::string_view name) {
  const auto found = std::ranges::find(spec.columns, name, &ColumnSpec::name);
  return static_cast<std::size_t>(found - spec.columns.begin());
}

using ZoneNumbers = std::map<std::string, std::int64_t, std::less<>>;
using RoomSlots =
    // NOLINTNEXTLINE(whitespace/indent_namespace): wrapped type alias.
    std::map<std::pair<std::string, std::string>, std::int64_t, std::less<>>;

struct CatalogRows {
  std::span<const TableRow> challenges;
  std::span<const TableRow> zones;
  std::span<const TableRow> rooms;
};

std::expected<PuzzleChallengeCatalog, std::string> FromRows(
    const CatalogRows& rows) {
  const TableSpec& zones_spec = ZoneTableSpec(ZoneTable::kZones);
  const std::size_t zone_id = ColumnOf(zones_spec, "id");
  const std::size_t legacy_zone = ColumnOf(zones_spec, "legacy_zone");
  ZoneNumbers zones_by_id;
  std::map<std::int64_t, std::string> zone_ids_by_number;
  for (const auto& row : rows.zones) {
    zones_by_id.emplace(row.cells[zone_id], row.values[legacy_zone]);
    if (const auto [existing, inserted] = zone_ids_by_number.emplace(
            row.values[legacy_zone], row.cells[zone_id]);
        !inserted) {
      return std::unexpected(
          CellError(row.source, row.line, "legacy_zone",
                    std::format("duplicates zone {} from another zones row",
                                existing->second)));
    }
  }

  const TableSpec& rooms_spec = ZoneTableSpec(ZoneTable::kRooms);
  const std::size_t room_zone = ColumnOf(rooms_spec, "zone");
  const std::size_t room_slot = ColumnOf(rooms_spec, "slot");
  const std::size_t room_id = ColumnOf(rooms_spec, "room");
  RoomSlots slots;
  for (const auto& row : rows.rooms) {
    slots.emplace(std::pair{row.cells[room_zone], row.cells[room_id]},
                  row.values[room_slot]);
  }

  PuzzleChallengeCatalog catalog;
  std::set<std::pair<std::string, std::string>> assigned_rooms;
  for (const auto& row : rows.challenges) {
    const std::string& zone = row.cells[kZoneColumn];
    const std::string& room = row.cells[kRoomColumn];
    const std::string expected_id = PuzzleChallengeIdentity(zone, room);
    if (expected_id.empty() || row.cells[kIdColumn] != expected_id) {
      return std::unexpected(CellError(
          row.source, row.line, "id",
          std::format("must be the stable identity '{}'", expected_id)));
    }
    const auto number = zones_by_id.find(zone);
    if (number == zones_by_id.end()) {
      return std::unexpected(
          CellError(row.source, row.line, "zone",
                    std::format("'{}' names no row of zones", zone)));
    }
    const auto slot = slots.find(std::pair{zone, room});
    if (slot == slots.end()) {
      return std::unexpected(
          CellError(row.source, row.line, "room",
                    std::format("{} is not in {}'s room table (zone-rooms)",
                                room, zone)));
    }
    if (slot->second < 0 || slot->second >= kSigned16Maximum) {
      return std::unexpected(CellError(
          row.source, row.line, "room",
          std::format("{} is in slot {}; its 1-based map id does not fit a "
                      "signed 16-bit value",
                      room, slot->second)));
    }
    if (!assigned_rooms.emplace(zone, room).second) {
      return std::unexpected(
          CellError(row.source, row.line, "room",
                    std::format("{} already has a puzzle challenge", room)));
    }
    catalog.challenges.push_back(
        {.id = row.cells[kIdColumn],
         .zone = zone,
         .room = room,
         .legacy_zone = static_cast<std::int16_t>(number->second),
         .legacy_map_id = static_cast<std::int16_t>(slot->second + 1),
         .par_seconds = static_cast<std::int16_t>(row.values[kParColumn]),
         .rank_cap = static_cast<std::int16_t>(row.values[kRankCapColumn])});
  }
  return catalog;
}
}  // namespace

const PuzzleChallenge* PuzzleChallengeCatalog::Find(
    std::int16_t legacy_zone, std::int16_t legacy_map_id) const {
  const auto found = std::ranges::find_if(
      challenges, [legacy_zone, legacy_map_id](const PuzzleChallenge& entry) {
        return entry.legacy_zone == legacy_zone &&
               entry.legacy_map_id == legacy_map_id;
      });
  return found == challenges.end() ? nullptr : &*found;
}

const TableSpec& PuzzleChallengesSpec() { return kChallengesSpec; }

std::vector<CatalogTableSource> PuzzleChallengeCatalogSources() {
  return {{ZoneTableSpec(ZoneTable::kZones),
           Platform::Utf8Path(ZoneTablePath(ZoneTable::kZones))},
          {ZoneTableSpec(ZoneTable::kRooms),
           Platform::Utf8Path(ZoneTablePath(ZoneTable::kRooms))},
          {kChallengesSpec, Platform::Utf8Path(kPuzzleChallengePath)}};
}

std::string PuzzleChallengeIdentity(std::string_view zone,
                                    std::string_view room) {
  constexpr std::string_view kZonePrefix = "zone.";
  constexpr std::string_view kRoomPrefix = "room.";
  if (!zone.starts_with(kZonePrefix) || !room.starts_with(kRoomPrefix) ||
      zone.size() == kZonePrefix.size() || room.size() == kRoomPrefix.size()) {
    return {};
  }
  return std::format("challenge.{}.{}", zone.substr(kZonePrefix.size()),
                     room.substr(kRoomPrefix.size()));
}

std::string FormatPuzzleChallenges(const PuzzleChallengeCatalog& catalog) {
  std::vector<std::vector<std::string>> rows{
      {"id", "zone", "room", "par_seconds", "rank_cap"}};
  for (const auto& challenge : catalog.challenges) {
    rows.push_back({challenge.id, challenge.zone, challenge.room,
                    std::to_string(challenge.par_seconds),
                    std::to_string(challenge.rank_cap)});
  }
  return FormatCsv(rows);
}

std::expected<PuzzleChallengeCatalog, std::string> ParsePuzzleChallengeCatalog(
    const PuzzleChallengeTexts& texts) {
  auto challenges =
      ReadTable(kChallengesSpec, texts.challenges, kPuzzleChallengePath);
  if (!challenges) return std::unexpected(challenges.error());
  auto zones = ReadTable(ZoneTableSpec(ZoneTable::kZones), texts.zones,
                         ZoneTablePath(ZoneTable::kZones));
  if (!zones) return std::unexpected(zones.error());
  auto rooms = ReadTable(ZoneTableSpec(ZoneTable::kRooms), texts.rooms,
                         ZoneTablePath(ZoneTable::kRooms));
  if (!rooms) return std::unexpected(rooms.error());
  return FromRows({*challenges, *zones, *rooms});
}

std::expected<PuzzleChallengeCatalog, std::string> LoadPuzzleChallengeCatalog(
    const CatalogDatabase& database) {
  auto challenges = database.Read(kChallengesSpec);
  if (!challenges) return std::unexpected(challenges.error());
  auto zones = database.Read(ZoneTableSpec(ZoneTable::kZones));
  if (!zones) return std::unexpected(zones.error());
  auto rooms = database.Read(ZoneTableSpec(ZoneTable::kRooms));
  if (!rooms) return std::unexpected(rooms.error());
  return FromRows({*challenges, *zones, *rooms});
}
}  // namespace VS::Content
