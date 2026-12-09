#pragma once

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <map>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "Content/CatalogTable.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/FieldLocationCatalog.hpp"
#include "Content/ZoneTables.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "TestSupport/ScratchDataRoot.hpp"

namespace VS::test_support {
// A location of a sample catalog: its number, the zone number and room slot
// it leads to and whether it counts toward map completion.
struct SampleFieldLocation {
  std::uint16_t location = 0;
  std::uint8_t zone = 0;
  std::uint8_t slot = 0;
  bool counted = false;
};

// The three tables a field locations catalog reads.
struct FieldLocationTables {
  std::string locations;
  std::string zones;
  std::string rooms;

  [[nodiscard]] Content::FieldLocationTexts Texts() const {
    return {.locations = locations, .zones = zones, .rooms = rooms};
  }
};

inline std::string SampleZoneId(std::uint8_t zone) {
  return std::format("zone.sample-{:03}", zone);
}

inline std::string SampleRoomId(std::uint8_t zone, std::uint8_t slot) {
  return std::format("room.zone{:03}-slot{:03}", zone, slot);
}

// Zone and room tables holding exactly the rooms `samples` lead to, and the
// locations table naming them.
inline FieldLocationTables FieldLocationTablesFor(
    std::span<const SampleFieldLocation> samples) {
  std::map<std::uint8_t, std::map<std::uint8_t, std::string>> zones;
  Content::FieldLocationCatalog catalog;
  for (const auto& sample : samples) {
    const std::string room = SampleRoomId(sample.zone, sample.slot);
    zones[sample.zone][sample.slot] = room;
    catalog.locations.push_back({.id = Content::FieldLocationIdentity(room),
                                 .location = sample.location,
                                 .zone = SampleZoneId(sample.zone),
                                 .room = room,
                                 .zone_number = sample.zone,
                                 .room_slot = sample.slot,
                                 .counted = sample.counted});
  }
  std::ranges::sort(catalog.locations, {}, &Content::FieldLocation::location);
  std::vector<std::vector<std::string>> zone_rows{
      {"id", "display_name", "legacy_zone", "dummy", "music_id", "music",
       "wave_bank", "room_slots"}};
  std::vector<std::vector<std::string>> room_rows{
      {"zone", "display_name", "slot", "room"}};
  for (const auto& [zone, rooms] : zones) {
    const std::string id = SampleZoneId(zone);
    zone_rows.push_back({id, "Zone " + id, std::to_string(zone), "no", "0", "",
                         "", std::to_string(rooms.rbegin()->first + 1)});
    for (const auto& [slot, room] : rooms) {
      room_rows.push_back({id, "Room " + room, std::to_string(slot), room});
    }
  }
  return {.locations = Content::FormatFieldLocations(catalog),
          .zones = Content::FormatCsv(zone_rows),
          .rooms = Content::FormatCsv(room_rows)};
}

// Locations 0 and 1 count; location 2 leads to a room that does not.
inline std::vector<SampleFieldLocation> SampleFieldLocations() {
  return {{.location = 0, .zone = 9, .slot = 0, .counted = true},
          {.location = 1, .zone = 9, .slot = 1, .counted = true},
          {.location = 2, .zone = 12, .slot = 0, .counted = false}};
}

// Locations 0 to count - 1, each counted and leading to its own room (200
// rooms a zone, from zone 1).
inline std::vector<SampleFieldLocation> CountedFieldLocations(
    std::uint16_t count) {
  constexpr std::uint16_t kRoomsPerZone = 200;
  std::vector<SampleFieldLocation> samples;
  for (std::uint16_t location = 0; location < count; ++location) {
    samples.push_back(
        {.location = location,
         .zone = static_cast<std::uint8_t>(1 + (location / kRoomsPerZone)),
         .slot = static_cast<std::uint8_t>(location % kRoomsPerZone),
         .counted = true});
  }
  return samples;
}

// The countable set `bits` with its total, as a catalog counting exactly
// those locations gives it.
inline Content::CountableRooms CountableFromBits(
    const Content::FieldLocationBits& bits) {
  Content::CountableRooms countable{.bits = bits, .total = 0};
  for (const std::uint32_t word : bits) {
    countable.total += static_cast<std::uint32_t>(std::popcount(word));
  }
  return countable;
}

// The original game's countable set as far as its arithmetic goes: 361
// locations, the first 361 here.
inline Content::CountableRooms FirstCountableRooms(std::uint32_t count) {
  Content::FieldLocationBits bits{};
  for (std::uint32_t location = 0; location < count; ++location) {
    bits.at(location / Content::kFieldLocationWordBits) |=
        1U << (location % Content::kFieldLocationWordBits);
  }
  return CountableFromBits(bits);
}

// Writes the zone and room tables `tables` name, with their schemas, under
// `root`.
inline void WriteFieldLocationZones(const std::filesystem::path& root,
                                    const FieldLocationTables& tables) {
  for (const auto& [table, text] :
       {std::pair{Content::ZoneTable::kZones, &tables.zones},
        std::pair{Content::ZoneTable::kRooms, &tables.rooms}}) {
    WriteTestFile(root, Content::ZoneTablePath(table), *text);
    WriteTestFile(root, Content::ZoneTableSchemaPath(table),
                  Content::FormatTableSchema(Content::ZoneTableSpec(table)));
  }
}

// Publishes the field locations table `locations` under `root` and registers
// its conversion; the zone tables it names come from elsewhere.
inline void AddFieldLocationsTable(const std::filesystem::path& root,
                                   const std::string& locations,
                                   Content::ConversionManifest& manifest) {
  WriteTestFile(root, Content::kFieldLocationsPath, locations);
  WriteTestFile(root, "catalogs/world/field-locations.schema.json",
                Content::FormatTableSchema(Content::FieldLocationsSpec()));
  manifest.converters.emplace(Content::kFieldLocationsConverter.name,
                              Content::kFieldLocationsConverter.version);
  manifest.outputs.push_back(
      {.id = std::string(Content::kFieldLocationsOutputId),
       .source = std::string(Content::kFieldLocationsSource),
       .source_sha256 = std::string(64, 'b'),
       .converter = std::string(Content::kFieldLocationsConverter.name),
       .files = {std::string(Content::kFieldLocationsPath)},
       .dependencies = {},
       .note = {},
       .alias_of = {}});
}

// Publishes the field locations and the zone tables they name under `root`
// and registers their conversion.
inline void AddFieldLocationsCatalog(const std::filesystem::path& root,
                                     const FieldLocationTables& tables,
                                     Content::ConversionManifest& manifest) {
  AddFieldLocationsTable(root, tables.locations, manifest);
  WriteFieldLocationZones(root, tables);
}

// The active store for tests of the field's location consumers: the sample
// field locations unless the test publishes others.
class FieldLocationsRoot : public ScratchDataRoot {
 public:
  FieldLocationsRoot() : ScratchDataRoot("test-field-locations") {
    const auto samples = SampleFieldLocations();
    Publish(FieldLocationTablesFor(samples));
  }

  void Publish(const FieldLocationTables& tables) const {
    Write(Content::DataStore::ManifestName, "lba\tsize\tform\tpath\n");
    Content::ConversionManifest manifest;
    AddFieldLocationsCatalog(Root(), tables, manifest);
    const auto written = Extract::WriteConversionManifest(Root(), manifest);
    if (!written) FAIL(written.error());
    Open();
  }
};
}  // namespace VS::test_support
