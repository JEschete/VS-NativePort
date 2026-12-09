#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "Content/ActionCatalog.hpp"
#include "Content/BestiaryCatalog.hpp"
#include "Content/CatalogDatabase.hpp"
#include "Content/CatalogTable.hpp"
#include "Content/ConvertedZones.hpp"
#include "Content/DataStore.hpp"
#include "Content/EnemyCatalog.hpp"
#include "Content/EnemyCatalogLoading.hpp"
#include "Content/GameplayDomains.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/JsonText.hpp"
#include "Content/MaterialCatalog.hpp"
#include "Content/NativeText.hpp"
#include "Content/ZoneTables.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Platform/Paths.hpp"
#include "TestSupport/ModelFixtures.hpp"

// The seeded enemy and zone cold read (#199,
// Docs/pipeline/ENEMY_COLD_READ.md): each sampled row of the extracted enemy,
// equipment and zone tables takes the authoring edit its reading names. The
// edited tables compile through the catalog schemas, load as the typed
// definitions the game builds actors and zones from, change exactly the value
// the reading names, and restore the original files byte for byte when the
// edit is undone.
namespace {

namespace content = VS::Content;
namespace fs = std::filesystem;
using Catch::Matchers::ContainsSubstring;
using VS::test_support::ErrorOf;
using VS::test_support::Required;

// Each edited table's text by its data-root-relative path.
using TableTexts = std::map<std::string, std::string, std::less<>>;

std::string Text(const content::JsonDocument& json, std::string_view key) {
  return json.at(std::string(key)).get<std::string>();
}

std::string ReadTableText(const fs::path& root, std::string_view file) {
  const auto bytes = Required(VS::Extract::ReadFileBytes(
      root / VS::Platform::Utf8Path(std::string(file))));
  return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

std::string Formatted(std::span<const content::CsvRecord> records) {
  std::vector<std::vector<std::string>> fields;
  fields.reserve(records.size());
  for (const content::CsvRecord& record : records) {
    fields.push_back(record.fields);
  }
  return content::FormatCsv(fields);
}

std::size_t ColumnOf(const content::CsvRecord& header, std::string_view name) {
  const auto found = std::ranges::find(header.fields, name);
  REQUIRE(found != header.fields.end());
  return static_cast<std::size_t>(found - header.fields.begin());
}

// The record's row: by id, or zone/slot and zone/index in the zone tables.
std::size_t RowOf(std::span<const content::CsvRecord> records,
                  std::string_view key) {
  const content::CsvRecord& header = records.front();
  const bool by_id = std::ranges::contains(header.fields, "id");
  for (std::size_t at = 1; at < records.size(); ++at) {
    const auto& fields = records[at].fields;
    if (by_id) {
      if (fields.at(ColumnOf(header, "id")) == key) return at;
      continue;
    }
    const std::string_view position =
        std::ranges::contains(header.fields, "slot") ? "slot" : "index";
    if (std::format("{}/{}", fields.at(ColumnOf(header, "zone")),
                    fields.at(ColumnOf(header, position))) == key) {
      return at;
    }
  }
  FAIL("no row " << key);
  return 0;
}

// The record's cells by column, as the extracted table holds them.
std::map<std::string, std::string, std::less<>> CellsOf(
    const fs::path& root, const content::JsonDocument& record) {
  const auto file = Text(record, "table");
  const auto records =
      Required(content::ParseCsv(ReadTableText(root, file), file));
  const auto& row = records.at(RowOf(records, Text(record, "record")));
  std::map<std::string, std::string, std::less<>> cells;
  for (std::size_t at = 0; at < records.front().fields.size(); ++at) {
    cells.emplace(records.front().fields[at], row.fields.at(at));
  }
  return cells;
}

// Makes the record's edits to its table's text in `texts` (read from `root`
// first), forward or undone. Each edit finds the value it replaces.
void EditTable(const fs::path& root, TableTexts& texts,
               const content::JsonDocument& record, bool undo) {
  const auto file = Text(record, "table");
  auto [text, read] = texts.try_emplace(file);
  if (read) text->second = ReadTableText(root, file);
  auto records = Required(content::ParseCsv(text->second, file));
  CHECK(Formatted(records) == text->second);
  auto& row = records.at(RowOf(records, Text(record, "record")));
  for (const content::JsonDocument& edit : record.at("edits")) {
    const auto from = Text(edit, undo ? "to" : "from");
    std::string& cell =
        row.fields.at(ColumnOf(records.front(), Text(edit, "column")));
    CAPTURE(Text(edit, "column"));
    REQUIRE(cell == from);
    cell = Text(edit, undo ? "from" : "to");
  }
  text->second = Formatted(records);
}

// What the game reads: the typed enemy graph and bestiary compiled from the
// catalog tables with `texts` in place of their files, and the zone records.
struct Loaded {
  content::EnemyCatalog enemies;
  content::BestiaryCatalog bestiary;
  std::vector<content::ZoneRecord> zones;
};

std::expected<content::CatalogDatabase, std::string> Compiled(
    const content::DataStore& store, const TableTexts& texts) {
  if (store.Conversions() == nullptr) {
    return std::unexpected("the data root holds no conversion manifest");
  }
  auto sources = content::DataStore::CatalogSources(*store.Conversions());
  if (!sources) return std::unexpected(sources.error());
  std::vector<content::PendingCatalogTable> pending;
  for (const auto& [file, text] : texts) {
    const bool cataloged = std::ranges::any_of(*sources, [&](const auto& at) {
      return at.file.generic_string() == file;
    });
    if (cataloged) pending.push_back({VS::Platform::Utf8Path(file), text});
  }
  auto identities = content::EnemyCatalogResourceIdentities(store);
  if (!identities) return std::unexpected(identities.error());
  return content::CatalogDatabase::Preview(store.Root(), *sources, pending,
                                           *identities);
}

std::expected<std::vector<content::ZoneRecord>, std::string> ZonesOf(
    const content::DataStore& store, const TableTexts& texts) {
  return content::ReadZoneTables(
      [&](std::string_view path) -> std::expected<std::string, std::string> {
        if (const auto found = texts.find(path); found != texts.end()) {
          return found->second;
        }
        return ReadTableText(store.Root(), path);
      },
      content::ZoneTableScope::kPublished);
}

Loaded Load(const content::DataStore& store, const TableTexts& texts) {
  const auto database = Required(Compiled(store, texts));
  REQUIRE(store.SaveText() != nullptr);
  auto enemies = Required(content::LoadEnemyCatalogGraph(
      database, store, store.SaveText()->catalog,
      Required(content::LoadItems(database)),
      Required(content::LoadMaterials(database)),
      Required(content::LoadActionCatalog(database))));
  return {std::move(enemies), Required(content::LoadBestiary(database)),
          Required(ZonesOf(store, texts))};
}

const content::EnemyDefinition& EnemyOf(const Loaded& loaded,
                                        std::string_view id) {
  const auto ref = loaded.enemies.Find(id);
  REQUIRE(ref.has_value());
  return *loaded.enemies.Get(*ref);
}

const content::EnemyPartDefinition& PartOf(
    const content::EnemyDefinition& enemy, std::string_view part) {
  const auto found =
      std::ranges::find(enemy.parts, part, &content::EnemyPartDefinition::part);
  REQUIRE(found != enemy.parts.end());
  return *found;
}

std::string EnabledText(bool value) { return value ? "enabled" : "disabled"; }

std::string_view DomainName(std::span<const content::EnumValue> domain,
                            std::int64_t code) {
  const auto found = std::ranges::find(domain, code, &content::EnumValue::code);
  REQUIRE(found != domain.end());
  return found->name;
}

using Cells = std::map<std::string, std::string, std::less<>>;

// The probe's enemy, or the enemy the row names.
std::string ProbeEnemy(const content::JsonDocument& record,
                       const Cells& cells) {
  if (record.contains("probe")) return Text(record.at("probe"), "enemy");
  return cells.at("enemy");
}

std::string IdentityValue(const Loaded& loaded, std::string_view table,
                          const Cells& cells, std::string_view column) {
  const auto& species = loaded.enemies.Dependencies().species;
  if (table == "body-parts") {
    const auto plan = species.BodyPlans().Find(cells.at("body_plan"));
    REQUIRE(plan.has_value());
    const auto* part = species.BodyPlans().FindPart(*plan, cells.at("part"));
    REQUIRE(part != nullptr);
    return part->name;
  }
  if (table == "enemy-actor-bindings") {
    return EnabledText(EnemyOf(loaded, cells.at("id")).actor.model_less);
  }
  if (table == "species") {
    const auto ref = species.Find(cells.at("id"));
    REQUIRE(ref.has_value());
    return std::string(
        DomainName(content::kEnemyClasses,
                   static_cast<std::int64_t>(species.Get(*ref)->enemy_class)));
  }
  REQUIRE(table == "bestiary");
  const auto entry = std::ranges::find(loaded.bestiary, cells.at("id"),
                                       &content::BestiaryDefinition::id);
  REQUIRE(entry != loaded.bestiary.end());
  return std::to_string(column == "first_defeated_kind"
                            ? entry->first_defeated_kind
                            : entry->defeated_kind_count);
}

std::string VariantValue(const Loaded& loaded, std::string_view table,
                         const content::JsonDocument& record,
                         const Cells& cells) {
  const auto& enemy = EnemyOf(
      loaded, table == "enemies" ? cells.at("id") : ProbeEnemy(record, cells));
  if (table == "enemies") return std::to_string(enemy.ai.view_angle);
  if (table == "enemy-parts") {
    return std::to_string(PartOf(enemy, cells.at("part")).hp);
  }
  const auto order = std::stoul(cells.contains("order") ? cells.at("order")
                                                        : std::string("0"));
  if (table == "enemy-actions") {
    const auto& part = PartOf(enemy, Text(record.at("probe"), "part"));
    return part.actions.at(order).action.value_or("none");
  }
  if (table == "enemy-mobility-parts") {
    return EnabledText(enemy.mobility.at(order).status_check);
  }
  REQUIRE(table == "enemy-damage-shares");
  const auto& shares = PartOf(enemy, cells.at("source_part")).damage_shares;
  const auto share = std::ranges::find(shares, cells.at("target_part"),
                                       &content::EnemyDamageShare::target_part);
  return std::to_string(share == shares.end() ? 0U : share->percent);
}

std::string LoadoutValue(const Loaded& loaded, std::string_view table,
                         const Cells& cells) {
  const auto& dependencies = loaded.enemies.Dependencies();
  const auto& equipment = dependencies.equipment;
  if (table == "loadouts" || table == "loadout-armor") {
    const bool armor = table == "loadout-armor";
    const auto ref =
        dependencies.loadouts.Find(cells.at(armor ? "loadout" : "id"));
    REQUIRE(ref.has_value());
    const auto& loadout = *dependencies.loadouts.Get(*ref);
    if (!armor) return loadout.weapon.value_or("none");
    const auto bound = std::ranges::find(loadout.armor, cells.at("part"),
                                         &content::LoadoutArmorBinding::part);
    return bound == loadout.armor.end() ? "none" : bound->armor;
  }
  if (table == "armor-loadouts") {
    const auto ref = equipment.ArmorTemplates().Find(cells.at("id"));
    REQUIRE(ref.has_value());
    return std::to_string(equipment.ArmorTemplates().Get(*ref)->types.at(2));
  }
  const bool shield = table == "shield-loadouts";
  REQUIRE((shield || table == "weapon-loadouts"));
  const auto ref =
      equipment.Find(shield ? content::LoadoutEquipmentKind::kShield
                            : content::LoadoutEquipmentKind::kWeapon,
                     cells.at("id"));
  REQUIRE(ref.has_value());
  if (shield) return std::to_string(equipment.Shield(*ref)->gems.size());
  const auto& grip = equipment.Weapon(*ref)->grip;
  REQUIRE(grip.has_value());
  return equipment.Components().Grip(*grip)->id;
}

std::string SpawnValue(const Loaded& loaded, std::string_view table,
                       const Cells& cells, std::string_view column) {
  if (table == "enemy-imports") {
    for (const auto& enemy : loaded.enemies.Definitions()) {
      if (std::ranges::contains(enemy.imports, cells.at("id"),
                                &content::EnemyImportProvenance::id)) {
        return enemy.id;
      }
    }
    FAIL("no enemy owns " << cells.at("id"));
    return {};
  }
  REQUIRE(table == "loot-rolls");
  const auto& loot = loaded.enemies.Dependencies().loot;
  const auto ref = loot.Find(cells.at("loot"));
  REQUIRE(ref.has_value());
  const auto& rolls = loot.Get(*ref)->rolls;
  const auto roll =
      std::ranges::find(rolls, cells.at("id"), &content::EnemyLootRoll::id);
  REQUIRE(roll != rolls.end());
  return std::to_string(column == "chance_num" ? roll->chance.numerator
                                               : roll->chance.denominator);
}

const content::ZoneRecord& ZoneOf(const Loaded& loaded, std::string_view id) {
  const auto zone =
      std::ranges::find(loaded.zones, id, &content::ZoneRecord::id);
  REQUIRE(zone != loaded.zones.end());
  return *zone;
}

std::string ZoneValue(const Loaded& loaded, std::string_view table,
                      const Cells& cells, std::string_view column) {
  if (table == "zone-rooms") {
    return ZoneOf(loaded, cells.at("zone"))
        .rooms.at(std::stoul(cells.at("slot")));
  }
  if (table == "zone-textures") {
    return ZoneOf(loaded, cells.at("zone"))
        .textures.at(std::stoul(cells.at("index")));
  }
  REQUIRE(table == "zones");
  const auto& zone = ZoneOf(loaded, cells.at("id"));
  if (column == "music_id") return std::to_string(zone.music_id);
  if (column == "music") return zone.music;
  if (column == "wave_bank") return zone.wave_bank;
  REQUIRE(column == "room_slots");
  return std::to_string(zone.rooms.size());
}

// The loaded value the record's edit of `column` changes; nothing for the
// kinds table, which no loaded definition holds.
std::optional<std::string> LoadedValue(const Loaded& loaded,
                                       const content::JsonDocument& record,
                                       const Cells& cells,
                                       std::string_view column) {
  const std::string file = Text(record, "table");
  const std::string table = fs::path(file).stem().string();
  const std::string family = Text(record, "family");
  if (table == "enemy-kinds") return std::nullopt;
  if (family == "identity") return IdentityValue(loaded, table, cells, column);
  if (family == "variant") return VariantValue(loaded, table, record, cells);
  if (family == "loadout") return LoadoutValue(loaded, table, cells);
  if (family == "spawn") return SpawnValue(loaded, table, cells, column);
  REQUIRE(family == "zone");
  return ZoneValue(loaded, table, cells, column);
}

// The zone resolves as LoadLiveZone resolves it: its audio, room files and
// texture images.
void CheckZoneResolves(const content::DataStore& store,
                       const content::ZoneRecord& zone) {
  CAPTURE(zone.id);
  const auto audio = Required(content::ZoneAudioOf(zone, store.Catalog()));
  CHECK((audio.music != 0) == !zone.music.empty());
  const auto resolve = content::StoreZoneResolver(store);
  for (const std::string& room : zone.rooms) {
    if (!room.empty()) static_cast<void>(Required(resolve.room(room)));
  }
  for (const std::string& image : zone.textures) {
    static_cast<void>(Required(content::LoadZoneTextureRect(store, image)));
  }
}

const content::DataStore& ExtractedStore() {
  const auto models = VS::test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  const auto opened =
      content::DataStore::OpenShared(models->parent_path().parent_path());
  INFO(ErrorOf(opened));
  REQUIRE(opened.has_value());
  const content::DataStore* const store = content::DataStore::Get();
  REQUIRE(store != nullptr);
  return *store;
}

void CheckRecord(const Loaded& original, const Loaded& edited,
                 const fs::path& root, const content::JsonDocument& record) {
  CAPTURE(Text(record, "record"));
  const Cells cells = CellsOf(root, record);
  for (const content::JsonDocument& edit : record.at("edits")) {
    const std::string column = Text(edit, "column");
    CAPTURE(column);
    const auto before = LoadedValue(original, record, cells, column);
    if (!before) continue;
    CHECK(*before ==
          Text(edit, edit.contains("loaded_from") ? "loaded_from" : "from"));
    CHECK(LoadedValue(edited, record, cells, column) ==
          Text(edit, edit.contains("loaded_to") ? "loaded_to" : "to"));
  }
}

}  // namespace

TEST_CASE(
    "Each seeded enemy and zone cold-read edit loads as the game reads it",
    "[content-tables][enemy-cold-read][extract]") {
  content::DataStore::ScopedOverride restore;
  const content::DataStore& store = ExtractedStore();
  const content::JsonDocument fixture =
      VS::test_support::JsonFixture("enemies/cold-read-edits.json");
  const content::JsonDocument& records = fixture.at("records");
  // Five records from each of the five families.
  CHECK(records.size() == 25);
  TableTexts texts;
  for (const content::JsonDocument& record : records) {
    EditTable(store.Root(), texts, record, false);
  }
  const Loaded original = Load(store, {});
  const Loaded edited = Load(store, texts);
  for (const content::JsonDocument& record : records) {
    CheckRecord(original, edited, store.Root(), record);
  }
  for (const auto& zone : edited.zones) {
    const bool touched =
        std::ranges::any_of(records, [&](const content::JsonDocument& record) {
          return Text(record, "family") == "zone" &&
                 Text(record, "record").starts_with(zone.id);
        });
    if (touched) CheckZoneResolves(store, zone);
  }
  // Undoing every edit gives back the extracted files byte for byte.
  for (std::size_t at = records.size(); at > 0; --at) {
    EditTable(store.Root(), texts, records.at(at - 1), true);
  }
  for (const auto& [file, text] : texts) {
    CAPTURE(file);
    CHECK(text == ReadTableText(store.Root(), file));
  }
}

TEST_CASE("A drop chance for equipment the loadout lacks is refused",
          "[content-tables][enemy-cold-read][extract]") {
  content::DataStore::ScopedOverride restore;
  const content::DataStore& store = ExtractedStore();
  // The first seeded loot roll: the accessory slot of a loadout without an
  // accessory, which only a zero chance may describe.
  const std::string file = "catalogs/enemies/loot-rolls.csv";
  std::string text = ReadTableText(store.Root(), file);
  const std::string_view row =
      "loot-roll.enemy.blood-lizard.variant-10.accessory,"
      "loot.enemy.blood-lizard.variant-10,2,equipped-accessory,,0,255\n";
  const auto at = text.find(row);
  REQUIRE(at != std::string::npos);
  text.replace(at + row.size() - 6, 1, "64");
  const auto database = Required(Compiled(store, {{file, text}}));
  REQUIRE(store.SaveText() != nullptr);
  const auto enemies = content::LoadEnemyCatalogGraph(
      database, store, store.SaveText()->catalog,
      Required(content::LoadItems(database)),
      Required(content::LoadMaterials(database)),
      Required(content::LoadActionCatalog(database)));
  CHECK_THAT(ErrorOf(enemies),
             ContainsSubstring("positive drop chance from absent equipment"));
}

TEST_CASE("The cold read's kinds edit is refused when it repeats a number",
          "[content-tables][enemy-cold-read][extract]") {
  content::DataStore::ScopedOverride restore;
  const content::DataStore& store = ExtractedStore();
  const std::string file(content::ZoneTablePath(content::ZoneTable::kKinds));
  TableTexts texts{{file, ReadTableText(store.Root(), file)}};
  const auto replace = [&](std::string_view from, std::string_view to) {
    std::string& text = texts.at(file);
    const auto at = text.find(from);
    REQUIRE(at != std::string::npos);
    text.replace(at, from.size(), to);
  };
  replace("Skeleton Knight (kind 28),28\n", "Skeleton Knight (kind 28),29\n");
  CHECK(ZonesOf(store, texts).has_value());
  replace("Skeleton Knight (kind 28),29\n", "Skeleton Knight (kind 28),30\n");
  CHECK_THAT(ErrorOf(ZonesOf(store, texts)),
             ContainsSubstring("also names kind 30"));
}
