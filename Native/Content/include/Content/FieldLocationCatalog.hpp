#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/CatalogDatabase.hpp"
#include "Content/ConversionManifest.hpp"

// The field's locations (#62): the room each location number leads to and
// whether visiting it counts toward map completion. A location number is the
// number doors, teleports and events name and the bit the save's visited-room
// flags keep for the room; the zone and room slot it leads to are the zone
// tables' (catalogs/world/zones, zone-rooms). Map completion is the share of
// counted locations visited, so the countable set and its total both come
// from this catalog.
namespace VS::Content {

inline constexpr ConverterVersion kFieldLocationsConverter{
    kFieldLocationsCatalogConverters.front(),
};
// The location table is in the executable; the countable-room mask is in
// BATTLE.PRG.
inline constexpr std::string_view kFieldLocationsSource = "SLUS_010.40";
inline constexpr std::string_view kCountableRoomsSource = "BATTLE/BATTLE.PRG";
inline constexpr std::string_view kFieldLocationsOutputId{
    "catalog.world.field-locations",
};
inline constexpr std::string_view kFieldLocationsPath{
    "catalogs/world/field-locations.csv",
};
// The save keeps one visited bit per location number in 16 words.
inline constexpr std::size_t kFieldLocationCount = 512;
inline constexpr std::size_t kFieldLocationWords = 16;
inline constexpr std::size_t kFieldLocationWordBits = 32;
static_assert(kFieldLocationWords * kFieldLocationWordBits ==
              kFieldLocationCount);
// The save and the room loader hold a zone number and a room slot in a byte
// each.
inline constexpr std::uint32_t kFieldLocationByteLimit = 255;

using FieldLocationBits = std::array<std::uint32_t, kFieldLocationWords>;

struct FieldLocation {
  std::string id;  // location.workers-breakroom
  std::uint16_t location = 0;
  std::string zone;  // zone.map.zone009
  std::string room;  // room.workers-breakroom
  std::uint8_t zone_number = 0;
  std::uint8_t room_slot = 0;  // the room's slot in its zone's room table
  bool counted = false;

  bool operator==(const FieldLocation&) const = default;
};

// The locations map completion counts: one bit per location number, and how
// many there are.
struct CountableRooms {
  FieldLocationBits bits{};
  std::uint32_t total = 0;

  // How many of the visited locations `visited` (one bit per location) count.
  [[nodiscard]] std::uint32_t CountVisited(
      std::span<const std::uint32_t> visited) const noexcept;
  // count * 100 / total in wrapping 32-bit arithmetic, as the game divides;
  // 0 when nothing counts.
  [[nodiscard]] std::uint32_t Percent(std::uint32_t count) const noexcept;
  // Whether `count` reaches the total; never when nothing counts.
  [[nodiscard]] bool Complete(std::uint32_t count) const noexcept;
  bool operator==(const CountableRooms&) const = default;
};

struct FieldLocationCatalog {
  // In location order; a location number without a row leads nowhere.
  std::vector<FieldLocation> locations;

  [[nodiscard]] const FieldLocation* Find(std::size_t location) const;
  // The location leading to the room in `room_slot` of zone `zone_number`.
  [[nodiscard]] std::optional<std::uint16_t> LocationOf(
      std::uint32_t zone_number, std::uint32_t room_slot) const;
  [[nodiscard]] CountableRooms Countable() const;
  bool operator==(const FieldLocationCatalog&) const = default;
};

[[nodiscard]] const TableSpec& FieldLocationsSpec();
// The field-locations table with the zone tables it names.
[[nodiscard]] std::vector<CatalogTableSource> FieldLocationCatalogSources();
[[nodiscard]] std::string FormatFieldLocations(
    const FieldLocationCatalog& catalog);
// location.<room id without its kind>: room.workers-breakroom is
// location.workers-breakroom.
[[nodiscard]] std::string FieldLocationIdentity(std::string_view room);
// The zone number a zone id names (zone.map.zone009 is 9); nothing for an id
// without one that fits a byte.
[[nodiscard]] std::optional<std::uint8_t> FieldZoneNumber(
    std::string_view zone);

struct FieldLocationTexts {
  std::string_view locations;
  std::string_view zones;  // catalogs/world/zones.csv
  std::string_view rooms;  // catalogs/world/zone-rooms.csv
};
// Refuses a location numbered twice or past kFieldLocationCount, a zone the
// zones table does not hold or without a zone number, a room that is not in
// its zone's room table or whose slot does not fit a byte, and two locations
// leading to the same room.
[[nodiscard]] std::expected<FieldLocationCatalog, std::string>
ParseFieldLocationCatalog(const FieldLocationTexts& texts);
[[nodiscard]] std::expected<FieldLocationCatalog, std::string>
LoadFieldLocationCatalog(const CatalogDatabase& database);

}  // namespace VS::Content
