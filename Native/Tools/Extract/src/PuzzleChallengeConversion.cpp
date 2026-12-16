#include "Extract/PuzzleChallengeConversion.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/JsonText.hpp"
#include "Content/ZoneTables.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Platform/Paths.hpp"

namespace VS::Extract {
namespace {
constexpr std::string_view kProvenanceSchema = "vs.puzzle-challenges-import";
constexpr std::size_t kWordBytes = 2;
constexpr std::size_t kRankCapWord = 3;
constexpr std::uint16_t kByteMask{std::numeric_limits<std::uint8_t>::max()};
constexpr unsigned kByteBits = std::numeric_limits<std::uint8_t>::digits;

std::int16_t ReadInt16(std::span<const std::byte> bytes, std::size_t offset) {
  const std::uint16_t value =
      std::to_integer<std::uint16_t>(bytes[offset]) |
      (std::to_integer<std::uint16_t>(bytes[offset + 1]) << 8);
  return std::bit_cast<std::int16_t>(value);
}

void AppendInt16(std::vector<std::byte>& bytes, std::int16_t value) {
  const auto word = std::bit_cast<std::uint16_t>(value);
  bytes.push_back(static_cast<std::byte>(word & kByteMask));
  bytes.push_back(static_cast<std::byte>(word >> kByteBits));
}

std::size_t ColumnOf(const Content::TableSpec& spec, std::string_view name) {
  const auto found =
      std::ranges::find(spec.columns, name, &Content::ColumnSpec::name);
  return static_cast<std::size_t>(found - spec.columns.begin());
}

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

std::expected<std::map<std::int64_t, std::string>, std::string> ZoneIdsOf(
    std::string_view zones) {
  const auto& spec = Content::ZoneTableSpec(Content::ZoneTable::kZones);
  auto rows = Content::ReadTable(
      spec, zones, Content::ZoneTablePath(Content::ZoneTable::kZones));
  if (!rows) return std::unexpected(rows.error());
  const std::size_t id = ColumnOf(spec, "id");
  const std::size_t number = ColumnOf(spec, "legacy_zone");
  std::map<std::int64_t, std::string> ids;
  for (const auto& row : *rows) {
    if (!ids.emplace(row.values[number], row.cells[id]).second) {
      return std::unexpected(Content::CellError(
          row.source, row.line, "legacy_zone",
          "duplicates a zone number already in the zones table"));
    }
  }
  return ids;
}

std::expected<std::string, std::string> ReadText(
    const std::filesystem::path& root, std::string_view path) {
  auto bytes = ReadFileBytes(root / Platform::Utf8Path(path));
  if (!bytes) {
    return std::unexpected(
        std::format("puzzle challenges need {}: {}", path, bytes.error()));
  }
  return std::string(reinterpret_cast<const char*>(bytes->data()),
                     bytes->size());
}

std::expected<std::vector<Content::SourceDependency>, std::string>
DependenciesOf(const Content::ConversionManifest& manifest,
               const PuzzleChallengeProvenance& provenance) {
  std::map<std::string, std::string, std::less<>> dependencies;
  const auto add =
      [&](std::string_view source,
          std::string_view hash) -> std::expected<void, std::string> {
    const auto [found, inserted] =
        dependencies.emplace(std::string(source), std::string(hash));
    if (!inserted && found->second != hash) {
      return std::unexpected(std::format(
          "puzzle challenges: conflicting source hashes for {}", source));
    }
    return {};
  };
  for (const auto& record : provenance.records) {
    if (record.placeholder) continue;
    const std::string zone_path =
        Content::ZoneFilePath(static_cast<std::uint32_t>(record.legacy_zone));
    const auto* zone =
        manifest.FindSource(Content::kZndTableConverterName, zone_path);
    if (zone == nullptr) {
      return std::unexpected(std::format(
          "puzzle challenges: missing current znd-tables output for {}",
          zone_path));
    }
    if (auto added = add(zone->source, zone->source_sha256); !added) {
      return std::unexpected(added.error());
    }
    for (const auto& dependency : zone->dependencies) {
      if (auto added = add(dependency.source, dependency.source_sha256);
          !added) {
        return std::unexpected(added.error());
      }
    }
  }
  std::vector<Content::SourceDependency> result;
  result.reserve(dependencies.size());
  for (auto& [source, hash] : dependencies) {
    result.push_back(
        {.source = std::move(source), .source_sha256 = std::move(hash)});
  }
  return result;
}

std::expected<void, std::string> Write(const std::filesystem::path& root,
                                       const DecodedPuzzleChallenges& decoded,
                                       std::string_view zones,
                                       std::string_view rooms, bool preserve) {
  const std::string generated_csv =
      Content::FormatPuzzleChallenges(decoded.catalog);
  const std::string schema =
      Content::FormatTableSchema(Content::PuzzleChallengesSpec());
  const std::string provenance =
      FormatPuzzleChallengeProvenance(decoded.provenance);
  const auto authored_path =
      root / Platform::Utf8Path(Content::kPuzzleChallengePath);
  if (preserve && std::filesystem::exists(authored_path)) {
    auto authored = ReadText(root, Content::kPuzzleChallengePath);
    if (!authored) return std::unexpected(authored.error());
    auto checked = Content::ParsePuzzleChallengeCatalog(
        {.challenges = *authored, .zones = zones, .rooms = rooms});
    if (!checked) return std::unexpected(checked.error());
  }
  const auto bytes = [](const std::string& text) {
    return std::as_bytes(std::span(text));
  };
  const std::array files{
      OutputBytes{Content::kPuzzleChallengePath, bytes(generated_csv)},
      OutputBytes{kPuzzleChallengeSchemaPath, bytes(schema)},
      OutputBytes{kPuzzleChallengeImportPath, bytes(provenance)}};
  std::vector<OutputBytes> pending;
  for (const auto& file : files) {
    if (!preserve ||
        !std::filesystem::exists(root / Platform::Utf8Path(file.name))) {
      pending.push_back(file);
    }
  }
  return WriteOutputFiles(root, pending);
}
}  // namespace

std::expected<DecodedPuzzleChallenges, std::string>
DecodePuzzleChallengeRecords(std::span<const std::byte> bytes,
                             std::string_view zones, std::string_view rooms) {
  if (bytes.size() != kPuzzleChallengeSourceBytes) {
    return std::unexpected(std::format(
        "puzzle challenges: expected {} bytes of records at 0x{:X}, got {}",
        kPuzzleChallengeSourceBytes, kPuzzleChallengeSourceOffset,
        bytes.size()));
  }
  auto zone_ids = ZoneIdsOf(zones);
  if (!zone_ids) return std::unexpected(zone_ids.error());
  auto room_ids = RoomIdsOf(rooms);
  if (!room_ids) return std::unexpected(room_ids.error());

  DecodedPuzzleChallenges decoded;
  for (std::size_t index = 0; index < kPuzzleChallengeRecordCount; ++index) {
    const std::size_t offset = index * kPuzzleChallengeRecordBytes;
    auto& record = decoded.provenance.records[index];
    record.legacy_zone = ReadInt16(bytes, offset);
    record.legacy_map_id = ReadInt16(bytes, offset + kWordBytes);
    record.par_seconds = ReadInt16(bytes, offset + 2 * kWordBytes);
    record.rank_cap = ReadInt16(bytes, offset + kRankCapWord * kWordBytes);
    record.placeholder = record.legacy_zone == 0 && record.legacy_map_id == 0 &&
                         record.par_seconds == 0 && record.rank_cap == 0;
    if (record.placeholder) continue;
    if (record.legacy_map_id <= 0) {
      return std::unexpected(std::format(
          "puzzle challenges: record {} at byte 0x{:X} has invalid map id {}",
          index, kPuzzleChallengeSourceOffset + offset, record.legacy_map_id));
    }
    const auto zone =
        zone_ids->find(static_cast<std::int64_t>(record.legacy_zone));
    if (zone == zone_ids->end()) {
      return std::unexpected(std::format(
          "puzzle challenges: record {} at byte 0x{:X} names unknown zone {}",
          index, kPuzzleChallengeSourceOffset + offset, record.legacy_zone));
    }
    const auto room = room_ids->find(std::pair{
        zone->second, static_cast<std::int64_t>(record.legacy_map_id - 1)});
    if (room == room_ids->end()) {
      return std::unexpected(std::format(
          "puzzle challenges: record {} at byte 0x{:X} names no room at "
          "zone {} map {}",
          index, kPuzzleChallengeSourceOffset + offset, record.legacy_zone,
          record.legacy_map_id));
    }
    record.zone = zone->second;
    record.room = room->second;
    record.challenge =
        Content::PuzzleChallengeIdentity(record.zone, record.room);
    decoded.catalog.challenges.push_back({.id = record.challenge,
                                          .zone = record.zone,
                                          .room = record.room,
                                          .legacy_zone = record.legacy_zone,
                                          .legacy_map_id = record.legacy_map_id,
                                          .par_seconds = record.par_seconds,
                                          .rank_cap = record.rank_cap});
  }

  const std::string csv = Content::FormatPuzzleChallenges(decoded.catalog);
  auto checked = Content::ParsePuzzleChallengeCatalog(
      {.challenges = csv, .zones = zones, .rooms = rooms});
  if (!checked) return std::unexpected(checked.error());
  if (*checked != decoded.catalog) {
    return std::unexpected(
        "puzzle challenges: typed table does not preserve decoded records");
  }
  return decoded;
}

std::vector<std::byte> ReconstructPuzzleChallengeRecords(
    const PuzzleChallengeProvenance& provenance) {
  std::vector<std::byte> bytes;
  bytes.reserve(kPuzzleChallengeSourceBytes);
  for (const auto& record : provenance.records) {
    AppendInt16(bytes, record.legacy_zone);
    AppendInt16(bytes, record.legacy_map_id);
    AppendInt16(bytes, record.par_seconds);
    AppendInt16(bytes, record.rank_cap);
  }
  return bytes;
}

std::string FormatPuzzleChallengeProvenance(
    const PuzzleChallengeProvenance& provenance) {
  auto records = Content::JsonDocument::array();
  for (std::size_t index = 0; index < provenance.records.size(); ++index) {
    const auto& record = provenance.records[index];
    records.push_back(
        {{"index", index},
         {"byte_offset",
          kPuzzleChallengeSourceOffset + (index * kPuzzleChallengeRecordBytes)},
         {"legacy_zone", record.legacy_zone},
         {"legacy_map_id", record.legacy_map_id},
         {"par_seconds", record.par_seconds},
         {"rank_cap", record.rank_cap},
         {"placeholder", record.placeholder},
         {"zone", record.zone},
         {"room", record.room},
         {"challenge", record.challenge}});
  }
  return Content::FormatJsonText({{"schema", kProvenanceSchema},
                                  {"schema_version", 1},
                                  {"source", Content::kPuzzleChallengeSource},
                                  {"source_sha256", provenance.source_sha256},
                                  {"byte_offset", kPuzzleChallengeSourceOffset},
                                  {"record_bytes", kPuzzleChallengeRecordBytes},
                                  {"records", std::move(records)}}) +
         "\n";
}

std::expected<PuzzleChallengeProvenance, std::string>
ParsePuzzleChallengeProvenance(std::span<const std::byte> bytes) {
  auto json = Content::ParseJsonText(bytes, kPuzzleChallengeImportPath);
  if (!json) return std::unexpected(json.error());
  const Content::JsonMembers members(*json,
                                     std::string(kPuzzleChallengeImportPath));
  auto only =
      members.Only({"schema", "schema_version", "source", "source_sha256",
                    "byte_offset", "record_bytes", "records"});
  if (!only) return std::unexpected(only.error());
  auto source = Content::JsonSourceOf(members, kPuzzleChallengeImportPath,
                                      kProvenanceSchema, 1);
  auto offset = members.Unsigned("byte_offset", kPuzzleChallengeSourceOffset);
  auto record_bytes =
      members.Unsigned("record_bytes", kPuzzleChallengeRecordBytes);
  auto rows = members.Get("records");
  if (!source || source->source != Content::kPuzzleChallengeSource || !offset ||
      *offset != kPuzzleChallengeSourceOffset || !record_bytes ||
      *record_bytes != kPuzzleChallengeRecordBytes || !rows ||
      !(**rows).is_array() || (**rows).size() != kPuzzleChallengeRecordCount) {
    return std::unexpected(
        "puzzle challenges provenance: incompatible source extent");
  }

  PuzzleChallengeProvenance provenance{.source_sha256 = source->source_sha256,
                                       .records = {}};
  for (std::size_t index = 0; index < kPuzzleChallengeRecordCount; ++index) {
    const auto& value = (**rows).at(index);
    if (!value.is_object()) {
      return std::unexpected(std::format("{}: records[{}] must be an object",
                                         kPuzzleChallengeImportPath, index));
    }
    const Content::JsonMembers record(
        value,
        std::format("{}:records[{}]", kPuzzleChallengeImportPath, index));
    auto record_only = record.Only(
        {"index", "byte_offset", "legacy_zone", "legacy_map_id", "par_seconds",
         "rank_cap", "placeholder", "zone", "room", "challenge"});
    if (!record_only) return std::unexpected(record_only.error());
    auto record_index =
        record.Unsigned("index", kPuzzleChallengeRecordCount - 1);
    auto byte_offset = record.Unsigned(
        "byte_offset",
        kPuzzleChallengeSourceOffset +
            (kPuzzleChallengeRecordCount * kPuzzleChallengeRecordBytes));
    auto zone =
        record.Integer("legacy_zone", std::numeric_limits<std::int16_t>::min(),
                       std::numeric_limits<std::int16_t>::max());
    auto map = record.Integer("legacy_map_id",
                              std::numeric_limits<std::int16_t>::min(),
                              std::numeric_limits<std::int16_t>::max());
    auto par =
        record.Integer("par_seconds", std::numeric_limits<std::int16_t>::min(),
                       std::numeric_limits<std::int16_t>::max());
    auto cap =
        record.Integer("rank_cap", std::numeric_limits<std::int16_t>::min(),
                       std::numeric_limits<std::int16_t>::max());
    auto placeholder = record.Boolean("placeholder");
    auto zone_id = record.String("zone");
    auto room_id = record.String("room");
    auto challenge_id = record.String("challenge");
    const std::size_t expected_offset =
        kPuzzleChallengeSourceOffset + (index * kPuzzleChallengeRecordBytes);
    if (!record_index || *record_index != index || !byte_offset ||
        *byte_offset != expected_offset || !zone || !map || !par || !cap ||
        !placeholder || !zone_id || !room_id || !challenge_id) {
      return std::unexpected(
          std::format("{}: records[{}] has an invalid index, offset or value",
                      kPuzzleChallengeImportPath, index));
    }
    auto& decoded = provenance.records[index];
    decoded.legacy_zone = static_cast<std::int16_t>(*zone);
    decoded.legacy_map_id = static_cast<std::int16_t>(*map);
    decoded.par_seconds = static_cast<std::int16_t>(*par);
    decoded.rank_cap = static_cast<std::int16_t>(*cap);
    decoded.placeholder = *placeholder;
    decoded.zone = std::move(*zone_id);
    decoded.room = std::move(*room_id);
    decoded.challenge = std::move(*challenge_id);
    const bool is_placeholder =
        decoded.legacy_zone == 0 && decoded.legacy_map_id == 0 &&
        decoded.par_seconds == 0 && decoded.rank_cap == 0;
    if (decoded.placeholder != is_placeholder ||
        (is_placeholder && (!decoded.zone.empty() || !decoded.room.empty() ||
                            !decoded.challenge.empty())) ||
        (!is_placeholder &&
         (decoded.zone.empty() || decoded.room.empty() ||
          decoded.challenge !=
              Content::PuzzleChallengeIdentity(decoded.zone, decoded.room)))) {
      return std::unexpected(std::format(
          "{}: records[{}] has inconsistent placeholder or room identity",
          kPuzzleChallengeImportPath, index));
    }
  }
  return provenance;
}

std::expected<TableConversionReport, std::string> ConvertDiscPuzzleChallenges(
    const std::filesystem::path& root, bool force) {
  auto start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  auto batch =
      StartBatch(start->previous, Content::kPuzzleChallengeConverter.name,
                 Content::kPuzzleChallengeConverter.version, force);
  const auto source_entry =
      std::ranges::find(start->entries, Content::kPuzzleChallengeSource,
                        &Content::DataStore::Entry::path);
  if (source_entry == start->entries.end()) return TableConversionReport{};
  if (source_entry->form != "raw") {
    return std::unexpected(
        "puzzle challenges require raw SMALL/IQ.DIS under disc/");
  }
  auto source = ReadSource(root, Content::kPuzzleChallengeSource);
  if (!source) return std::unexpected(source.error());
  if (source->bytes.size() !=
      kPuzzleChallengeSourceOffset + kPuzzleChallengeSourceBytes) {
    return std::unexpected(std::format(
        "{}: expected {} bytes through its 64 challenge records at 0x{:X}; "
        "got {}",
        source->path,
        kPuzzleChallengeSourceOffset + kPuzzleChallengeSourceBytes,
        kPuzzleChallengeSourceOffset, source->bytes.size()));
  }
  auto zones =
      ReadText(root, Content::ZoneTablePath(Content::ZoneTable::kZones));
  if (!zones) return std::unexpected(zones.error());
  auto rooms =
      ReadText(root, Content::ZoneTablePath(Content::ZoneTable::kRooms));
  if (!rooms) return std::unexpected(rooms.error());

  const auto record_bytes =
      std::span(source->bytes)
          .subspan(kPuzzleChallengeSourceOffset, kPuzzleChallengeSourceBytes);
  auto decoded = DecodePuzzleChallengeRecords(record_bytes, *zones, *rooms);
  if (!decoded) return std::unexpected(decoded.error());
  decoded->provenance.source_sha256 = HashOf(*source);
  if (!std::ranges::equal(
          ReconstructPuzzleChallengeRecords(decoded->provenance),
          record_bytes)) {
    return std::unexpected(
        "puzzle challenges: exact source record preservation failed");
  }

  auto dependencies = DependenciesOf(start->previous, decoded->provenance);
  if (!dependencies) return std::unexpected(dependencies.error());
  Content::ConversionOutput output{
      .id = std::string(Content::kPuzzleChallengeOutputId),
      .source = source->path,
      .source_sha256 = decoded->provenance.source_sha256,
      .converter = std::string(Content::kPuzzleChallengeConverter.name),
      .files = {std::string(Content::kPuzzleChallengePath),
                std::string(kPuzzleChallengeSchemaPath),
                std::string(kPuzzleChallengeImportPath)},
      .dependencies = std::move(*dependencies),
      .note =
          "SMALL/IQ.DIS's 64 signed 16-bit challenge records at byte "
          "0x10440. All-zero records are unused placeholders; active room "
          "pairs resolve through the current zone tables. The importer "
          "retains every record and its source offset.",
      .alias_of = {}};
  Content::ConversionOutput expected = output;
  expected.files.clear();
  if (batch.reuse &&
      MatchingOutput(start->previous, root, expected) != nullptr) {
    return TableConversionReport{.unchanged = 1};
  }
  auto published = PublishAuthoredBatch(
      start->previous, root, batch, output, force,
      [&] { return Write(root, *decoded, *zones, *rooms, !force); });
  if (!published) return std::unexpected(published.error());
  return TableConversionReport{.converted = 1, .removed = *published};
}
}  // namespace VS::Extract
