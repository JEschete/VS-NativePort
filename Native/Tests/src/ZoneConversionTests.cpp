#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Content/ActionCatalog.hpp"
#include "Content/ActorArchetype.hpp"
#include "Content/CatalogTable.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/ConvertedZones.hpp"
#include "Content/DataStore.hpp"
#include "Content/FieldLocationCatalog.hpp"
#include "Content/GameTextCodec.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/TimFile.hpp"
#include "Content/ZndFile.hpp"
#include "Content/ZoneTables.hpp"
#include "Core/Memory/Heap.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/FieldLocationsConversion.hpp"
#include "Extract/ImageFilesWriter.hpp"
#include "Extract/ZndConversion.hpp"
#include "Extract/ZoneAuthoring.hpp"
#include "Field/Locations.hpp"
#include "Field/RoomLoadingLive.hpp"
#include "Field/RoomLoadingLiveState.hpp"
#include "TestSupport/ActionRoot.hpp"
#include "TestSupport/AudioCatalogRoot.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/ZoneTemplates.hpp"

namespace {

namespace fs = std::filesystem;
namespace content = VS::Content;
namespace extract = VS::Extract;
using Bytes = std::vector<std::byte>;
using content::ZoneTable;
using VS::test_support::ErrorOf;
using VS::test_support::ExtractedModels;
using VS::test_support::ModelRoot;
using VS::test_support::ReadModel;
using VS::test_support::Required;

constexpr std::size_t kExtractedZoneCount = 256;

// The fixture's files from ModelRoot::kFirstLba on: two rooms, a ZUD and the
// zone, each starting on the sector after the one before.
constexpr std::int32_t kRoomSector = 100;       // 3000 bytes, 2 sectors
constexpr std::int32_t kSmallRoomSector = 102;  // 100 bytes, 1 sector
constexpr std::int32_t kZudSector = 103;        // 5000 bytes, 3 sectors
constexpr std::uint32_t kZoneSector = 106;
constexpr std::int32_t kSector = 2048;
constexpr std::string_view kZonePath = "MAP/ZONE001.ZND";
constexpr std::string_view kZudPath = "MAP/Z001U00.ZUD";
constexpr std::string_view kArchetypeId = "archetype.bb-1";
constexpr std::string_view kEnemyId = "enemy.map.zone001.00";
// No area map names the fixture's rooms.
constexpr std::string_view kRoomId = "room.untitled-001";
constexpr std::string_view kSmallRoomId = "room.untitled-002";

// A 16-bit TIM of `width` x 1 words at (x, y), word i being first + i.
Bytes Tim(std::int16_t x, std::int16_t y, std::uint16_t width,
          std::uint16_t first) {
  content::TimFile tim{
      .id = content::kTimMagic,
      .flags = 2,
      .clut = std::nullopt,
      .image = {.rect = {.x = x, .y = y, .width = width, .height = 1},
                .words = {}}};
  for (std::uint16_t index = 0; index < width; ++index) {
    tim.image.words.push_back(static_cast<std::uint16_t>(first + index));
  }
  auto bytes = content::EncodeTim(tim);
  REQUIRE(bytes.has_value());
  return *std::move(bytes);
}

content::ZndFile SampleZone() {
  content::ZndFile zone;
  zone.music_id = 7;
  zone.rooms = {{.sector = kRoomSector, .bytes = 2 * kSector},
                {.sector = 0, .bytes = 0},
                {.sector = kSmallRoomSector, .bytes = kSector}};
  content::ZndEnemy enemy;
  enemy.zud = {.sector = kZudSector, .bytes = 3 * kSector};
  for (std::size_t at = 0; at < enemy.data.size(); ++at) {
    enemy.data.at(at) = static_cast<std::byte>((at * 13) + 5);
  }
  // Valid native authoring domains, without changing the other byte patterns.
  enemy.data[3] = std::byte{0x65};
  enemy.data[0x124] = std::byte{5};
  enemy.data[0x200] = std::byte{3};
  for (std::size_t limb = 0; limb < 6; ++limb) {
    enemy.data[0x238 + limb * 0x5C + 0x50] = static_cast<std::byte>(limb + 1);
  }
  VS::test_support::UseValidPartCodes(enemy.data, 1);
  VS::test_support::UseKnownActions(enemy.data, 1);
  VS::test_support::UseTextNames(enemy.data, 1);
  VS::test_support::UseReservedBytes(enemy.data);
  // Status immunities with bit 31, which version 3 wrote as a negative number,
  // and AI settings with bit 31, which version 9 did.
  enemy.data[0x2B] |= std::byte{0x80};
  enemy.data[0x2F] |= std::byte{0x80};
  zone.enemies.push_back(enemy);
  // A room palette row with STP words and a texture page.
  zone.textures =
      std::vector<Bytes>{Tim(768, 224, 16, 0x8001), Tim(320, 256, 4, 0x1234)};
  return zone;
}

Bytes Encoded(const content::ZndFile& zone) {
  auto bytes = content::EncodeZndFile(zone);
  INFO(ErrorOf(bytes));
  REQUIRE(bytes.has_value());
  return *std::move(bytes);
}

std::vector<extract::SourceFile> ZoneSources(const Bytes& zone) {
  return {{.path = "MAP/MAP001.MPD", .bytes = Bytes(3000, std::byte{1})},
          {.path = "MAP/MAP002.MPD", .bytes = Bytes(100, std::byte{2})},
          {.path = std::string(kZudPath), .bytes = Bytes(5000, std::byte{3})},
          {.path = std::string(kZonePath), .bytes = zone}};
}

// Records the archetype the zone names, as the zud-json converter would, and
// the rooms its slots hold, as the mpd-room converter would; publishes the
// synthetic action catalog the template's limbs name and the audio catalog
// its music names.
void RecordArchetype(const fs::path& root) {
  VS::test_support::WriteAudioCatalog(root);
  VS::test_support::WriteTestFile(root, content::kActionsPath,
                                  VS::test_support::SyntheticActionsText());
  VS::test_support::WriteTestFile(root, "models/archetypes/bb-1.json", "{}");
  const auto output = [&root](std::string_view id, std::string_view source,
                              std::string_view converter,
                              std::vector<std::string> files) {
    const std::string path(source);
    return content::ConversionOutput{
        .id = std::string(id),
        .source = path,
        .source_sha256 = extract::HashOf(
            {.path = path, .bytes = ReadModel(root / "disc" / fs::path(path))}),
        .converter = std::string(converter),
        .files = std::move(files),
        .dependencies = {},
        .unreferenced = false,
        .note = {},
        .alias_of = {}};
  };
  content::ConversionManifest manifest;
  extract::ReplaceConverterOutputs(
      manifest, content::kZudArchetypeConverterName, 1,
      {output(kArchetypeId, kZudPath, content::kZudArchetypeConverterName,
              {"models/archetypes/bb-1.json"})});
  extract::ReplaceConverterOutputs(
      manifest, content::kRoomConverterName, content::kRoomConverterVersion,
      {output(kRoomId, "MAP/MAP001.MPD", content::kRoomConverterName,
              {"rooms/untitled-001/room.json"}),
       output(kSmallRoomId, "MAP/MAP002.MPD", content::kRoomConverterName,
              {"rooms/untitled-002/room.json"})});
  REQUIRE(extract::WriteConversionManifest(root, manifest).has_value());
}

extract::ZoneConversionReport Convert(const ModelRoot& root,
                                      bool force = false) {
  auto report = extract::ConvertDiscZones(root.Root(), force);
  INFO(ErrorOf(report));
  REQUIRE(report.has_value());
  return *report;
}

// The zone file the published tables and images rebuild, as the converter's
// preservation check does. The templates are not published (#199).
std::expected<Bytes, std::string> Load(const ModelRoot& root) {
  content::DataStore::ScopedOverride restore;
  if (auto opened = content::DataStore::Open(root.Root()); !opened) {
    return std::unexpected(opened.error());
  }
  const content::DataStore& store = *content::DataStore::Get();
  auto zones = content::LoadConvertedZoneTables(store);
  if (!zones) return std::unexpected(zones.error());
  const auto zone =
      std::ranges::find(**zones, 1U, &content::ZoneRecord::legacy_zone);
  if (zone == (*zones)->end()) return std::unexpected("no zone 1");
  auto file = content::ZndFileOf(*zone, content::StoreZoneResolver(store));
  if (!file) return std::unexpected(file.error());
  return content::EncodeZndFile(*file);
}

std::expected<content::SharedZoneRecords, std::string> LoadTables(
    const ModelRoot& root) {
  content::DataStore::ScopedOverride restore;
  if (auto opened = content::DataStore::Open(root.Root()); !opened) {
    return std::unexpected(opened.error());
  }
  return content::LoadConvertedZoneTables(*content::DataStore::Get());
}

Bytes Loaded(const ModelRoot& root) {
  auto bytes = Load(root);
  INFO(ErrorOf(bytes));
  REQUIRE(bytes.has_value());
  return *std::move(bytes);
}

// `zone`'s bytes without its templates: what the published tables rebuild.
Bytes Published(content::ZndFile zone) {
  zone.enemies.clear();
  return Encoded(zone);
}

std::string ReadText(const fs::path& path) {
  std::ifstream file(path, std::ios::binary);
  REQUIRE(file.good());
  return {std::istreambuf_iterator<char>(file), {}};
}

void WriteText(const fs::path& path, std::string_view text) {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  file << text;
  REQUIRE(file.good());
}

void RemoveSourceEntry(const ModelRoot& root, std::string_view source) {
  const fs::path index = root.Root() / "files.tsv";
  std::string text = ReadText(index);
  const auto at = text.find(source);
  REQUIRE(at != std::string::npos);
  const auto previous = text.rfind('\n', at);
  const auto begin = previous == std::string::npos ? 0 : previous + 1;
  const auto end = text.find('\n', at);
  text.erase(begin, end == std::string::npos ? end : end - begin + 1);
  WriteText(index, text);
}

fs::path TableFile(const ModelRoot& root, ZoneTable table) {
  return root.Root() / fs::path(content::ZoneTablePath(table));
}

// Replaces the first `from` in the table file.
void EditTable(const ModelRoot& root, ZoneTable table, std::string_view from,
               std::string_view to) {
  const fs::path path = TableFile(root, table);
  std::string text = ReadText(path);
  const std::size_t at = text.find(from);
  REQUIRE(at != std::string::npos);
  text.replace(at, from.size(), to);
  WriteText(path, text);
}

// Packs the parts table's attack_shape and attack_angle back into the single
// shape_bits byte that version 2 tables had.
void PackShapeBits(std::vector<std::vector<std::string>>& rows,
                   const std::vector<content::TableRow>& checked) {
  auto& header = rows.front();
  const auto shape = std::ranges::find(header, "attack_shape");
  REQUIRE(shape != header.end());
  REQUIRE(std::next(shape) != header.end());
  REQUIRE(*std::next(shape) == "attack_angle");
  const auto at = static_cast<std::size_t>(shape - header.begin());
  for (std::size_t row = 0; row < rows.size(); ++row) {
    auto& fields = rows.at(row);
    if (row == 0) {
      fields.at(at) = "shape_bits";
    } else {
      const auto& values = checked.at(row - 1).values;
      fields.at(at) = std::to_string(values.at(at) + (values.at(at + 1) * 8));
    }
    fields.erase(fields.begin() + static_cast<std::ptrdiff_t>(at + 1));
  }
}

// Packs the enemies table's AI settings columns, by their bit positions, back
// into the signed ai_settings word that version 9 tables had.
void PackAiSettings(std::vector<std::vector<std::string>>& rows,
                    const std::vector<content::TableRow>& checked) {
  constexpr std::array<unsigned, 19> kShifts{
      2, 4, 7, 8, 10, 12, 13, 14, 15, 16, 18, 21, 23, 24, 25, 26, 27, 28, 30};
  auto& header = rows.front();
  const auto first = std::ranges::find(header, "facing_delay_preset");
  REQUIRE(first != header.end());
  const auto at = static_cast<std::size_t>(first - header.begin());
  REQUIRE(at + kShifts.size() <= header.size());
  REQUIRE(header.at(at + kShifts.size() - 1) == "terrain_preset");
  for (std::size_t row = 0; row < rows.size(); ++row) {
    auto& fields = rows.at(row);
    if (row == 0) {
      fields.at(at) = "ai_settings";
    } else {
      const auto& values = checked.at(row - 1).values;
      std::uint32_t word = 0;
      for (std::size_t index = 0; index < kShifts.size(); ++index) {
        word |= static_cast<std::uint32_t>(values.at(at + index))
                << kShifts.at(index);
      }
      fields.at(at) = std::to_string(static_cast<std::int32_t>(word));
    }
    fields.erase(
        fields.begin() + static_cast<std::ptrdiff_t>(at + 1),
        fields.begin() + static_cast<std::ptrdiff_t>(at + kShifts.size()));
  }
}

// Adds back the raw_<offset> columns version 4 tables had for reserved bytes,
// the action_N_index columns version 5 had for each action slot's index, the
// equipment index columns version 6 had, version 8's zud_index, which held
// the template's slot, and the class and affinity tail columns under the
// numbered names version 1 gave them.
void AddReservedColumns(std::vector<std::vector<std::string>>& rows,
                        ZoneTable table,
                        const std::vector<content::TableRow>& checked) {
  if (table == ZoneTable::kEnemies) {
    const auto slot = std::ranges::find(rows.front(), "slot");
    REQUIRE(slot != rows.front().end());
    const auto slot_at = static_cast<std::size_t>(slot - rows.front().begin());
    rows.front().insert(rows.front().end(),
                        {"raw_33", "raw_236", "raw_237", "weapon_index",
                         "shield_index", "accessory_index", "zud_index"});
    for (std::size_t row = 1; row < rows.size(); ++row) {
      const std::string template_slot = rows.at(row).at(slot_at);
      rows.at(row).insert(rows.at(row).end(),
                          {"0", "0", "0", "0", "0", "0", template_slot});
    }
  }
  if (table == ZoneTable::kParts) {
    rows.front().insert(rows.front().end(),
                        {"index", "class_7", "class_8", "affinity_8"});
    for (std::size_t row = 1; row < rows.size(); ++row) {
      rows.at(row).insert(rows.at(row).end(), {"0", "0", "0", "0"});
    }
  }
  if (table != ZoneTable::kLimbs) return;
  const auto columns = content::ZoneTableSpec(table).columns;
  const auto material = std::ranges::find(
      columns, std::string_view("armor_material"), &content::ColumnSpec::name);
  REQUIRE(material != columns.end());
  const auto at = static_cast<std::size_t>(material - columns.begin());
  rows.front().insert(
      rows.front().end(),
      {"raw_52", "raw_5a", "raw_5b", "action_1_index", "action_2_index",
       "action_3_index", "action_4_index", "armor_index", "affinity_8"});
  for (std::size_t row = 1; row < rows.size(); ++row) {
    const bool armored = checked.at(row - 1).values.at(at) != 0;
    rows.at(row).insert(rows.at(row).end(), {armored ? "1" : "0", "0", "0", "0",
                                             "1", "2", "3", "0", "0"});
  }
}

// The number version 5 wrote for the synthetic action `id`; 0 for none.
std::string LegacyActionCell(const std::string& id) {
  if (id.empty()) return "0";
  static const auto definitions =
      VS::test_support::SyntheticActions().definitions;
  const auto found =
      std::ranges::find(definitions.actions, id, &content::ActionRule::id);
  REQUIRE(found != definitions.actions.end());
  return std::to_string(found - definitions.actions.begin());
}

// The 48 hexadecimal digits version 11 wrote for the name `text`.
std::string LegacyNameCell(const std::string& text) {
  const auto bytes = content::EncodeZoneName(text, "fixture name");
  if (!bytes) FAIL(bytes.error());
  std::string cell;
  for (const std::byte value : *bytes) {
    cell += std::format("{:02x}", std::to_integer<unsigned>(value));
  }
  return cell;
}

// The number version 12 wrote for each enemy kind id.
std::map<std::string, std::string> LegacyKinds(const ModelRoot& root) {
  const auto path = TableFile(root, ZoneTable::kKinds);
  auto records = content::ParseCsv(ReadText(path), path.string());
  if (!records) FAIL(records.error());
  REQUIRE_FALSE(records->empty());
  REQUIRE(records->front().fields ==
          std::vector<std::string>{"id", "legacy_id"});
  std::map<std::string, std::string> kinds;
  for (std::size_t row = 1; row < records->size(); ++row) {
    const auto& fields = records->at(row).fields;
    REQUIRE(fields.size() == 2);
    kinds.emplace(fields[0], fields[1]);
  }
  return kinds;
}

// Version 12 had no enemy-kinds table or schema.
void RemoveKindsTable(const ModelRoot& root,
                      content::ConversionManifest& manifest) {
  for (const std::string& file :
       {content::ZoneTablePath(ZoneTable::kKinds),
        content::ZoneTableSchemaPath(ZoneTable::kKinds)}) {
    REQUIRE(fs::remove(root.Root() / fs::path(file)));
    for (auto& output : manifest.outputs) std::erase(output.files, file);
  }
}

// Writes `column`'s header and cells as the converter versions before the
// current one did.
void LegacyColumn(const content::TableSpec& spec, std::size_t column,
                  const std::vector<content::TableRow>& checked,
                  const std::map<std::string, std::string>& kinds,
                  std::vector<content::CsvRecord>& records) {
  const auto& column_spec = spec.columns[column];
  if (!column_spec.legacy_name.empty()) {
    records.front().fields[column] = column_spec.legacy_name;
  }
  const auto type = column_spec.type;
  const auto rewrite = [&](const auto& legacy_cell) {
    for (std::size_t row = 1; row < records.size(); ++row) {
      auto& cell = records[row].fields[column];
      cell = legacy_cell(cell, checked[row - 1].values[column]);
    }
  };
  if (column_spec.references == "actions") {
    // Version 5 wrote action ids as numbers.
    rewrite([](const std::string& cell, std::int64_t) {
      return LegacyActionCell(cell);
    });
  } else if (column_spec.references == "enemy-kinds") {
    // Version 12 wrote enemy kinds as numbers.
    rewrite([&](const std::string& cell, std::int64_t) {
      const auto found = kinds.find(cell);
      CHECK(found != kinds.end());
      return found == kinds.end() ? cell : found->second;
    });
  } else if (type == content::ColumnType::kText) {
    // Version 11 wrote names as their 24 bytes in hexadecimal.
    rewrite([](const std::string& cell, std::int64_t) {
      return LegacyNameCell(cell);
    });
  } else if (column_spec.name == "agility_defense_bonus") {
    // Version 7 wrote the limbs' signed agility bonus unsigned.
    rewrite([](const std::string&, std::int64_t value) {
      return std::to_string(static_cast<std::uint8_t>(value));
    });
  } else if (type == content::ColumnType::kEnum) {
    rewrite([](const std::string&, std::int64_t value) {
      return std::to_string(value);
    });
  } else if (type == content::ColumnType::kFlags) {
    // Flags as the signed number version 3 wrote.
    rewrite([](const std::string&, std::int64_t value) {
      return std::to_string(
          static_cast<std::int32_t>(static_cast<std::uint32_t>(value)));
    });
  }
}

template <typename Edit>
void EditManifest(const ModelRoot& root, const Edit& edit) {
  auto manifest = content::LoadConversionManifest(root.Root());
  if (!manifest || !*manifest) FAIL("fixture conversion manifest missing");
  edit(**manifest);
  REQUIRE(
      extract::WriteConversionManifest(root.Root(), **manifest).has_value());
}

// The template tables and schemas version 20 published, and its manifest
// listed, from the source zone.
std::vector<std::string> WriteTemplateTables(const ModelRoot& root) {
  const auto zones = Required(extract::ReadSourceZoneTemplates(
      root.Root(), Required(content::DataStore::LoadManifest(root.Root()))));
  const auto tables = Required(content::FormatZoneTables(
      zones,
      [&root](
          std::string_view path) -> std::expected<std::string, std::string> {
        return ReadText(root.Root() / fs::path(path));
      }));
  std::vector<std::string> files;
  for (const auto table : content::kZoneTables) {
    if (content::IsPublishedZoneTable(table)) continue;
    WriteText(TableFile(root, table),
              tables.at(static_cast<std::size_t>(table)));
    const std::string schema = content::ZoneTableSchemaPath(table);
    WriteText(root.Root() / fs::path(schema),
              content::FormatTableSchema(content::ZoneTableSpec(table)));
    files.push_back(content::ZoneTablePath(table));
    files.push_back(schema);
  }
  EditManifest(root, [&files](content::ConversionManifest& manifest) {
    for (auto& output : manifest.outputs) {
      if (output.converter != content::kZndTableConverterName ||
          !output.alias_of.empty()) {
        continue;
      }
      output.files.insert(output.files.end(), files.begin(), files.end());
      std::ranges::sort(output.files);
    }
  });
  return files;
}

// Whether the files or any zone output lists them remain.
bool AnyTemplateFile(const ModelRoot& root,
                     const std::vector<std::string>& files) {
  const auto manifest = Required(content::LoadConversionManifest(root.Root()));
  REQUIRE(manifest.has_value());
  for (const std::string& file : files) {
    if (fs::exists(root.Root() / fs::path(file))) return true;
    if (!manifest) continue;
    for (const auto& output : manifest->outputs) {
      if (std::ranges::find(output.files, file) != output.files.end()) {
        return true;
      }
    }
  }
  return false;
}

// Rewrites every table as the converter versions before the current one did.
void LegacyTableHeaders(const ModelRoot& root) {
  const auto kinds = LegacyKinds(root);
  for (const auto table : content::kZoneTables) {
    if (table == ZoneTable::kKinds) continue;
    const auto path = TableFile(root, table);
    const auto text = ReadText(path);
    const auto& spec = content::ZoneTableSpec(table);
    auto checked = content::ReadTable(spec, text, path.string());
    if (!checked) FAIL(checked.error());
    auto records = content::ParseCsv(text, path.string());
    if (!records) FAIL(records.error());
    REQUIRE(records->size() == checked->size() + 1);
    for (std::size_t column = 0; column < spec.columns.size(); ++column) {
      LegacyColumn(spec, column, *checked, kinds, *records);
    }
    std::vector<std::vector<std::string>> rows;
    for (const auto& record : *records) rows.push_back(record.fields);
    if (table == ZoneTable::kParts) PackShapeBits(rows, *checked);
    if (table == ZoneTable::kEnemies) PackAiSettings(rows, *checked);
    AddReservedColumns(rows, table, *checked);
    WriteText(path, content::FormatCsv(rows));
  }
  auto manifest = content::LoadConversionManifest(root.Root());
  if (!manifest || !*manifest) FAIL("fixture conversion manifest missing");
  RemoveKindsTable(root, **manifest);
  (**manifest).converters[std::string(content::kZndTableConverterName)] = 1;
  REQUIRE(
      extract::WriteConversionManifest(root.Root(), **manifest).has_value());
}

// Writes version 20's template tables, then makes every table legacy; returns
// the template files.
std::vector<std::string> LegacyZoneAuthoring(const ModelRoot& root) {
  auto files = WriteTemplateTables(root);
  LegacyTableHeaders(root);
  return files;
}

// Version 12's sub_type numbers became the enemy-kinds table's ids.
void CheckUpgradedKinds(const ModelRoot& root) {
  const std::string kinds = ReadText(TableFile(root, ZoneTable::kKinds));
  CHECK(kinds.starts_with("id,legacy_id\nenemy-kind."));
  CHECK(kinds.contains("\nenemy-kind.bb-1-"));
}

// Every converted file's bytes, by path under the root.
std::map<std::string, Bytes> OutputFiles(const ModelRoot& root) {
  std::map<std::string, Bytes> files;
  for (const auto& directory : {"catalogs", "textures"}) {
    for (const auto& entry :
         fs::recursive_directory_iterator(root.Root() / directory)) {
      if (!entry.is_regular_file()) continue;
      files[fs::relative(entry.path(), root.Root()).generic_string()] =
          ReadModel(entry.path());
    }
  }
  return files;
}

struct ZoneSnapshot {
  std::map<std::string, Bytes> files;
  std::string manifest;

  explicit ZoneSnapshot(const ModelRoot& root)
      : files(OutputFiles(root)),
        manifest(ReadText(root.Root() / "manifest.json")) {}

  void CheckUnchanged(const ModelRoot& root) const {
    CHECK(OutputFiles(root) == files);
    CHECK(ReadText(root.Root() / "manifest.json") == manifest);
  }
};

void CheckRefusedConversion(const ModelRoot& root, std::string_view reason,
                            const ZoneSnapshot& before, bool force = false) {
  const auto converted = extract::ConvertDiscZones(root.Root(), force);
  REQUIRE_FALSE(converted.has_value());
  CHECK(converted.error().contains(reason));
  before.CheckUnchanged(root);
}

std::optional<fs::path> RepositoryPath(const fs::path& relative) {
  for (auto directory = fs::current_path();
       directory.has_parent_path() && directory != directory.parent_path();
       directory = directory.parent_path()) {
    if (fs::exists(directory / relative)) return directory / relative;
  }
  return std::nullopt;
}

// Edits the zone's music_id; loads and an unchanged rerun keep the edit.
void CheckEditedZone(const ModelRoot& root) {
  EditTable(root, ZoneTable::kZones, "zone.untitled-001,1,no,7,",
            "zone.untitled-001,1,no,8,");
  content::ZndFile expected = SampleZone();
  expected.music_id = 8;
  CHECK(Loaded(root) == Published(expected));
  CHECK(Convert(root).unchanged == 1);
  CHECK(Loaded(root) == Published(expected));
}

void CheckEditedRoom(const ModelRoot& root) {
  EditTable(root, ZoneTable::kRooms,
            std::format("zone.untitled-001,2,{}", kSmallRoomId),
            std::format("zone.untitled-001,2,{}", kRoomId));
  const auto zone = content::DecodeZndFile(Loaded(root));
  REQUIRE(zone.has_value());
  CHECK(zone->rooms.at(2) ==
        content::ZndFileEntry{.sector = kRoomSector, .bytes = 2 * kSector});
}

void CheckEditedTexture(const ModelRoot& root) {
  const fs::path directory = root.Root() / "textures" / "zone" / "ZONE001";
  auto document = content::LoadImageFiles(directory, "01");
  INFO(ErrorOf(document));
  REQUIRE(document.has_value());
  document->image.texels.at(0) = 0x7FFF;
  auto files = extract::EncodeImageFiles(*document, "01");
  REQUIRE(files.has_value());
  REQUIRE(extract::WriteImageFiles(directory, *files).has_value());
  const auto zone = content::DecodeZndFile(Loaded(root));
  REQUIRE(zone.has_value());
  Bytes expected = Tim(320, 256, 4, 0x1234);
  // The first word follows the id, flags and block header (20 bytes).
  expected.at(20) = std::byte{0xFF};
  expected.at(21) = std::byte{0x7F};
  const auto& textures = zone->textures;
  REQUIRE(textures.has_value());
  if (textures) CHECK(textures->at(1) == expected);
}

void CheckRefusedLoads(const ModelRoot& root) {
  EditTable(root, ZoneTable::kRooms, std::format(",{}\n", kRoomId),
            ",room.untitled-999\n");
  CHECK(ErrorOf(Load(root)) ==
        "zone.untitled-001 room slot 0: no mpd-room output is "
        "room.untitled-999 (run VS.Extract rooms <dir>)");
  EditTable(root, ZoneTable::kRooms, ",room.untitled-999\n",
            std::format(",{}\n", kRoomId));
  EditTable(root, ZoneTable::kZones, "zone.untitled-001,1,no,7,",
            "zone.untitled-001,1,no,x,");
  CHECK(ErrorOf(Load(root)) ==
        "catalogs/world/zones.csv:2: column 'music_id': 'x' is not a decimal "
        "integer");
  EditTable(root, ZoneTable::kZones, "zone.untitled-001,1,no,x,",
            "zone.untitled-001,1,no,7,");
  // An image from another conversion of the zone.
  const fs::path sidecar =
      root.Root() / "textures" / "zone" / "ZONE001" / "00.image.json";
  const std::string text = ReadText(sidecar);
  const std::size_t key = text.find("\"source_sha256\"");
  REQUIRE(key != std::string::npos);
  const std::size_t at = text.find('"', text.find(':', key)) + 1;
  std::string stale = text;
  stale.at(at) = stale.at(at) == '0' ? '1' : '0';
  WriteText(sidecar, stale);
  CHECK(ErrorOf(Load(root)) ==
        "zone.untitled-001: image.zone.untitled-001.palette-00 does not match "
        "its "
        "conversion manifest");
  WriteText(sidecar, text);
}

// The live zone holds what the original read from the zone file: its room
// file table, the images of the TIMs that parse and its music.
void CheckLiveZone(const content::LiveZone& live,
                   const content::ZndFile& zone) {
  CHECK(live.music_id == zone.music_id);
  REQUIRE(live.room_files.size() == zone.rooms.size());
  for (std::size_t slot = 0; slot < zone.rooms.size(); ++slot) {
    CAPTURE(slot);
    CHECK(live.room_files[slot].sector == zone.rooms[slot].sector);
    CHECK(live.room_files[slot].bytes == zone.rooms[slot].bytes);
  }
  std::vector<content::TimBlock> images;
  for (const Bytes& tim : zone.textures.value_or(std::vector<Bytes>{})) {
    if (auto decoded = content::DecodeTim(tim)) {
      images.push_back(std::move(decoded->tim.image));
    }
  }
  CHECK(live.textures == images);
}

// A live read loads the zone's records; a sector that starts no zone loads
// nothing.
void CheckLiveReads(const ModelRoot& root, const Bytes& source) {
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::Open(root.Root()).has_value());
  const auto live = content::ReadLiveConvertedZone(
      {.sector = static_cast<std::int32_t>(kZoneSector),
       .bytes = static_cast<std::int32_t>(source.size()),
       .asset = {}});
  INFO(ErrorOf(live));
  REQUIRE(live.has_value());
  CHECK((*live)->id == "zone.untitled-001");
  CheckLiveZone(**live, Required(content::DecodeZndFile(source)));
  CHECK_FALSE(content::ReadLiveConvertedZone(
                  {.sector = kRoomSector, .bytes = 3000, .asset = {}})
                  .has_value());
}

// Zone 0 names the fixture's zone; its disc extent and the zone context are
// restored afterwards.
struct LiveZoneReadFixture {
  VS::Field::ZoneDiscFile saved_file = VS::Field::legacyZoneDiscFiles.at(0);
  decltype(VS::Field::zoneContext) saved_context = VS::Field::zoneContext;

  explicit LiveZoneReadFixture(std::size_t bytes) {
    VS::Field::zoneContext = {};
    VS::Field::legacyZoneDiscFiles.at(0) = {
        .sector = static_cast<std::int32_t>(kZoneSector),
        .bytes = static_cast<std::int32_t>(bytes)};
  }
  ~LiveZoneReadFixture() {
    VS::Field::SetLiveRoomPrefetch(false);
    VS::Field::LiveForgetFileReads();
    VS::Field::legacyZoneDiscFiles.at(0) = saved_file;
    VS::Field::zoneContext = saved_context;
  }
  LiveZoneReadFixture(const LiveZoneReadFixture&) = delete;
  LiveZoneReadFixture& operator=(const LiveZoneReadFixture&) = delete;
  LiveZoneReadFixture(LiveZoneReadFixture&&) = delete;
  LiveZoneReadFixture& operator=(LiveZoneReadFixture&&) = delete;
};

bool CheckNameSlot(std::span<const std::byte> source, std::string_view id) {
  // Empty fixed slots are import records, not unterminated strings to invent.
  if (std::ranges::all_of(
          source, [](std::byte value) { return value == std::byte{}; })) {
    return false;
  }
  const auto decoded = content::DecodeGameText(source, id);
  if (!decoded) FAIL(decoded.error());
  auto encoded = content::EncodeGameText(*decoded, id);
  if (!encoded) FAIL(encoded.error());
  CHECK(encoded->size() == decoded->consumed);
  const auto suffix = source.subspan(decoded->consumed);
  encoded->insert(encoded->end(), suffix.begin(), suffix.end());
  CHECK(*encoded == Bytes(source.begin(), source.end()));
  return true;
}

// The zone tables' text form of a disc name slot rebuilds it.
void CheckZoneNameText(std::span<const std::byte> slot, std::string_view id,
                       bool present) {
  const auto text = content::ZoneNameText(slot, id);
  if (!text) FAIL(text.error());
  CHECK(text->empty() != present);
}

std::size_t CheckTextTable(const fs::path& path) {
  const auto source = ReadModel(path);
  REQUIRE(source.size() >= 2);
  const auto halfword = [&source](std::size_t index) -> std::size_t {
    return std::to_integer<unsigned>(source.at(index * 2)) |
           (std::to_integer<unsigned>(source.at(index * 2 + 1)) << 8);
  };
  const std::size_t count = halfword(0);
  REQUIRE(count * 2 <= source.size());
  for (std::size_t index = 0; index < count; ++index) {
    const std::size_t begin = halfword(index) * 2;
    const std::size_t end =
        index + 1 < count ? halfword(index + 1) * 2 : source.size();
    REQUIRE(begin >= count * 2);
    REQUIRE(end > begin);
    REQUIRE(end <= source.size());
    const auto id = std::format("{} entry {}", path.filename().string(), index);
    CHECK(CheckNameSlot(std::span(source).subspan(begin, end - begin), id));
  }
  return count;
}

}  // namespace

TEST_CASE("Item help and workshop text preserve controls and import provenance",
          "[game-text-codec][extract]") {
  const auto data = RepositoryPath(fs::path("Native") / "data");
  if (!data) SKIP("Extracted Native/data is unavailable");
  std::size_t strings = 0;
  for (const auto* name : {"ITEMHELP.BIN", "MENU12.BIN"}) {
    strings += CheckTextTable(*data / "disc" / "MENU" / name);
  }
  CHECK(strings == 766);
}

TEST_CASE(
    "Item and enemy names round-trip through readable text with provenance",
    "[game-text-codec][extract]") {
  const auto data = RepositoryPath(fs::path("Native") / "data");
  if (!data) SKIP("Extracted Native/data is unavailable");
  const auto items = ReadModel(*data / "disc" / "MENU" / "ITEMNAME.BIN");
  constexpr std::size_t kNameBytes = 24;
  REQUIRE(items.size() % kNameBytes == 0);
  std::size_t names = 0;
  std::size_t empty = 0;
  for (std::size_t at = 0; at < items.size(); at += kNameBytes) {
    const bool present =
        CheckNameSlot(std::span(items).subspan(at, kNameBytes),
                      std::format("ITEMNAME.BIN slot {}", at / kNameBytes));
    ++(present ? names : empty);
  }
  const auto zones = Required(extract::ReadSourceZoneTemplates(
      *data, Required(content::DataStore::LoadManifest(*data))));
  for (const auto& zone : zones) {
    for (const auto& enemy : zone.enemies) {
      for (const std::size_t at : {std::size_t{0x04}, std::size_t{0x128}}) {
        const auto slot = std::span(enemy.data).subspan(at, kNameBytes);
        const bool present = CheckNameSlot(slot, enemy.id);
        ++(present ? names : empty);
        CheckZoneNameText(slot, enemy.id, present);
      }
    }
  }
  CHECK(names == 1419);
  CHECK(empty == 3);
}

TEST_CASE("Zone texture ids name their image files", "[content-tables][znd]") {
  CHECK(content::ZoneTextureId(9, 3) == "image.map.zone009.03");
  const auto location = content::ZoneTextureLocationOf("image.map.zone009.03");
  REQUIRE(location.has_value());
  CHECK(*location ==
        content::ZoneTextureLocation{.directory = "textures/zone/ZONE009",
                                     .stem = "03",
                                     .source = "MAP/ZONE009.ZND"});
  CHECK(ErrorOf(content::ZoneTextureLocationOf("image.map.zone009.x")) ==
        "'image.map.zone009.x' is not a zone texture id");
}

TEST_CASE("Zone image roles validate sidecar ownership before editing tables",
          "[content-tables][znd][zone-images]") {
  const ModelRoot root(ZoneSources(Encoded(SampleZone())));
  RecordArchetype(root.Root());
  REQUIRE(Convert(root).converted == 1);
  constexpr std::string_view kPalette = "image.zone.untitled-001.palette-00";
  constexpr std::string_view kTexels = "image.zone.untitled-001.texels-01";
  const auto original = OutputFiles(root);
  const auto path = root.Root() / "textures/zone/ZONE001/00.image.json";
  auto text = ReadText(path);
  const auto at = text.find(kPalette);
  REQUIRE(at != std::string::npos);
  EditTable(root, ZoneTable::kTextures, kPalette, "image.map.zone001.00");
  SECTION("wrong sidecar") {
    WriteText(path, text.replace(at, kPalette.size(), kTexels));
    const ZoneSnapshot before(root);
    CHECK_FALSE(extract::UpgradeZoneImages(root.Root()));
    before.CheckUnchanged(root);
    return;
  }
  WriteText(path, text.replace(at, kPalette.size(), "image.map.zone001.00"));
  CHECK(Required(extract::UpgradeZoneImages(root.Root())) == 2);
  CHECK(OutputFiles(root) == original);
  CHECK(Required(extract::UpgradeZoneImages(root.Root())) == 0);
}

TEST_CASE("Zone image roles keep imported slots independent of upload order",
          "[content-tables][znd][zone-images]") {
  const ModelRoot root(ZoneSources(Encoded(SampleZone())));
  RecordArchetype(root.Root());
  REQUIRE(Convert(root).converted == 1);
  EditTable(root, ZoneTable::kTextures, "image.zone.untitled-001.palette-00",
            "image.map.zone001.01");
  auto edited = SampleZone();
  if (!edited.textures) FAIL("missing fixture texture table");
  edited.textures->front() = edited.textures->back();
  CHECK(Loaded(root) == Published(edited));
  REQUIRE(Convert(root).unchanged == 1);
  CHECK(Loaded(root) == Published(edited));
}

TEST_CASE("ZND zones convert to tables that load as their bytes",
          "[content-tables][znd]") {
  const Bytes source = Encoded(SampleZone());
  const ModelRoot root(ZoneSources(source));
  REQUIRE(root.Read(3).lba == kZoneSector);
  RecordArchetype(root.Root());
  const auto first = Convert(root);
  CHECK(first.converted == 1);
  CHECK(first.unchanged == 0);
  CHECK(Loaded(root) == Published(SampleZone()));
  // The templates are imported into the enemy catalogs, not published.
  for (const auto table : content::kZoneTables) {
    CHECK(fs::exists(TableFile(root, table)) ==
          content::IsPublishedZoneTable(table));
  }
  CHECK(Required(extract::ReadSourceZoneTemplates(
                     root.Root(),
                     Required(content::DataStore::LoadManifest(root.Root()))))
            .at(0)
            .enemies.at(0)
            .id == kEnemyId);
  CHECK(fs::exists(root.Root() / "textures/zone/ZONE001/00.png"));
  // Two forced conversions write the same files.
  const auto before = OutputFiles(root);
  CHECK(Convert(root, true).converted == 1);
  CHECK(OutputFiles(root) == before);
}

TEST_CASE("Edited ZND zone tables load until --force replaces them",
          "[content-tables][znd]") {
  const Bytes source = Encoded(SampleZone());
  const ModelRoot root(ZoneSources(source));
  RecordArchetype(root.Root());
  REQUIRE(Convert(root).converted == 1);
  CheckEditedZone(root);
  CheckEditedRoom(root);
  CheckEditedTexture(root);
  // --force replaces the edited tables and images.
  CHECK(Convert(root, true).converted == 1);
  CHECK(Loaded(root) == Published(SampleZone()));
  CheckRefusedLoads(root);
  CheckLiveReads(root, source);
}

TEST_CASE("An incomplete zone set cannot overwrite shared tables or images",
          "[content-tables][znd][table-repair]") {
  auto sources = ZoneSources(Encoded(SampleZone()));
  content::ZndFile other;
  other.textures = std::vector<Bytes>{Tim(320, 256, 2, 0x7FFF)};
  sources.push_back({.path = "MAP/ZONE002.ZND", .bytes = Encoded(other)});
  const ModelRoot root(sources);
  RecordArchetype(root.Root());
  REQUIRE(Convert(root).converted == 2);
  const ZoneSnapshot original(root);
  const auto archetype = root.Root() / "models/archetypes/bb-1.json";
  const auto unrelated = ReadText(archetype);
  const auto manifest = Required(content::LoadConversionManifest(root.Root()));
  REQUIRE(manifest);
  const auto rooms = content::ZoneTablePath(ZoneTable::kRooms);
  std::set<std::string> paths;
  for (const auto number : {1U, 2U}) {
    const auto* alias = manifest->Find(content::LegacyZoneId(number));
    REQUIRE(alias != nullptr);
    REQUIRE_FALSE(alias->alias_of.empty());
    const auto* owner = manifest->FilesOf(*alias);
    REQUIRE(owner != nullptr);
    REQUIRE(std::ranges::contains(owner->files, rooms));
    paths.insert(owner->files.begin(), owner->files.end());
  }
  for (const auto& missing : paths) {
    DYNAMIC_SECTION("missing " << missing) {
      if (missing == rooms) {
        CheckEditedTexture(root);
      } else {
        CheckEditedRoom(root);
      }
      REQUIRE(fs::remove(root.Root() / missing));
      const ZoneSnapshot edited(root);
      const auto result = extract::ConvertDiscZones(root.Root(), false);
      REQUIRE_FALSE(result);
      CHECK(result.error().contains(missing));
      CHECK(result.error().contains(
          missing == rooms ? "textures/zone/ZONE001/01." : rooms));
      CHECK(result.error().contains("--force"));
      edited.CheckUnchanged(root);
      CHECK(ReadText(archetype) == unrelated);
      CHECK(Convert(root, true).converted == 2);
      original.CheckUnchanged(root);
      CHECK(Convert(root).unchanged == 2);
      original.CheckUnchanged(root);
      CHECK(ReadText(archetype) == unrelated);
    }
  }
}

TEST_CASE("Even forced zone conversion requires ownership of shared paths",
          "[content-tables][znd][table-repair]") {
  const ModelRoot root(ZoneSources(Encoded(SampleZone())));
  RecordArchetype(root.Root());
  REQUIRE(Convert(root).converted == 1);
  const auto path = content::ZoneTablePath(ZoneTable::kRooms);
  SECTION("unregistered file") {
    EditManifest(root, [&](auto& manifest) {
      for (auto& output : manifest.outputs) {
        std::erase(output.files, path);
      }
    });
  }
  SECTION("another converter also owns the table") {
    EditManifest(root, [&](auto& manifest) {
      for (auto& output : manifest.outputs) {
        if (output.id == kArchetypeId) output.files.push_back(path);
      }
    });
  }
  REQUIRE(fs::remove(root.Root() /
                     content::ZoneTableSchemaPath(ZoneTable::kRooms)));
  const ZoneSnapshot before(root);
  for (const bool force : {false, true}) {
    CheckRefusedConversion(root, path, before, force);
  }
}

TEST_CASE("Zone conversion invalidates changed room dependencies",
          "[content-tables][znd][zone-dependencies]") {
  const ModelRoot root(ZoneSources(Encoded(SampleZone())));
  RecordArchetype(root.Root());
  REQUIRE(Convert(root).converted == 1);
  const auto original = OutputFiles(root);
  const auto manifest = ReadText(root.Root() / "manifest.json");
  const fs::path room = root.Root() / "disc" / "MAP" / "MAP001.MPD";
  const auto timestamp = fs::last_write_time(room);
  WriteText(room, std::string(3000, 'x'));
  fs::last_write_time(room, timestamp);
  const auto invalidated = extract::ConvertDiscZones(root.Root(), false);
  REQUIRE_FALSE(invalidated.has_value());
  CHECK(invalidated.error().contains("dependencies changed"));
  CHECK(OutputFiles(root) == original);
  CHECK(ReadText(root.Root() / "manifest.json") == manifest);
  CHECK(Convert(root, true).converted == 1);
  const auto before = OutputFiles(root);
  CHECK(Convert(root).unchanged == 1);
  CHECK(OutputFiles(root) == before);
}

TEST_CASE("Zone conversion refuses missing and stale archetypes atomically",
          "[content-tables][znd][zone-dependencies]") {
  const ModelRoot root(ZoneSources(Encoded(SampleZone())));
  RecordArchetype(root.Root());
  REQUIRE(Convert(root).converted == 1);
  const ZoneSnapshot before(root);
  std::string reason;
  SECTION("deleted source") {
    REQUIRE(fs::remove(root.Root() / "disc" / fs::path(kZudPath)));
    reason = "Z001U00.ZUD";
  }
  SECTION("deleted files.tsv entry") {
    RemoveSourceEntry(root, kZudPath);
    reason = "no extracted .ZUD file";
  }
  SECTION("changed source with stale archetype output") {
    WriteText(root.Root() / "disc" / fs::path(kZudPath),
              std::string(5000, 'x'));
    reason = "convert the models first";
  }
  SECTION("deleted converted archetype") {
    REQUIRE(fs::remove(root.Root() / "models/archetypes/bb-1.json"));
    reason = "archetype output files are missing";
  }
  for (const bool force : {false, true}) {
    CheckRefusedConversion(root, reason, before, force);
  }
}

TEST_CASE("Zone dependency adoption preserves authored tables",
          "[content-tables][znd][zone-dependencies]") {
  const Bytes source = Encoded(SampleZone());
  const ModelRoot root(ZoneSources(source));
  RecordArchetype(root.Root());
  REQUIRE(Convert(root).converted == 1);
  CheckEditedZone(root);
  EditManifest(root, [](content::ConversionManifest& manifest) {
    for (auto& output : manifest.outputs) {
      if (output.converter == content::kZndTableConverterName) {
        output.dependencies.clear();
      }
    }
  });
  const auto authored = OutputFiles(root);
  const auto adopted = Convert(root);
  CHECK(adopted.unchanged == 1);
  CHECK(adopted.dependencies_recorded == 1);
  CHECK(OutputFiles(root) == authored);
  const auto recorded = ReadText(root.Root() / "manifest.json");
  CHECK(Convert(root).dependencies_recorded == 0);
  CHECK(ReadText(root.Root() / "manifest.json") == recorded);
  CHECK(OutputFiles(root) == authored);
}

TEST_CASE("Zone conversion tracks transitive archetype sources",
          "[content-tables][znd][zone-dependencies]") {
  const extract::SourceFile bank{.path = "OBJ/TEST.SEQ",
                                 .bytes = Bytes(16, std::byte{1})};
  auto sources = ZoneSources(Encoded(SampleZone()));
  sources.push_back(bank);
  const ModelRoot root(sources);
  RecordArchetype(root.Root());
  EditManifest(root, [&bank](content::ConversionManifest& manifest) {
    for (auto& output : manifest.outputs) {
      if (output.id == kArchetypeId) {
        output.dependencies.push_back(
            {.source = bank.path, .source_sha256 = extract::HashOf(bank)});
      }
    }
  });
  REQUIRE(Convert(root).converted == 1);
  const ZoneSnapshot before(root);
  SECTION("deleted source") {
    REQUIRE(fs::remove(root.Root() / "disc" / fs::path(bank.path)));
  }
  SECTION("deleted source index entry") { RemoveSourceEntry(root, bank.path); }
  SECTION("changed source") {
    WriteText(root.Root() / "disc" / fs::path(bank.path), std::string(16, 'x'));
  }
  CheckRefusedConversion(root, "TEST.SEQ", before);
}

TEST_CASE("Zone conversion tracks removed room naming sources",
          "[content-tables][znd][zone-dependencies]") {
  constexpr std::string_view kSource = "SMALL/SCEN001.ARM";
  auto sources = ZoneSources(Encoded(SampleZone()));
  sources.push_back({.path = std::string(kSource), .bytes = Bytes(4)});
  const ModelRoot root(sources);
  RecordArchetype(root.Root());
  REQUIRE(Convert(root).converted == 1);
  const auto before = OutputFiles(root);
  const auto recorded = ReadText(root.Root() / "manifest.json");
  SECTION("deleted file") {
    REQUIRE(fs::remove(root.Root() / "disc" / fs::path(kSource)));
  }
  SECTION("removed from the source inventory") {
    RemoveSourceEntry(root, kSource);
  }
  const auto converted = extract::ConvertDiscZones(root.Root(), false);
  REQUIRE_FALSE(converted.has_value());
  CHECK(OutputFiles(root) == before);
  CHECK(ReadText(root.Root() / "manifest.json") == recorded);
}

TEST_CASE("Zone runtime reloads same-size same-timestamp authoring edits",
          "[content-tables][znd][zone-cache]") {
  auto zone = SampleZone();
  const ModelRoot root(ZoneSources(Encoded(zone)));
  RecordArchetype(root.Root());
  REQUIRE(Convert(root).converted == 1);
  CHECK(Loaded(root) == Published(zone));
  const auto previous = LoadTables(root);
  if (!previous) FAIL(previous.error());
  const fs::path path = TableFile(root, ZoneTable::kZones);
  const auto stamp = fs::last_write_time(path);
  EditTable(root, ZoneTable::kZones, "zone.untitled-001,1,no,7,",
            "zone.untitled-001,1,no,8,");
  fs::last_write_time(path, stamp);
  zone.music_id = 8;
  CHECK(Loaded(root) == Published(zone));
  const auto current = LoadTables(root);
  if (!current) FAIL(current.error());
  CHECK(*current != *previous);
  CHECK((*previous)->at(0).music_id == 7);
}

TEST_CASE("Failed zone table reloads preserve the last valid snapshot",
          "[content-tables][znd][zone-cache]") {
  const ModelRoot root(ZoneSources(Encoded(SampleZone())));
  RecordArchetype(root.Root());
  REQUIRE(Convert(root).converted == 1);
  const auto previous = LoadTables(root);
  if (!previous) FAIL(previous.error());
  const fs::path path = TableFile(root, ZoneTable::kZones);
  const std::string valid = ReadText(path);
  const auto stamp = fs::last_write_time(path);
  REQUIRE(fs::remove(path));
  CHECK_FALSE(LoadTables(root).has_value());
  WriteText(path, valid);
  fs::last_write_time(path, stamp);
  CHECK(LoadTables(root) == previous);
}

TEST_CASE("Zone runtime rejects metadata-preserving invalid edits",
          "[content-tables][znd][zone-cache]") {
  const ModelRoot root(ZoneSources(Encoded(SampleZone())));
  RecordArchetype(root.Root());
  REQUIRE(Convert(root).converted == 1);
  const auto previous = LoadTables(root);
  if (!previous) FAIL(previous.error());
  // A malformed zone field.
  const fs::path path = TableFile(root, ZoneTable::kZones);
  const std::string_view from = ",7,";
  const std::string_view to = ",x,";
  const auto stamp = fs::last_write_time(path);
  const std::string valid = ReadText(path);
  std::string edited = valid;
  const auto at = edited.find(from);
  REQUIRE(at != std::string::npos);
  edited.replace(at, from.size(), to);
  WriteText(path, edited);
  fs::last_write_time(path, stamp);
  CHECK_FALSE(LoadTables(root).has_value());
  WriteText(path, valid);
  fs::last_write_time(path, stamp);
  CHECK(LoadTables(root) == previous);
}

// A zone read that loaded from its conversion has no disc request, yet stays
// in flight until the load awaiting it releases it; otherwise that load reads
// the zone again (#560).
TEST_CASE("A converted zone read stays in flight until it is released",
          "[content-tables][znd][field]") {
  const Bytes source = Encoded(SampleZone());
  const ModelRoot root(ZoneSources(source));
  RecordArchetype(root.Root());
  CHECK(Convert(root).converted == 1);
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::Open(root.Root()).has_value());
  const LiveZoneReadFixture live(source.size());

  const bool prefetch = GENERATE(false, true);
  VS::Field::SetLiveRoomPrefetch(prefetch);
  VS::Field::LiveQueueZoneLoad(0, 0);
  VS::Field::SetLiveRoomPrefetch(!prefetch);
  CHECK(VS::Field::LiveFileReadPending());
  VS::Field::LiveForgetFileReads();
  CHECK_FALSE(VS::Field::LiveFileReadPending());
  VS::Field::LiveQueueZoneLoad(0, 2);
  CHECK(VS::Field::LiveFileReadPending());
  VS::Field::LiveForgetFileReads();
  CHECK_FALSE(VS::Field::LiveFileReadPending());
}

// A saved location's zone number and room slot name the room the zone's room
// table holds there (the save summary's room, #198).
TEST_CASE("A zone's room slots name their converted rooms",
          "[content-tables][znd]") {
  const ModelRoot root(ZoneSources(Encoded(SampleZone())));
  RecordArchetype(root.Root());
  CHECK(Convert(root).converted == 1);
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::Open(root.Root()).has_value());
  const content::DataStore& store = *content::DataStore::Get();
  CHECK(content::ZoneSlotRoomId(store, 1, 0) == kRoomId);
  CHECK(content::ZoneSlotRoomId(store, 1, 2) == kSmallRoomId);
  CHECK(ErrorOf(content::ZoneSlotRoomId(store, 1, 1)) ==
        "zone.untitled-001 room slot 1 is empty");
  CHECK(ErrorOf(content::ZoneSlotRoomId(store, 1, 3)) ==
        "zone.untitled-001 has no room slot 3");
  CHECK(ErrorOf(content::ZoneSlotRoomId(store, 2, 0)) ==
        "the zone tables hold no zone 2");
}

TEST_CASE("The zone converter names the read it cannot resolve",
          "[content-tables][znd]") {
  struct Refused {
    content::ZndFile zone;
    bool archetype = true;
    std::string_view error;
  };
  content::ZndFile mid_room = SampleZone();
  mid_room.rooms.at(0).sector = kRoomSector + 1;
  content::ZndFile short_room = SampleZone();
  short_room.rooms.at(0).bytes = kSector;
  content::ZndFile no_tims = SampleZone();
  no_tims.textures.emplace();
  // A disc template whose reserved bytes the tables would not rebuild.
  content::ZndFile padded = SampleZone();
  padded.enemies.at(0).data.at(0x33) = std::byte{5};
  content::ZndFile unflagged = SampleZone();
  unflagged.enemies.at(0).data.at(0x238 + 0x52) = std::byte{};
  // Limb 0's second action slot (+0x14) holding the first slot's index.
  content::ZndFile misindexed = SampleZone();
  misindexed.enemies.at(0).data.at(0x238 + 0x17) = std::byte{};
  // A blade (at 0x34) naming the inventory slot it came from (+0x17).
  content::ZndFile slotted = SampleZone();
  slotted.enemies.at(0).data.at(0x34 + 0x17) = std::byte{2};
  // Template 0 loading ZUD entry 1 (0x460), not its own.
  content::ZndFile borrowed = SampleZone();
  borrowed.enemies.at(0).data.at(0x460) = std::byte{1};
  // The AI settings' unread low bits (0x2C bits 0-1) set.
  content::ZndFile low_bits = SampleZone();
  low_bits.enemies.at(0).data.at(0x2C) |= std::byte{2};
  // The blade's (0x34) class array tail (+0x26) set.
  content::ZndFile class_tail = SampleZone();
  class_tail.enemies.at(0).data.at(0x34 + 0x26) = std::byte{4};
  const std::vector<Refused> refusals{
      {mid_room, true,
       "MAP/ZONE001.ZND: room slot 0: sector 101 (4096 bytes) is no "
       "extracted .MPD file's read"},
      {short_room, true,
       "MAP/ZONE001.ZND: room slot 0: sector 100 (2048 bytes) is no "
       "extracted .MPD file's read"},
      {no_tims, true,
       "MAP/ZONE001.ZND: an empty texture table has no native form"},
      {padded, true,
       "MAP/ZONE001.ZND: enemy.map.zone001.00: reserved byte 0x033 is 5, not "
       "padding 0"},
      {unflagged, true,
       "MAP/ZONE001.ZND: enemy.map.zone001.00: reserved byte 0x28A is 0, not "
       "the 1 its armor_material gives"},
      {misindexed, true,
       "MAP/ZONE001.ZND: enemy.map.zone001.00: reserved byte 0x24F is 0, not "
       "the 1 it always holds"},
      {slotted, true,
       "MAP/ZONE001.ZND: enemy.map.zone001.00: reserved byte 0x04B is 2, not "
       "the 0 it always holds"},
      {borrowed, true,
       "MAP/ZONE001.ZND: enemy.map.zone001.00: reserved byte 0x460 is 1, not "
       "the 0 its slot 0 gives"},
      {low_bits, true,
       "MAP/ZONE001.ZND: enemy.map.zone001.00: bits 0x03 of reserved byte "
       "0x02C are 2, not padding 0"},
      {class_tail, true,
       "MAP/ZONE001.ZND: enemy.map.zone001.00: reserved byte 0x05A is 4, not "
       "the 0 it always holds"},
      {SampleZone(), false,
       "MAP/ZONE001.ZND: enemy.map.zone001.00 loads archetype.bb-1, "
       "which the zud-json converter has not recorded (convert the models "
       "first)"},
  };
  for (const Refused& refused : refusals) {
    CAPTURE(refused.error);
    const ModelRoot root(ZoneSources(Encoded(refused.zone)));
    if (refused.archetype) RecordArchetype(root.Root());
    CHECK(ErrorOf(extract::ConvertDiscZones(root.Root(), false)) ==
          refused.error);
  }
}

TEST_CASE("Old zone authoring upgrades without overwriting native edits",
          "[zone-authoring][content-tables][znd]") {
  const auto source = Encoded(SampleZone());
  const ModelRoot root(ZoneSources(source));
  RecordArchetype(root.Root());
  REQUIRE(Convert(root).converted == 1);
  CheckEditedZone(root);
  const auto edited = Loaded(root);
  const auto templates = LegacyZoneAuthoring(root);
  REQUIRE(AnyTemplateFile(root, templates));
  CHECK(Convert(root).unchanged == 1);
  CHECK(Loaded(root) == edited);
  // Version 20's template tables and schemas are deleted and unlisted.
  CHECK_FALSE(AnyTemplateFile(root, templates));
  CheckUpgradedKinds(root);
  const auto repeat = extract::UpgradeZoneAuthoring(root.Root());
  if (!repeat) FAIL(repeat.error());
  CHECK(repeat->written == 0);
  CHECK(repeat->removed == 0);
}

TEST_CASE("Failed zone authoring upgrades preserve files and converter version",
          "[zone-authoring][content-tables][znd]") {
  const ModelRoot root(ZoneSources(Encoded(SampleZone())));
  RecordArchetype(root.Root());
  REQUIRE(Convert(root).converted == 1);
  const auto templates = LegacyZoneAuthoring(root);
  // An enemies row its header does not describe.
  const fs::path enemies = TableFile(root, ZoneTable::kEnemies);
  WriteText(enemies, ReadText(enemies) + "bad\n");
  const auto before = OutputFiles(root);
  const auto manifest = ReadText(root.Root() / "manifest.json");
  const auto upgraded = extract::UpgradeZoneAuthoring(root.Root());
  REQUIRE_FALSE(upgraded.has_value());
  CHECK(AnyTemplateFile(root, templates));
  CHECK(OutputFiles(root) == before);
  CHECK(ReadText(root.Root() / "manifest.json") == manifest);
}

TEST_CASE("Zone authoring cannot publish new tables before registration",
          "[zone-authoring][znd][table-repair]") {
  const ModelRoot root(ZoneSources(Encoded(SampleZone())));
  RecordArchetype(root.Root());
  REQUIRE(Convert(root).converted == 1);
  const auto templates = LegacyZoneAuthoring(root);
  const ZoneSnapshot before(root);
  const auto conflict = root.Root() / "manifest.json.bak";
  WriteText(conflict, "unrelated");
  const auto refused = extract::UpgradeZoneAuthoring(root.Root());
  REQUIRE_FALSE(refused);
  CHECK(refused.error().contains("manifest.json"));
  before.CheckUnchanged(root);
  CHECK(ReadText(conflict) == "unrelated");
  REQUIRE(fs::remove(conflict));
  REQUIRE(extract::UpgradeZoneAuthoring(root.Root()));
  CHECK_FALSE(AnyTemplateFile(root, templates));
  CHECK(Required(extract::UpgradeZoneAuthoring(root.Root())).written == 0);
}

TEST_CASE("Zone authoring refuses numeric kinds beside an enemy-kinds table",
          "[zone-authoring][content-tables][znd]") {
  const ModelRoot root(ZoneSources(Encoded(SampleZone())));
  RecordArchetype(root.Root());
  REQUIRE(Convert(root).converted == 1);
  const auto kinds = TableFile(root, ZoneTable::kKinds);
  const auto text = ReadText(kinds);
  LegacyZoneAuthoring(root);
  WriteText(kinds, text);
  CHECK(ErrorOf(extract::UpgradeZoneAuthoring(root.Root())) ==
        "catalogs/enemies/enemy-kinds.csv exists, but the enemies table names "
        "kinds by number (sub_type)");
}

// Version 15 named each room by its disc file, and the labels pass captioned
// an unnamed room by that id; both follow the room's id.
TEST_CASE("Zone room tables that name rooms by disc file upgrade to room ids",
          "[zone-authoring][content-tables][znd]") {
  const Bytes source = Encoded(SampleZone());
  const ModelRoot root(ZoneSources(source));
  RecordArchetype(root.Root());
  REQUIRE(Convert(root).converted == 1);
  const fs::path rooms = TableFile(root, ZoneTable::kRooms);
  WriteText(rooms,
            "zone,display_name,slot,room\n"
            "zone.map.zone001,Room room.map.map001,0,room.map.map001\n"
            "zone.map.zone001,Cellar,2,room.map.map002\n");
  const auto upgraded = extract::UpgradeZoneAuthoring(root.Root());
  if (!upgraded) FAIL(upgraded.error());
  CHECK(ReadText(rooms) ==
        "zone,display_name,slot,room\n"
        "zone.untitled-001,Room room.untitled-001,0,room.untitled-001\n"
        "zone.untitled-001,Cellar,2,room.untitled-002\n");
  CHECK(Loaded(root) == Published(SampleZone()));
  // A disc file the data does not hold names no room.
  WriteText(rooms, "zone,slot,room\nzone.map.zone001,0,room.map.map009\n");
  CHECK(ErrorOf(extract::UpgradeZoneAuthoring(root.Root())) ==
        "catalogs/world/zone-rooms.csv line 2: room.map.map009 is no "
        "extracted room");
}

namespace {
// Rewrites zone 1's zones and zone-rooms tables as version 18 wrote them:
// named by disc file, without the legacy_zone and dummy columns.
void RecordDiscFileZones(const fs::path& zones, const fs::path& rooms) {
  const auto replace = [](std::string text, std::string_view from,
                          std::string_view to) {
    const std::size_t at = text.find(from);
    REQUIRE(at != std::string::npos);
    if (at != std::string::npos) text.replace(at, from.size(), to);
    return text;
  };
  std::string legacy = replace(ReadText(zones), ",legacy_zone,dummy", "");
  legacy = replace(replace(legacy, ",1,no,", ","), "zone.untitled-001,",
                   "zone.map.zone001,");
  WriteText(zones, legacy);
  WriteText(rooms, replace(ReadText(rooms), "zone.untitled-001,",
                           "zone.map.zone001,"));
}
}  // namespace

// Version 18 named each zone by its disc file and had no legacy_zone or dummy
// column; the upgrade names zones by their semantic id.
TEST_CASE("Zone tables that name zones by disc file upgrade to zone ids",
          "[zone-authoring][content-tables][znd]") {
  const Bytes source = Encoded(SampleZone());
  const ModelRoot root(ZoneSources(source));
  RecordArchetype(root.Root());
  REQUIRE(Convert(root).converted == 1);
  const fs::path zones = TableFile(root, ZoneTable::kZones);
  const fs::path rooms = TableFile(root, ZoneTable::kRooms);
  const std::string current = ReadText(zones);
  const std::string edited = ReadText(rooms);
  RecordDiscFileZones(zones, rooms);
  const auto upgraded = extract::UpgradeZoneAuthoring(root.Root());
  if (!upgraded) FAIL(upgraded.error());
  CHECK(ReadText(zones) == current);
  CHECK(ReadText(rooms) == edited);
  CHECK(Loaded(root) == Published(SampleZone()));
  // A second upgrade changes nothing.
  REQUIRE(extract::UpgradeZoneAuthoring(root.Root()).has_value());
  CHECK(ReadText(zones) == current);
  CHECK(ReadText(rooms) == edited);
}

namespace {
// The zone's music and wave bank cells as the converter writes them: music 7
// and the wave bank the original pairs with it, file 85.
std::string AudioCells() {
  return std::format(",{},{},", VS::test_support::TestMusicAssetId(7),
                     VS::test_support::TestWaveBankAssetId(85));
}

std::string Replaced(std::string text, std::string_view from,
                     std::string_view to) {
  const std::size_t at = text.find(from);
  REQUIRE(at != std::string::npos);
  if (at != std::string::npos) text.replace(at, from.size(), to);
  return text;
}

std::expected<content::ZoneAudio, std::string> LiveAudio(
    const ModelRoot& root) {
  content::DataStore::ScopedOverride restore;
  if (auto opened = content::DataStore::Open(root.Root()); !opened) {
    return std::unexpected(opened.error());
  }
  auto live = content::LoadLiveZone(*content::DataStore::Get(), kZoneSector);
  if (!live) return std::unexpected(live.error());
  return (*live)->audio;
}
}  // namespace

// Version 19 zones named no music or wave bank asset; the upgrade names the
// ones the zone's music_id loads, as conversion does.
TEST_CASE("Zone tables without audio asset ids upgrade from music_id",
          "[zone-authoring][content-tables][znd]") {
  const Bytes source = Encoded(SampleZone());
  const ModelRoot root(ZoneSources(source));
  RecordArchetype(root.Root());
  REQUIRE(Convert(root).converted == 1);
  const fs::path zones = TableFile(root, ZoneTable::kZones);
  const std::string current = ReadText(zones);
  CHECK(current.contains(",music_id,music,wave_bank,"));
  CHECK(current.contains(",7" + AudioCells()));
  WriteText(zones, Replaced(Replaced(current, ",music,wave_bank,", ","),
                            AudioCells(), ","));
  const auto upgraded = extract::UpgradeZoneAuthoring(root.Root());
  if (!upgraded) FAIL(upgraded.error());
  CHECK(ReadText(zones) == current);
  REQUIRE(extract::UpgradeZoneAuthoring(root.Root()).has_value());
  CHECK(ReadText(zones) == current);
  CHECK(Loaded(root) == Published(SampleZone()));
}

// The zone plays what its row names; music_id stays the number scripts
// compare. A row naming audio the catalog's tables lack does not load.
TEST_CASE("A zone row's audio asset ids choose its music and wave bank",
          "[content-tables][znd]") {
  namespace support = VS::test_support;
  const ModelRoot root(ZoneSources(Encoded(SampleZone())));
  RecordArchetype(root.Root());
  REQUIRE(Convert(root).converted == 1);
  CHECK(Required(LiveAudio(root)) ==
        content::ZoneAudio{.music = 7, .wave_bank = 85});
  const fs::path zones = TableFile(root, ZoneTable::kZones);
  const std::string current = ReadText(zones);
  const auto edit = [&](const std::string& music, const std::string& wave) {
    WriteText(zones,
              Replaced(current, AudioCells(), "," + music + "," + wave + ","));
  };
  edit(support::TestMusicAssetId(16), support::TestWaveBankAssetId(69));
  CHECK(Required(LiveAudio(root)) ==
        content::ZoneAudio{.music = 16, .wave_bank = 69});
  edit(support::TestWaveBankAssetId(69), support::TestWaveBankAssetId(69));
  CHECK(ErrorOf(LiveAudio(root)) ==
        "zone.untitled-001 music: 'asset.test.wave0069' is not in the audio "
        "catalog's music table");
  edit(support::TestMusicAssetId(16), "asset.test.missing");
  CHECK(ErrorOf(LiveAudio(root)) ==
        "zone.untitled-001 wave_bank: the asset catalog has no asset "
        "'asset.test.missing'");
  edit(support::TestMusicAssetId(0), support::TestWaveBankAssetId(69));
  CHECK(ErrorOf(LiveAudio(root)) ==
        "zone.untitled-001 music: 'asset.test.music000' is music 0, which "
        "plays nothing");
  edit(support::TestMusicAssetId(16), "");
  CHECK(ErrorOf(LiveAudio(root))
            .contains("music and wave_bank are both set or both empty"));
  content::ZoneRecord record{.id = "zone.test",
                             .music = support::TestMusicAssetId(16),
                             .wave_bank = support::TestWaveBankAssetId(69),
                             .rooms = {},
                             .textures = {},
                             .enemies = {}};
  CHECK(ErrorOf(content::ZoneAudioOf(record, nullptr)) ==
        "zone.test: no asset catalog resolves its music");
}

namespace {
// Zone 1's sources with field location destinations 0 and 1 leading to its
// rooms 0 and 2.
std::vector<extract::SourceFile> FieldLocationZoneSources() {
  extract::FieldLocationsSource original;
  original.destinations[0] = {.zone = 1, .room = 0};
  original.destinations[1] = {.zone = 1, .room = 2};
  const auto padded = [](std::size_t offset, const Bytes& records) {
    Bytes bytes(offset);
    bytes.insert(bytes.end(), records.begin(), records.end());
    return bytes;
  };
  std::vector<extract::SourceFile> sources = ZoneSources(Encoded(SampleZone()));
  sources.push_back(
      {.path = "SLUS_010.40",
       .bytes = padded(extract::kFieldLocationsSourceOffset,
                       extract::ReconstructFieldLocationsSource(original))});
  sources.push_back(
      {.path = "BATTLE/BATTLE.PRG",
       .bytes = padded(extract::kCountableRoomsSourceOffset,
                       extract::ReconstructCountableRoomsSource(original))});
  return sources;
}

// Writes `table` as version 1 recorded it, naming rooms by disc file, and
// marks the field locations converted by that version.
void RecordDiscFileLocations(const ModelRoot& root, const fs::path& table,
                             std::string legacy) {
  const auto rename = [&legacy](std::string_view from, std::string_view to) {
    for (std::size_t at = legacy.find(from); at != std::string::npos;
         at = legacy.find(from)) {
      legacy.replace(at, from.size(), to);
    }
  };
  rename("room.untitled-00", "room.map.map00");
  rename("zone.untitled-001", "zone.map.zone001");
  WriteText(table, legacy);
  auto manifest = Required(content::LoadConversionManifest(root.Root()));
  REQUIRE(manifest.has_value());
  if (!manifest) return;
  manifest->converters[std::string(content::kFieldLocationsConverter.name)] =
      content::kFieldLocationsConverter.version - 1;
  REQUIRE(extract::WriteConversionManifest(root.Root(), *manifest).has_value());
}
}  // namespace

// Version 1 named each field location, and the room it leads to, by the
// room's disc file; an authored table keeps its edits with the rooms renamed.
TEST_CASE("Field locations that name rooms by disc file upgrade to room ids",
          "[field-locations][content-tables][znd]") {
  const ModelRoot root(FieldLocationZoneSources());
  RecordArchetype(root.Root());
  REQUIRE(Convert(root).converted == 1);
  REQUIRE(extract::ConvertDiscFieldLocations(root.Root(), false).has_value());
  const fs::path table = root.Root() / fs::path(content::kFieldLocationsPath);
  const std::string converted = ReadText(table);
  const std::string_view caption = "Location 1 (zone 1 room 2)";
  REQUIRE(converted.contains(
      std::format("location.untitled-002,{},1,zone.untitled-001,"
                  "room.untitled-002,",
                  caption)));
  std::string edited = converted;
  edited.replace(edited.find(caption), caption.size(), "Cellar door");
  RecordDiscFileLocations(root, table, edited);
  const auto upgraded = extract::ConvertDiscFieldLocations(root.Root(), false);
  if (!upgraded) FAIL(upgraded.error());
  CHECK(upgraded->converted == 1);
  CHECK(ReadText(table) == edited);
}

TEST_CASE("Committed zone table schemas match the converter's",
          "[content-tables][znd]") {
  for (const ZoneTable table : content::kZoneTables) {
    const std::string path = content::ZoneTableSchemaPath(table);
    CAPTURE(path);
    const auto committed = RepositoryPath(fs::path("Native") / "Content" /
                                          "schemas" / fs::path(path));
    // The template tables are import-only, so no schema is committed.
    CHECK(committed.has_value() == content::IsPublishedZoneTable(table));
    if (!committed) continue;
    std::string text = ReadText(*committed);
    std::erase(text, '\r');
    CHECK(text == content::FormatTableSchema(content::ZoneTableSpec(table)));
  }
}

// One extracted zone's published tables and the templates decoded from its
// file rebuild that file byte for byte, and it loads as its records.
void CheckExtractedZone(const content::DataStore& store,
                        std::span<const content::ZoneRecord> zones,
                        std::span<const content::ZoneRecord> templates,
                        const content::DataStore::Entry& entry) {
  CAPTURE(entry.path);
  const Bytes original = ReadModel(store.FileOf(entry));
  const auto number = content::ZoneFileNumber(entry.path);
  REQUIRE(number.has_value());
  const auto zone =
      std::ranges::find(zones, *number, &content::ZoneRecord::legacy_zone);
  const auto source =
      std::ranges::find(templates, *number, &content::ZoneRecord::legacy_zone);
  REQUIRE(zone != zones.end());
  REQUIRE(source != templates.end());
  CHECK(zone->enemies.empty());
  content::ZoneRecord record = *zone;
  record.enemies = source->enemies;
  const auto file =
      content::ZndFileOf(record, content::StoreZoneResolver(store));
  INFO(ErrorOf(file));
  REQUIRE(file.has_value());
  CHECK(Encoded(*file) == original);
  const auto live = content::LoadLiveZone(store, entry.lba);
  INFO(ErrorOf(live));
  REQUIRE(live.has_value());
  CheckLiveZone(**live, Required(content::DecodeZndFile(original)));
}

TEST_CASE(
    "Extracted ZND zones load from their tables as exact bytes and records",
    "[content-tables][znd][extract]") {
  const auto models = ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  content::DataStore::ScopedOverride restore;
  const auto opened =
      content::DataStore::OpenShared(models->parent_path().parent_path());
  INFO(ErrorOf(opened));
  REQUIRE(opened.has_value());
  const content::DataStore* store = content::DataStore::Get();
  REQUIRE(store != nullptr);
  const auto required = store->RequireConversions();
  INFO(ErrorOf(required));
  REQUIRE(required.has_value());
  const auto records = Required(content::LoadConvertedZoneTables(*store));
  const auto templates = Required(
      extract::ReadSourceZoneTemplates(store->Root(), store->Entries()));
  std::size_t zones = 0;
  for (const content::DataStore::Entry& entry : store->Entries()) {
    if (entry.form != "raw" || !entry.path.ends_with(content::kZndExtension)) {
      continue;
    }
    CheckExtractedZone(*store, *records, templates, entry);
    ++zones;
  }
  CHECK(zones == kExtractedZoneCount);
}
