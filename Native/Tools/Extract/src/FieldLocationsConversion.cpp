#include "Extract/FieldLocationsConversion.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/FieldLocationCatalog.hpp"
#include "Content/JsonText.hpp"
#include "Content/ZoneTables.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/RoomNaming.hpp"
#include "Platform/Paths.hpp"

namespace VS::Extract {
namespace {
constexpr std::string_view kSchema = "vs.field-locations-import";
constexpr std::string_view kLocationsSchema{
    "catalogs/world/field-locations.schema.json",
};
constexpr std::size_t kWordBytes = 4;
constexpr std::size_t kPairBytes = 2;

using source_bytes::Append;
using source_bytes::Read;

std::size_t ColumnOf(const Content::TableSpec& spec, std::string_view name) {
  const auto found =
      std::ranges::find(spec.columns, name, &Content::ColumnSpec::name);
  return static_cast<std::size_t>(found - spec.columns.begin());
}

// Each room by its zone id and slot.
using RoomIds =
    // NOLINTNEXTLINE(whitespace/indent_namespace): wrapped type alias.
    std::map<std::pair<std::string, std::int64_t>, std::string, std::less<>>;

std::expected<RoomIds, std::string> RoomIdsOf(std::string_view rooms) {
  const auto& spec = Content::ZoneTableSpec(Content::ZoneTable::kRooms);
  auto rows = Content::ReadTable(
      spec, rooms, Content::ZoneTablePath(Content::ZoneTable::kRooms));
  if (!rows) return std::unexpected(rows.error());
  const std::size_t zone = ColumnOf(spec, "zone");
  const std::size_t slot = ColumnOf(spec, "slot");
  const std::size_t room = ColumnOf(spec, "room");
  RoomIds ids;
  for (const auto& row : *rows) {
    ids.emplace(std::pair{row.cells[zone], row.values[slot]}, row.cells[room]);
  }
  return ids;
}

// Each zone's id by its legacy_zone.
std::expected<std::map<std::int64_t, std::string>, std::string> ZoneIdsOf(
    std::string_view zones) {
  const auto& spec = Content::ZoneTableSpec(Content::ZoneTable::kZones);
  auto rows = Content::ReadTable(
      spec, zones, Content::ZoneTablePath(Content::ZoneTable::kZones));
  if (!rows) return std::unexpected(rows.error());
  const std::size_t id = ColumnOf(spec, "id");
  const std::size_t number = ColumnOf(spec, "legacy_zone");
  std::map<std::int64_t, std::string> ids;
  for (const auto& row : *rows) ids.emplace(row.values[number], row.cells[id]);
  return ids;
}

bool Counted(const FieldLocationsSource& source, std::size_t location) {
  const std::uint32_t word =
      source.countable_room_words[location / Content::kFieldLocationWordBits];
  return ((word >> (location % Content::kFieldLocationWordBits)) & 1U) != 0;
}

std::expected<std::string, std::string> ReadText(
    const std::filesystem::path& root, std::string_view path) {
  auto bytes = ReadFileBytes(root / Platform::Utf8Path(path));
  if (!bytes) {
    return std::unexpected(std::format(
        "field locations need the zone table {}: {}", path, bytes.error()));
  }
  return std::string(reinterpret_cast<const char*>(bytes->data()),
                     bytes->size());
}

std::expected<void, std::string> Write(const std::filesystem::path& root,
                                       const ImportedFieldLocations& imported,
                                       const FieldLocationsHashes& hashes,
                                       bool preserve) {
  const auto locations = Content::FormatFieldLocations(imported.definitions);
  const auto schema = Content::FormatTableSchema(Content::FieldLocationsSpec());
  const auto provenance =
      FormatFieldLocationsProvenance(imported.original, hashes);
  const auto bytes = [](const std::string& text) {
    return std::as_bytes(std::span(text));
  };
  const std::array files{
      OutputBytes{Content::kFieldLocationsPath, bytes(locations)},
      OutputBytes{kLocationsSchema, bytes(schema)},
      OutputBytes{kFieldLocationsImportPath, bytes(provenance)}};
  std::vector<OutputBytes> pending;
  for (const auto& file : files) {
    if (!preserve || !std::filesystem::exists(root / file.name)) {
      pending.push_back(file);
    }
  }
  // Version 1 named rooms by their disc file and version 2 zones; an
  // authored table keeps its rows with the rooms (and the ids made from
  // them) and zones renamed.
  std::optional<std::string> renamed;
  if (preserve && std::ranges::none_of(pending, [](const OutputBytes& file) {
        return file.name == Content::kFieldLocationsPath;
      })) {
    auto text = ReadText(root, Content::kFieldLocationsPath);
    if (!text) return std::unexpected(text.error());
    auto upgraded = RenameLegacyRooms(
        root, *text, Content::kFieldLocationsPath,
        [](std::span<const std::string> header, std::span<std::string> fields,
           std::string_view legacy, std::string_view id) {
          const auto at = static_cast<std::size_t>(
              std::ranges::find(header, "id") - header.begin());
          if (at < fields.size() &&
              fields[at] == Content::FieldLocationIdentity(legacy)) {
            fields[at] = Content::FieldLocationIdentity(id);
          }
        });
    if (!upgraded) return std::unexpected(upgraded.error());
    renamed = *std::move(upgraded);
    auto zoned = RenameLegacyZones(root, renamed.value_or(*text),
                                   Content::kFieldLocationsPath, "zone", false);
    if (!zoned) return std::unexpected(zoned.error());
    if (zoned->has_value()) renamed = *std::move(zoned);
    if (renamed) {
      pending.push_back({Content::kFieldLocationsPath, bytes(*renamed)});
    }
  }
  return WriteOutputFiles(root, pending);
}

bool ReadPairs(const Content::JsonDocument& rows,
               FieldLocationsSource& source) {
  if (!rows.is_array() || rows.size() != source.destinations.size()) {
    return false;
  }
  for (std::size_t index = 0; index < rows.size(); ++index) {
    const auto& pair = rows[index];
    if (!pair.is_array() || pair.size() != 2) return false;
    const auto zone = Content::JsonWholeNumber(pair[0]);
    const auto room = Content::JsonWholeNumber(pair[1]);
    if (!zone || !room || *zone < 0 || *zone > UINT8_MAX || *room < 0 ||
        *room > UINT8_MAX) {
      return false;
    }
    source.destinations[index] = {static_cast<std::uint8_t>(*zone),
                                  static_cast<std::uint8_t>(*room)};
  }
  return true;
}

bool ReadWords(const Content::JsonDocument& words,
               FieldLocationsSource& source) {
  if (!words.is_array() || words.size() != source.countable_room_words.size()) {
    return false;
  }
  for (std::size_t index = 0; index < words.size(); ++index) {
    const auto word = Content::JsonWholeNumber(words[index]);
    if (!word || *word < 0 || *word > UINT32_MAX) return false;
    source.countable_room_words[index] = static_cast<std::uint32_t>(*word);
  }
  return true;
}
}  // namespace

std::expected<FieldLocationsSource, std::string> DecodeFieldLocationsSource(
    std::span<const std::byte> locations,
    std::span<const std::byte> countable_rooms) {
  if (locations.size() != kFieldLocationsSourceBytes ||
      countable_rooms.size() != kCountableRoomsSourceBytes) {
    return std::unexpected(std::format(
        "field locations source: expected {} location bytes and {} countable "
        "room bytes",
        kFieldLocationsSourceBytes, kCountableRoomsSourceBytes));
  }
  FieldLocationsSource source;
  for (std::size_t index = 0; index < source.destinations.size(); ++index) {
    const std::size_t at = index * kPairBytes;
    source.destinations[index] = {
        static_cast<std::uint8_t>(Read(locations, at, 1)),
        static_cast<std::uint8_t>(Read(locations, at + 1, 1))};
  }
  for (std::size_t word = 0; word < source.countable_room_words.size();
       ++word) {
    source.countable_room_words[word] =
        Read(countable_rooms, word * kWordBytes, kWordBytes);
  }
  return source;
}

std::vector<std::byte> ReconstructFieldLocationsSource(
    const FieldLocationsSource& source) {
  std::vector<std::byte> bytes;
  for (const auto& pair : source.destinations) {
    Append(bytes, pair.zone, 1);
    Append(bytes, pair.room, 1);
  }
  return bytes;
}

std::vector<std::byte> ReconstructCountableRoomsSource(
    const FieldLocationsSource& source) {
  std::vector<std::byte> bytes;
  for (const auto word : source.countable_room_words) {
    Append(bytes, word, kWordBytes);
  }
  return bytes;
}

std::expected<ImportedFieldLocations, std::string> DecodeFieldLocations(
    std::span<const std::byte> locations,
    std::span<const std::byte> countable_rooms, std::string_view zones,
    std::string_view rooms) {
  auto source = DecodeFieldLocationsSource(locations, countable_rooms);
  if (!source) return std::unexpected(source.error());
  auto room_ids = RoomIdsOf(rooms);
  if (!room_ids) return std::unexpected(room_ids.error());
  auto zone_ids = ZoneIdsOf(zones);
  if (!zone_ids) return std::unexpected(zone_ids.error());
  ImportedFieldLocations imported{
      .original = *source, .definitions = {}, .unresolved = {}};
  auto& catalog = imported.definitions;
  for (std::size_t index = 0; index < source->destinations.size(); ++index) {
    const auto& pair = source->destinations[index];
    const auto zone_id = zone_ids->find(pair.zone);
    const std::string zone =
        zone_id == zone_ids->end() ? std::string{} : zone_id->second;
    const auto room = room_ids->find(std::pair{zone, std::int64_t{pair.room}});
    if (room == room_ids->end()) {
      if (Counted(*source, index)) {
        return std::unexpected(std::format(
            "field location {} counts toward map completion, but zone {} "
            "room slot {} names no room in the zone tables",
            index, pair.zone, pair.room));
      }
      imported.unresolved.push_back(static_cast<std::uint16_t>(index));
      continue;
    }
    catalog.locations.push_back(
        {.id = Content::FieldLocationIdentity(room->second),
         .location = static_cast<std::uint16_t>(index),
         .zone = zone,
         .room = room->second,
         .zone_number = pair.zone,
         .room_slot = pair.room,
         .counted = Counted(*source, index)});
  }
  // The table's own reader refuses what it cannot hold; the import is that
  // reading of the formatted table.
  const auto text = Content::FormatFieldLocations(catalog);
  auto checked = Content::ParseFieldLocationCatalog(
      {.locations = text, .zones = zones, .rooms = rooms});
  if (!checked) return std::unexpected(checked.error());
  catalog = std::move(*checked);
  return imported;
}

std::string FormatFieldLocationsProvenance(const FieldLocationsSource& source,
                                           const FieldLocationsHashes& hashes) {
  auto pairs = Content::JsonDocument::array();
  for (const auto& pair : source.destinations) {
    pairs.push_back(Content::JsonDocument::array({pair.zone, pair.room}));
  }
  return Content::FormatJsonText(
             {{"schema", kSchema},
              {"schema_version", 1},
              {"source", Content::kFieldLocationsSource},
              {"source_sha256", hashes.locations},
              {"byte_offset", kFieldLocationsSourceOffset},
              {"zone_room_pairs", pairs},
              {"countable_rooms_source", Content::kCountableRoomsSource},
              {"countable_rooms_sha256", hashes.countable_rooms},
              {"countable_rooms_byte_offset", kCountableRoomsSourceOffset},
              {"countable_room_words", source.countable_room_words}}) +
         "\n";
}

std::expected<FieldLocationsSource, std::string> ParseFieldLocationsProvenance(
    std::span<const std::byte> bytes) {
  auto json = Content::ParseJsonText(bytes, kFieldLocationsImportPath);
  if (!json) return std::unexpected(json.error());
  const Content::JsonMembers members(*json,
                                     std::string(kFieldLocationsImportPath));
  auto only = members.Only(
      {"schema", "schema_version", "source", "source_sha256", "byte_offset",
       "zone_room_pairs", "countable_rooms_source", "countable_rooms_sha256",
       "countable_rooms_byte_offset", "countable_room_words"});
  if (!only) return std::unexpected(only.error());
  auto source =
      Content::JsonSourceOf(members, kFieldLocationsImportPath, kSchema, 1);
  auto offset = members.Unsigned("byte_offset", kFieldLocationsSourceOffset);
  auto rooms_source = members.String("countable_rooms_source");
  auto rooms_hash = members.String("countable_rooms_sha256");
  auto rooms_offset = members.Unsigned("countable_rooms_byte_offset",
                                       kCountableRoomsSourceOffset);
  if (!source || source->source != Content::kFieldLocationsSource || !offset ||
      *offset != kFieldLocationsSourceOffset || !rooms_source ||
      *rooms_source != Content::kCountableRoomsSource || !rooms_hash ||
      !rooms_offset || *rooms_offset != kCountableRoomsSourceOffset) {
    return std::unexpected(
        "field locations provenance: incompatible source extent");
  }
  FieldLocationsSource original;
  auto pairs = members.Get("zone_room_pairs");
  auto words = members.Get("countable_room_words");
  if (!pairs || !ReadPairs(**pairs, original) || !words ||
      !ReadWords(**words, original)) {
    return std::unexpected("field locations provenance: invalid source record");
  }
  return original;
}

std::expected<TableConversionReport, std::string> ConvertDiscFieldLocations(
    const std::filesystem::path& root, bool force) {
  auto start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  auto batch =
      StartBatch(start->previous, Content::kFieldLocationsConverter.name,
                 Content::kFieldLocationsConverter.version, force);
  const auto raw = [&](std::string_view path) {
    const auto entry = std::ranges::find(start->entries, path,
                                         &Content::DataStore::Entry::path);
    return entry == start->entries.end() ? std::optional<bool>{}
                                         : entry->form == "raw";
  };
  const auto locations_raw = raw(Content::kFieldLocationsSource);
  if (!locations_raw) return TableConversionReport{};
  const auto rooms_raw = raw(Content::kCountableRoomsSource);
  if (!*locations_raw || !rooms_raw || !*rooms_raw) {
    return std::unexpected(
        "field locations import requires raw SLUS_010.40 and BATTLE.PRG");
  }
  auto locations = ReadSource(root, Content::kFieldLocationsSource);
  if (!locations) return std::unexpected(locations.error());
  auto countable = ReadSource(root, Content::kCountableRoomsSource);
  if (!countable) return std::unexpected(countable.error());
  if (locations->bytes.size() <
          kFieldLocationsSourceOffset + kFieldLocationsSourceBytes ||
      countable->bytes.size() <
          kCountableRoomsSourceOffset + kCountableRoomsSourceBytes) {
    return std::unexpected(
        "SLUS_010.40 or BATTLE.PRG is too short for the location table at "
        "0x3F8CC or the countable rooms at 0x7FD08");
  }
  const std::string countable_hash = HashOf(*countable);
  Content::ConversionOutput output{
      .id = std::string(Content::kFieldLocationsOutputId),
      .source = locations->path,
      .source_sha256 = HashOf(*locations),
      .converter = std::string(Content::kFieldLocationsConverter.name),
      .files = {},
      .dependencies = {{.source = countable->path,
                        .source_sha256 = countable_hash}},
      .note =
          "G01913 and G00038 only: SLUS_010.40's 1024-byte location table at "
          "0x3F8CC and BATTLE.PRG's 64-byte countable room mask at 0x7FD08. "
          "Rooms are named through the zone tables; the pairs that name no "
          "room there (the debug zone's truncated slots) and every mask word "
          "are preserved offline. Not whole SLUS_010.40 or BATTLE.PRG "
          "conversion.",
      .alias_of = {}};
  if (batch.reuse && MatchingOutput(start->previous, root, output) != nullptr) {
    return TableConversionReport{.unchanged = 1};
  }
  const auto zones =
      ReadText(root, Content::ZoneTablePath(Content::ZoneTable::kZones));
  if (!zones) return std::unexpected(zones.error());
  const auto rooms =
      ReadText(root, Content::ZoneTablePath(Content::ZoneTable::kRooms));
  if (!rooms) return std::unexpected(rooms.error());
  const auto location_bytes =
      std::span(locations->bytes)
          .subspan(kFieldLocationsSourceOffset, kFieldLocationsSourceBytes);
  const auto room_bytes =
      std::span(countable->bytes)
          .subspan(kCountableRoomsSourceOffset, kCountableRoomsSourceBytes);
  auto imported =
      DecodeFieldLocations(location_bytes, room_bytes, *zones, *rooms);
  if (!imported) return std::unexpected(imported.error());
  if (!std::ranges::equal(ReconstructFieldLocationsSource(imported->original),
                          location_bytes) ||
      !std::ranges::equal(ReconstructCountableRoomsSource(imported->original),
                          room_bytes)) {
    return std::unexpected("field locations exact source preservation failed");
  }
  output.files = {std::string(Content::kFieldLocationsPath),
                  std::string(kLocationsSchema),
                  std::string(kFieldLocationsImportPath)};
  const FieldLocationsHashes hashes{.locations = output.source_sha256,
                                    .countable_rooms = countable_hash};
  auto published = PublishAuthoredBatch(
      start->previous, root, batch, output, force,
      [&] { return Write(root, *imported, hashes, !force); });
  if (!published) return std::unexpected(published.error());
  return TableConversionReport{.converted = 1, .removed = *published};
}
}  // namespace VS::Extract
