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
#include "Content/DataStore.hpp"
#include "Content/GameTextCodec.hpp"
#include "Content/JsonText.hpp"
#include "Content/ResultImages.hpp"
#include "Content/TitleImages.hpp"
#include "Content/WorkshopRecipes.hpp"
#include "Content/ZoneTables.hpp"
#include "Core/Arena.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/RoomNaming.hpp"
#include "Extract/ShpModelConversion.hpp"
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
constexpr std::string_view kEnemies = "zone-enemies";
constexpr std::string_view kLimbs = "zone-enemy-limbs";
constexpr std::string_view kParts = "zone-enemy-parts";
constexpr std::string_view kKinds = "enemy-kinds";
// BATTLE.PRG's limb names: pointers into the module, which the game loads at
// Core::kOverlayBase, to the target labels' texts. Each text starts with a
// '#' the labels can skip (TargetingLive.cpp SetLabelText); name 0 is empty.
// decomp: vs_battle_limbNames (src/BATTLE/BATTLE.PRG/battleUi.h:269)
constexpr std::size_t kLimbNamesAt = 0x81E20;
constexpr std::size_t kLimbNameCount = 20;
constexpr std::size_t kPointerBytes = 4;
constexpr char kLimbNameMarker = '#';
constexpr std::int64_t kLowLimbMask = 0x0F;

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

std::expected<std::vector<Table>, std::string> LoadTables(
    const fs::path& root) {
  std::map<std::string, const Content::TableSpec*> specs;
  for (const auto table : Content::kZoneTables) {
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
    auto bytes = ReadFileBytes(root / Platform::Utf8Path(path));
    if (!bytes) return std::unexpected(bytes.error());
    const std::string text = TextOf(*bytes);
    auto records = Content::ParseCsv(text, path);
    if (!records) return std::unexpected(records.error());
    auto rows = Content::ReadTable(*spec, text, path);
    if (!rows) return std::unexpected(rows.error());
    tables.push_back({.path = path,
                      .spec = spec,
                      .records = std::move(*records),
                      .rows = std::move(*rows)});
  }
  return tables;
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

// The labels a body model's bone carries (ShpBone tag and limb_ids).
struct BoneLabels {
  std::int64_t tag = 0;
  std::int64_t limb_ids = 0;
};

struct LabelIndex {
  std::vector<std::string> items;
  std::vector<std::string> limb_names;
  std::map<std::string, std::string, std::less<>> enemies;
  std::map<std::string, std::string, std::less<>> enemy_archetypes;
  // Each enemy kind's first template name, in table order.
  std::map<std::string, std::string, std::less<>> kinds;
  std::map<std::string, std::vector<BoneLabels>, std::less<>> bodies;
  std::map<std::string, std::string, std::less<>> results;
  // Each named room's area-map name, by room id.
  std::map<std::string, std::string, std::less<>> rooms;
  std::map<std::string, std::string, std::less<>> zones;
  NameMap ids;
  NameMap weapons;
  NameMap shields;
  NameMap files;
  NameMap sources;

  std::string Item(std::int64_t id) const {
    if (id >= 0 && static_cast<std::uint64_t>(id) < items.size()) {
      const std::string& name = items.at(static_cast<std::size_t>(id));
      if (!name.empty()) return name;
    }
    return std::format("Item {}", id);
  }
  std::string Enemy(std::string_view id) const {
    const auto found = enemies.find(id);
    return found == enemies.end() ? std::string(id) : found->second;
  }
  // The name the target labels show for `enemy`'s limb, as the spawn picks
  // it: the tag of the first body bone whose low limb nibble is the limb
  // plus 1. Empty when the body or the names are unknown.
  // decomp: func_80076784 (src/BATTLE/BATTLE.PRG/146C.c:5941)
  std::string LimbName(std::string_view enemy, std::int64_t limb) const {
    const auto archetype = enemy_archetypes.find(enemy);
    if (archetype == enemy_archetypes.end()) return {};
    const auto body = bodies.find(archetype->second);
    if (body == bodies.end()) return {};
    const auto bone =
        std::ranges::find(body->second, limb + 1, [](const BoneLabels& labels) {
          return labels.limb_ids & kLowLimbMask;
        });
    if (bone == body->second.end() || bone->tag < 0 ||
        static_cast<std::uint64_t>(bone->tag) >= limb_names.size()) {
      return {};
    }
    return limb_names.at(static_cast<std::size_t>(bone->tag));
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

Check LoadLimbNames(const fs::path& root, const RunStart& run,
                    LabelIndex& names) {
  if (std::ranges::find(run.entries, kBattleProgramPath,
                        &Content::DataStore::Entry::path) ==
      run.entries.end()) {
    return {};
  }
  auto source = ReadSource(root, kBattleProgramPath);
  if (!source) return std::unexpected(source.error());
  auto loaded = ReadLimbDisplayNames(*source);
  if (!loaded) return std::unexpected(loaded.error());
  names.limb_names = std::move(*loaded);
  return {};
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
  return {};
}

Check IndexEnemies(std::span<const Table> tables, LabelIndex& names) {
  for (const Table& table : tables) {
    if (table.spec->name != kEnemies) continue;
    for (std::size_t row = 0; row < table.rows.size(); ++row) {
      auto name = NameCell(table, row, "name");
      if (!name) return std::unexpected(name.error());
      auto weapon = NameCell(table, row, "weapon_name");
      if (!weapon) return std::unexpected(weapon.error());
      const std::string& id = table.Cell(row, "id");
      const std::string& archetype = table.Cell(row, "archetype");
      names.enemies[id] = name->empty() ? id : *name;
      names.enemy_archetypes[id] = archetype;
      if (!name->empty()) {
        names.kinds.try_emplace(table.Cell(row, "kind"), *name);
        names.ids[archetype].insert(*name);
      }
      if (!weapon->empty()) names.weapons[archetype].insert(*weapon);
    }
  }
  return {};
}

void IndexItems(std::span<const Table> tables, LabelIndex& names) {
  constexpr std::int64_t kEquipmentItemBase = 126;
  for (const Table& table : tables) {
    if (table.spec->name.ends_with("-results")) {
      const bool blade = table.spec->name == "combination-blade-results";
      for (std::size_t row = 0; row < table.rows.size(); ++row) {
        const auto legacy = table.Number(row, "legacy_id");
        names.results[table.Cell(row, "id")] =
            legacy == 0 ? "Empty result"
                        : names.Item(legacy + (blade ? 0 : kEquipmentItemBase));
      }
    } else if (table.spec->name == kParts) {
      for (std::size_t row = 0; row < table.rows.size(); ++row) {
        const auto owner =
            names.enemy_archetypes.find(table.Cell(row, "enemy"));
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
  }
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

// The bone labels of the glTF model `path`, or none when it has no bones.
std::expected<std::vector<BoneLabels>, std::string> ModelBones(
    const fs::path& root, const std::string& path) {
  auto present = Present(root / Platform::Utf8Path(path));
  if (!present) return std::unexpected(present.error());
  if (!*present) return std::vector<BoneLabels>{};
  auto json = ReadJson(root, path);
  if (!json) return std::unexpected(json.error());
  const Json* bones = &*json;
  for (const std::string_view key : {"asset", "extras", "vs", "bones"}) {
    if (!bones->is_object()) return std::vector<BoneLabels>{};
    const auto found = bones->find(std::string(key));
    if (found == bones->end()) return std::vector<BoneLabels>{};
    bones = &*found;
  }
  std::vector<BoneLabels> labels;
  if (!bones->is_array()) return labels;
  for (const Json& bone : *bones) {
    const auto integer =
        [&bone](std::string_view key) -> std::optional<std::int64_t> {
      if (!bone.is_object()) return std::nullopt;
      const auto found = bone.find(std::string(key));
      if (found == bone.end() || !found->is_number_integer()) {
        return std::nullopt;
      }
      return found->get<std::int64_t>();
    };
    const auto tag = integer("tag");
    const auto limb_ids = integer("limb_ids");
    if (!tag || !limb_ids) {
      return std::unexpected(
          std::format("{}: a bone's tag or limb_ids is not an integer", path));
    }
    labels.push_back({.tag = *tag, .limb_ids = *limb_ids});
  }
  return labels;
}

using ModelFiles = std::map<std::string, std::string, std::less<>>;
using BoneCache = std::map<std::string, std::vector<BoneLabels>, std::less<>>;

// Indexes the bones of `archetype`'s body model, which the archetype names
// by model id or by its own file beside `file`.
Check IndexBody(const fs::path& root, const Json& document,
                std::string_view file, std::string_view archetype,
                const ModelFiles& models, BoneCache& cache, LabelIndex& names) {
  const auto body = document.find("body");
  if (body == document.end() || !body->is_object()) return {};
  std::string path = ModelFile(*body, file);
  if (path.empty()) {
    const auto model = models.find(StringMember(*body, "model"));
    if (model == models.end()) return {};
    path = model->second;
  }
  auto cached = cache.find(path);
  if (cached == cache.end()) {
    auto bones = ModelBones(root, path);
    if (!bones) return std::unexpected(bones.error());
    cached = cache.emplace(path, std::move(*bones)).first;
  }
  names.bodies[std::string(archetype)] = cached->second;
  return {};
}

Check IndexArchetypes(const fs::path& root,
                      const Content::ConversionManifest& manifest,
                      LabelIndex& names) {
  ModelFiles models;
  for (const auto& output : manifest.outputs) {
    const auto gltf = std::ranges::find_if(
        output.files,
        [](const std::string& file) { return file.ends_with(".gltf"); });
    if (gltf != output.files.end()) models.try_emplace(output.id, *gltf);
  }
  BoneCache cache;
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
      if (auto body =
              IndexBody(root, *json, file, output.id, models, cache, names);
          !body) {
        return body;
      }
    }
  }
  for (const auto& output : manifest.outputs) {
    const Names& labels = names.ids[output.id];
    names.sources[output.source].insert(labels.begin(), labels.end());
    for (const std::string& file : output.files) {
      names.files[file].insert(labels.begin(), labels.end());
    }
  }
  return {};
}

std::string Material(std::int64_t id) {
  constexpr std::array<std::string_view, 8> kMaterials{
      "None", "Wood",   "Leather", "Bronze",
      "Iron", "Hagane", "Silver",  "Damascus"};
  if (id >= 0 && static_cast<std::uint64_t>(id) < kMaterials.size()) {
    return std::string(kMaterials.at(static_cast<std::size_t>(id)));
  }
  return std::format("Material {}", id);
}

std::string RowLabel(const Table& table, std::size_t row,
                     const LabelIndex& names) {
  const std::string_view kind = table.spec->name;
  if (kind == kEnemies) return names.Enemy(table.Cell(row, "id"));
  if (kind == kLimbs) {
    const std::string& enemy = table.Cell(row, "enemy");
    const std::int64_t limb = table.Number(row, "limb");
    std::string label = std::format("{} - limb {}", names.Enemy(enemy), limb);
    if (const std::string part = names.LimbName(enemy, limb); !part.empty()) {
      label += std::format(" ({})", part);
    }
    return label;
  }
  if (kind == kParts) {
    return std::format("{} - {}: {}", names.Enemy(table.Cell(row, "enemy")),
                       table.Cell(row, "part"),
                       names.Item(table.Number(row, "item_id")));
  }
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
  std::string label = std::format(
      "{} + {} -> {}", Material(table.Number(row, "first_material")),
      Material(table.Number(row, "second_material")),
      Material(table.Number(row, "material")));
  if (kind != "combination-shield-materials") {
    label += std::format(" ({} + {})", table.Cell(row, "first_category"),
                         table.Cell(row, "second_category"));
  }
  return label;
}

// The caption earlier versions generated for a row whose RowLabel has since
// changed (material rules once showed category numbers, limbs no body part,
// rooms no area-map name, zones their file's id), or empty.
std::string RetiredRowLabel(const Table& table, std::size_t row,
                            const LabelIndex& names) {
  const std::string_view kind = table.spec->name;
  if (kind == kLimbs) {
    return std::format("{} - limb {}", names.Enemy(table.Cell(row, "enemy")),
                       table.Number(row, "limb"));
  }
  if (kind == "zone-rooms") return "Room " + table.Cell(row, "room");
  if (kind == "zones") {
    return "Zone " + Content::LegacyZoneId(static_cast<std::uint32_t>(
                         table.Number(row, "legacy_zone")));
  }
  if (!kind.ends_with("-materials") || kind == "combination-shield-materials") {
    return {};
  }
  return std::format("{} + {} -> {} (categories {} + {})",
                     Material(table.Number(row, "first_material")),
                     Material(table.Number(row, "second_material")),
                     Material(table.Number(row, "material")),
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
      const std::string retired = RetiredRowLabel(table, row, names);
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

std::string FileLabel(const LabelIndex& names, std::string_view file,
                      const Json& document, std::string_view source) {
  if (file == "catalogs/assets.json") return "Asset catalog";
  if (file == "catalogs/audio.json") return "Audio catalog";
  if (file == "audio/streams/index.json") return "Audio stream index";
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
    if (const auto* results =
            Content::ResultsImageById(StringMember(document, "id"))) {
      return results->display_name;
    }
    if (const auto* title =
            Content::TitleImageById(StringMember(document, "id"))) {
      return std::string(title->display_name);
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
    const std::uint64_t at = std::uint64_t{address} - Core::kOverlayBase;
    if (address < Core::kOverlayBase || at >= program.size()) {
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

std::expected<AssetLabelReport, std::string> LabelNativeAssets(
    const fs::path& root, bool refresh) {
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
  auto tables = LoadTables(root);
  if (!tables) return std::unexpected(tables.error());
  LabelIndex names;
  if (auto items = LoadItemNames(root, run, names); !items) {
    return std::unexpected(items.error());
  }
  if (auto limbs = LoadLimbNames(root, run, names); !limbs) {
    return std::unexpected(limbs.error());
  }
  if (auto rooms = IndexWorld(root, run, names); !rooms) {
    return std::unexpected(rooms.error());
  }
  if (auto enemies = IndexEnemies(*tables, names); !enemies) {
    return std::unexpected(enemies.error());
  }
  IndexItems(*tables, names);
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
  for (const auto& [file, source] : files) {
    if (auto labeled =
            LabelJsonFile(root, file, source, names, refresh, report);
        !labeled) {
      return std::unexpected(labeled.error());
    }
  }
  return report;
}

}  // namespace VS::Extract
