#include "Content/FieldLocationCatalog.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "Content/ZoneTables.hpp"
#include "Platform/Paths.hpp"

namespace VS::Content {
namespace {
constexpr std::uint32_t kPercent = 100;
constexpr std::string_view kLocationKind = "location";
constexpr std::string_view kZoneNumberPrefix = "zone.map.zone";
constexpr std::string_view kZonesTable = "zones";
constexpr auto kLastLocation = static_cast<std::int64_t>(kFieldLocationCount);

constexpr std::array<EnumValue, 2> kCompletion{{
    {0, "not-counted"},
    {1, "counted"},
}};

enum LocationColumn : std::uint8_t {
  kIdColumn,
  kLocationColumn,
  kZoneColumn,
  kRoomColumn,
  kCompletionColumn,
};
constexpr std::array kLocationColumns{
    ColumnSpec{.name = "id",
               .type = ColumnType::kId,
               .references = {},
               .description = "Semantic identity: location.<the room id "
                              "without its kind>."},
    ColumnSpec{.name = "location",
               .minimum = 0,
               .maximum = kLastLocation - 1,
               .references = {},
               .description =
                   "The location number doors, teleports and events name, "
                   "and the bit of the save's visited-room flags that "
                   "records the room. Unique; a number without a row leads "
                   "nowhere."},
    ColumnSpec{.name = "zone",
               .type = ColumnType::kReference,
               .references = kZonesTable,
               .description =
                   "The zone the location leads to; its id must end in its "
                   "zone number (zone.map.zone009 is 9, at most 255)."},
    ColumnSpec{.name = "room",
               .type = ColumnType::kId,
               .references = {},
               .description =
                   "The room the location leads to: a room of the zone's "
                   "room table (zone-rooms) in a slot of at most 255. No two "
                   "locations lead to the same room."},
    EnumColumn("map_completion", kCompletion,
               "Whether visiting the location counts toward map "
               "completion: the percentage is the counted locations visited "
               "times 100 over the number counted."),
};
constexpr std::array<std::string_view, 1> kLocationKey{"id"};
constexpr TableSpec kLocationsSpec = {
    .name = "field-locations",
    .description =
        "The room each field location number leads to and whether it "
        "counts toward map completion.",
    .columns = kLocationColumns,
    .key = kLocationKey,
};

std::size_t ColumnOf(const TableSpec& spec, std::string_view name) {
  const auto found = std::ranges::find(spec.columns, name, &ColumnSpec::name);
  return static_cast<std::size_t>(found - spec.columns.begin());
}

// Each zone's rooms: (zone id, room id) to its slot.
using RoomSlots =
    // NOLINTNEXTLINE(whitespace/indent_namespace): wrapped type alias.
    std::map<std::pair<std::string, std::string>, std::int64_t, std::less<>>;

RoomSlots SlotsOf(std::span<const TableRow> rooms) {
  const TableSpec& spec = ZoneTableSpec(ZoneTable::kRooms);
  const std::size_t zone = ColumnOf(spec, "zone");
  const std::size_t slot = ColumnOf(spec, "slot");
  const std::size_t room = ColumnOf(spec, "room");
  RoomSlots slots;
  for (const auto& row : rooms) {
    slots.emplace(std::pair{row.cells[zone], row.cells[room]},
                  row.values[slot]);
  }
  return slots;
}

std::set<std::string, std::less<>> ZoneIdsOf(std::span<const TableRow> zones) {
  const std::size_t id = ColumnOf(ZoneTableSpec(ZoneTable::kZones), "id");
  std::set<std::string, std::less<>> ids;
  for (const auto& row : zones) ids.insert(row.cells[id]);
  return ids;
}

struct CatalogRows {
  std::span<const TableRow> locations;
  std::span<const TableRow> zones;
  std::span<const TableRow> rooms;
};

std::expected<FieldLocation, std::string> LocationFrom(
    const TableRow& row, const std::set<std::string, std::less<>>& zones,
    const RoomSlots& slots) {
  FieldLocation location{
      .id = row.cells[kIdColumn],
      .location = static_cast<std::uint16_t>(row.values[kLocationColumn]),
      .zone = row.cells[kZoneColumn],
      .room = row.cells[kRoomColumn],
      .zone_number = 0,
      .room_slot = 0,
      .counted = row.values[kCompletionColumn] != 0};
  if (!zones.contains(location.zone)) {
    return std::unexpected(
        CellError(row.source, row.line, "zone",
                  std::format("'{}' names no row of zones", location.zone)));
  }
  const auto number = FieldZoneNumber(location.zone);
  if (!number) {
    return std::unexpected(CellError(
        row.source, row.line, "zone",
        std::format("{} has no zone number of at most {} (zone.map.zoneNNN)",
                    location.zone, kFieldLocationByteLimit)));
  }
  location.zone_number = *number;
  const auto slot = slots.find(std::pair{location.zone, location.room});
  if (slot == slots.end()) {
    return std::unexpected(
        CellError(row.source, row.line, "room",
                  std::format("{} is not in {}'s room table (zone-rooms)",
                              location.room, location.zone)));
  }
  if (slot->second < 0 || slot->second > kFieldLocationByteLimit) {
    return std::unexpected(CellError(
        row.source, row.line, "room",
        std::format("{} is in slot {}; a location holds slots up to {}",
                    location.room, slot->second, kFieldLocationByteLimit)));
  }
  location.room_slot = static_cast<std::uint8_t>(slot->second);
  return location;
}

std::expected<FieldLocationCatalog, std::string> FromRows(
    const CatalogRows& rows) {
  const auto zones = ZoneIdsOf(rows.zones);
  const RoomSlots slots = SlotsOf(rows.rooms);
  FieldLocationCatalog catalog;
  std::map<std::uint16_t, std::size_t> numbers;
  std::map<std::pair<std::string, std::string>, std::size_t> rooms;
  for (const auto& row : rows.locations) {
    auto location = LocationFrom(row, zones, slots);
    if (!location) return std::unexpected(location.error());
    if (const auto [found, added] =
            numbers.emplace(location->location, row.line);
        !added) {
      return std::unexpected(
          CellError(row.source, row.line, "location",
                    std::format("{} repeats the location of line {}",
                                location->location, found->second)));
    }
    if (const auto [found, added] =
            rooms.emplace(std::pair{location->zone, location->room}, row.line);
        !added) {
      return std::unexpected(
          CellError(row.source, row.line, "room",
                    std::format("{} is already the room of line {}",
                                location->room, found->second)));
    }
    catalog.locations.push_back(std::move(*location));
  }
  std::ranges::sort(catalog.locations, {}, &FieldLocation::location);
  return catalog;
}
}  // namespace

std::uint32_t CountableRooms::CountVisited(
    std::span<const std::uint32_t> visited) const noexcept {
  const std::size_t words = std::min(visited.size(), bits.size());
  std::uint32_t count = 0;
  for (std::size_t word = 0; word < words; ++word) {
    count +=
        static_cast<std::uint32_t>(std::popcount(visited[word] & bits[word]));
  }
  return count;
}

std::uint32_t CountableRooms::Percent(std::uint32_t count) const noexcept {
  if (total == 0) return 0;
  return (count * kPercent) / total;
}

bool CountableRooms::Complete(std::uint32_t count) const noexcept {
  return total != 0 && count >= total;
}

const FieldLocation* FieldLocationCatalog::Find(std::size_t location) const {
  const auto found = std::ranges::lower_bound(
      locations, location, {},
      [](const FieldLocation& entry) { return std::size_t{entry.location}; });
  return found != locations.end() && found->location == location ? &*found
                                                                 : nullptr;
}

std::optional<std::uint16_t> FieldLocationCatalog::LocationOf(
    std::uint32_t zone_number, std::uint32_t room_slot) const {
  for (const auto& entry : locations) {
    if (entry.zone_number == zone_number && entry.room_slot == room_slot) {
      return entry.location;
    }
  }
  return std::nullopt;
}

CountableRooms FieldLocationCatalog::Countable() const {
  CountableRooms countable;
  for (const auto& entry : locations) {
    if (!entry.counted) continue;
    countable.bits.at(entry.location / kFieldLocationWordBits) |=
        1U << (entry.location % kFieldLocationWordBits);
    ++countable.total;
  }
  return countable;
}

const TableSpec& FieldLocationsSpec() { return kLocationsSpec; }

std::vector<CatalogTableSource> FieldLocationCatalogSources() {
  return {{ZoneTableSpec(ZoneTable::kZones),
           Platform::Utf8Path(ZoneTablePath(ZoneTable::kZones))},
          {ZoneTableSpec(ZoneTable::kRooms),
           Platform::Utf8Path(ZoneTablePath(ZoneTable::kRooms))},
          {kLocationsSpec, Platform::Utf8Path(kFieldLocationsPath)}};
}

std::string FieldLocationIdentity(std::string_view room) {
  const auto dot = room.find('.');
  return std::string(kLocationKind) +
         std::string(dot == std::string_view::npos ? room : room.substr(dot));
}

std::optional<std::uint8_t> FieldZoneNumber(std::string_view zone) {
  if (!zone.starts_with(kZoneNumberPrefix)) return std::nullopt;
  const std::string_view digits = zone.substr(kZoneNumberPrefix.size());
  const auto is_digit = [](char c) { return c >= '0' && c <= '9'; };
  if (digits.empty() || !std::ranges::all_of(digits, is_digit)) {
    return std::nullopt;
  }
  std::uint32_t number = 0;
  const auto [end, error] =
      std::from_chars(digits.data(), digits.data() + digits.size(), number);
  if (error != std::errc() || end != digits.data() + digits.size() ||
      number > kFieldLocationByteLimit) {
    return std::nullopt;
  }
  return static_cast<std::uint8_t>(number);
}

std::string FormatFieldLocations(const FieldLocationCatalog& catalog) {
  std::vector<std::vector<std::string>> rows{
      {"id", "display_name", "location", "zone", "room", "map_completion"}};
  for (const auto& entry : catalog.locations) {
    rows.push_back({entry.id,
                    std::format("Location {} (zone {} room {})", entry.location,
                                entry.zone_number, entry.room_slot),
                    std::to_string(entry.location), entry.zone, entry.room,
                    std::string(kCompletion.at(entry.counted ? 1 : 0).name)});
  }
  return FormatCsv(rows);
}

std::expected<FieldLocationCatalog, std::string> ParseFieldLocationCatalog(
    const FieldLocationTexts& texts) {
  auto locations =
      ReadTable(kLocationsSpec, texts.locations, kFieldLocationsPath);
  if (!locations) return std::unexpected(locations.error());
  auto zones = ReadTable(ZoneTableSpec(ZoneTable::kZones), texts.zones,
                         ZoneTablePath(ZoneTable::kZones));
  if (!zones) return std::unexpected(zones.error());
  auto rooms = ReadTable(ZoneTableSpec(ZoneTable::kRooms), texts.rooms,
                         ZoneTablePath(ZoneTable::kRooms));
  if (!rooms) return std::unexpected(rooms.error());
  return FromRows({*locations, *zones, *rooms});
}

std::expected<FieldLocationCatalog, std::string> LoadFieldLocationCatalog(
    const CatalogDatabase& database) {
  auto locations = database.Read(kLocationsSpec);
  if (!locations) return std::unexpected(locations.error());
  auto zones = database.Read(ZoneTableSpec(ZoneTable::kZones));
  if (!zones) return std::unexpected(zones.error());
  auto rooms = database.Read(ZoneTableSpec(ZoneTable::kRooms));
  if (!rooms) return std::unexpected(rooms.error());
  return FromRows({*locations, *zones, *rooms});
}
}  // namespace VS::Content
