#include "Extract/ZoneAuthoring.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "Content/CatalogTable.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/ConvertedZones.hpp"
#include "Content/DataStore.hpp"
#include "Content/EventScript.hpp"
#include "Content/FieldLocationCatalog.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/ZoneTables.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/RoomNaming.hpp"
#include "Extract/SceneAuthoring.hpp"
#include "Extract/ShpModelConversion.hpp"
#include "Extract/ZndConversion.hpp"
#include "Platform/Paths.hpp"

namespace VS::Extract {
namespace {
namespace fs = std::filesystem;
using Texts = std::map<std::string, std::string>;
using Paths = std::vector<std::string>;

std::expected<std::string, std::string> Read(const fs::path& file) {
  auto bytes = ReadFileBytes(file);
  if (!bytes) return std::unexpected(bytes.error());
  if (bytes->empty()) {
    return std::unexpected("empty zone table file " + Platform::PathText(file));
  }
  return std::string(reinterpret_cast<const char*>(bytes->data()),
                     bytes->size());
}

Content::ZoneTableReader Reader(const Texts& texts) {
  return [&texts](
             std::string_view path) -> std::expected<std::string, std::string> {
    const auto found = texts.find(std::string(path));
    if (found == texts.end()) {
      return std::unexpected("missing " + std::string(path));
    }
    return found->second;
  };
}

std::expected<bool, std::string> Exists(const fs::path& file) {
  std::error_code error;
  const bool exists = fs::exists(file, error);
  if (error) {
    return std::unexpected(Platform::PathText(file) + ": " + error.message());
  }
  return exists;
}

// The table's text. Version 12 has no enemy-kinds table: when the enemies'
// migration made one (`made`), it is the table, and is written.
std::expected<std::string, std::string> TableText(const fs::path& root,
                                                  Content::ZoneTable table,
                                                  const std::string& made,
                                                  Texts& pending) {
  const auto path = Content::ZoneTablePath(table);
  const fs::path file = root / Platform::Utf8Path(path);
  if (table != Content::ZoneTable::kKinds || made.empty()) return Read(file);
  auto exists = Exists(file);
  if (!exists) return std::unexpected(exists.error());
  if (*exists) {
    return std::unexpected(path +
                           " exists, but the enemies table names kinds by "
                           "number (sub_type)");
  }
  pending.emplace(path, made);
  return made;
}

// Writes the table's schema when it is missing or differs.
std::expected<void, std::string> PrepareSchema(const fs::path& root,
                                               Content::ZoneTable table,
                                               Texts& pending) {
  const auto path = Content::ZoneTableSchemaPath(table);
  const fs::path file = root / Platform::Utf8Path(path);
  const auto expected =
      Content::FormatTableSchema(Content::ZoneTableSpec(table));
  auto exists = Exists(file);
  if (!exists) return std::unexpected(exists.error());
  if (*exists) {
    auto schema = Read(file);
    if (!schema) return std::unexpected(schema.error());
    if (*schema == expected) return {};
  }
  pending.insert_or_assign(path, expected);
  return {};
}

// Version 15 names each room by its disc file (room.map.map009); later
// versions by its semantic id (RoomNaming.hpp). A display_name made from the
// old id follows it.
std::expected<std::string, std::string> RenameRooms(const fs::path& root,
                                                    const std::string& text,
                                                    std::string_view path) {
  auto renamed = RenameLegacyRooms(
      root, text, path,
      [](std::span<const std::string> header, std::span<std::string> fields,
         std::string_view legacy, std::string_view id) {
        const auto label = static_cast<std::size_t>(
            std::ranges::find(header, Content::kDisplayName) - header.begin());
        if (label < fields.size() &&
            fields[label] == std::format("Room {}", legacy)) {
          fields[label] = std::format("Room {}", id);
        }
      });
  if (!renamed) return std::unexpected(renamed.error());
  return renamed->value_or(text);
}

// Version 18 names each zone by its file (zone.map.zone009) and its zones
// table has no legacy_zone or dummy column; later versions name zones by
// their semantic id (RoomNaming.hpp).
std::expected<std::string, std::string> RenameZones(const fs::path& root,
                                                    Content::ZoneTable table,
                                                    const std::string& text,
                                                    std::string_view path) {
  const bool zones = table == Content::ZoneTable::kZones;
  auto renamed =
      RenameLegacyZones(root, text, path, zones ? "id" : "zone", zones);
  if (!renamed) return std::unexpected(renamed.error());
  return renamed->value_or(text);
}

// Version 19 zones name no music or wave_bank asset: each follows music_id,
// as the converter names them (ZoneAudioIdsOf).
std::expected<std::string, std::string> AddZoneAudio(const fs::path& root,
                                                     Content::ZoneTable table,
                                                     const std::string& text,
                                                     std::string_view path) {
  if (table != Content::ZoneTable::kZones) return text;
  auto records = Content::ParseCsv(text, path);
  if (!records) return std::unexpected(records.error());
  if (records->empty()) return text;
  std::vector<std::string>& header = records->front().fields;
  if (std::ranges::find(header, "music") != header.end()) return text;
  const auto found = std::ranges::find(header, "music_id");
  if (found == header.end()) return text;
  const auto at = static_cast<std::size_t>(found - header.begin());
  std::optional<std::optional<Content::AssetCatalog>> catalog;
  for (Content::CsvRecord& record : *records | std::views::drop(1)) {
    if (record.fields.size() <= at) continue;
    const std::string& cell = record.fields[at];
    std::int32_t music_id = 0;
    const auto [end, error] =
        std::from_chars(cell.data(), cell.data() + cell.size(), music_id);
    if (error != std::errc() || end != cell.data() + cell.size()) {
      return std::unexpected(std::format(
          "{} line {}: music_id '{}' is no number", path, record.line, cell));
    }
    if (music_id != 0 && !catalog.has_value()) {
      auto loaded = LoadAudioCatalog(root);
      if (!loaded) return std::unexpected(loaded.error());
      catalog = *std::move(loaded);
    }
    auto ids = ZoneAudioIdsOf(
        catalog.has_value() && catalog->has_value() ? &**catalog : nullptr,
        music_id);
    if (!ids) {
      return std::unexpected(
          std::format("{} line {}: {}", path, record.line, ids.error()));
    }
    const auto next = record.fields.begin() + static_cast<std::ptrdiff_t>(at);
    record.fields.insert(next + 1, {ids->music, ids->wave_bank});
  }
  header.insert(header.begin() + static_cast<std::ptrdiff_t>(at) + 1,
                {std::string("music"), std::string("wave_bank")});
  std::vector<std::vector<std::string>> fields;
  fields.reserve(records->size());
  for (Content::CsvRecord& record : *records) {
    fields.push_back(std::move(record.fields));
  }
  return Content::FormatCsv(fields);
}

// Version 20 and earlier published the enemy template tables, which are
// import-only now (#199): they are deleted, with their schemas. A version 12
// enemies table still names the kinds its migration makes the enemy-kinds
// table of; nothing else of them is kept.
std::expected<std::string, std::string> RetireTemplateTable(
    const fs::path& root, Content::ZoneTable table, Paths& retired) {
  const auto path = Content::ZoneTablePath(table);
  bool present = false;
  for (const std::string& file : {path, Content::ZoneTableSchemaPath(table)}) {
    auto exists = Exists(root / Platform::Utf8Path(file));
    if (!exists) return std::unexpected(exists.error());
    if (!*exists) continue;
    retired.push_back(file);
    present = present || file == path;
  }
  if (table != Content::ZoneTable::kEnemies || !present) return std::string{};
  auto text = Read(root / Platform::Utf8Path(path));
  if (!text) return std::unexpected(text.error());
  auto zoned = RenameZones(root, table, *text, path);
  if (!zoned) return std::unexpected(zoned.error());
  auto migrated = Content::MigrateZoneColumns(table, *zoned, path);
  if (!migrated) return std::unexpected(migrated.error());
  return std::move(migrated->kinds);
}

std::expected<void, std::string> PrepareFiles(const fs::path& root,
                                              Texts& pending, Paths& retired,
                                              ZoneAuthoringReport& report) {
  Texts original;
  Texts normalized;
  std::string kinds;  // the enemy-kinds table the enemies' migration made
  for (const auto table : Content::kZoneTables) {
    const auto path = Content::ZoneTablePath(table);
    if (!Content::IsPublishedZoneTable(table)) {
      auto made = RetireTemplateTable(root, table, retired);
      if (!made) return std::unexpected(made.error());
      if (!made->empty()) kinds = *std::move(made);
      continue;
    }
    auto text = TableText(root, table, kinds, pending);
    if (!text) return std::unexpected(text.error());
    auto zoned = RenameZones(root, table, *text, path);
    if (!zoned) return std::unexpected(zoned.error());
    auto audio = AddZoneAudio(root, table, *zoned, path);
    if (!audio) return std::unexpected(audio.error());
    std::string current = *std::move(audio);
    if (table == Content::ZoneTable::kRooms) {
      auto renamed = RenameRooms(root, current, path);
      if (!renamed) return std::unexpected(renamed.error());
      current = *std::move(renamed);
    }
    // The migration is checked to be lossless; the records check below
    // compares its result with the normalized tables.
    auto migrated = Content::MigrateZoneColumns(table, current, path);
    if (!migrated) return std::unexpected(migrated.error());
    report.split_columns += migrated->split_columns;
    report.retired_columns += migrated->retired_columns;
    report.named_values += migrated->named_values;
    report.resigned_values += migrated->resigned_values;
    report.decoded_texts += migrated->decoded_texts;
    auto rewrite = Content::NormalizeTableText(Content::ZoneTableSpec(table),
                                               migrated->text, path);
    if (!rewrite) return std::unexpected(rewrite.error());
    original.emplace(path, migrated->text);
    normalized.emplace(path, rewrite->text);
    if (*text != rewrite->text) pending.insert_or_assign(path, rewrite->text);
    report.renamed_columns += rewrite->renamed_columns;
    report.named_values += rewrite->named_values;
    if (auto schema = PrepareSchema(root, table, pending); !schema) {
      return std::unexpected(schema.error());
    }
  }
  auto before = Content::ReadZoneTables(Reader(original),
                                        Content::ZoneTableScope::kPublished);
  if (!before) return std::unexpected(before.error());
  auto after = Content::ReadZoneTables(Reader(normalized),
                                       Content::ZoneTableScope::kPublished);
  if (!after) return std::unexpected(after.error());
  if (*before != *after) {
    return std::unexpected("zone authoring migration changed native records");
  }
  return {};
}

std::expected<bool, std::string> HasTables(const fs::path& root) {
  bool any = false;
  for (const auto table : Content::kZoneTables) {
    auto exists =
        Exists(root / Platform::Utf8Path(Content::ZoneTablePath(table)));
    if (!exists) return std::unexpected(exists.error());
    any = any || *exists;
  }
  return any;
}

// Lists every published zone table and schema in each zone output that lists
// files, as ConvertDiscZones does, and no template table; whether a list
// changed (a table version 13 added, the template tables version 21
// retired). Unlisted files would be removed as stale.
bool ListTableFiles(Content::ConversionManifest& manifest) {
  Paths tables;
  Paths retired;
  for (const auto table : Content::kZoneTables) {
    Paths& paths = Content::IsPublishedZoneTable(table) ? tables : retired;
    paths.push_back(Content::ZoneTablePath(table));
    paths.push_back(Content::ZoneTableSchemaPath(table));
  }
  bool changed = false;
  for (Content::ConversionOutput& output : manifest.outputs) {
    if (output.converter != Content::kZndTableConverterName ||
        output.files.empty()) {
      continue;
    }
    for (const std::string& file : tables) {
      if (std::ranges::find(output.files, file) != output.files.end()) continue;
      output.files.push_back(file);
      changed = true;
    }
    changed = std::erase_if(output.files,
                            [&retired](const std::string& file) {
                              return std::ranges::find(retired, file) !=
                                     retired.end();
                            }) != 0 ||
              changed;
    std::ranges::sort(output.files);
  }
  return changed;
}

std::expected<std::size_t, std::string> RemoveFiles(
    const fs::path& root, const Paths& files,
    const std::optional<Content::ConversionManifest>& manifest) {
  std::size_t removed = 0;
  for (const std::string& file : files) {
    if (manifest &&
        std::ranges::any_of(manifest->outputs, [&](const auto& owner) {
          return std::ranges::contains(owner.files, file);
        })) {
      continue;
    }
    std::error_code error;
    if (fs::remove(root / Platform::Utf8Path(file), error)) ++removed;
    if (error) {
      return std::unexpected(
          std::format("cannot remove {}: {}", file, error.message()));
    }
  }
  return removed;
}
}  // namespace

std::expected<ZoneAuthoringReport, std::string> UpgradeZoneAuthoring(
    const fs::path& root) {
  auto present = HasTables(root);
  if (!present) return std::unexpected(present.error());
  if (!*present) return ZoneAuthoringReport{};
  auto manifest = Content::LoadConversionManifest(root);
  if (!manifest) return std::unexpected(manifest.error());
  bool version_changed = false;
  if (*manifest) {
    auto found = (**manifest).converters.find(Content::kZndTableConverterName);
    if (found != (**manifest).converters.end()) {
      // Version 1 tables have numeric names and values, version 2 the packed
      // shape_bits, version 3 numeric status_immunities, version 4 the
      // reserved bytes' raw_<offset> columns, version 5 numeric action ids
      // and the action_N_index columns, version 6 the equipment index
      // columns, version 7 unsigned agility_defense_bonus cells, version 8
      // the zud_index column, version 9 the packed ai_settings, version 10
      // the class and affinity storage columns, version 11 hexadecimal
      // names, version 12 numeric sub_type kinds without the enemy-kinds
      // table, version 13 numeric gem effects, version 14 numeric part
      // categories, version 15 rooms named by their disc file, version 18
      // zones named by their file without legacy_zone and dummy and version
      // 19 zones without music and wave_bank asset ids; all upgrade in
      // place. Version 20 and earlier published the enemy template tables,
      // which are deleted.
      if (found->second < 1 ||
          found->second > Content::kZndTableConverterVersion) {
        return std::unexpected(
            "unsupported zone table version for authoring migration");
      }
      version_changed = found->second != Content::kZndTableConverterVersion;
      found->second = Content::kZndTableConverterVersion;
    }
  }
  ZoneAuthoringReport report;
  Texts pending;
  Paths retired;
  if (auto prepared = PrepareFiles(root, pending, retired, report); !prepared) {
    return std::unexpected(prepared.error());
  }
  const bool lists_changed = *manifest && ListTableFiles(**manifest);
  if (version_changed || lists_changed || !pending.empty()) {
    std::vector<OutputBytes> files;
    for (const auto& [name, text] : pending) {
      files.push_back({name, std::as_bytes(std::span(text))});
    }
    auto written = *manifest ? WriteRegisteredFiles(root, **manifest, files)
                             : WriteOutputFiles(root, files);
    if (!written) return std::unexpected(written.error());
    report.written = files.size() + (manifest->has_value() ? 1 : 0);
  }
  // The manifest no longer lists them, so a failure leaves only stale files.
  auto removed = RemoveFiles(root, retired, *manifest);
  if (!removed) {
    return std::unexpected("zone authoring committed, stale cleanup failed: " +
                           removed.error());
  }
  report.removed = *removed;
  return report;
}

namespace {
using Output = Content::ConversionOutput;
using Manifest = Content::ConversionManifest;
using Json = Content::JsonDocument;
using Changes = std::map<std::string, std::string, std::less<>>;
using Bytes = std::vector<std::byte>;
using Pending = std::map<std::string, Bytes>;
template <class T>
using Result = std::expected<T, std::string>;

bool UnnamedWorld(const Output& output) {
  return output.alias_of.empty() &&
         ((output.converter == Content::kRoomConverterName &&
           output.id.starts_with("room.untitled-")) ||
          (output.converter == Content::kZndTableConverterName &&
           output.id.starts_with("zone.untitled-")));
}

Result<void> PlanWorldRoles(const fs::path& root, const Manifest& manifest,
                            Changes& changes) {
  auto files = Content::DataStore::LoadManifest(root);
  if (!files) return std::unexpected(files.error());
  auto rooms = ReadRoomIdentities(root, *files);
  if (!rooms) return std::unexpected(rooms.error());
  auto zones = ReadZoneIdentities(root, *files);
  if (!zones) return std::unexpected(zones.error());
  std::set<std::string> targets;
  for (const auto& output : manifest.outputs) {
    if (!UnnamedWorld(output)) continue;
    const bool room = output.converter == Content::kRoomConverterName;
    std::string id;
    std::string old;
    if (room) {
      const auto found = rooms->find(output.source);
      if (found == rooms->end()) continue;
      id = found->second.id;
      old = PreviousRoomId(output.source, id);
    } else {
      const auto number = Content::ZoneFileNumber(output.source);
      if (!number || !zones->contains(*number)) continue;
      id = zones->at(*number).id;
      old = PreviousZoneId(*number, id);
    }
    if (old.empty()) continue;
    if (old != output.id || manifest.Find(id) || !targets.insert(id).second) {
      return std::unexpected(output.id + ": conflicting world identity " + id);
    }
    changes.emplace(old, id);
    if (room) {
      changes.emplace(Content::FieldLocationIdentity(old),
                      Content::FieldLocationIdentity(id));
    }
  }
  return {};
}

Bytes WorldBytes(const std::string& text) {
  const auto bytes = std::as_bytes(std::span(text));
  return {bytes.begin(), bytes.end()};
}

Result<void> StageWorldTable(const fs::path& root, const std::string& path,
                             const Changes& changes, Pending& pending) {
  auto text = Read(root / Platform::Utf8Path(path));
  if (!text) return std::unexpected(text.error());
  auto rows = Content::ParseCsv(*text, path);
  if (!rows) return std::unexpected(rows.error());
  if (rows->empty()) return std::unexpected(path + ": empty world table");
  const auto& header = rows->front().fields;
  bool changed = false;
  for (const auto column : {"id", "zone", "room", "image"}) {
    const auto field = std::ranges::find(header, column);
    if (field == header.end()) continue;
    const auto index = static_cast<std::size_t>(field - header.begin());
    for (auto& row : *rows | std::views::drop(1)) {
      if (row.fields.size() != header.size()) {
        return std::unexpected(
            std::format("{}:{}: wrong world column count", path, row.line));
      }
      const auto next = changes.find(row.fields[index]);
      if (next == changes.end()) continue;
      row.fields[index] = next->second;
      changed = true;
    }
  }
  if (changed) {
    pending.emplace(path, WorldBytes(FormatEditedRows(*std::move(rows))));
  }
  return {};
}

Result<void> StageWorldTables(const fs::path& root, const Manifest& manifest,
                              const Changes& changes, Pending& pending) {
  using Content::ZoneTable;
  const auto owner =
      std::ranges::find_if(manifest.outputs, [](const Output& output) {
        return output.converter == Content::kZndTableConverterName &&
               output.alias_of.empty();
      });
  if (owner != manifest.outputs.end()) {
    for (const auto table :
         {ZoneTable::kZones, ZoneTable::kRooms, ZoneTable::kTextures}) {
      const auto path = Content::ZoneTablePath(table);
      if (!std::ranges::contains(owner->files, path)) {
        return std::unexpected(path + ": missing zone table ownership");
      }
      if (auto staged = StageWorldTable(root, path, changes, pending);
          !staged) {
        return staged;
      }
    }
    const auto path = Content::ZoneTableSchemaPath(ZoneTable::kZones);
    auto text = Read(root / Platform::Utf8Path(path));
    if (!text) return std::unexpected(text.error());
    const auto schema =
        Content::FormatTableSchema(Content::ZoneTableSpec(ZoneTable::kZones));
    if (*text != schema) {
      auto doc = Content::ParseJsonText(WorldBytes(*text), path);
      if (!doc) return std::unexpected(doc.error());
      const Json::json_pointer description("/columns/0/description");
      if (!doc->contains(description) || !doc->at(description).is_string()) {
        return std::unexpected(path + ": missing zone ID description");
      }
      const auto expected = Content::ParseJsonText(WorldBytes(schema), path);
      if (!expected) return std::unexpected(expected.error());
      if (doc->at(description)
              .get<std::string>()
              .contains("zone.untitled-NNN")) {
        doc->at(description) = expected->at(description);
        pending.emplace(path, WorldBytes(Content::FormatJsonText(*doc) + "\n"));
      }
    }
  }
  if (const auto* locations = manifest.Find(Content::kFieldLocationsOutputId)) {
    const std::string path(Content::kFieldLocationsPath);
    if (!std::ranges::contains(locations->files, path)) {
      return std::unexpected(path + ": missing field location ownership");
    }
    return StageWorldTable(root, path, changes, pending);
  }
  return {};
}

bool NameWorldReferences(Json& value, const Changes& changes,
                         std::string_view field = {}) {
  if (value.is_string()) {
    if (field != "id" && field != "zone" && field != "room" &&
        field != "target" && field != "sound_effects") {
      return false;
    }
    const auto name = value.get<std::string>();
    if (const auto found = changes.find(name); found != changes.end()) {
      value = found->second;
      return true;
    }
    constexpr std::string_view kSound = "sequence.sfx.";
    if (!name.starts_with(kSound)) return false;
    const auto suffix = name.find(".sound-", kSound.size());
    if (suffix == std::string::npos) return false;
    const auto owner =
        changes.find(name.substr(kSound.size(), suffix - kSound.size()));
    if (owner == changes.end()) return false;
    value = std::format("{}{}{}", kSound, owner->second, name.substr(suffix));
    return true;
  }
  if (!value.is_structured()) return false;
  bool changed = false;
  for (auto& [key, member] : value.items()) {
    if (NameWorldReferences(member, changes,
                            value.is_array() ? field : std::string_view(key))) {
      changed = true;
    }
  }
  return changed;
}

Result<void> StageWorldFile(const fs::path& root, const std::string& path,
                            const std::string& target, const Output& output,
                            const Changes& changes, Pending& pending) {
  if (path != target && fs::exists(root / Platform::Utf8Path(target))) {
    return std::unexpected(target +
                           ": refusing to replace an existing room asset");
  }
  const bool room = output.converter == Content::kRoomConverterName;
  const bool program =
      room ? path.ends_with("/room.json") &&
                 !path.ends_with(Content::kRoomImportFile)
           : path == Content::EventPath(output.id.substr(
                         Content::kEventScriptDirectory.size() + 1));
  const bool sound =
      room && path.contains("/audio/") && path.ends_with(".json");
  if (target == path && !program) return {};
  auto bytes = ReadFileBytes(root / Platform::Utf8Path(path));
  if (!bytes) return std::unexpected(bytes.error());
  if (program || sound) {
    auto json = Content::ParseJsonText(*bytes, path);
    if (!json) return std::unexpected(json.error());
    auto id = Content::JsonMembers(*json, path).String("id");
    if (!id) return std::unexpected(id.error());
    if (program && (room ? *id : Content::EventOutputId(*id)) != output.id) {
      return std::unexpected(path + ": mismatched world program identity");
    }
    if (sound && !path.contains(*id)) {
      return std::unexpected(path + ": mismatched room sound owner");
    }
    if (NameWorldReferences(*json, changes)) {
      *bytes = WorldBytes(Content::FormatJsonText(*json) + "\n");
    } else if (path == target) {
      return {};
    }
  }
  if (!pending.try_emplace(target, *std::move(bytes)).second) {
    return std::unexpected(target + ": duplicate world destination");
  }
  return {};
}

Result<void> StageWorldOwner(const fs::path& root, const Output& owner,
                             const Changes& changes, ConverterBatch& batch,
                             Pending& pending) {
  auto output = owner;
  if (!output.alias_of.empty()) {
    if (auto it = changes.find(output.alias_of); it != changes.end()) {
      output.alias_of = it->second;
      output.note = "Compatibility alias of " + it->second;
    }
    batch.outputs.push_back(std::move(output));
    return {};
  }
  const auto rename = changes.find(owner.id);
  if (owner.converter == Content::kRoomConverterName) {
    auto directory = Content::RoomDirectoryOf(owner.id);
    if (!directory) return std::unexpected(directory.error());
    auto target = Content::RoomDirectoryOf(
        rename == changes.end() ? owner.id : rename->second);
    if (!target) return std::unexpected(target.error());
    if (!std::ranges::contains(owner.files, *directory + "/room.json")) {
      return std::unexpected(owner.id + ": missing room document ownership");
    }
    for (auto& file : output.files) {
      // Bound zone images may be shared by rooms. They never move.
      if (!file.starts_with(*directory + "/")) continue;
      auto name = *target + file.substr(directory->size());
      if (rename != changes.end() && name.contains("/audio/")) {
        const auto at = name.find(owner.id + ".sound-");
        if (at == std::string::npos) {
          return std::unexpected(file + ": unexpected room sound");
        }
        name.replace(at, owner.id.size(), rename->second);
      }
      if (auto staged =
              StageWorldFile(root, file, name, owner, changes, pending);
          !staged) {
        return staged;
      }
      file = std::move(name);
    }
  } else if (owner.converter == Content::kEventScriptConverter.name) {
    if (!owner.id.starts_with("events.")) {
      return std::unexpected(owner.id + ": invalid event registration");
    }
    const auto path = Content::EventPath(
        owner.id.substr(Content::kEventScriptDirectory.size() + 1));
    if (!std::ranges::contains(owner.files, path)) {
      return std::unexpected(owner.id + ": missing event document ownership");
    }
    if (auto staged = StageWorldFile(root, path, path, owner, changes, pending);
        !staged) {
      return staged;
    }
  }
  if (rename != changes.end()) {
    output.id = rename->second;
    batch.outputs.push_back(AliasOutputOf(output, owner.id));
  }
  batch.outputs.push_back(std::move(output));
  return {};
}
Result<void> CheckWorldOwnership(const Manifest& manifest,
                                 const Changes& changes,
                                 const Pending& pending) {
  std::set<std::string_view> moved;
  for (const auto& output : manifest.outputs) {
    if (output.converter != Content::kRoomConverterName ||
        !changes.contains(output.id)) {
      continue;
    }
    const auto directory = Content::RoomDirectoryOf(changes.at(output.id));
    if (!directory) return std::unexpected(directory.error());
    const auto prefix = *directory + "/";
    for (auto it = pending.lower_bound(prefix);
         it != pending.end() && it->first.starts_with(prefix); ++it) {
      moved.insert(it->first);
    }
  }
  std::map<std::string_view, std::string_view> owners;
  for (const auto& output : manifest.outputs) {
    for (const auto& path : output.files) {
      if (moved.contains(path)) {
        return std::unexpected(path + ": room destination already registered");
      }
      if (!pending.contains(path) && !path.starts_with("rooms/untitled-")) {
        continue;
      }
      const auto [owner, inserted] = owners.emplace(path, output.converter);
      if (!inserted && (owner->second != Content::kZndTableConverterName ||
                        output.converter != owner->second)) {
        return std::unexpected(path + ": conflicting world file owners");
      }
    }
  }
  return {};
}

Result<void> StageZoneImages(const fs::path& root, const Output& owner,
                             Changes& changes, Pending& pending) {
  const auto number = Content::ZoneFileNumber(owner.source);
  if (!number) return std::unexpected(owner.id + ": invalid zone source");
  const auto first =
      Content::ZoneTextureLocationOf(Content::ZoneTextureId(*number, 0));
  if (!first) return std::unexpected(first.error());
  const auto prefix = first->directory + "/";
  const auto read =
      Content::DirectoryFileReader(root / Platform::Utf8Path(first->directory));
  for (const auto& path : owner.files) {
    if (!path.ends_with(Content::kImageSidecarSuffix)) continue;
    if (!path.starts_with(prefix)) {
      return std::unexpected(path + ": wrong zone image owner");
    }
    const auto stem = std::string_view(path).substr(
        prefix.size(),
        path.size() - prefix.size() - Content::kImageSidecarSuffix.size());
    const auto slot = Content::ZoneTextureSlot(stem);
    if (!slot) {
      return std::unexpected(path + ": invalid zone image slot");
    }
    auto image = Content::DecodeImageSidecar(stem, read);
    if (!image) return std::unexpected(path + ": " + image.error());
    const auto& origin = image->provenance;
    if (!origin.tim || origin.source != owner.source ||
        origin.source_sha256 != owner.source_sha256) {
      return std::unexpected(path + ": mismatched zone image source");
    }
    const auto old = Content::ZoneTextureId(*number, *slot);
    const auto id =
        Content::ZoneTextureRoleId(owner.id, *slot, origin.tim->image);
    if (!changes.emplace(old, id).second) {
      return std::unexpected(path + ": duplicate zone image owner");
    }
    if (image->id == id) continue;
    if (image->id != old) {
      return std::unexpected(path + ": wrong zone image ID");
    }
    auto bytes = ReadFileBytes(root / Platform::Utf8Path(path));
    if (!bytes) return std::unexpected(bytes.error());
    auto json = Content::ParseJsonText(*bytes, path);
    if (!json) return std::unexpected(json.error());
    json->at("id") = id;
    pending.emplace(path, WorldBytes(Content::FormatJsonText(*json) + "\n"));
  }
  return {};
}

Result<void> StageRoomMaterials(const fs::path& root, const Output& owner,
                                const Changes& changes, Pending& pending) {
  auto directory = Content::RoomDirectoryOf(owner.id);
  if (!directory) return std::unexpected(directory.error());
  const auto path = *directory + "/geometry.gltf";
  if (!std::ranges::contains(owner.files, path)) return {};
  auto bytes = ReadFileBytes(root / Platform::Utf8Path(path));
  if (!bytes) return std::unexpected(bytes.error());
  auto json = Content::ParseJsonText(*bytes, path);
  if (!json) return std::unexpected(json.error());
  if (!json->contains("materials")) return {};
  auto& materials = json->at("materials");
  if (!materials.is_array()) {
    return std::unexpected(path + ": invalid materials");
  }
  bool changed = false;
  const Json::json_pointer extras("/extras/vs");
  for (auto& material : materials) {
    if (!material.contains(extras)) continue;
    auto& fields = material.at(extras);
    for (const auto key : {"image", "palette"}) {
      auto value = fields.find(key);
      if (value == fields.end() || !value->is_string()) continue;
      const auto next = changes.find(value->get<std::string>());
      if (next == changes.end()) continue;
      *value = next->second;
      changed = true;
    }
  }
  if (changed) {
    pending.emplace(path, WorldBytes(Content::FormatJsonText(*json) + "\n"));
  }
  return {};
}
}  // namespace

Result<std::size_t> UpgradeZoneImages(const fs::path& root) {
  auto previous = Content::LoadConversionManifest(root);
  if (!previous) return std::unexpected(previous.error());
  if (!*previous) return 0;
  const auto& manifest = **previous;
  const auto table = Content::ZoneTablePath(Content::ZoneTable::kTextures);
  Changes changes;
  Pending pending;
  for (const auto& owner : manifest.outputs) {
    if (owner.converter != Content::kZndTableConverterName ||
        !owner.alias_of.empty() || !std::ranges::contains(owner.files, table)) {
      continue;
    }
    if (auto staged = StageZoneImages(root, owner, changes, pending); !staged) {
      return std::unexpected(staged.error());
    }
  }
  if (changes.empty()) return 0;
  if (auto staged = StageWorldTable(root, table, changes, pending); !staged) {
    return std::unexpected(staged.error());
  }
  if (pending.empty()) return 0;
  for (const auto& owner : manifest.outputs) {
    if (owner.converter == Content::kRoomConverterName &&
        owner.alias_of.empty()) {
      if (auto staged = StageRoomMaterials(root, owner, changes, pending);
          !staged) {
        return std::unexpected(staged.error());
      }
    }
  }
  if (auto valid = CheckWorldOwnership(manifest, {}, pending); !valid) {
    return std::unexpected(valid.error());
  }
  std::vector<OutputBytes> files;
  for (const auto& [path, bytes] : pending) files.push_back({path, bytes});
  if (auto written = WriteRegisteredFiles(root, manifest, files); !written) {
    return std::unexpected(written.error());
  }
  return files.size();
}

Result<std::size_t> UpgradeWorldRoles(const fs::path& root) {
  auto previous = Content::LoadConversionManifest(root);
  if (!previous) return std::unexpected(previous.error());
  if (!*previous || std::ranges::none_of((**previous).outputs, UnnamedWorld)) {
    return 0;
  }
  const auto& manifest = **previous;
  Changes changes;
  if (auto plan = PlanWorldRoles(root, manifest, changes); !plan) {
    return std::unexpected(plan.error());
  }
  if (changes.empty()) return 0;
  Pending pending;
  if (auto staged = StageWorldTables(root, manifest, changes, pending);
      !staged) {
    return std::unexpected(staged.error());
  }
  std::vector<ConverterBatch> batches;
  for (const auto converter :
       {Content::kRoomConverterName, Content::kZndTableConverterName,
        Content::kEventScriptConverter.name,
        Content::kFieldLocationsConverter.name}) {
    const auto version = manifest.converters.find(converter);
    if (version == manifest.converters.end()) continue;
    auto& batch = batches.emplace_back(
        StartBatch(manifest, converter, version->second, false));
    for (const auto& owner : manifest.outputs) {
      if (owner.converter != converter) continue;
      if (auto staged = StageWorldOwner(root, owner, changes, batch, pending);
          !staged) {
        return std::unexpected(staged.error());
      }
    }
  }
  if (auto valid = CheckWorldOwnership(manifest, changes, pending); !valid) {
    return std::unexpected(valid.error());
  }
  std::vector<OutputBytes> files;
  for (const auto& [path, bytes] : pending) files.push_back({path, bytes});
  auto published = PublishPreparedBatches(root, manifest, batches, files);
  if (!published) return std::unexpected(published.error());
  return files.size() + 1;
}
}  // namespace VS::Extract
