#include "Extract/AssetLabels.hpp"

#include <algorithm>
#include <array>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "Content/ActorArchetype.hpp"
#include "Content/BackgroundAssets.hpp"
#include "Content/CatalogTable.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/CreditsTimeline.hpp"
#include "Content/DataStore.hpp"
#include "Content/EndingArt.hpp"
#include "Content/GameTextCodec.hpp"
#include "Content/HelpAtlas.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/JsonText.hpp"
#include "Content/MaterialCatalog.hpp"
#include "Content/NativeText.hpp"
#include "Content/ResultImages.hpp"
#include "Content/SaveScreenAssets.hpp"
#include "Content/TitleImages.hpp"
#include "Content/WepFile.hpp"
#include "Content/WepModelFiles.hpp"
#include "Content/WorkshopRecipes.hpp"
#include "Content/ZoneTables.hpp"
#include "Core/Log.hpp"
#include "Extract/AnimationSetNaming.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/RoomNaming.hpp"
#include "Extract/SaveScreenConversion.hpp"
#include "Extract/SaveTextConversion.hpp"
#include "Extract/ShpModelConversion.hpp"
#include "Extract/WorkshopAuthoring.hpp"
#include "Extract/ZndConversion.hpp"
#include "Platform/Paths.hpp"
#include "Render/EncodedText.hpp"

namespace VS::Extract {
namespace {
namespace fs = std::filesystem;
using Json = Content::JsonDocument;
using Check = std::expected<void, std::string>;
using Names = std::set<std::string, std::less<>>;
using NameMap = std::map<std::string, Names, std::less<>>;
constexpr std::size_t kNameBytes = 24;
constexpr std::string_view kItemNames = "MENU/ITEMNAME.BIN";
constexpr std::string_view kKinds = "enemy-kinds";
constexpr std::uint32_t kBattleLoadAddress = 0x80068800u;
// BATTLE.PRG's limb names: original addresses decoded as file offsets. Each
// text starts with a '#' the labels can skip (TargetingLive.cpp SetLabelText);
// name 0 is empty.
// decomp: vs_battle_limbNames (src/BATTLE/BATTLE.PRG/battleUi.h:269)
constexpr std::size_t kLimbNamesAt = 0x81E20;
constexpr std::size_t kLimbNameCount = 20;
constexpr std::size_t kPointerBytes = 4;
constexpr char kLimbNameMarker = '#';

std::string Join(const Names& names) {
  std::string joined;
  for (const std::string& name : names) {
    if (!joined.empty()) joined += " / ";
    joined += name;
  }
  return joined;
}

std::string TextOf(std::span<const std::byte> bytes) {
  if (bytes.empty()) return {};
  return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

std::expected<bool, std::string> Present(const fs::path& path) {
  std::error_code error;
  const bool present = fs::is_regular_file(path, error);
  if (error && error != std::errc::no_such_file_or_directory) {
    return std::unexpected(
        std::format("{}: {}", Platform::PathText(path), error.message()));
  }
  return present;
}

std::expected<Json, std::string> ReadJson(const fs::path& root,
                                          std::string_view file) {
  auto bytes = ReadFileBytes(root / Platform::Utf8Path(file));
  if (!bytes) return std::unexpected(bytes.error());
  return Content::ParseJsonText(*bytes, file);
}

std::expected<std::string, std::string> ReadText(const fs::path& root,
                                                 std::string_view file) {
  auto bytes = ReadFileBytes(root / Platform::Utf8Path(file));
  if (!bytes) return std::unexpected(bytes.error());
  return TextOf(*bytes);
}

struct Table {
  std::string path;
  const Content::TableSpec* spec = nullptr;
  std::vector<Content::CsvRecord> records;
  std::vector<Content::TableRow> rows;

  std::size_t Column(std::string_view name) const {
    const auto column =
        std::ranges::find(spec->columns, name, &Content::ColumnSpec::name);
    if (column == spec->columns.end()) {
      throw std::logic_error(std::format("{}: no column {}", path, name));
    }
    return static_cast<std::size_t>(column - spec->columns.begin());
  }
  const std::string& Cell(std::size_t row, std::string_view name) const {
    return rows.at(row).cells.at(Column(name));
  }
  std::int64_t Number(std::size_t row, std::string_view name) const {
    return rows.at(row).values.at(Column(name));
  }
};

std::expected<Table, std::string> ParseTable(std::string path,
                                             const Content::TableSpec& spec,
                                             const std::string& text) {
  auto records = Content::ParseCsv(text, path);
  if (!records) return std::unexpected(records.error());
  auto rows = Content::ReadTable(spec, text, path);
  if (!rows) return std::unexpected(rows.error());
  return Table{.path = std::move(path),
               .spec = &spec,
               .records = std::move(*records),
               .rows = std::move(*rows)};
}

std::expected<std::vector<Table>, std::string> LoadTables(
    const fs::path& root) {
  std::map<std::string, const Content::TableSpec*> specs;
  for (const auto table : Content::kPublishedZoneTables) {
    specs.emplace(Content::ZoneTablePath(table),
                  &Content::ZoneTableSpec(table));
  }
  for (const auto kind : Content::kWorkshopKinds) {
    for (const auto part : Content::kWorkshopTableParts) {
      specs.emplace(Content::WorkshopTablePath(kind, part),
                    &Content::WorkshopTableSpec(kind, part));
    }
  }
  std::vector<Table> tables;
  for (const auto& [path, spec] : specs) {
    auto present = Present(root / Platform::Utf8Path(path));
    if (!present) return std::unexpected(present.error());
    if (!*present) continue;
    auto text = ReadText(root, path);
    if (!text) return std::unexpected(text.error());
    auto parsed = ParseTable(path, *spec, *text);
    if (!parsed) return std::unexpected(parsed.error());
    tables.push_back(*std::move(parsed));
  }
  return tables;
}

struct Templates {
  Table enemies;
  Table parts;
};

// The source zones' enemy templates and their equipment parts, decoded from
// the disc as the enemy import reads them; none without zone sources. They
// name the enemies, kinds and archetypes; they are not published (#199).
std::expected<std::optional<Templates>, std::string> LoadTemplates(
    const fs::path& root, const RunStart& run) {
  if (std::ranges::none_of(run.entries, [](const auto& entry) {
        return entry.path.ends_with(Content::kZndExtension);
      })) {
    return std::nullopt;
  }
  auto zones = ReadSourceZoneTemplates(root, run.entries);
  if (!zones) return std::unexpected(zones.error());
  // The limbs name their actions from the action catalog.
  auto text = Content::FormatZoneTables(
      *zones, [&root](std::string_view path) { return ReadText(root, path); });
  if (!text) return std::unexpected(text.error());
  const auto parse =
      [&text](Content::ZoneTable table) -> std::expected<Table, std::string> {
    return ParseTable(Content::ZoneTablePath(table),
                      Content::ZoneTableSpec(table),
                      text->at(static_cast<std::size_t>(table)));
  };
  auto enemies = parse(Content::ZoneTable::kEnemies);
  if (!enemies) return std::unexpected(enemies.error());
  auto parts = parse(Content::ZoneTable::kParts);
  if (!parts) return std::unexpected(parts.error());
  return Templates{.enemies = *std::move(enemies), .parts = *std::move(parts)};
}

std::expected<std::string, std::string> NameCell(const Table& table,
                                                 std::size_t row,
                                                 std::string_view column) {
  const std::string& cell = table.Cell(row, column);
  const std::size_t line = table.rows.at(row).line;
  const auto bytes = Content::EncodeZoneName(cell, std::format("'{}'", cell));
  if (!bytes) {
    return std::unexpected(
        Content::CellError(table.path, line, column, bytes.error()));
  }
  auto name = DecodeAssetName(*bytes);
  if (!name) {
    return std::unexpected(
        Content::CellError(table.path, line, column, name.error()));
  }
  return name;
}

struct LabelIndex {
  std::vector<std::string> items;
  std::map<std::string, std::string, std::less<>> enemy_archetypes;
  // Each enemy kind's first template name, in table order.
  std::map<std::string, std::string, std::less<>> kinds;
  std::map<std::string, std::string, std::less<>> results;
  // Each named room's area-map name, by room id.
  std::map<std::string, std::string, std::less<>> rooms;
  std::map<std::string, std::string, std::less<>> zones;
  NameMap ids;
  NameMap weapons;
  NameMap shields;
  // Each workshop blade and shield name, by the WEP file it shows.
  NameMap equipment;
  NameMap files;
  NameMap sources;

  std::string Item(std::int64_t id) const {
    if (id >= 0 && static_cast<std::uint64_t>(id) < items.size()) {
      const std::string& name = items.at(static_cast<std::size_t>(id));
      if (!name.empty()) return name;
    }
    return std::format("Item {}", id);
  }
  std::string Result(std::string_view id) const {
    const auto found = results.find(id);
    return found == results.end() ? std::string(id) : found->second;
  }
  std::string Zone(std::string_view id) const {
    const auto found = zones.find(id);
    return found == zones.end() ? std::format("Zone {}", id) : found->second;
  }
  std::string Room(std::string_view id) const {
    const auto found = rooms.find(id);
    return found == rooms.end() ? std::format("Room {}", id) : found->second;
  }
};

Check LoadItemNames(const fs::path& root, const RunStart& run,
                    LabelIndex& names) {
  if (std::ranges::find(run.entries, kItemNames,
                        &Content::DataStore::Entry::path) ==
      run.entries.end()) {
    return {};
  }
  auto loaded = ReadItemDisplayNames(root);
  if (!loaded) return std::unexpected(loaded.error());
  names.items = std::move(*loaded);
  return {};
}

std::uint32_t ReadPointer(std::span<const std::byte> data, std::size_t at) {
  std::uint32_t word = 0;
  for (std::size_t index = 0; index < kPointerBytes; ++index) {
    word |= std::to_integer<std::uint32_t>(data[at + index])
            << (CHAR_BIT * index);
  }
  return word;
}

Check IndexWorld(const fs::path& root, const RunStart& run, LabelIndex& names) {
  auto rooms = ReadRoomIdentities(root, run.entries);
  if (!rooms) return std::unexpected(rooms.error());
  for (auto& [file, room] : *rooms) {
    if (!room.display_name.empty()) {
      names.sources[file].insert(room.display_name);
      names.rooms.emplace(std::move(room.id), std::move(room.display_name));
    }
  }
  auto zones = ReadZoneIdentities(root, run.entries);
  if (!zones) return std::unexpected(zones.error());
  for (auto& [number, zone] : *zones) {
    if (!zone.display_name.empty()) {
      names.zones.emplace(std::move(zone.id), std::move(zone.display_name));
    }
  }
  auto sets = ReadAnimationSetIdentities(root, run.entries);
  if (!sets) return std::unexpected(sets.error());
  for (const auto& [file, set] : *sets) {
    if (!set.display_name.empty()) {
      names.sources[file].insert("Shared animations: " + set.display_name);
    }
  }
  return {};
}

Check IndexEnemies(const Table& table, LabelIndex& names) {
  for (std::size_t row = 0; row < table.rows.size(); ++row) {
    auto name = NameCell(table, row, "name");
    if (!name) return std::unexpected(name.error());
    auto weapon = NameCell(table, row, "weapon_name");
    if (!weapon) return std::unexpected(weapon.error());
    const std::string& id = table.Cell(row, "id");
    const std::string& archetype = table.Cell(row, "archetype");
    names.enemy_archetypes[id] = archetype;
    if (!name->empty()) {
      names.kinds.try_emplace(table.Cell(row, "kind"), *name);
      names.ids[archetype].insert(*name);
    }
    if (!weapon->empty()) names.weapons[archetype].insert(*weapon);
  }
  return {};
}

void IndexParts(const Table& table, LabelIndex& names) {
  for (std::size_t row = 0; row < table.rows.size(); ++row) {
    const auto owner = names.enemy_archetypes.find(table.Cell(row, "enemy"));
    if (owner == names.enemy_archetypes.end()) continue;
    const std::string& part = table.Cell(row, "part");
    if (part == "shield.base") {
      names.shields[owner->second].insert(
          names.Item(table.Number(row, "item_id")));
    } else if (part == "weapon.blade") {
      names.weapons[owner->second].insert(
          names.Item(table.Number(row, "item_id")));
    }
  }
}

std::expected<bool, std::string> IndexItemLabels(const fs::path& root,
                                                 LabelIndex& names) {
  auto present = Present(root / Platform::Utf8Path(Content::kItemTablePath));
  if (!present) return std::unexpected(present.error());
  if (!*present) return false;
  auto text = ReadText(root, Content::kItemTablePath);
  if (!text) return std::unexpected(text.error());
  const auto items = ParseTable(std::string(Content::kItemTablePath),
                                Content::ItemTableSpec(), *text);
  if (!items) return std::unexpected(items.error());
  const auto& header = items->records.front().fields;
  const auto caption = std::ranges::find(header, Content::kDisplayName);
  for (std::size_t row = 0; row < items->rows.size(); ++row) {
    const auto& id = items->Cell(row, "id");
    const auto& model = items->Cell(row, "model");
    std::string label;
    if (caption != header.end()) {
      label = items->records.at(row + 1).fields.at(
          static_cast<std::size_t>(caption - header.begin()));
    }
    if (label.empty()) {
      label = items->Cell(row, "legacy_id").empty()
                  ? id
                  : names.Item(items->Number(row, "legacy_id"));
    }
    names.results.emplace(id, label);
    if (!model.empty() && model != Content::kNoneReference) {
      names.ids[model].insert(label);
    }
  }
  return true;
}

Check IndexResults(const fs::path& root, std::span<const Table> tables,
                   LabelIndex& names) {
  constexpr std::int64_t kEquipmentItemBase = 126;
  const auto indexed = IndexItemLabels(root, names);
  if (!indexed) return std::unexpected(indexed.error());
  for (const Table& table : tables) {
    if (!table.spec->name.ends_with("-results")) continue;
    const bool blade = table.spec->name == "combination-blade-results";
    const bool shown =
        blade || table.spec->name == "combination-shield-results";
    std::map<std::int64_t, std::uint8_t> imported;
    if (shown && !*indexed) {
      auto provenance =
          ReadWorkshopImport(root, blade ? Content::WorkshopKind::kBlade
                                         : Content::WorkshopKind::kShield);
      if (!provenance) return std::unexpected(provenance.error());
      for (const auto& entry : provenance->reserved_bytes) {
        if (entry.offset == kSydModelByte) {
          imported.emplace(entry.legacy_id, entry.value);
        }
      }
    }
    for (std::size_t row = 0; row < table.rows.size(); ++row) {
      const auto& id = table.Cell(row, "id");
      if (!names.results.contains(id) &&
          !table.Cell(row, "legacy_id").empty()) {
        const auto legacy = table.Number(row, "legacy_id");
        names.results[id] =
            legacy == 0 ? "Empty result"
                        : names.Item(legacy + (blade ? 0 : kEquipmentItemBase));
        const auto source = imported.find(legacy);
        if (source != imported.end() && legacy != 0) {
          names
              .equipment[std::format("OBJ/{:02X}{}", source->second,
                                     Content::kWepExtension)]
              .insert(names.results[id]);
        }
      }
    }
  }
  return {};
}

std::string StringMember(const Json& object, std::string_view key) {
  if (!object.is_object()) return {};
  const auto found = object.find(std::string(key));
  return found != object.end() && found->is_string() ? found->get<std::string>()
                                                     : std::string{};
}

std::string ModelFile(const Json& part, std::string_view file) {
  const std::string own = StringMember(part, "file");
  if (own.empty()) return {};
  return std::string(file.substr(0, file.rfind('/') + 1)) + own;
}

void BindNames(const Json& document, std::string_view member,
               const Names& labels, std::string_view file, LabelIndex& names) {
  const auto part = document.find(std::string(member));
  if (part == document.end() || !part->is_object()) return;
  const std::string model = StringMember(*part, "model");
  if (!model.empty()) {
    names.ids[model].insert(labels.begin(), labels.end());
  }
  const std::string own = ModelFile(*part, file);
  if (!own.empty()) {
    names.files[own].insert(labels.begin(), labels.end());
  }
}

Check IndexArchetypes(const fs::path& root,
                      const Content::ConversionManifest& manifest,
                      LabelIndex& names) {
  for (const auto& output : manifest.outputs) {
    if (output.converter != Content::kZudArchetypeConverterName) continue;
    for (const std::string& file : output.files) {
      if (!file.ends_with(".json") || file.ends_with(".image.json")) continue;
      auto json = ReadJson(root, file);
      if (!json) return std::unexpected(json.error());
      if (StringMember(*json, "schema") != Content::kActorArchetypeSchema) {
        continue;
      }
      BindNames(*json, "body", names.ids[output.id], file, names);
      BindNames(*json, "weapon", names.weapons[output.id], file, names);
      BindNames(*json, "shield", names.shields[output.id], file, names);
    }
  }
  for (const auto& output : manifest.outputs) {
    Names& labels = names.ids[output.id];
    if (output.converter == Content::kWepModelConverterName) {
      const auto shown = names.equipment.find(output.source);
      if (shown != names.equipment.end()) {
        labels.insert(shown->second.begin(), shown->second.end());
      }
    }
    names.sources[output.source].insert(labels.begin(), labels.end());
    for (const std::string& file : output.files) {
      names.files[file].insert(labels.begin(), labels.end());
    }
  }
  return {};
}

std::string Material(std::string_view id) {
  constexpr std::array<std::string_view, 8> kMaterials{
      "None", "Wood",   "Leather", "Bronze",
      "Iron", "Hagane", "Silver",  "Damascus"};
  const auto found = std::ranges::find(Content::kMaterialIds, id);
  if (found != Content::kMaterialIds.end()) {
    return std::string(kMaterials.at(
        static_cast<std::size_t>(found - Content::kMaterialIds.begin())));
  }
  return std::string(id);
}

std::string RowLabel(const Table& table, std::size_t row,
                     const LabelIndex& names) {
  const std::string_view kind = table.spec->name;
  if (kind == "zones") return names.Zone(table.Cell(row, "id"));
  if (kind == "zone-rooms") return names.Room(table.Cell(row, "room"));
  if (kind == "zone-textures") return "Texture " + table.Cell(row, "image");
  if (kind == kKinds) {
    const std::int64_t legacy = table.Number(row, "legacy_id");
    const auto named = names.kinds.find(table.Cell(row, "id"));
    return named == names.kinds.end()
               ? std::format("Kind {}", legacy)
               : std::format("{} (kind {})", named->second, legacy);
  }
  if (kind.ends_with("-results")) {
    return names.Result(table.Cell(row, "id"));
  }
  if (kind.ends_with("-pairs")) {
    return std::format("{} + {} -> {}", names.Result(table.Cell(row, "first")),
                       names.Result(table.Cell(row, "second")),
                       names.Result(table.Cell(row, "result")));
  }
  std::string label =
      std::format("{} + {} -> {}", Material(table.Cell(row, "first_material")),
                  Material(table.Cell(row, "second_material")),
                  Material(table.Cell(row, "material")));
  if (kind != "combination-shield-materials") {
    label += std::format(" ({} + {})", table.Cell(row, "first_category"),
                         table.Cell(row, "second_category"));
  }
  return label;
}

// The caption earlier versions generated for a row whose RowLabel has since
// changed (material rules once showed category numbers, rooms no area-map
// name, zones their file's id), or empty.
std::string RetiredRowLabel(const Table& table, std::size_t row) {
  const std::string_view kind = table.spec->name;
  if (kind == "zone-rooms") return "Room " + table.Cell(row, "room");
  if (kind == "zones") {
    return "Zone " + Content::LegacyZoneId(static_cast<std::uint32_t>(
                         table.Number(row, "legacy_zone")));
  }
  if (!kind.ends_with("-materials") || kind == "combination-shield-materials") {
    return {};
  }
  return std::format("{} + {} -> {} (categories {} + {})",
                     Material(table.Cell(row, "first_material")),
                     Material(table.Cell(row, "second_material")),
                     Material(table.Cell(row, "material")),
                     table.Number(row, "first_category"),
                     table.Number(row, "second_category"));
}

Check WriteChanged(const fs::path& root, std::string_view file,
                   const std::string& text, AssetLabelReport& report) {
  auto before = ReadFileBytes(root / Platform::Utf8Path(file));
  if (!before) return std::unexpected(before.error());
  if (TextOf(*before) == text) {
    ++report.unchanged;
    return {};
  }
  const OutputBytes output{
      .name = file,
      .bytes = std::as_bytes(std::span(text.data(), text.size()))};
  auto written = WriteOutputFiles(root, std::span(&output, 1));
  if (!written) return written;
  ++report.written;
  return {};
}

Check LabelTable(const fs::path& root, const Table& table,
                 const LabelIndex& names, bool refresh,
                 AssetLabelReport& report) {
  auto header = table.records.front().fields;
  const auto previous = std::ranges::find(header, Content::kDisplayName);
  const std::size_t label_at =
      static_cast<std::size_t>(previous - header.begin());
  const bool labeled = previous != header.end();
  if (labeled) header.erase(previous);
  header.insert(header.begin() + 1, std::string(Content::kDisplayName));
  std::vector<std::vector<std::string>> records{std::move(header)};
  for (std::size_t row = 0; row < table.rows.size(); ++row) {
    auto cells = table.records.at(row + 1).fields;
    std::string label =
        labeled && !refresh ? cells.at(label_at) : RowLabel(table, row, names);
    // A generated caption of an older version is not an owner edit.
    if (labeled && !refresh) {
      const std::string retired = RetiredRowLabel(table, row);
      if (!retired.empty() && label == retired) {
        label = RowLabel(table, row, names);
      }
    }
    if (labeled) {
      cells.erase(cells.begin() + static_cast<std::ptrdiff_t>(label_at));
    }
    cells.insert(cells.begin() + 1, std::move(label));
    records.push_back(std::move(cells));
  }
  if (auto written =
          WriteChanged(root, table.path, Content::FormatCsv(records), report);
      !written) {
    return written;
  }
  const std::string schema =
      table.path.substr(0, table.path.size() - Content::kCsvSuffix.size()) +
      std::string(Content::kTableSchemaSuffix);
  report.rows += table.rows.size();
  return WriteChanged(root, schema, Content::FormatTableSchema(*table.spec),
                      report);
}

Check PutLabel(Json& object, std::string label, bool refresh,
               std::string_view where) {
  if (!object.is_object()) {
    return std::unexpected(std::format("{} must be an object", where));
  }
  const auto existing = object.find(std::string(Content::kDisplayName));
  if (existing != object.end()) {
    if (!existing->is_string()) {
      return std::unexpected(
          std::format("{}.display_name must be a string", where));
    }
    if (!refresh) label = existing->get<std::string>();
  }
  Json named = {{std::string(Content::kDisplayName), std::move(label)}};
  for (auto& [key, value] : object.items()) {
    if (key != Content::kDisplayName) named[key] = std::move(value);
  }
  object = std::move(named);
  return {};
}

std::string SourceRole(std::string_view source) {
  if (source.starts_with("SOUND/WAVE")) return "Sound bank";
  if (source.starts_with("MUSIC/")) return "Music";
  constexpr std::array<std::pair<std::string_view, std::string_view>, 17>
      kRoles{{{".SHP", "Actor model"},
              {".WEP", "Equipment model"},
              {".ZUD", "Actor archetype"},
              {".ZND", "Zone"},
              {".MPD", "Room"},
              {".ARM", "Area map"},
              {".EVT", "Event script"},
              {".SEQ", "Animation"},
              {".ESQ", "Shared animations"},
              {".ETM", "Texture animation"},
              {".TIM", "Image"},
              {".FBT", "Effect texture"},
              {".FBC", "Effect palette"},
              {".SYD", "Workshop recipes"},
              {".STR", "Movie"},
              {".XA", "Streamed audio"},
              {".P", "Effect package"}}};
  for (const auto& [extension, role] : kRoles) {
    if (source.ends_with(extension)) return std::string(role);
  }
  return "Asset";
}

std::string SourceLabel(const LabelIndex& names, std::string_view source) {
  const auto found = names.sources.find(source);
  if (found != names.sources.end() && !found->second.empty()) {
    return std::format("{} ({})", Join(found->second), source);
  }
  return std::format("{} {}", SourceRole(source), source);
}

std::optional<std::string> HelpAtlasLabel(std::string_view id) {
  for (std::uint32_t topic = 1; topic <= Content::kHelpTopicCount; ++topic) {
    for (const auto depth :
         {Content::ImageDepth::kIndexed4, Content::ImageDepth::kIndexed8}) {
      if (Content::HelpAtlasId(topic, depth) == id) {
        return std::format(
            "{} manual illustration atlas ({})",
            Content::HelpTopicNameOf(topic).title,
            depth == Content::ImageDepth::kIndexed4 ? "4-bit" : "8-bit");
      }
    }
  }
  return std::nullopt;
}

std::string FileLabel(const LabelIndex& names, std::string_view file,
                      const Json& document, std::string_view source) {
  if (file == "catalogs/assets.json") return "Asset catalog";
  if (file == "catalogs/audio.json") return "Audio catalog";
  if (file == "audio/streams/index.json") return "Audio stream index";
  if (file == Content::kCreditsTimelinePath) {
    return "Staff roll text, illustrations and timing";
  }
  std::string declared_source = StringMember(document, "source");
  const auto provenance = document.find("provenance");
  if (declared_source.empty() && provenance != document.end()) {
    declared_source = StringMember(*provenance, "source");
  }
  if (!declared_source.empty()) source = declared_source;
  if (const auto* background = Content::BackgroundAssetForSource(source)) {
    if (file.ends_with(".image.json") || file.ends_with(".background.json")) {
      return std::string(file.ends_with(".image.json")
                             ? "Background image: "
                             : "Background layout: ") +
             std::string(background->display_name);
    }
  }
  if (file.ends_with(".image.json")) {
    const auto id = StringMember(document, "id");
    if (id == Content::kSaveFontImageId) return std::string(kSaveFontLabel);
    if (id == Content::kSaveFileIconsId) return std::string(kFileIconsLabel);
    if (id == Content::kSaveLocationPalettesId) {
      return std::string(kLocationPalettesLabel);
    }
    if (const auto* art = Content::EndingArtById(id)) return art->display_name;
    if (const auto* dis = Content::DisImageById(id)) {
      return dis->display_name;
    }
    if (const auto* title = Content::TitleImageById(id)) {
      return std::string(title->display_name);
    }
  }
  if (StringMember(document, "schema") == Content::kHelpAtlasSchema) {
    if (auto label = HelpAtlasLabel(StringMember(document, "id"))) {
      return *std::move(label);
    }
  }
  const auto found = names.files.find(file);
  std::string label = found != names.files.end() && !found->second.empty()
                          ? Join(found->second)
                          : SourceLabel(names, source.empty() ? file : source);
  if (file.ends_with(".image.json")) {
    label += " - texture " + StringMember(document, "id");
  } else if (file.ends_with("/stream.json")) {
    label += " - audio stream";
  }
  return label;
}

Check LabelCatalogEntries(Json& json, const LabelIndex& names, bool refresh,
                          std::string_view file) {
  const auto assets = json.find("assets");
  if (assets != json.end() && assets->is_array()) {
    for (Json& asset : *assets) {
      const auto provenance = asset.find("provenance");
      const std::string source = provenance == asset.end()
                                     ? StringMember(asset, "file")
                                     : StringMember(*provenance, "disc_path");
      if (auto label =
              PutLabel(asset, SourceLabel(names, source), refresh, file);
          !label) {
        return label;
      }
    }
  }
  for (const std::string_view key : {"music", "sfx_banks", "wave_banks"}) {
    const auto entries = json.find(std::string(key));
    if (entries == json.end() || !entries->is_array()) continue;
    for (std::size_t index = 0; index < entries->size(); ++index) {
      Json& entry = (*entries)[index];
      if (auto label = PutLabel(entry,
                                std::format("{} {}: {}", key, index,
                                            StringMember(entry, "asset")),
                                refresh, file);
          !label) {
        return label;
      }
    }
  }
  return {};
}

Check LabelInstruments(Json& json, std::string_view name, bool refresh,
                       std::string_view file) {
  const auto instruments = json.find("instruments");
  if (instruments == json.end() || !instruments->is_array()) return {};
  for (std::size_t index = 0; index < instruments->size(); ++index) {
    if (auto label =
            PutLabel((*instruments)[index],
                     std::format("{} - sample {}", name, index), refresh, file);
        !label) {
      return label;
    }
  }
  return {};
}

Check LabelStreams(Json& json, const LabelIndex& names, bool refresh,
                   std::string_view file) {
  for (const std::string_view key : {"streams", "xa"}) {
    const auto entries = json.find(std::string(key));
    if (entries == json.end() || !entries->is_array()) continue;
    for (Json& entry : *entries) {
      const std::string source = StringMember(entry, "source");
      const std::string label =
          std::format("{} from {}", key == "xa" ? "XA audio" : "Audio stream",
                      SourceLabel(names, source));
      if (auto named = PutLabel(entry, label, refresh, file); !named) {
        return named;
      }
    }
  }
  return {};
}

Check LabelJsonFile(const fs::path& root, std::string_view file,
                    std::string_view source, const LabelIndex& names,
                    bool refresh, AssetLabelReport& report) {
  auto document = ReadJson(root, file);
  if (!document) return std::unexpected(document.error());
  const auto schema = StringMember(*document, "schema");
  // These native definitions and preservation records have their own semantic
  // owners; a containing executable is not their display identity (#526).
  // A room's display_name is its area-map name, which its converter writes.
  if (schema == "vs.strings" || schema == "vs.font" ||
      schema == "vs.compact-font" || schema == "vs.variable-font" ||
      schema == "vs.text-contributions" || schema == "vs.room" ||
      schema.ends_with("-import")) {
    ++report.unchanged;
    return {};
  }
  if (file.ends_with(".gltf")) {
    // Custom glTF metadata belongs in extras, never in a nonstandard root key.
    auto asset = document->find("asset");
    if (asset == document->end() || !asset->is_object() ||
        !asset->contains("extras") || !(*asset)["extras"].is_object() ||
        !(*asset)["extras"].contains("vs")) {
      return std::unexpected(std::format("{}: no native glTF payload", file));
    }
    Json& payload = (*asset)["extras"]["vs"];
    const std::string label = FileLabel(names, file, payload, source);
    if (auto named = PutLabel(payload, label, refresh, file); !named) {
      return named;
    }
  } else {
    const std::string label = FileLabel(names, file, *document, source);
    if (auto named = PutLabel(*document, label, refresh, file); !named) {
      return named;
    }
    if (auto entries = LabelCatalogEntries(*document, names, refresh, file);
        !entries) {
      return entries;
    }
    if (auto samples = LabelInstruments(*document, label, refresh, file);
        !samples) {
      return samples;
    }
    if (auto streams = LabelStreams(*document, names, refresh, file);
        !streams) {
      return streams;
    }
  }
  return WriteChanged(root, file, Content::FormatJsonText(*document) + "\n",
                      report);
}

std::map<std::string, std::string> StructuredFiles(
    const Content::ConversionManifest& manifest) {
  std::map<std::string, std::string> files;
  for (const auto& output : manifest.outputs) {
    for (const std::string& file : output.files) {
      if (file.starts_with("catalogs/menu/import/")) continue;
      if ((file.ends_with(".json") && !file.ends_with(".schema.json")) ||
          file.ends_with(".gltf")) {
        files.try_emplace(file, output.source);
      }
    }
  }
  return files;
}

}  // namespace

std::expected<std::string, std::string> DecodeAssetName(
    std::span<const std::byte> bytes) {
  if (std::ranges::all_of(bytes,
                          [](std::byte byte) { return byte == std::byte{}; })) {
    return std::string{};
  }
  std::string text;
  for (std::size_t index = 0; index < bytes.size(); ++index) {
    const auto code = std::to_integer<std::uint8_t>(bytes[index]);
    if (code == Render::kTextTerminator) break;
    if (code < Render::kTextFirstControl) {
      Content::AppendGameGlyphLabel(text, code);
    } else if (code == Render::kTextNewline) {
      text += ' ';
    } else if (code >= Render::kTextFirstParameterized) {
      if (++index == bytes.size()) {
        return std::unexpected(
            std::format("control {:02X} has no parameter", code));
      }
      const auto parameter = std::to_integer<std::uint8_t>(bytes[index]);
      if (code == Render::kTextSpacing) {
        if (parameter != 0 && !text.empty() && text.back() != ' ') text += ' ';
      } else if (code != Render::kTextFontControl) {
        text += std::format("[control {:02X}:{:02X}]", code, parameter);
      }
    }
  }
  const auto first = text.find_first_not_of(' ');
  if (first == std::string::npos) return std::string{};
  return text.substr(first, text.find_last_not_of(' ') - first + 1);
}

std::expected<std::vector<std::string>, std::string> ReadLimbDisplayNames(
    const SourceFile& battle) {
  const std::span<const std::byte> program = battle.bytes;
  if (program.size() < kLimbNamesAt + (kLimbNameCount * kPointerBytes)) {
    return std::unexpected(std::format("{}: no limb name table", battle.path));
  }
  std::vector<std::string> loaded;
  for (std::size_t index = 0; index < kLimbNameCount; ++index) {
    const std::uint32_t address =
        ReadPointer(program, kLimbNamesAt + (index * kPointerBytes));
    const std::uint64_t at = std::uint64_t{address} - kBattleLoadAddress;
    if (address < kBattleLoadAddress || at >= program.size()) {
      return std::unexpected(
          std::format("{}: limb name {} at {:08X} is outside "
                      "the module",
                      battle.path, index, address));
    }
    const auto text = program.subspan(static_cast<std::size_t>(at));
    const auto end = std::ranges::find(text, std::byte{});
    std::string name;
    for (auto byte = text.begin(); byte != end; ++byte) {
      const auto code = std::to_integer<unsigned char>(*byte);
      if (code < ' ' || code > '~') {
        return std::unexpected(std::format("{}: limb name {} is not plain text",
                                           battle.path, index));
      }
      name += static_cast<char>(code);
    }
    if (end == text.end()) {
      return std::unexpected(
          std::format("{}: limb name {} is unterminated", battle.path, index));
    }
    if (name.starts_with(kLimbNameMarker)) name.erase(0, 1);
    loaded.push_back(std::move(name));
  }
  return loaded;
}

std::expected<std::vector<std::string>, std::string> ReadItemDisplayNames(
    const fs::path& root) {
  auto source = ReadSource(root, kItemNames);
  if (!source) return std::unexpected(source.error());
  if (source->bytes.size() % kNameBytes != 0) {
    return std::unexpected("MENU/ITEMNAME.BIN: incomplete 24-byte name");
  }
  std::vector<std::string> names;
  for (std::size_t at = 0; at < source->bytes.size(); at += kNameBytes) {
    auto name =
        DecodeAssetName(std::span(source->bytes).subspan(at, kNameBytes));
    if (!name) {
      return std::unexpected(std::format("{} item {}: {}", kItemNames,
                                         at / kNameBytes, name.error()));
    }
    names.push_back(std::move(*name));
  }
  return names;
}

namespace {
std::expected<RunStart, std::string> LoadLabelSources(const fs::path& root) {
  std::error_code error;
  const bool directory = fs::is_directory(root, error);
  if (error) {
    return std::unexpected(
        std::format("{}: {}", Platform::PathText(root), error.message()));
  }
  if (!directory) {
    return std::unexpected(
        std::format("{} is not an asset directory", Platform::PathText(root)));
  }
  auto manifest = Content::LoadConversionManifest(root);
  if (!manifest) return std::unexpected(manifest.error());
  RunStart run{.entries = {},
               .previous = manifest->value_or(Content::ConversionManifest{})};
  auto has_inventory = Present(root / Content::DataStore::ManifestName);
  if (!has_inventory) return std::unexpected(has_inventory.error());
  if (*has_inventory) {
    auto entries = Content::DataStore::LoadManifest(root);
    if (!entries) return std::unexpected(entries.error());
    run.entries = std::move(*entries);
  }
  return run;
}
}  // namespace

std::expected<AssetLabelReport, std::string> LabelNativeAssets(
    const fs::path& root, bool refresh) {
  auto sources = LoadLabelSources(root);
  if (!sources) return std::unexpected(sources.error());
  const auto& run = *sources;
  auto tables = LoadTables(root);
  if (!tables) return std::unexpected(tables.error());
  LabelIndex names;
  if (auto items = LoadItemNames(root, run, names); !items) {
    return std::unexpected(items.error());
  }
  if (auto rooms = IndexWorld(root, run, names); !rooms) {
    return std::unexpected(rooms.error());
  }
  auto templates = LoadTemplates(root, run);
  if (!templates) return std::unexpected(templates.error());
  if (*templates) {
    if (auto enemies = IndexEnemies((*templates)->enemies, names); !enemies) {
      return std::unexpected(enemies.error());
    }
    IndexParts((*templates)->parts, names);
  }
  if (auto results = IndexResults(root, *tables, names); !results) {
    return std::unexpected(results.error());
  }
  if (auto archetypes = IndexArchetypes(root, run.previous, names);
      !archetypes) {
    return std::unexpected(archetypes.error());
  }
  AssetLabelReport report;
  for (const Table& table : *tables) {
    if (auto labeled = LabelTable(root, table, names, refresh, report);
        !labeled) {
      return std::unexpected(labeled.error());
    }
  }
  auto files = StructuredFiles(run.previous);
  for (const std::string_view file :
       {"catalogs/assets.json", "catalogs/audio.json",
        "audio/streams/index.json"}) {
    auto present = Present(root / Platform::Utf8Path(file));
    if (!present) return std::unexpected(present.error());
    if (*present) files.try_emplace(std::string(file), std::string(file));
  }
  std::size_t completed = 0;
  for (const auto& [file, source] : files) {
    if (auto labeled =
            LabelJsonFile(root, file, source, names, refresh, report);
        !labeled) {
      return std::unexpected(labeled.error());
    }
    constexpr std::size_t kProgressInterval = 500;
    ++completed;
    if (completed % kProgressInterval == 0 || completed == files.size()) {
      Core::LogDebug("setup", "Asset labels: {} of {} files checked", completed,
                     files.size());
    }
  }
  return report;
}

}  // namespace VS::Extract
