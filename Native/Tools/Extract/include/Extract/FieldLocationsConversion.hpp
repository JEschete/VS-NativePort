#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/FieldLocationCatalog.hpp"
#include "Extract/WorkshopRecipeConversion.hpp"

// Imports the executable's location table (G01913) and BATTLE.PRG's countable
// room mask (G00038) into catalogs/world/field-locations. Both extents stay
// offline in the import provenance and rebuild byte for byte; the game reads
// only the catalog. A location names a room by its zone and room slot, which
// the zone tables (catalogs/world/zones, zone-rooms) resolve to room ids; a
// location whose pair names no room there has no row and stays in the
// provenance only.
namespace VS::Extract {
inline constexpr std::size_t kFieldLocationsSourceOffset = 0x3F8CC;
inline constexpr std::size_t kFieldLocationsSourceBytes{
    Content::kFieldLocationCount * 2,
};
inline constexpr std::size_t kCountableRoomsSourceOffset = 0x7FD08;
inline constexpr std::size_t kCountableRoomsSourceBytes{
    Content::kFieldLocationWords * 4,
};
inline constexpr std::string_view kFieldLocationsImportPath{
    "catalogs/world/import/field-locations.json",
};

// Offline source records only; the runtime never sees this layout.
struct FieldLocationSourcePair {
  std::uint8_t zone = 0;
  std::uint8_t room = 0;
  bool operator==(const FieldLocationSourcePair&) const = default;
};
struct FieldLocationsSource {
  std::array<FieldLocationSourcePair, Content::kFieldLocationCount>
      destinations{};
  Content::FieldLocationBits countable_room_words{};
  bool operator==(const FieldLocationsSource&) const = default;
};
struct ImportedFieldLocations {
  FieldLocationsSource original;
  Content::FieldLocationCatalog definitions;
  // The locations whose pair names no room in the zone tables, in order.
  std::vector<std::uint16_t> unresolved;
};

[[nodiscard]] std::expected<FieldLocationsSource, std::string>
DecodeFieldLocationsSource(std::span<const std::byte> locations,
                           std::span<const std::byte> countable_rooms);
[[nodiscard]] std::vector<std::byte> ReconstructFieldLocationsSource(
    const FieldLocationsSource& source);
[[nodiscard]] std::vector<std::byte> ReconstructCountableRoomsSource(
    const FieldLocationsSource& source);
// The catalog of every location whose zone and room slot the zone tables
// (`zones`, `rooms`: zones.csv and zone-rooms.csv) name; refuses a counted
// location that names no room, and whatever the catalog's reader refuses.
[[nodiscard]] std::expected<ImportedFieldLocations, std::string>
DecodeFieldLocations(std::span<const std::byte> locations,
                     std::span<const std::byte> countable_rooms,
                     std::string_view zones, std::string_view rooms);
struct FieldLocationsHashes {
  std::string_view locations;
  std::string_view countable_rooms;
};
[[nodiscard]] std::string FormatFieldLocationsProvenance(
    const FieldLocationsSource& source, const FieldLocationsHashes& hashes);
[[nodiscard]] std::expected<FieldLocationsSource, std::string>
ParseFieldLocationsProvenance(std::span<const std::byte> bytes);
[[nodiscard]] std::expected<TableConversionReport, std::string>
ConvertDiscFieldLocations(const std::filesystem::path& root, bool force);
}  // namespace VS::Extract
