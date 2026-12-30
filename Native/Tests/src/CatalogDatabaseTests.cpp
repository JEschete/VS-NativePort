#include <sqlite3.h>

#include <algorithm>
#include <array>
#include <bit>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Actors/ActorSpawning.hpp"
#include "Actors/ActorSpawningLive.hpp"
#include "Actors/CharacterInit.hpp"
#include "Actors/EnemyTemplates.hpp"
#include "Battle/Ai/ActorSettings.hpp"
#include "Content/ActionCatalog.hpp"
#include "Content/ActorArchetype.hpp"
#include "Content/ArmorTemplateCatalog.hpp"
#include "Content/BestiaryCatalog.hpp"
#include "Content/BodyPlanCatalog.hpp"
#include "Content/CatalogDatabase.hpp"
#include "Content/ConvertedModels.hpp"
#include "Content/ConvertedZones.hpp"
#include "Content/DataStore.hpp"
#include "Content/EnemyCatalog.hpp"
#include "Content/EnemyCatalogLoading.hpp"
#include "Content/EnemyLootCatalog.hpp"
#include "Content/EquipmentTemplateCatalog.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/JsonText.hpp"
#include "Content/LoadoutCatalog.hpp"
#include "Content/MaterialCatalog.hpp"
#include "Content/NativeText.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Content/SpeciesCatalog.hpp"
#include "Content/TextCatalogRegistration.hpp"
#include "Content/WeaponComponentCatalog.hpp"
#include "Content/WepModelFiles.hpp"
#include "Content/WorkshopRecipes.hpp"
#include "Content/ZoneTables.hpp"
#include "Extract/AssetLabels.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "Extract/EnemyDefinitionSource.hpp"
#include "Extract/EnemyEquipmentSource.hpp"
#include "Extract/EnemyGraphConversion.hpp"
#include "Extract/EnemyGraphSource.hpp"
#include "Extract/EnemyIdentityPolicy.hpp"
#include "Extract/EnemySource.hpp"
#include "Extract/ModelNaming.hpp"
#include "Extract/WorkshopAuthoring.hpp"
#include "Extract/ZndConversion.hpp"
#include "Menu/Setup/Combination.hpp"
#include "Menu/Setup/SetupLive.hpp"
#include "Platform/Paths.hpp"
#include "TestSupport/EnemyAiTables.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/ScratchDataRoot.hpp"
#include "TestSupport/WorkshopRecipeRoot.hpp"
#include "TestSupport/ZoneTemplates.hpp"

namespace {
namespace content = VS::Content;
namespace setup = VS::Menu::Setup;
namespace fs = std::filesystem;
using content::WorkshopKind;
using content::WorkshopTablePart;
using VS::test_support::WorkshopRecipeRoot;

constexpr std::array<content::EnumValue, 2> kOverrideModes{{
    {0, "none"},
    {1, "enabled"},
}};
constexpr std::array<content::ColumnSpec, 4> kOverrideColumns{{
    {.name = "id",
     .type = content::ColumnType::kId,
     .references = {},
     .description = "Synthetic enemy identity"},
    {.name = "hp",
     .type = content::ColumnType::kInteger,
     .minimum = 0,
     .maximum = 1000,
     .references = {},
     .description = "Hit point override",
     .optional = true},
    {.name = "mode",
     .type = content::ColumnType::kEnum,
     .minimum = 0,
     .maximum = 1,
     .references = {},
     .description = "Synthetic mode override",
     .enumeration = kOverrideModes,
     .optional = true},
    {.name = "flags",
     .type = content::ColumnType::kFlags,
     .minimum = 0,
     .maximum = 1,
     .references = {},
     .description = "Synthetic flag override",
     .enumeration = std::span(kOverrideModes).subspan(1),
     .optional = true},
}};
constexpr std::array<std::string_view, 1> kOverrideKey{"id"};
constexpr content::TableSpec kOverrideSpec{
    .name = "enemy-overrides",
    .description = "Synthetic inherited scalar overrides",
    .columns = kOverrideColumns,
    .key = kOverrideKey,
};
constexpr std::string_view kOverrideRows = R"(id,hp,mode,flags
enemy.base,17,enabled,enabled
enemy.inherited,,,
enemy.cleared,0,none,none
)";

constexpr std::array kInheritedColumns{
    kOverrideColumns[0],
    kOverrideColumns[1],
    kOverrideColumns[2],
    kOverrideColumns[3],
    content::ColumnSpec{.name = "extends",
                        .type = content::ColumnType::kReference,
                        .references = "enemy-variants",
                        .description = "Parent definition",
                        .optional = true},
};
constexpr content::TableSpec kInheritedSpec{
    .name = "enemy-variants",
    .description = "Synthetic inherited enemy definitions",
    .columns = kInheritedColumns,
    .key = kOverrideKey,
};
constexpr std::string_view kInheritedRows = R"(id,hp,mode,flags,extends
enemy.child,,,,enemy.base
enemy.zero,0,none,none,enemy.child
enemy.base,17,enabled,enabled,
)";

void Write(const fs::path& path, const std::string& text) {
  fs::create_directories(path.parent_path());
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  file << text;
  REQUIRE(file.good());
}

std::string Read(const fs::path& path) {
  std::ifstream file(path, std::ios::binary);
  REQUIRE(file.is_open());
  return {std::istreambuf_iterator<char>(file),
          std::istreambuf_iterator<char>()};
}

void Prepare(WorkshopRecipeRoot& root) {
  root.WriteSources();
  REQUIRE(root.Convert(false).converted == 3);
  auto& blade = root.Table(WorkshopKind::kBlade);
  blade.blades[1].id = "blade.battle-knife";
  blade.blades[2].id = "blade.scramasax";
  blade.blades[1].stats.strength = 10;
  blade.pairs = {{"blade.battle-knife", "blade.scramasax", "blade.scramasax"}};
  const auto texts = content::FormatWorkshopTables(blade);
  for (const auto part : content::kWorkshopTableParts) {
    Write(root.TableFile(WorkshopKind::kBlade, part),
          texts.at(static_cast<std::size_t>(part)));
  }
}

void Layers(const WorkshopRecipeRoot& root) {
  fs::create_directories(root.Root() / "patch");
  fs::create_directories(root.Root() / "mod");
  Write(
      root.Root() / "catalog-layers.json",
      R"({"schema":"vs.catalog-layers","schema_version":1,"layers":["patch","mod"]})");
}

void Patch(const WorkshopRecipeRoot& root, std::string_view layer,
           WorkshopTablePart part, const std::string& text) {
  Write(root.Root() / layer /
            content::WorkshopTablePath(WorkshopKind::kBlade, part),
        text);
}

content::CatalogDatabase Load(const WorkshopRecipeRoot& root) {
  const std::array identities{content::OriginalWorkshopMaterialIdentities()};
  auto database = content::CatalogDatabase::Load(
      root.Root(), content::WorkshopCatalogSources(), true, identities);
  if (!database) FAIL(database.error());
  return std::move(*database);
}

content::CatalogDatabase LoadNativeRecipeLayers(WorkshopRecipeRoot& root) {
  Prepare(root);
  Layers(root);
  Write(root.Root() / content::kMaterialTablePath,
        content::FormatMaterials(content::OriginalMaterialDefinitions()));
  Write(root.Root() / content::kMaterialSchemaPath,
        content::FormatTableSchema(content::MaterialTableSpec()));
  Write(root.Root() / "mod" / content::kMaterialTablePath,
        "id,legacy_id,strength,intelligence,agility,name,appearance,_op\n"
        "material.adamant,,70000,-40000,11,Adamant,material.wood,add\n");
  Patch(root, "mod", WorkshopTablePart::kResults,
        "id,legacy_id,strength,recovery_delay\nblade.battle-knife,1000,40000,"
        "60000\n");
  Patch(
      root, "mod", WorkshopTablePart::kMaterials,
      "first_material,first_category,second_material,second_category,material\n"
      "material.adamant,dagger,material.bronze,sword,material.adamant\n");
  auto sources = content::WorkshopCatalogSources();
  sources.push_back(content::MaterialCatalogSource());
  auto database = content::CatalogDatabase::Load(root.Root(), sources, false);
  if (!database) FAIL(database.error());
  return std::move(*database);
}

content::WorkshopRecipeCatalog Recipes(
    const content::CatalogDatabase& database) {
  auto recipes = content::LoadWorkshopRecipes(database);
  if (!recipes) FAIL(recipes.error());
  return std::move(*recipes);
}

void Publish(const content::CatalogDatabase& database) {
  const auto published = database.PublishCache();
  if (!published) FAIL(published.error());
}

void Persist(const content::CatalogDatabase& database) {
  const auto validated = content::LoadWorkshopRecipes(database);
  if (!validated) FAIL(validated.error());
  Publish(database);
}

using SqlDatabase = std::unique_ptr<sqlite3, decltype(&sqlite3_close_v2)>;

SqlDatabase OpenCache(const fs::path& path, int flags) {
  sqlite3* raw = nullptr;
  const auto opened = sqlite3_open_v2(VS::Platform::PathText(path).c_str(),
                                      &raw, flags, nullptr);
  SqlDatabase database(raw, sqlite3_close_v2);
  REQUIRE(opened == SQLITE_OK);
  return database;
}

void EditCache(const fs::path& path, const char* sql) {
  const auto database = OpenCache(path, SQLITE_OPEN_READWRITE);
  REQUIRE(sqlite3_exec(database.get(), sql, nullptr, nullptr, nullptr) ==
          SQLITE_OK);
}

int CacheInteger(const fs::path& path, const char* sql) {
  const auto database = OpenCache(path, SQLITE_OPEN_READONLY);
  sqlite3_stmt* raw = nullptr;
  const int prepared =
      sqlite3_prepare_v2(database.get(), sql, -1, &raw, nullptr);
  const std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> statement(
      raw, sqlite3_finalize);
  REQUIRE(prepared == SQLITE_OK);
  REQUIRE(sqlite3_step(statement.get()) == SQLITE_ROW);
  return sqlite3_column_int(statement.get(), 0);
}

void WriteOverrides(const WorkshopRecipeRoot& root) {
  Write(root.Root() / "enemy-overrides.csv", std::string(kOverrideRows));
  Write(root.Root() / "enemy-overrides.schema.json",
        content::FormatTableSchema(kOverrideSpec));
}

content::CatalogDatabase LoadOverrides(const WorkshopRecipeRoot& root) {
  const std::array sources{
      content::CatalogTableSource{kOverrideSpec, "enemy-overrides.csv"}};
  auto database = content::CatalogDatabase::Load(root.Root(), sources);
  if (!database) FAIL(database.error());
  return std::move(*database);
}

std::vector<content::TableRow> OverrideRows(
    const content::CatalogDatabase& database) {
  auto rows = database.Read(kOverrideSpec);
  if (!rows) FAIL(rows.error());
  return std::move(*rows);
}

std::vector<content::TableRow> InheritedRows(std::string_view text) {
  auto rows = content::ReadTable(kInheritedSpec, text, "enemy-variants.csv");
  if (!rows) FAIL(rows.error());
  return std::move(*rows);
}

void WriteInherited(const WorkshopRecipeRoot& root) {
  Write(root.Root() / "enemy-variants.csv", std::string(kInheritedRows));
  Write(root.Root() / "enemy-variants.schema.json",
        content::FormatTableSchema(kInheritedSpec));
}

content::CatalogDatabase LoadInherited(const WorkshopRecipeRoot& root) {
  const std::array sources{
      content::CatalogTableSource{kInheritedSpec, "enemy-variants.csv"}};
  auto database = content::CatalogDatabase::Load(root.Root(), sources);
  if (!database) FAIL(database.error());
  return std::move(*database);
}

std::vector<content::TableRow> ExpandedRows(
    const content::CatalogDatabase& database) {
  auto rows = database.Read(kInheritedSpec);
  if (!rows) FAIL(rows.error());
  auto expanded = content::ExpandTableInheritance(kInheritedSpec, *rows);
  if (!expanded) FAIL(expanded.error());
  return std::move(*expanded);
}

constexpr std::string_view kLootTables = R"(id
loot.training
loot.empty
)";
constexpr std::string_view kLootRollHeader{
    "id,loot,order,source,limb,chance_num,chance_den\n",
};
constexpr std::string_view kLootRollRows = R"(
loot.training.head,loot.training,3,equipped-armor,head,255,255
loot.training.shield,loot.training,1,equipped-shield,,0,255
loot.training.weapon,loot.training,0,equipped-weapon,,37,255
loot.training.accessory,loot.training,2,equipped-accessory,,128,255
)";

content::EnemyLootCatalog LootCatalog() {
  auto catalog = content::ParseEnemyLoot(
      kLootTables, std::string(kLootRollHeader) + std::string(kLootRollRows));
  if (!catalog) FAIL(catalog.error());
  return std::move(*catalog);
}

const content::EnemyLootDefinition& LootDefinition(
    const content::EnemyLootCatalog& catalog, std::string_view id) {
  const auto reference = catalog.Find(id);
  if (!reference) FAIL("Missing loot definition");
  const auto* definition = catalog.Get(*reference);
  if (definition == nullptr) FAIL("Invalid loot reference");
  return *definition;
}

void WriteLoot(const WorkshopRecipeRoot& root) {
  const auto sources = content::EnemyLootCatalogSources();
  const std::array texts{
      std::string(kLootTables),
      std::string(kLootRollHeader) + std::string(kLootRollRows)};
  for (std::size_t index = 0; index < sources.size(); ++index) {
    const auto file = root.Root() / sources[index].file;
    Write(file, texts[index]);
    auto schema = file;
    schema.replace_extension(".schema.json");
    Write(schema, content::FormatTableSchema(sources[index].spec));
  }
}

content::CatalogDatabase LoadLootDatabase(const WorkshopRecipeRoot& root) {
  auto database = content::CatalogDatabase::Load(
      root.Root(), content::EnemyLootCatalogSources());
  if (!database) FAIL(database.error());
  return std::move(*database);
}

content::EnemyLootCatalog LoadLoot(const content::CatalogDatabase& database) {
  auto catalog = content::LoadEnemyLoot(database);
  if (!catalog) FAIL(catalog.error());
  return std::move(*catalog);
}

constexpr std::string_view kBodyPlans = R"(id
bodyplan.training
bodyplan.empty
)";
constexpr std::string_view kBodyPartHeader{
    "id,body_plan,part,order,bone,name\n",
};
constexpr std::string_view kBodyPartRows = R"(
bodypart.training.head,bodyplan.training,head,2,257,Head
bodypart.training.core,bodyplan.training,core,0,0,Core
bodypart.training.sense,bodyplan.training,sense,1,0,
)";

content::BodyPlanCatalog BodyPlans() {
  auto catalog = content::ParseBodyPlans(
      kBodyPlans, std::string(kBodyPartHeader) + std::string(kBodyPartRows));
  if (!catalog) FAIL(catalog.error());
  return std::move(*catalog);
}

const content::BodyPlanDefinition& BodyPlan(
    const content::BodyPlanCatalog& catalog, std::string_view id) {
  const auto reference = catalog.Find(id);
  if (!reference) FAIL("Missing body plan");
  const auto* definition = catalog.Get(*reference);
  if (definition == nullptr) FAIL("Invalid body-plan reference");
  return *definition;
}

void WriteBodyPlans(const WorkshopRecipeRoot& root) {
  const auto sources = content::BodyPlanCatalogSources();
  const std::array texts{
      std::string(kBodyPlans),
      std::string(kBodyPartHeader) + std::string(kBodyPartRows)};
  for (std::size_t index = 0; index < sources.size(); ++index) {
    const auto file = root.Root() / sources[index].file;
    Write(file, texts[index]);
    auto schema = file;
    schema.replace_extension(".schema.json");
    Write(schema, content::FormatTableSchema(sources[index].spec));
  }
}

content::CatalogDatabase LoadBodyPlanDatabase(const WorkshopRecipeRoot& root) {
  auto database = content::CatalogDatabase::Load(
      root.Root(), content::BodyPlanCatalogSources());
  if (!database) FAIL(database.error());
  return std::move(*database);
}

content::BodyPlanCatalog BodyPlansFromDatabase(
    const content::CatalogDatabase& database) {
  auto catalog = content::LoadBodyPlans(database);
  if (!catalog) FAIL(catalog.error());
  return std::move(*catalog);
}

constexpr std::string_view kSpeciesHeader{
    "id,name,class,body_plan,archetype,legacy_kind\n",
};
constexpr std::string_view kSpeciesRows = R"(
species.training,text.species.training,beast,bodyplan.training,archetype.training,0
species.split,text.species.training,phantom,bodyplan.training,archetype.altered,0
species.new,text.species.training,dragon,bodyplan.training,archetype.training,
)";

content::NativeTextCatalog SpeciesNames() {
  auto name =
      content::ParseNativeText("Training creature", "text.species.training");
  if (!name) FAIL(name.error());
  content::NativeTextCatalog names;
  names.strings.emplace("text.species.training", std::move(*name));
  return names;
}

std::expected<std::size_t, std::string> SpeciesBody(std::string_view id) {
  if (id == "archetype.training" || id == "archetype.altered") return 258;
  return std::unexpected("missing validated archetype");
}

content::SpeciesCatalog Species() {
  auto catalog = content::SpeciesCatalog::Parse(
      std::string(kSpeciesHeader) + std::string(kSpeciesRows), BodyPlans(),
      SpeciesBody, SpeciesNames());
  if (!catalog) FAIL(catalog.error());
  return std::move(*catalog);
}

const content::SpeciesDefinition& SpeciesDefinition(
    const content::SpeciesCatalog& catalog, std::string_view id) {
  const auto reference = catalog.Find(id);
  if (!reference) FAIL("Missing species");
  const auto* definition = catalog.Get(*reference);
  if (definition == nullptr) FAIL("Invalid species reference");
  return *definition;
}

void WriteSpecies(const WorkshopRecipeRoot& root) {
  WriteBodyPlans(root);
  const auto source = content::SpeciesCatalogSource();
  auto path = root.Root() / source.file;
  Write(path, std::string(kSpeciesHeader) + std::string(kSpeciesRows));
  path.replace_extension(".schema.json");
  Write(path, content::FormatTableSchema(source.spec));
}

content::CatalogDatabase LoadSpeciesDatabase(const WorkshopRecipeRoot& root) {
  const auto plans = content::BodyPlanCatalogSources();
  std::vector<content::CatalogTableSource> sources(plans.begin(), plans.end());
  sources.push_back(content::SpeciesCatalogSource());
  const std::array identities{content::CatalogIdentitySource{
      .table = "archetypes",
      .ids = {"archetype.training", "archetype.altered"}}};
  auto database =
      content::CatalogDatabase::Load(root.Root(), sources, true, identities);
  if (!database) FAIL(database.error());
  return std::move(*database);
}

content::SpeciesCatalog SpeciesFromDatabase(
    const content::CatalogDatabase& database) {
  auto catalog = content::SpeciesCatalog::Load(
      database, BodyPlansFromDatabase(database), SpeciesBody, SpeciesNames());
  if (!catalog) FAIL(catalog.error());
  return std::move(*catalog);
}

constexpr std::array kClearReferenceColumns{
    kOverrideColumns[0],
    content::ColumnSpec{.name = "extends",
                        .type = content::ColumnType::kReference,
                        .references = "reference-overrides",
                        .description = "Optional parent",
                        .optional = true,
                        .allow_none = true},
    content::ColumnSpec{.name = "gear",
                        .type = content::ColumnType::kReference,
                        .references = "loot",
                        .description = "Clearable inherited reference",
                        .optional = true,
                        .allow_none = true},
    content::ColumnSpec{.name = "extra",
                        .type = content::ColumnType::kReference,
                        .references = "loot",
                        .description = "Ordinary optional reference",
                        .optional = true},
    content::ColumnSpec{.name = "second",
                        .type = content::ColumnType::kReference,
                        .references = "loot",
                        .description = "Another clearable reference",
                        .optional = true,
                        .allow_none = true},
};
constexpr content::TableSpec kClearReferenceSpec{
    .name = "reference-overrides",
    .description = "Synthetic loadout reference inheritance",
    .columns = kClearReferenceColumns,
    .key = kOverrideKey,
};
constexpr std::string_view kClearRows = R"(id,extends,gear,extra,second
loadout.base,,loot.training,none,loot.empty
loadout.inherit,loadout.base,,,
loadout.clear,loadout.base,none,,none
loadout.reinherit,loadout.clear,,,
loadout.replace,loadout.clear,loot.empty,,loot.training
loadout.standalone,none,,,
)";

auto ClearReferenceSources() {
  return std::array{content::CatalogTableSource{
                        content::EnemyLootTableSpec(),
                        VS::Platform::Utf8Path(content::kEnemyLootPath)},
                    content::CatalogTableSource{kClearReferenceSpec,
                                                "reference-overrides.csv"}};
}

void WriteClearReferences(const WorkshopRecipeRoot& root) {
  const auto sources = ClearReferenceSources();
  const std::array texts{std::string(kLootTables) + "none\n",
                         std::string(kClearRows)};
  for (std::size_t index = 0; index < sources.size(); ++index) {
    auto path = root.Root() / sources[index].file;
    Write(path, texts[index]);
    path.replace_extension(".schema.json");
    Write(path, content::FormatTableSchema(sources[index].spec));
  }
}

content::CatalogDatabase LoadClearReferences(const WorkshopRecipeRoot& root) {
  auto database =
      content::CatalogDatabase::Load(root.Root(), ClearReferenceSources());
  if (!database) FAIL(database.error());
  return std::move(*database);
}

std::vector<content::TableRow> ClearReferenceRows(
    const content::CatalogDatabase& database, bool expand) {
  auto rows = database.Read(kClearReferenceSpec);
  if (!rows) FAIL(rows.error());
  if (!expand) return std::move(*rows);
  auto expanded = content::ExpandTableInheritance(kClearReferenceSpec, *rows);
  if (!expanded) FAIL(expanded.error());
  return std::move(*expanded);
}

constexpr std::array kAssetReferenceColumns{
    kOverrideColumns[0],
    content::ColumnSpec{.name = "archetype",
                        .type = content::ColumnType::kReference,
                        .references = "archetypes",
                        .description = "An externally authored archetype."},
};
constexpr content::TableSpec kAssetReferenceSpec{
    .name = "enemy-assets",
    .description = "Synthetic native enemy asset references.",
    .columns = kAssetReferenceColumns,
    .key = kOverrideKey,
};

auto AssetReferenceSources() {
  return std::array{content::CatalogTableSource{kAssetReferenceSpec,
                                                "catalogs/enemy-assets.csv"}};
}

std::vector<content::CatalogIdentitySource> AssetIdentities() {
  return {{"archetypes", {"archetype.wolf", "archetype.dragon"}}};
}

void WriteAssetReferences(const WorkshopRecipeRoot& root) {
  Write(root.Root() / "catalogs/enemy-assets.csv",
        "id,archetype\nenemy.wolf,archetype.wolf\n");
  Write(root.Root() / "catalogs/enemy-assets.schema.json",
        content::FormatTableSchema(kAssetReferenceSpec));
}

content::CatalogDatabase LoadAssetReferences(
    const WorkshopRecipeRoot& root,
    std::span<const content::CatalogIdentitySource> identities) {
  auto database = content::CatalogDatabase::Load(
      root.Root(), AssetReferenceSources(), true, identities);
  if (!database) FAIL(database.error());
  return std::move(*database);
}

std::string ReferencedArchetype(const content::CatalogDatabase& database) {
  auto rows = database.Read(kAssetReferenceSpec);
  if (!rows) FAIL(rows.error());
  return rows->at(0).cells.at(1);
}

constexpr std::string_view kLoadoutRows{
    R"(id,extends,weapon,shield,accessory,unarmed_name
loadout.child,loadout.base,,none,,
loadout.base,,weapon.training,shield.training,armor.charm,
loadout.grandchild,loadout.child,none,,,
loadout.rearmed,loadout.grandchild,weapon.training,shield.training,none,
loadout.bare,none,none,none,none,
)",
};
constexpr std::string_view kArmorRows = R"(id,loadout,part,armor
binding.base.head,loadout.base,head,armor.helm
binding.base.body,loadout.base,body,armor.coat
binding.child.head,loadout.child,head,armor.crown
binding.child.body,loadout.child,body,none
binding.child.legs,loadout.child,legs,armor.greaves
binding.grandchild.head,loadout.grandchild,head,
binding.grandchild.legs,loadout.grandchild,legs,none
binding.rearmed.legs,loadout.rearmed,legs,armor.greaves
)";

std::expected<void, std::string> LoadoutEquipment(
    content::LoadoutEquipmentKind kind, std::string_view id) {
  using enum content::LoadoutEquipmentKind;
  switch (kind) {
    case kWeapon:
      if (id == "weapon.training") return {};
      break;
    case kShield:
      if (id == "shield.training") return {};
      break;
    case kAccessory:
      if (id == "armor.charm") return {};
      break;
    case kArmor:
      if (id == "armor.helm" || id == "armor.coat" || id == "armor.crown" ||
          id == "armor.greaves") {
        return {};
      }
      break;
  }
  return std::unexpected("missing template or wrong equipment kind");
}

content::LoadoutCatalog Loadouts() {
  auto catalog = content::LoadoutCatalog::Parse(kLoadoutRows, kArmorRows,
                                                LoadoutEquipment, {});
  if (!catalog) FAIL(catalog.error());
  return std::move(*catalog);
}

content::NativeTextCatalog UnarmedNames() {
  content::NativeTextCatalog names;
  names.strings.emplace("text.unarmed",
                        VS::test_support::Required(content::ParseNativeText(
                            "Unarmed{spacing:6}", "text.unarmed")));
  return names;
}

const content::LoadoutDefinition& Loadout(
    const content::LoadoutCatalog& catalog, std::string_view id) {
  const auto reference = catalog.Find(id);
  if (!reference) FAIL("Missing loadout");
  const auto* definition = catalog.Get(*reference);
  if (definition == nullptr) FAIL("Invalid loadout reference");
  return *definition;
}

void WriteLoadouts(const WorkshopRecipeRoot& root) {
  const auto sources = content::LoadoutCatalogSources();
  const std::array texts{kLoadoutRows, kArmorRows};
  for (std::size_t index = 0; index < sources.size(); ++index) {
    auto path = root.Root() / sources[index].file;
    Write(path, std::string(texts[index]));
    path.replace_extension(".schema.json");
    Write(path, content::FormatTableSchema(sources[index].spec));
  }
}

content::CatalogDatabase LoadLoadoutDatabase(const WorkshopRecipeRoot& root) {
  const std::array identities{
      content::CatalogIdentitySource{.table = "weapon-loadouts",
                                     .ids = {"weapon.training"}},
      content::CatalogIdentitySource{.table = "shield-loadouts",
                                     .ids = {"shield.training"}},
      content::CatalogIdentitySource{
          .table = "armor-loadouts",
          .ids = {"armor.charm", "armor.helm", "armor.coat", "armor.crown",
                  "armor.greaves"}}};
  auto database = content::CatalogDatabase::Load(
      root.Root(), content::LoadoutCatalogSources(), true, identities);
  if (!database) FAIL(database.error());
  return std::move(*database);
}

content::LoadoutCatalog LoadoutsFromDatabase(
    const content::CatalogDatabase& database) {
  auto catalog = content::LoadoutCatalog::Load(database, LoadoutEquipment, {});
  if (!catalog) FAIL(catalog.error());
  return std::move(*catalog);
}

using ArmorCells = std::vector<std::string>;

void SetTemplateCell(const content::TableSpec& spec, ArmorCells& cells,
                     std::string_view name, std::string_view value) {
  const auto columns = spec.columns;
  const auto found =
      std::ranges::find(columns, name, &content::ColumnSpec::name);
  if (found == columns.end()) FAIL("Unknown template fixture column");
  cells.at(static_cast<std::size_t>(found - columns.begin())) = value;
}

void SetArmorCell(ArmorCells& cells, std::string_view name,
                  std::string_view value) {
  SetTemplateCell(content::ArmorTemplateTableSpec(), cells, name, value);
}

ArmorCells ArmorTemplateCells(std::string_view id = "armor.training") {
  ArmorCells cells(content::ArmorTemplateTableSpec().columns.size(), "0");
  SetArmorCell(cells, "id", id);
  SetArmorCell(cells, "extends", "");
  SetArmorCell(cells, "item", "armor.helm");
  SetArmorCell(cells, "material", "material.iron");
  SetArmorCell(cells, "model", "none");
  SetArmorCell(cells, "current_dp", "70000");
  SetArmorCell(cells, "max_dp", "90000");
  SetArmorCell(cells, "current_pp", "7");
  SetArmorCell(cells, "max_pp", "12");
  SetArmorCell(cells, "strength", "400");
  SetArmorCell(cells, "intelligence", "-350");
  SetArmorCell(cells, "agility", "125");
  SetArmorCell(cells, "type_edged", "-1000");
  SetArmorCell(cells, "class_dragon", "800");
  SetArmorCell(cells, "affinity_dark", "-900");
  return cells;
}

ArmorCells ShieldTemplateCells() {
  auto row = ArmorTemplateCells();
  SetArmorCell(row, "item", "shield.round");
  SetArmorCell(row, "model", "model.training-shield");
  return row;
}

content::ItemCatalog ArmorItems() {
  auto items = content::ItemCatalog::Create({
      {"armor.helm", 143, content::ItemKind::kHelm},
      {"shield.round", 127, content::ItemKind::kShield},
      {"accessory.charm", 207, content::ItemKind::kAccessory},
      {"blade.training", 1, content::ItemKind::kBlade},
  });
  if (!items) FAIL(items.error());
  return std::move(*items);
}

content::MaterialCatalog ArmorMaterials() {
  return content::OriginalMaterialDefinitions();
}

std::expected<void, std::string> ArmorAppearance(
    std::string_view model, std::string_view /*material*/) {
  if (model == "model.training-shield") return {};
  return std::unexpected("missing shield model");
}

std::string ArmorTemplateText(std::span<const ArmorCells> rows) {
  return content::FormatTable(content::ArmorTemplateTableSpec(), rows);
}

content::ArmorTemplateCatalog ArmorTemplates(std::span<const ArmorCells> rows) {
  auto catalog = content::ArmorTemplateCatalog::Parse(
      ArmorTemplateText(rows), ArmorItems(), ArmorMaterials(), ArmorAppearance);
  if (!catalog) FAIL(catalog.error());
  return std::move(*catalog);
}

const content::ArmorTemplateDefinition& ArmorTemplate(
    const content::ArmorTemplateCatalog& catalog, std::string_view id) {
  const auto ref = catalog.Find(id);
  if (!ref) FAIL("Missing armor template");
  const auto* definition = catalog.Get(*ref);
  if (definition == nullptr) FAIL("Invalid armor template reference");
  return *definition;
}

void WriteArmorTemplates(const WorkshopRecipeRoot& root,
                         std::span<const ArmorCells> rows) {
  auto path =
      root.Root() / VS::Platform::Utf8Path(content::kArmorTemplatesPath);
  Write(path, ArmorTemplateText(rows));
  path.replace_extension(".schema.json");
  Write(path, content::FormatTableSchema(content::ArmorTemplateTableSpec()));
}

content::CatalogDatabase ArmorDatabase(const WorkshopRecipeRoot& root) {
  std::vector<std::string> materials;
  for (const auto id : content::kMaterialIds) materials.emplace_back(id);
  const std::array identities{
      content::CatalogIdentitySource{
          .table = "items",
          .ids = {"armor.helm", "shield.round", "accessory.charm",
                  "blade.training"}},
      content::CatalogIdentitySource{.table = "materials",
                                     .ids = std::move(materials)},
      content::CatalogIdentitySource{.table = "weapon-models",
                                     .ids = {"model.training-shield"}}};
  const std::array sources{content::ArmorTemplateCatalogSource()};
  auto database =
      content::CatalogDatabase::Load(root.Root(), sources, true, identities);
  if (!database) FAIL(database.error());
  return std::move(*database);
}

content::ArmorTemplateCatalog ArmorTemplatesFromDatabase(
    const content::CatalogDatabase& database) {
  auto catalog = content::ArmorTemplateCatalog::Load(
      database, ArmorItems(), ArmorMaterials(), ArmorAppearance);
  if (!catalog) FAIL(catalog.error());
  return std::move(*catalog);
}

content::ItemCatalog ComponentItems() {
  auto items = content::ItemCatalog::Create({
      {"blade.training", 1, content::ItemKind::kBlade},
      {"grip.training", 96, content::ItemKind::kGrip},
      {"gem.training", 261, content::ItemKind::kGem},
  });
  if (!items) FAIL(items.error());
  return std::move(*items);
}

std::expected<void, std::string> ComponentAppearance(
    std::string_view model, std::string_view /*material*/) {
  if (model == "model.training-blade") return {};
  return std::unexpected("missing blade model");
}

struct ComponentFixture {
  std::array<std::vector<ArmorCells>, 3> tables;

  ComponentFixture() {
    const auto sources = content::WeaponComponentCatalogSources();
    constexpr std::array<std::string_view, 3> kIds{
        "blade.training", "grip.training", "gem.training"};
    for (std::size_t table = 0; table < tables.size(); ++table) {
      const auto& spec = sources[table].spec;
      ArmorCells cells(spec.columns.size(), "0");
      for (std::size_t column = 0; column < cells.size(); ++column) {
        if (spec.columns[column].type == content::ColumnType::kEnum) {
          cells[column] = spec.columns[column].enumeration.front().name;
        }
      }
      SetTemplateCell(spec, cells, "id", kIds[table]);
      SetTemplateCell(spec, cells, "extends", "");
      SetTemplateCell(spec, cells, "item", kIds[table]);
      SetTemplateCell(spec, cells, "strength", "450");
      SetTemplateCell(spec, cells, "intelligence", "-320");
      SetTemplateCell(spec, cells, "agility", "130");
      tables[table].push_back(std::move(cells));
    }
    Set(0, "material", "material.iron");
    Set(0, "model", "model.training-blade");
    Set(0, "category", "sword");
    Set(0, "damage_type", "edged");
    Set(0, "cost_type", "risk");
    Set(0, "cost", "500");
    Set(0, "current_dp", "70000");
    Set(0, "max_dp", "90000");
    Set(0, "current_pp", "5");
    Set(0, "max_pp", "15");
    Set(0, "recovery_delay", "600");
    Set(0, "range_x", "400");
    Set(0, "range_y", "300");
    Set(0, "range_z", "200");
    Set(0, "attack_shape", "ellipsoid");
    Set(0, "attack_pitch", "31");
    Set(0, "class_evil", "-800");
    Set(0, "affinity_dark", "900");
    Set(1, "category", "short-grip");
    Set(1, "gem_capacity", "5");
    Set(1, "type_edged", "-700");
    Set(2, "effect", "evade-numbness");
    Set(2, "class_dragon", "800");
    Set(2, "affinity_light", "-900");
  }

  void Set(std::size_t table, std::string_view column, std::string_view value) {
    SetTemplateCell(content::WeaponComponentCatalogSources().at(table).spec,
                    tables.at(table).at(0), column, value);
  }

  std::string Text(std::size_t table) const {
    return content::FormatTable(
        content::WeaponComponentCatalogSources().at(table).spec,
        tables.at(table));
  }

  std::expected<content::WeaponComponentCatalog, std::string> Parse(
      const content::EquipmentAppearanceResolver& resolver =
          ComponentAppearance) const {
    return content::WeaponComponentCatalog::Parse(Text(0), Text(1), Text(2),
                                                  ComponentItems(),
                                                  ArmorMaterials(), resolver);
  }
};

content::WeaponComponentCatalog Components(const ComponentFixture& fixture) {
  auto catalog = fixture.Parse();
  if (!catalog) FAIL(catalog.error());
  return std::move(*catalog);
}

content::WeaponComponentRef ComponentRef(
    const content::WeaponComponentCatalog& catalog,
    content::WeaponComponentKind kind, std::string_view id) {
  const auto ref = catalog.Find(kind, id);
  if (!ref) FAIL("Missing component reference");
  return *ref;
}

const content::BladeTemplateDefinition& ComponentBlade(
    const content::WeaponComponentCatalog& catalog,
    std::string_view id = "blade.training") {
  const auto* blade = catalog.Blade(
      ComponentRef(catalog, content::WeaponComponentKind::kBlade, id));
  if (blade == nullptr) FAIL("Invalid blade reference");
  return *blade;
}

void WriteComponents(const WorkshopRecipeRoot& root,
                     const ComponentFixture& fixture) {
  const auto sources = content::WeaponComponentCatalogSources();
  for (std::size_t table = 0; table < sources.size(); ++table) {
    auto path = root.Root() / sources[table].file;
    Write(path, fixture.Text(table));
    path.replace_extension(".schema.json");
    Write(path, content::FormatTableSchema(sources[table].spec));
  }
}

content::CatalogDatabase ComponentDatabase(const WorkshopRecipeRoot& root) {
  std::vector<std::string> materials;
  for (const auto id : content::kMaterialIds) materials.emplace_back(id);
  const std::array identities{
      content::CatalogIdentitySource{
          .table = "items",
          .ids = {"blade.training", "grip.training", "gem.training"}},
      content::CatalogIdentitySource{.table = "materials",
                                     .ids = std::move(materials)},
      content::CatalogIdentitySource{.table = "weapon-models",
                                     .ids = {"model.training-blade"}}};
  auto database = content::CatalogDatabase::Load(
      root.Root(), content::WeaponComponentCatalogSources(), true, identities);
  if (!database) FAIL(database.error());
  return std::move(*database);
}

content::WeaponComponentCatalog ComponentsFromDatabase(
    const content::CatalogDatabase& database) {
  auto catalog = content::WeaponComponentCatalog::Load(
      database, ComponentItems(), ArmorMaterials(), ComponentAppearance);
  if (!catalog) FAIL(catalog.error());
  return std::move(*catalog);
}

using AssemblyTexts =
    // NOLINTNEXTLINE(whitespace/indent_namespace): wrapped array alias.
    std::array<std::string, content::kEquipmentTemplateTableCount>;

AssemblyTexts AssemblyFixture() {
  return {
      "id,extends,blade,grip,name,gems\n"
      "weapon.training,,blade.training,grip.training,text.weapon.training,gems."
      "training\n",
      "id,extends,base,gems\nshield.training,,shield.base,gems.training\n",
      "id\ngems.training\ngems.replacement\ngems.empty\n",
      "id,set,socket,gem\n"
      "socket.last,gems.training,2,gem.training\n"
      "socket.first,gems.training,0,gem.training\n"
      "socket.empty,gems.training,1,none\n"
      "socket.replacement,gems.replacement,0,gem.training\n",
  };
}

std::array<ArmorCells, 3> AssemblyArmorRows() {
  auto shield = ShieldTemplateCells();
  SetArmorCell(shield, "id", "shield.base");
  SetArmorCell(shield, "gem_capacity", "5");
  auto accessory = ArmorTemplateCells("accessory.training");
  SetArmorCell(accessory, "item", "accessory.charm");
  return {ArmorTemplateCells(), std::move(shield), std::move(accessory)};
}

content::NativeTextCatalog AssemblyNames() {
  content::NativeTextCatalog names;
  auto name =
      content::ParseNativeText("Training weapon", "text.weapon.training");
  if (!name) FAIL(name.error());
  names.strings.emplace("text.weapon.training", std::move(*name));
  return names;
}

std::expected<content::EquipmentTemplateCatalog, std::string> ParseAssemblies(
    const AssemblyTexts& texts, const ComponentFixture& components = {}) {
  return content::EquipmentTemplateCatalog::Parse(
      {texts[0], texts[1], texts[2], texts[3]}, Components(components),
      ArmorTemplates(AssemblyArmorRows()), AssemblyNames());
}

content::EquipmentTemplateCatalog Assemblies(
    const AssemblyTexts& texts = AssemblyFixture()) {
  auto catalog = ParseAssemblies(texts);
  if (!catalog) FAIL(catalog.error());
  return std::move(*catalog);
}

content::EquipmentTemplateRef AssemblyRef(
    const content::EquipmentTemplateCatalog& catalog,
    content::LoadoutEquipmentKind kind, std::string_view id) {
  const auto ref = catalog.Find(kind, id);
  if (!ref) FAIL("Missing equipment assembly reference");
  return *ref;
}

const content::WeaponTemplateDefinition& AssembledWeapon(
    const content::EquipmentTemplateCatalog& catalog,
    std::string_view id = "weapon.training") {
  const auto* weapon = catalog.Weapon(
      AssemblyRef(catalog, content::LoadoutEquipmentKind::kWeapon, id));
  if (weapon == nullptr) FAIL("Invalid weapon assembly reference");
  return *weapon;
}

void WriteAssemblies(const WorkshopRecipeRoot& root,
                     const AssemblyTexts& texts) {
  WriteComponents(root, ComponentFixture{});
  WriteArmorTemplates(root, AssemblyArmorRows());
  const auto sources = content::EquipmentTemplateCatalogSources();
  for (std::size_t table = 0; table < sources.size(); ++table) {
    auto path = root.Root() / sources[table].file;
    Write(path, texts[table]);
    path.replace_extension(".schema.json");
    Write(path, content::FormatTableSchema(sources[table].spec));
  }
}

content::CatalogDatabase AssemblyDatabase(const WorkshopRecipeRoot& root) {
  const auto assembly_sources = content::EquipmentTemplateCatalogSources();
  std::vector<content::CatalogTableSource> sources(assembly_sources.begin(),
                                                   assembly_sources.end());
  const auto component_sources = content::WeaponComponentCatalogSources();
  sources.insert(sources.end(), component_sources.begin(),
                 component_sources.end());
  sources.push_back(content::ArmorTemplateCatalogSource());
  std::vector<std::string> materials;
  for (const auto id : content::kMaterialIds) materials.emplace_back(id);
  const std::array identities{
      content::CatalogIdentitySource{
          .table = "items",
          .ids = {"blade.training", "grip.training", "gem.training",
                  "armor.helm", "shield.round", "accessory.charm"}},
      content::CatalogIdentitySource{.table = "materials",
                                     .ids = std::move(materials)},
      content::CatalogIdentitySource{
          .table = "weapon-models",
          .ids = {"model.training-blade", "model.training-shield"}},
      content::CatalogIdentitySource{.table = "native-text",
                                     .ids = {"text.weapon.training"}}};
  auto database =
      content::CatalogDatabase::Load(root.Root(), sources, true, identities);
  if (!database) FAIL(database.error());
  return std::move(*database);
}

content::EquipmentTemplateCatalog AssembliesFromDatabase(
    const content::CatalogDatabase& database) {
  auto catalog = content::EquipmentTemplateCatalog::Load(
      database, ComponentsFromDatabase(database),
      ArmorTemplatesFromDatabase(database), AssemblyNames());
  if (!catalog) FAIL(catalog.error());
  return std::move(*catalog);
}

content::LoadoutCatalog AssemblyLoadouts(
    const content::EquipmentTemplateCatalog& equipment,
    std::string_view weapon = "weapon.training") {
  auto loadouts = content::LoadoutCatalog::Parse(
      "id,extends,weapon,shield,accessory,unarmed_name\nloadout.training,," +
          std::string(weapon) + ",shield.training,accessory.training,\n",
      "id,loadout,part,armor\nbinding.head,loadout.training,head,armor."
      "training\n",
      [&](content::LoadoutEquipmentKind kind, std::string_view id) {
        return equipment.Validate(kind, id);
      },
      {});
  if (!loadouts) FAIL(loadouts.error());
  return std::move(*loadouts);
}

content::EnemyCatalogDependencies EnemyDependencies() {
  auto equipment = Assemblies();
  auto loadouts = AssemblyLoadouts(equipment);
  content::ActionCatalog actions;
  actions.actions[1].id = "action.training";
  return {.species = Species(),
          .equipment = std::move(equipment),
          .loadouts = std::move(loadouts),
          .loot = LootCatalog(),
          .actions = std::move(actions)};
}

void SetEnemyCell(ArmorCells& cells, std::string_view name,
                  std::string_view value) {
  SetTemplateCell(content::EnemyTableSpec(), cells, name, value);
}

std::vector<ArmorCells> EnemyRows() {
  ArmorCells base(content::EnemyTableSpec().columns.size(), "0");
  SetEnemyCell(base, "id", "enemy.training");
  SetEnemyCell(base, "extends", "");
  SetEnemyCell(base, "species", "species.training");
  SetEnemyCell(base, "name", "");
  SetEnemyCell(base, "archetype", "");
  SetEnemyCell(base, "loadout", "loadout.training");
  SetEnemyCell(base, "loot", "loot.training");
  SetEnemyCell(base, "hp", "70000");
  SetEnemyCell(base, "mp", "17");
  SetEnemyCell(base, "strength", "400");
  SetEnemyCell(base, "reach", "33");
  SetEnemyCell(base, "movement_class", "walk|flight-walk");
  SetEnemyCell(base, "walk_speed", "300");
  SetEnemyCell(base, "gait_class", "run");
  SetEnemyCell(base, "status_immunities", "poison|spell-immunity");
  SetEnemyCell(base, "mobility", "mobility.training");
  SetEnemyCell(base, "default_target_part", "core");
  SetEnemyCell(base, "facing_turn_scale", "300");
  SetEnemyCell(base, "wander_move_period", "70000");
  SetEnemyCell(base, "wander_rest_period", "30");
  SetEnemyCell(base, "wander_restart_exponent", "8");
  SetEnemyCell(base, "step_height", "70000");
  SetEnemyCell(base, "tile_step_limit", "7");
  SetEnemyCell(base, "view_angle", "190");
  SetEnemyCell(base, "perception_range_squared", "3211264");
  SetEnemyCell(base, "relation_category", "passive");
  SetEnemyCell(base, "flee_rule", "below-quarter-hp");
  SetEnemyCell(base, "avoided_trap_marks", "flag_100|disabled");
  SetEnemyCell(base, "walks_to_waypoints", "enabled");
  SetEnemyCell(base, "hostile_on_harm", "enabled");
  SetEnemyCell(base, "orbiting_boss", "enabled");
  ArmorCells child(base.size());
  SetEnemyCell(child, "id", "enemy.child");
  SetEnemyCell(child, "extends", "enemy.training");
  SetEnemyCell(child, "hp", "0");
  SetEnemyCell(child, "mp", "0");
  SetEnemyCell(child, "name", "none");
  SetEnemyCell(child, "movement_class", "none");
  SetEnemyCell(child, "status_immunities", "none");
  return {std::move(child), std::move(base)};
}

using EnemyTexts = std::array<std::string, content::kEnemyCatalogTableCount>;

std::vector<ArmorCells> EnemyPartRows() {
  std::vector<ArmorCells> rows;
  const auto& spec = content::EnemyPartTableSpec();
  for (const std::string_view part : {"head", "sense", "core"}) {
    ArmorCells row(spec.columns.size(), "0");
    SetTemplateCell(spec, row, "id", "stats.training." + std::string(part));
    SetTemplateCell(spec, row, "enemy", "enemy.training");
    SetTemplateCell(spec, row, "part", part);
    SetTemplateCell(spec, row, "hp", part == "sense" ? "0" : "70000");
    SetTemplateCell(spec, row, "agility_defense_bonus", "-400");
    SetTemplateCell(spec, row, "chain_evasion", "128");
    SetTemplateCell(spec, row, "type_edged", "-250");
    SetTemplateCell(spec, row, "affinity_water", "900");
    SetTemplateCell(spec, row, "actions",
                    part == "head" ? "actions.training" : "none");
    rows.push_back(std::move(row));
  }
  return rows;
}

EnemyTexts EnemyFixture(std::span<const ArmorCells> rows) {
  return {
      content::FormatTable(content::EnemyTableSpec(), rows),
      content::FormatTable(content::EnemyPartTableSpec(), EnemyPartRows()),
      "id,enemy,source_part,target_part,percent\n"
      "share.head.head,enemy.training,head,head,100\n"
      "share.head.core,enemy.training,head,core,200\n",
      "id\nmobility.training\nmobility.empty\n",
      "id,set,order,part,status_check\n"
      "mobility.training.head,mobility.training,1,head,enabled\n"
      "mobility.training.core,mobility.training,0,core,disabled\n",
      "id\nactions.training\nactions.empty\n",
      "id,set,order,action,animation,refuse_animation\n"
      "action.last,actions.training,2,action.training,none,disabled\n"
      "action.first,actions.training,0,action.training,none,disabled\n"
      "action.empty,actions.training,1,none,none,disabled\n",
      content::FormatTable(content::EnemyImportTableSpec(), {}),
      "id,legacy_model_id,secondary_body,model_less\n"
      "enemy.training,27,,disabled\n",
  };
}

content::EnemyCatalogTexts EnemyViews(const EnemyTexts& texts) {
  content::EnemyCatalogTexts views;
  std::ranges::copy(texts, views.begin());
  return views;
}

content::EnemyCatalog Enemies(
    const EnemyTexts& texts,
    const content::EnemySecondaryBodyResolver& secondary = {}) {
  auto catalog =
      content::EnemyCatalog::Parse(EnemyViews(texts), EnemyDependencies(),
                                   SpeciesNames(), SpeciesBody, {}, secondary);
  if (!catalog) FAIL(catalog.error());
  return std::move(*catalog);
}

content::EnemyCatalog Enemies(std::span<const ArmorCells> rows) {
  return Enemies(EnemyFixture(rows));
}

const content::EnemyDefinition& Enemy(const content::EnemyCatalog& catalog,
                                      std::string_view id) {
  const auto ref = catalog.Find(id);
  const auto* definition = ref ? catalog.Get(*ref) : nullptr;
  if (definition == nullptr) FAIL("Missing enemy definition");
  return *definition;
}

const content::EnemyPartDefinition& EnemyPart(
    const content::EnemyCatalog& catalog, std::string_view enemy,
    std::string_view part) {
  const auto& definition = Enemy(catalog, enemy);
  const auto found = std::ranges::find(definition.parts, part,
                                       &content::EnemyPartDefinition::part);
  if (found == definition.parts.end()) FAIL("Missing enemy body part");
  return *found;
}

void WriteEnemies(const WorkshopRecipeRoot& root) {
  const auto sources = content::EnemyCatalogSources();
  const auto texts = EnemyFixture(EnemyRows());
  for (std::size_t index = 0; index < sources.size(); ++index) {
    auto path = root.Root() / sources[index].file;
    Write(path, texts[index]);
    path.replace_extension(".schema.json");
    Write(path, content::FormatTableSchema(sources[index].spec));
  }
}

content::CatalogDatabase EnemyDatabase(const WorkshopRecipeRoot& root) {
  const auto sources = content::EnemyCatalogSources();
  const std::array identities{
      content::CatalogIdentitySource{"species", {"species.training"}},
      content::CatalogIdentitySource{"loadouts", {"loadout.training"}},
      content::CatalogIdentitySource{"loot", {"loot.training", "loot.empty"}},
      content::CatalogIdentitySource{
          "archetypes", {"archetype.training", "archetype.altered"}},
      content::CatalogIdentitySource{"native-text", {"text.species.training"}},
      content::CatalogIdentitySource{"actions", {"action.training"}},
      content::CatalogIdentitySource{"animations", {"animation.training"}},
      content::CatalogIdentitySource{"character-models", {"model.secondary"}},
  };
  auto database =
      content::CatalogDatabase::Load(root.Root(), sources, true, identities);
  if (!database) FAIL(database.error());
  return std::move(*database);
}

content::EnemyCatalog EnemiesFromDatabase(
    const content::CatalogDatabase& database,
    const content::EnemySecondaryBodyResolver& secondary = {}) {
  auto catalog =
      content::EnemyCatalog::Load(database, EnemyDependencies(), SpeciesNames(),
                                  SpeciesBody, {}, secondary);
  if (!catalog) FAIL(catalog.error());
  return std::move(*catalog);
}

ArmorCells EnemyImportRow() {
  return {"import.training",
          "enemy.training",
          "MAP/ZONE049.ZND",
          std::string(64, 'a'),
          "49",
          "6",
          "4096",
          "65535",
          "196",
          "4294967295"};
}

std::array<ArmorCells, 2> EnemyMultipleImportRows() {
  std::array rows{EnemyImportRow(), EnemyImportRow()};
  rows[1][0] = "import.training.second";
  SetTemplateCell(content::EnemyImportTableSpec(), rows[1], "source",
                  "MAP/ZONE050.ZND");
  SetTemplateCell(content::EnemyImportTableSpec(), rows[1], "zone_index", "50");
  return rows;
}

std::string EnemyImportText(const ArmorCells& row) {
  const std::array rows{row};
  return content::FormatTable(content::EnemyImportTableSpec(), rows);
}

const content::EnemyImportProvenance& EnemyImport(
    const content::EnemyCatalog& catalog, std::string_view id,
    std::size_t index = 0) {
  const auto& sources = Enemy(catalog, id).imports;
  if (index >= sources.size()) FAIL("Missing enemy import provenance");
  return sources.at(index);
}
}  // namespace

namespace {
void CheckPreviewPreservation(const WorkshopRecipeRoot& root,
                              const std::string& cache) {
  CHECK(Read(root.Root() / "enemy-variants.csv") == kInheritedRows);
  CHECK(Read(root.Root() / ".cache" / "catalog.sqlite") == cache);
}
}  // namespace

TEST_CASE(
    "A scoped catalog applies its patches but cannot displace the game cache",
    "[catalog-cache][transfer-catalogs]") {
  const WorkshopRecipeRoot root;
  WriteInherited(root);
  Publish(LoadInherited(root));
  const auto cache_path = root.Root() / ".cache" / "catalog.sqlite";
  const auto cache = Read(cache_path);
  Layers(root);
  Write(root.Root() / "patch" / "enemy-variants.csv", "id,hp\nenemy.base,31\n");
  Write(root.Root() / "mod" / "catalogs" / "other.csv", "id,hp\nother,7\n");
  const std::array sources{
      content::CatalogTableSource{kInheritedSpec, "enemy-variants.csv"}};
  const auto subset = VS::test_support::Required(
      content::CatalogDatabase::LoadSubset(root.Root(), sources, {}));
  CHECK(ExpandedRows(subset)[0].values[1] == 31);
  CHECK_FALSE(subset.PublishCache());
  CHECK(Read(cache_path) == cache);
  CHECK_FALSE(content::CatalogDatabase::Load(root.Root(), sources));
}

TEST_CASE("Pending catalogs combine new base rows with current layers",
          "[catalog-preview][catalog-layers]") {
  const WorkshopRecipeRoot root;
  WriteInherited(root);
  WriteOverrides(root);
  Layers(root);
  Write(root.Root() / "patch" / "enemy-variants.csv", "id,hp\nenemy.base,31\n");
  Write(root.Root() / "mod" / "enemy-variants.csv", "id,hp\nenemy.base,32\n");
  const std::array sources{
      content::CatalogTableSource{kInheritedSpec, "enemy-variants.csv"},
      content::CatalogTableSource{kOverrideSpec, "enemy-overrides.csv"}};
  const auto original = VS::test_support::Required(
      content::CatalogDatabase::Load(root.Root(), sources));
  Publish(original);
  const auto cache = Read(root.Root() / ".cache" / "catalog.sqlite");
  const std::array pending{
      content::PendingCatalogTable{"enemy-variants.csv",
                                   "id,hp,mode,flags,extends\n"
                                   "enemy.child,,,,enemy.base\n"
                                   "enemy.zero,0,none,none,enemy.child\n"
                                   "enemy.base,25,none,none,\n"}};
  const auto preview = VS::test_support::Required(
      content::CatalogDatabase::Preview(root.Root(), sources, pending));
  CHECK_FALSE(preview.CacheHit());
  CHECK(ExpandedRows(preview)[0].values[1] == 32);
  CHECK(ExpandedRows(preview)[0].cells[2] == "none");
  CHECK(ExpandedRows(original)[0].cells[2] == "enabled");
  CHECK(OverrideRows(preview)[0].values[1] == 17);
  REQUIRE(preview.Conflicts().size() == 1);
  CHECK(preview.Conflicts().front().winning_source.contains("mod"));
  CheckPreviewPreservation(root, cache);
}

TEST_CASE("Pending catalogs need no prior base files and cannot publish caches",
          "[catalog-preview][catalog-cache]") {
  const WorkshopRecipeRoot root;
  const auto previous = GENERATE("absent", "invalid", "cached");
  if (std::string_view(previous) == "invalid") {
    Write(root.Root() / "enemy-variants.csv", "invalid prior CSV");
    Write(root.Root() / "enemy-variants.schema.json", "invalid prior schema");
  } else if (std::string_view(previous) == "cached") {
    WriteInherited(root);
    Publish(LoadInherited(root));
  }
  const auto cache_path = root.Root() / ".cache" / "catalog.sqlite";
  const auto cache = fs::exists(cache_path) ? Read(cache_path) : std::string{};
  const std::array sources{
      content::CatalogTableSource{kInheritedSpec, "enemy-variants.csv"}};
  const std::array pending{content::PendingCatalogTable{
      "enemy-variants.csv", std::string(kInheritedRows)}};
  auto preview = VS::test_support::Required(
      content::CatalogDatabase::Preview(root.Root(), sources, pending));
  CHECK_FALSE(preview.CacheHit());
  CHECK(ExpandedRows(preview)[0].values[1] == 17);
  auto retained = std::move(preview);
  const auto refused = retained.PublishCache();
  if (refused) FAIL("Preview published a cache");
  CHECK(refused.error().contains("previews cannot publish"));
  if (std::string_view(previous) == "cached") {
    CHECK(Read(cache_path) == cache);
  } else {
    CHECK_FALSE(fs::exists(cache_path));
  }
  CHECK(fs::exists(root.Root() / "enemy-variants.csv") ==
        (std::string_view(previous) != "absent"));
}

TEST_CASE("Pending catalogs reject invalid ownership rows and references",
          "[catalog-preview]") {
  const WorkshopRecipeRoot root;
  const std::array sources{
      content::CatalogTableSource{kInheritedSpec, "enemy-variants.csv"}};
  std::vector pending{content::PendingCatalogTable{
      "enemy-variants.csv", std::string(kInheritedRows)}};
  std::string_view expected;
  SECTION("Unknown table cannot replace arbitrary files") {
    pending.front().file = "catalog-layers.json";
    expected = "undeclared pending catalog table";
  }
  SECTION("A base table has only one pending producer") {
    pending.push_back(pending.front());
    expected = "duplicate pending catalog table";
  }
  SECTION("CSV values still pass the declared schema") {
    pending.front().csv = "id,hp,mode,flags,extends\nenemy.bad,-1,none,none,\n";
    expected = "hp";
  }
  SECTION("References resolve against pending identities") {
    pending.front().csv =
        "id,hp,mode,flags,extends\nenemy.child,,,,enemy.missing\n";
    expected = "names no row";
  }
  SECTION("Unprovided tables must still exist") {
    pending.clear();
    expected = "cannot open";
  }
  const auto preview =
      content::CatalogDatabase::Preview(root.Root(), sources, pending);
  if (preview) FAIL("Invalid pending catalog was accepted");
  CHECK(preview.error().contains(expected));
  CHECK_FALSE(fs::exists(root.Root() / ".cache" / "catalog.sqlite"));
}

TEST_CASE("Enemy actor bindings inherit independently of import provenance",
          "[enemy-actor-bindings][enemy-catalog]") {
  auto texts = EnemyFixture(EnemyRows());
  texts[7] = EnemyImportText(EnemyImportRow());
  const auto catalog = Enemies(texts);
  const auto& base = Enemy(catalog, "enemy.training");
  const auto& child = Enemy(catalog, "enemy.child");
  CHECK(base.actor.legacy_model_id == 27);
  CHECK(EnemyImport(catalog, "enemy.training").model_id == 196);
  CHECK(child.actor == base.actor);
  CHECK(child.imports.empty());
}

TEST_CASE("Complete actor overrides clear optional compatibility and models",
          "[enemy-actor-bindings][enemy-catalog]") {
  auto texts = EnemyFixture(EnemyRows());
  texts.back() =
      "id,legacy_model_id,secondary_body,model_less\n"
      "enemy.training,127,model.secondary,disabled\n"
      "enemy.child,,,enabled\n";
  std::vector<std::string> requested;
  const auto catalog = Enemies(
      texts, [&](std::string_view id) -> std::expected<void, std::string> {
        requested.emplace_back(id);
        return {};
      });
  const auto& child = Enemy(catalog, "enemy.child").actor;
  CHECK_FALSE(child.legacy_model_id.has_value());
  CHECK_FALSE(child.secondary_body.has_value());
  CHECK(child.model_less);
  CHECK_FALSE(Enemy(catalog, "enemy.training").actor.model_less);
  CHECK(requested == std::vector<std::string>{"model.secondary"});
}

TEST_CASE("Actor bindings reject missing owners policies and invalid selectors",
          "[enemy-actor-bindings][enemy-catalog]") {
  const auto row = GENERATE(
      "", "enemy.missing,0,,disabled\n", "enemy.training,256,,disabled\n",
      "enemy.training,-1,,disabled\n", "enemy.training,0,,\n",
      "enemy.training,0,,unknown\n");
  auto texts = EnemyFixture(EnemyRows());
  texts.back() =
      "id,legacy_model_id,secondary_body,model_less\n" + std::string(row);
  const auto result = content::EnemyCatalog::Parse(
      EnemyViews(texts), EnemyDependencies(), SpeciesNames(), SpeciesBody);
  REQUIRE_FALSE(result.has_value());
  CHECK_FALSE(result.error().empty());
}

TEST_CASE("Secondary body bindings require validated character models",
          "[enemy-actor-bindings][enemy-catalog]") {
  const bool resolver = GENERATE(false, true);
  auto texts = EnemyFixture(EnemyRows());
  texts.back() =
      "id,legacy_model_id,secondary_body,model_less\n"
      "enemy.training,0,model.secondary,disabled\n";
  content::EnemySecondaryBodyResolver secondary;
  if (resolver) {
    secondary = [](std::string_view) -> std::expected<void, std::string> {
      return std::unexpected("invalid character model payload");
    };
  }
  const auto result =
      content::EnemyCatalog::Parse(EnemyViews(texts), EnemyDependencies(),
                                   SpeciesNames(), SpeciesBody, {}, secondary);
  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().contains("secondary_body"));
  CHECK(result.error().contains(resolver ? "invalid character model payload"
                                         : "missing secondary body resolver"));
}

TEST_CASE(
    "Layered actor bindings preserve zero and earlier snapshots",
    "[enemy-actor-bindings][enemy-catalog][catalog-layers][catalog-cache]") {
  const WorkshopRecipeRoot root;
  WriteEnemies(root);
  Layers(root);
  const auto database = EnemyDatabase(root);
  const auto original = EnemiesFromDatabase(database);
  REQUIRE(database.PublishCache().has_value());
  Write(root.Root() / "mod" / content::kEnemyActorBindingsPath,
        "id,legacy_model_id,secondary_body,model_less\n"
        "enemy.child,0,,enabled\n");
  const auto changed = EnemyDatabase(root);
  CHECK_FALSE(changed.CacheHit());
  const auto current = EnemiesFromDatabase(changed);
  CHECK(Enemy(current, "enemy.child").actor.legacy_model_id == 0);
  CHECK(Enemy(current, "enemy.child").actor.model_less);
  CHECK(Enemy(original, "enemy.child").actor.legacy_model_id == 27);
  CHECK_FALSE(Enemy(original, "enemy.child").actor.model_less);
}

TEST_CASE("Enemy import provenance is exact and never inherited",
          "[enemy-imports][enemy-catalog]") {
  auto texts = EnemyFixture(EnemyRows());
  texts[7] = EnemyImportText(EnemyImportRow());
  const auto catalog = Enemies(texts);
  const content::EnemyImportProvenance expected{
      .id = "import.training",
      .source = "MAP/ZONE049.ZND",
      .source_sha256 = std::string(64, 'a'),
      .zone_index = 49,
      .template_index = 6,
      .template_offset = 4096,
      .sub_type = 65535,
      .model_id = 196,
      .ai_settings = 4294967295U};
  CHECK(EnemyImport(catalog, "enemy.training") == expected);
  CHECK(Enemy(catalog, "enemy.child").imports.empty());
  auto child = EnemyImportRow();
  child[0] = "import.child";
  child[1] = "enemy.child";
  for (std::size_t index = 4; index < child.size(); ++index) child[index] = "0";
  texts[7] = EnemyImportText(child);
  const auto changed = Enemies(texts);
  CHECK(EnemyImport(changed, "enemy.child").model_id == 0);
  CHECK(Enemy(changed, "enemy.training").imports.empty());
}

TEST_CASE("Enemy imports reject invalid owners paths hashes and source widths",
          "[enemy-imports][enemy-catalog]") {
  const auto [column, value] = GENERATE(
      std::pair{"enemy", "enemy.missing"},
      std::pair{"source", "../MAP/ZONE049.ZND"},
      std::pair{"source", "C:/MAP/ZONE049.ZND"},
      std::pair{"source", "MAP\\ZONE049.ZND"},
      std::pair{"source_sha256", "bad"}, std::pair{"sub_type", "65536"},
      std::pair{"model_id", "256"}, std::pair{"template_index", "-1"},
      std::pair{"template_offset", "4294967296"},
      std::pair{"ai_settings", "4294967296"});
  auto row = EnemyImportRow();
  SetTemplateCell(content::EnemyImportTableSpec(), row, column, value);
  auto texts = EnemyFixture(EnemyRows());
  texts[7] = EnemyImportText(row);
  const auto refused = content::EnemyCatalog::Parse(
      EnemyViews(texts), EnemyDependencies(), SpeciesNames(), SpeciesBody);
  if (refused) FAIL("Invalid import provenance was accepted");
  CHECK(refused.error().contains("enemy-imports.csv"));
  CHECK(refused.error().contains(column));
}

TEST_CASE("Enemy import rows cannot repeat a patch identity",
          "[enemy-imports][enemy-catalog]") {
  auto second = EnemyImportRow();
  SetTemplateCell(content::EnemyImportTableSpec(), second, "model_id", "167");
  const std::array rows{EnemyImportRow(), second};
  auto texts = EnemyFixture(EnemyRows());
  texts[7] = content::FormatTable(content::EnemyImportTableSpec(), rows);
  const auto refused = content::EnemyCatalog::Parse(
      EnemyViews(texts), EnemyDependencies(), SpeciesNames(), SpeciesBody);
  if (refused) FAIL("Duplicate enemy import identity was accepted");
  CHECK(refused.error().contains("enemy-imports.csv"));
}

TEST_CASE("Shared enemy definitions retain every source record in stable order",
          "[enemy-imports][enemy-catalog]") {
  auto rows = EnemyMultipleImportRows();
  const bool same_file = GENERATE(false, true);
  if (same_file) {
    SetTemplateCell(content::EnemyImportTableSpec(), rows[1], "source",
                    "MAP/ZONE049.ZND");
    SetTemplateCell(content::EnemyImportTableSpec(), rows[1], "zone_index",
                    "49");
    SetTemplateCell(content::EnemyImportTableSpec(), rows[1], "template_index",
                    "7");
    SetTemplateCell(content::EnemyImportTableSpec(), rows[1], "template_offset",
                    "5220");
  }
  if (GENERATE(false, true)) std::ranges::reverse(rows);
  auto texts = EnemyFixture(EnemyRows());
  texts[7] = content::FormatTable(content::EnemyImportTableSpec(), rows);
  const auto catalog = Enemies(texts);
  REQUIRE(Enemy(catalog, "enemy.training").imports.size() == 2);
  CHECK(EnemyImport(catalog, "enemy.training").source == "MAP/ZONE049.ZND");
  CHECK(EnemyImport(catalog, "enemy.training").template_index == 6);
  CHECK(EnemyImport(catalog, "enemy.training", 1).source ==
        (same_file ? "MAP/ZONE049.ZND" : "MAP/ZONE050.ZND"));
  CHECK(EnemyImport(catalog, "enemy.training", 1).template_index ==
        (same_file ? 7 : 6));
  CHECK(Enemy(catalog, "enemy.child").imports.empty());
}

TEST_CASE("Enemy imports reject repeated source records under distinct row IDs",
          "[enemy-imports][enemy-catalog]") {
  auto second = EnemyImportRow();
  second[0] = "import.training.other";
  const std::array rows{EnemyImportRow(), second};
  auto texts = EnemyFixture(EnemyRows());
  texts[7] = content::FormatTable(content::EnemyImportTableSpec(), rows);
  const auto refused = content::EnemyCatalog::Parse(
      EnemyViews(texts), EnemyDependencies(), SpeciesNames(), SpeciesBody);
  if (refused) FAIL("Repeated source provenance was accepted");
  CHECK(refused.error().contains("enemy-imports.csv"));
  CHECK(refused.error().contains("duplicate source/template"));
}

TEST_CASE("Enemy import SQL cache and patches keep independent owned snapshots",
          "[enemy-imports][enemy-catalog][catalog-cache][catalog-layers]") {
  const WorkshopRecipeRoot root;
  WriteEnemies(root);
  Layers(root);
  Write(root.Root() / content::kEnemyImportsPath,
        content::FormatTable(content::EnemyImportTableSpec(),
                             EnemyMultipleImportRows()));
  auto database = EnemyDatabase(root);
  const auto original = EnemiesFromDatabase(database);
  Publish(database);
  const auto cached = EnemyDatabase(root);
  REQUIRE(cached.CacheHit());
  CHECK(Enemy(EnemiesFromDatabase(cached), "enemy.training").imports ==
        Enemy(original, "enemy.training").imports);
  Write(root.Root() / "mod" / content::kEnemyImportsPath,
        "id,model_id\nimport.training,167\n");
  const auto changed_database = EnemyDatabase(root);
  CHECK_FALSE(changed_database.CacheHit());
  const auto changed = EnemiesFromDatabase(changed_database);
  CHECK(EnemyImport(changed, "enemy.training").model_id == 167);
  CHECK(EnemyImport(changed, "enemy.training", 1).model_id == 196);
  CHECK(EnemyImport(original, "enemy.training").model_id == 196);
  CHECK(Enemy(changed, "enemy.child").imports.empty());
}

TEST_CASE("Removing one original record keeps the shared enemy's other origins",
          "[enemy-imports][enemy-catalog][catalog-layers]") {
  const WorkshopRecipeRoot root;
  WriteEnemies(root);
  Layers(root);
  Write(root.Root() / content::kEnemyImportsPath,
        content::FormatTable(content::EnemyImportTableSpec(),
                             EnemyMultipleImportRows()));
  const auto original = EnemiesFromDatabase(EnemyDatabase(root));
  Write(root.Root() / "mod" / content::kEnemyImportsPath,
        "id,_op\nimport.training,remove\n");
  const auto changed = EnemiesFromDatabase(EnemyDatabase(root));
  REQUIRE(Enemy(changed, "enemy.training").imports.size() == 1);
  CHECK(EnemyImport(changed, "enemy.training").source == "MAP/ZONE050.ZND");
  CHECK(Enemy(original, "enemy.training").imports.size() == 2);
  CHECK(Enemy(changed, "enemy.child").imports.empty());
}

TEST_CASE("Enemy import typed checks still reject patched invalid hashes",
          "[enemy-imports][enemy-catalog][catalog-cache][catalog-layers]") {
  const WorkshopRecipeRoot root;
  WriteEnemies(root);
  Layers(root);
  Write(root.Root() / content::kEnemyImportsPath,
        EnemyImportText(EnemyImportRow()));
  auto database = EnemyDatabase(root);
  const auto original = EnemiesFromDatabase(database);
  Publish(database);
  Write(root.Root() / "mod" / content::kEnemyImportsPath,
        "id,source_sha256\nimport.training," + std::string(64, 'A') + "\n");
  const auto patched = EnemyDatabase(root);
  CHECK_FALSE(patched.CacheHit());
  const auto refused = content::EnemyCatalog::Load(patched, EnemyDependencies(),
                                                   SpeciesNames(), SpeciesBody);
  if (refused) FAIL("Patched invalid import hash was accepted");
  CHECK(refused.error().contains("source_sha256"));
  CHECK(EnemyImport(original, "enemy.training").source_sha256 ==
        std::string(64, 'a'));
}

TEST_CASE(
    "Removing enemy provenance does not restore a parent's original record",
    "[enemy-imports][enemy-catalog][catalog-layers]") {
  const WorkshopRecipeRoot root;
  WriteEnemies(root);
  Layers(root);
  auto child = EnemyImportRow();
  child[0] = "import.child";
  child[1] = "enemy.child";
  const std::array rows{EnemyImportRow(), child};
  Write(root.Root() / content::kEnemyImportsPath,
        content::FormatTable(content::EnemyImportTableSpec(), rows));
  const auto original = EnemiesFromDatabase(EnemyDatabase(root));
  Write(root.Root() / "mod" / content::kEnemyImportsPath,
        "id,_op\nimport.child,remove\n");
  const auto changed = EnemiesFromDatabase(EnemyDatabase(root));
  CHECK(Enemy(changed, "enemy.child").imports.empty());
  CHECK_FALSE(Enemy(original, "enemy.child").imports.empty());
  CHECK(Enemy(changed, "enemy.training").imports ==
        Enemy(original, "enemy.training").imports);
}

TEST_CASE(
    "Enemy mobility keeps semantic order and separate status participation",
    "[enemy-part-bindings][enemy-catalog]") {
  const auto catalog = Enemies(EnemyRows());
  const std::vector<content::EnemyMobilityPart> expected{{"core", false},
                                                         {"head", true}};
  CHECK(Enemy(catalog, "enemy.training").mobility == expected);
  CHECK(Enemy(catalog, "enemy.child").mobility == expected);
  CHECK(Enemy(catalog, "enemy.child").default_target_part == "core");
}

TEST_CASE("Enemy mobility arrays replace inherit and explicitly clear",
          "[enemy-part-bindings][enemy-catalog]") {
  const auto replacement =
      GENERATE("mobility.alternate", "mobility.empty", "none");
  auto rows = EnemyRows();
  SetEnemyCell(rows[0], "mobility", replacement);
  SetEnemyCell(rows[0], "default_target_part", "head");
  auto texts = EnemyFixture(rows);
  texts[3] += "mobility.alternate\n";
  texts[4] += "alternate.head,mobility.alternate,0,head,enabled\n";
  const auto catalog = Enemies(texts);
  const std::vector<content::EnemyMobilityPart> expected =
      std::string_view(replacement) == "mobility.alternate"
          ? std::vector<content::EnemyMobilityPart>{{"head", true}}
          : std::vector<content::EnemyMobilityPart>{};
  CHECK(Enemy(catalog, "enemy.child").mobility == expected);
  CHECK(Enemy(catalog, "enemy.child").default_target_part == "head");
  CHECK(Enemy(catalog, "enemy.training").mobility.size() == 2);
  CHECK(Enemy(catalog, "enemy.training").default_target_part == "core");
}

TEST_CASE("Mobility arrays retain repeated bindings and more than two entries",
          "[enemy-part-bindings][enemy-catalog]") {
  auto texts = EnemyFixture(EnemyRows());
  texts[4] +=
      "mobility.repeat,mobility.training,2,core,enabled\n"
      "mobility.sense,mobility.training,3,sense,enabled\n";
  const auto catalog = Enemies(texts);
  const std::vector<content::EnemyMobilityPart> expected{
      {"core", false}, {"head", true}, {"core", true}, {"sense", true}};
  CHECK(Enemy(catalog, "enemy.child").mobility == expected);
}

TEST_CASE("Enemy target and mobility bindings reject missing or unknown values",
          "[enemy-part-bindings][enemy-catalog]") {
  const auto [column, value] = GENERATE(table<std::string, std::string>({
      {"default_target_part", ""},
      {"default_target_part", "missing"},
      {"mobility", ""},
      {"mobility", "mobility.missing"},
  }));
  auto rows = EnemyRows();
  SetEnemyCell(rows[1], column, value);
  const auto refused = content::EnemyCatalog::Parse(
      EnemyViews(EnemyFixture(rows)), EnemyDependencies(), SpeciesNames(),
      SpeciesBody);
  if (refused) FAIL("Invalid part binding was accepted");
  CHECK(refused.error().contains(column));
  CHECK(refused.error().contains("enemies.csv"));
}

TEST_CASE("Mobility rows reject orphans bad order and invalid status domains",
          "[enemy-part-bindings][enemy-catalog]") {
  const auto extra = GENERATE("orphan,mobility.missing,0,head,enabled\n",
                              "duplicate,mobility.training,1,head,enabled\n",
                              "gap,mobility.training,3,head,enabled\n",
                              "negative,mobility.training,-1,head,enabled\n",
                              "unknown,mobility.training,2,missing,enabled\n",
                              "disabled,mobility.training,2,missing,disabled\n",
                              "invalid,mobility.training,2,head,sometimes\n",
                              "absent,mobility.training,2,head,\n");
  auto texts = EnemyFixture(EnemyRows());
  texts[4] += extra;
  const auto refused = content::EnemyCatalog::Parse(
      EnemyViews(texts), EnemyDependencies(), SpeciesNames(), SpeciesBody);
  if (refused) FAIL("Invalid mobility row was accepted");
  CHECK(refused.error().contains("enemy-mobility-parts.csv"));
}

TEST_CASE(
    "Mobility SQL patches invalidate cache before inherited binding",
    "[enemy-part-bindings][enemy-catalog][catalog-layers][catalog-cache]") {
  const WorkshopRecipeRoot root;
  WriteEnemies(root);
  Layers(root);
  auto database = EnemyDatabase(root);
  const auto original = EnemiesFromDatabase(database);
  Publish(database);
  CHECK(EnemyDatabase(root).CacheHit());
  Write(root.Root() / "mod" / content::kEnemyMobilityPartsPath,
        "id,part,status_check\nmobility.training.core,head,enabled\n");
  const auto changed_database = EnemyDatabase(root);
  CHECK_FALSE(changed_database.CacheHit());
  const auto changed = EnemiesFromDatabase(changed_database);
  const std::vector<content::EnemyMobilityPart> expected{{"head", true},
                                                         {"head", true}};
  CHECK(Enemy(changed, "enemy.child").mobility == expected);
  CHECK(Enemy(original, "enemy.child").mobility != expected);
  Write(root.Root() / "mod" / content::kEnemyMobilityPartsPath,
        "id,part\nmobility.training.core,deleted-part\n");
  const auto refused = content::EnemyCatalog::Load(
      EnemyDatabase(root), EnemyDependencies(), SpeciesNames(), SpeciesBody);
  if (refused) FAIL("Patched unknown body part was accepted");
  CHECK(refused.error().contains("deleted-part"));
}

TEST_CASE(
    "Enemy action arrays retain order empty slots and independent animations",
    "[enemy-actions][enemy-catalog]") {
  auto texts = EnemyFixture(EnemyRows());
  texts[6] +=
      "action.special,actions.training,3,action.training,animation.training,"
      "disabled\n"
      "action.no-action,actions.training,4,none,animation.training,disabled\n";
  std::vector<std::pair<std::string, std::string>> calls;
  const auto catalog = content::EnemyCatalog::Parse(
      EnemyViews(texts), EnemyDependencies(), SpeciesNames(), SpeciesBody,
      [&](std::string_view archetype,
          std::string_view animation) -> std::expected<void, std::string> {
        calls.emplace_back(archetype, animation);
        return {};
      });
  if (!catalog) FAIL(catalog.error());
  const std::vector<content::EnemyActionBinding> expected{
      {"action.training", {}},
      {{}, {}},
      {"action.training", {}},
      {"action.training", "animation.training"},
      {{}, "animation.training"}};
  CHECK(EnemyPart(*catalog, "enemy.training", "head").actions == expected);
  CHECK(EnemyPart(*catalog, "enemy.child", "head").actions == expected);
  CHECK(EnemyPart(*catalog, "enemy.child", "sense").actions.empty());
  CHECK(calls == std::vector<std::pair<std::string, std::string>>{
                     {"archetype.training", "animation.training"}});
}

TEST_CASE("Enemy part action arrays replace instead of merging inherited slots",
          "[enemy-actions][enemy-catalog]") {
  const auto replacement =
      GENERATE("actions.other", "actions.empty", "none", "");
  auto parts = EnemyPartRows();
  const auto& spec = content::EnemyPartTableSpec();
  ArmorCells child(spec.columns.size());
  SetTemplateCell(spec, child, "id", "stats.child.head");
  SetTemplateCell(spec, child, "enemy", "enemy.child");
  SetTemplateCell(spec, child, "part", "head");
  SetTemplateCell(spec, child, "actions", replacement);
  parts.push_back(std::move(child));
  auto texts = EnemyFixture(EnemyRows());
  texts[1] = content::FormatTable(spec, parts);
  texts[5] += "actions.other\n";
  texts[6] += "action.other,actions.other,0,none,none,disabled\n";
  const auto catalog = Enemies(texts);
  const std::string_view value = replacement;
  const std::size_t expected =
      value.empty() ? 3 : (value == "actions.other" ? 1 : 0);
  CHECK(EnemyPart(catalog, "enemy.child", "head").actions.size() == expected);
  CHECK(EnemyPart(catalog, "enemy.training", "head").actions.size() == 3);
  CHECK(EnemyPart(catalog, "enemy.child", "head").hp == 70000);
}

TEST_CASE("Explicit animation refusals survive inheritance layers and cache",
          "[enemy-actions][enemy-catalog][catalog-cache]") {
  const WorkshopRecipeRoot root;
  WriteEnemies(root);
  Layers(root);
  const auto original = EnemiesFromDatabase(EnemyDatabase(root));
  Write(root.Root() / "mod" / content::kEnemyActionsPath,
        "id,refuse_animation\naction.first,enabled\n");
  auto database = EnemyDatabase(root);
  const auto changed = EnemiesFromDatabase(database);
  const auto& binding =
      EnemyPart(changed, "enemy.child", "head").actions.front();
  CHECK(binding.action == "action.training");
  CHECK_FALSE(binding.animation);
  CHECK(binding.refuse_animation);
  CHECK_FALSE(EnemyPart(original, "enemy.child", "head")
                  .actions.front()
                  .refuse_animation);
  Publish(database);
  auto cached = EnemyDatabase(root);
  CHECK(cached.CacheHit());
  CHECK(EnemyPart(EnemiesFromDatabase(cached), "enemy.child", "head")
            .actions.front()
            .refuse_animation);
}

TEST_CASE("Enemy action bindings reject incomplete arrays and missing actions",
          "[enemy-actions][enemy-catalog]") {
  const auto extra =
      GENERATE("orphan,actions.missing,0,action.training,none,disabled\n",
               "gap,actions.training,4,action.training,none,disabled\n",
               "duplicate,actions.training,2,action.training,none,disabled\n",
               "missing,actions.training,3,action.deleted,none,disabled\n",
               "blank,actions.training,3,,none,disabled\n",
               "blank-animation,actions.training,3,none,,disabled\n",
               "blank-refusal,actions.training,3,none,none,\n",
               "bad-refusal,actions.training,3,none,none,unknown\n",
               "conflict,actions.training,3,none,animation.training,enabled\n");
  auto texts = EnemyFixture(EnemyRows());
  texts[6] += extra;
  const auto refused = content::EnemyCatalog::Parse(
      EnemyViews(texts), EnemyDependencies(), SpeciesNames(), SpeciesBody);
  if (refused) FAIL("Invalid action array was accepted");
  CHECK(refused.error().contains("enemy-actions.csv"));
}

TEST_CASE("Enemy actions require actual dependencies not just SQL identities",
          "[enemy-actions][enemy-catalog][catalog-cache]") {
  const WorkshopRecipeRoot root;
  WriteEnemies(root);
  auto database = EnemyDatabase(root);
  static_cast<void>(EnemiesFromDatabase(database));
  Publish(database);
  const auto cached = EnemyDatabase(root);
  CHECK(cached.CacheHit());
  auto dependencies = EnemyDependencies();
  SECTION("duplicate original") {
    dependencies.actions.actions[2] = dependencies.actions.actions[1];
  }
  SECTION("native action aliases an original") {
    dependencies.actions.native_actions.push_back(
        dependencies.actions.actions[1]);
  }
  SECTION("missing") { dependencies.actions.actions[1].id = "action.other"; }
  const auto refused = content::EnemyCatalog::Load(
      cached, std::move(dependencies), SpeciesNames(), SpeciesBody);
  if (refused) FAIL("Invalid action snapshot was accepted");
  CHECK(refused.error().contains("action"));
}

TEST_CASE("Enemy animation validation follows each resolved archetype",
          "[enemy-actions][enemy-catalog]") {
  auto rows = EnemyRows();
  SetEnemyCell(rows[0], "archetype", "archetype.altered");
  std::ranges::reverse(rows);
  auto texts = EnemyFixture(rows);
  texts[6] += "animated,actions.training,3,none,animation.training,disabled\n";
  std::vector<std::string> calls;
  const auto refused = content::EnemyCatalog::Parse(
      EnemyViews(texts), EnemyDependencies(), SpeciesNames(), SpeciesBody,
      [&](std::string_view archetype,
          std::string_view) -> std::expected<void, std::string> {
        calls.emplace_back(archetype);
        if (archetype == "archetype.altered") {
          return std::unexpected("incompatible animation bones");
        }
        return {};
      });
  if (refused) FAIL("Incompatible animation was accepted");
  CHECK(refused.error().contains("incompatible animation bones"));
  CHECK(refused.error().contains("archetype.altered"));
  CHECK(calls ==
        std::vector<std::string>{"archetype.training", "archetype.altered"});
}

TEST_CASE(
    "Enemy action SQL layers replace arrays without changing old snapshots",
    "[enemy-actions][enemy-catalog][catalog-layers]") {
  const WorkshopRecipeRoot root;
  WriteEnemies(root);
  Layers(root);
  const auto original = EnemiesFromDatabase(EnemyDatabase(root));
  Write(root.Root() / "mod" / content::kEnemyPartsPath,
        "id,actions\nstats.training.head,none\n");
  const auto changed = EnemiesFromDatabase(EnemyDatabase(root));
  CHECK(EnemyPart(changed, "enemy.child", "head").actions.empty());
  CHECK(EnemyPart(original, "enemy.child", "head").actions.size() == 3);
}

TEST_CASE("Enemy action SQL cache hits still revalidate animation banks",
          "[enemy-actions][enemy-catalog][catalog-cache]") {
  const WorkshopRecipeRoot root;
  WriteEnemies(root);
  Layers(root);
  Write(root.Root() / "mod" / content::kEnemyActionsPath,
        "id,animation\naction.first,animation.training\n");
  auto database = EnemyDatabase(root);
  const content::EnemyAnimationResolver resolve =
      [](std::string_view,
         std::string_view) -> std::expected<void, std::string> { return {}; };
  const auto original = content::EnemyCatalog::Load(
      database, EnemyDependencies(), SpeciesNames(), SpeciesBody, resolve);
  if (!original) FAIL(original.error());
  Publish(database);
  const auto cached = EnemyDatabase(root);
  CHECK(cached.CacheHit());
  const auto no_resolver = content::EnemyCatalog::Load(
      cached, EnemyDependencies(), SpeciesNames(), SpeciesBody);
  if (no_resolver) FAIL("Animation without a validator was accepted");
  CHECK(no_resolver.error().contains("missing animation resolver"));
  const auto stale = content::EnemyCatalog::Load(
      cached, EnemyDependencies(), SpeciesNames(), SpeciesBody,
      [](std::string_view,
         std::string_view) -> std::expected<void, std::string> {
        return std::unexpected("animation dependency deleted");
      });
  if (stale) FAIL("Cached missing animation was accepted");
  CHECK(stale.error().contains("animation dependency deleted"));
}

TEST_CASE(
    "Enemy part statistics preserve zero HP signed ratings and body order",
    "[enemy-parts][enemy-catalog]") {
  const auto catalog = Enemies(EnemyRows());
  const auto& parts = Enemy(catalog, "enemy.training").parts;
  if (parts.size() != 3) FAIL("Incorrect body part count");
  CHECK(parts[0].part == "core");
  CHECK(parts[1].part == "sense");
  CHECK(parts[2].part == "head");
  CHECK(parts[1].hp == 0);
  CHECK(parts[2].hp == 70000);
  CHECK(parts[2].agility_defense_bonus == -400);
  CHECK(parts[2].types[2] == -250);
  CHECK(parts[2].affinities[4] == 900);
}

TEST_CASE("Enemy part maps merge individual fields and explicit zero overrides",
          "[enemy-parts][enemy-catalog]") {
  auto parts = EnemyPartRows();
  const auto& spec = content::EnemyPartTableSpec();
  ArmorCells override_row(spec.columns.size());
  SetTemplateCell(spec, override_row, "id", "stats.child.head");
  SetTemplateCell(spec, override_row, "enemy", "enemy.child");
  SetTemplateCell(spec, override_row, "part", "head");
  SetTemplateCell(spec, override_row, "hp", "0");
  SetTemplateCell(spec, override_row, "type_edged", "0");
  parts.insert(parts.begin(), std::move(override_row));
  auto texts = EnemyFixture(EnemyRows());
  texts[1] = content::FormatTable(spec, parts);
  const auto catalog = Enemies(texts);
  const auto& head = EnemyPart(catalog, "enemy.child", "head");
  CHECK(head.hp == 0);
  CHECK(head.types[2] == 0);
  CHECK(head.agility_defense_bonus == -400);
  CHECK(head.affinities[4] == 900);
  CHECK(EnemyPart(catalog, "enemy.child", "core").hp == 70000);
  CHECK(EnemyPart(catalog, "enemy.training", "head").hp == 70000);
}

TEST_CASE("Damage shares retain direction over-100 values and target order",
          "[enemy-parts][enemy-catalog]") {
  auto texts = EnemyFixture(EnemyRows());
  texts[2] +=
      "share.child.head.core,enemy.child,head,core,0\n"
      "share.child.head.head,enemy.child,head,head,\n"
      "share.child.core.head,enemy.child,core,head,70\n";
  const auto catalog = Enemies(texts);
  const auto& base = EnemyPart(catalog, "enemy.training", "head");
  const auto& child = EnemyPart(catalog, "enemy.child", "head");
  const std::vector<content::EnemyDamageShare> base_shares{{"core", 200},
                                                           {"head", 100}};
  const std::vector<content::EnemyDamageShare> child_shares{{"core", 0},
                                                            {"head", 100}};
  CHECK(base.damage_shares == base_shares);
  CHECK(child.damage_shares == child_shares);
  const auto& reverse = EnemyPart(catalog, "enemy.child", "core").damage_shares;
  if (reverse.size() != 1) FAIL("Missing reverse share");
  CHECK(reverse[0].target_part == "head");
  CHECK(reverse[0].percent == 70);
  CHECK(EnemyPart(catalog, "enemy.training", "core").damage_shares.empty());
}

TEST_CASE(
    "Enemy parts require known owners unique keys and complete body plans",
    "[enemy-parts][enemy-catalog]") {
  auto parts = EnemyPartRows();
  const auto& spec = content::EnemyPartTableSpec();
  std::string_view expected;
  SECTION("Missing required body part") {
    parts.erase(parts.begin());
    expected = "missing statistics";
  }
  SECTION("Orphan override") {
    SetTemplateCell(spec, parts[0], "enemy", "enemy.deleted");
    expected = "missing enemy owner";
  }
  SECTION("Repeated semantic key under a different row ID") {
    auto duplicate = parts[0];
    SetTemplateCell(spec, duplicate, "id", "stats.duplicate");
    parts.push_back(std::move(duplicate));
    expected = "duplicate part binding";
  }
  SECTION("Unknown additional part") {
    auto extra = parts[0];
    SetTemplateCell(spec, extra, "id", "stats.extra");
    SetTemplateCell(spec, extra, "part", "missing-part");
    parts.push_back(std::move(extra));
    expected = "unknown body-plan part";
  }
  auto texts = EnemyFixture(EnemyRows());
  texts[1] = content::FormatTable(spec, parts);
  const auto refused = content::EnemyCatalog::Parse(
      EnemyViews(texts), EnemyDependencies(), SpeciesNames(), SpeciesBody);
  if (refused) FAIL("Invalid part relationship was accepted");
  CHECK(refused.error().contains(expected));
}

TEST_CASE("Enemy part fields reject incomplete or invalid values",
          "[enemy-parts][enemy-catalog]") {
  const auto [column, value] = GENERATE(table<std::string, std::string>({
      {"hp", ""},
      {"hp", "-1"},
      {"hp", "4294967296"},
      {"chain_evasion", "256"},
      {"agility_defense_bonus", "-2147483649"},
      {"type_edged", "2147483648"},
      {"actions", ""},
      {"actions", "actions.missing"},
  }));
  auto parts = EnemyPartRows();
  SetTemplateCell(content::EnemyPartTableSpec(), parts[0], column, value);
  auto texts = EnemyFixture(EnemyRows());
  texts[1] = content::FormatTable(content::EnemyPartTableSpec(), parts);
  const auto refused = content::EnemyCatalog::Parse(
      EnemyViews(texts), EnemyDependencies(), SpeciesNames(), SpeciesBody);
  if (refused) FAIL("Invalid part field was accepted");
  CHECK(refused.error().contains(column));
  CHECK(refused.error().contains("enemy-parts.csv"));
}

TEST_CASE(
    "Damage shares reject duplicate pairs missing owners and unknown parts",
    "[enemy-parts][enemy-catalog]") {
  const auto extra =
      GENERATE("share.duplicate,enemy.training,head,core,0\n",
               "share.orphan,enemy.deleted,head,core,0\n",
               "share.source,enemy.training,missing,core,0\n",
               "share.target,enemy.training,core,missing,0\n",
               "share.empty,enemy.training,core,head,\n",
               "share.overflow,enemy.training,core,head,4294967296\n");
  auto texts = EnemyFixture(EnemyRows());
  texts[2] += extra;
  const auto refused = content::EnemyCatalog::Parse(
      EnemyViews(texts), EnemyDependencies(), SpeciesNames(), SpeciesBody);
  if (refused) FAIL("Invalid damage-share relationship was accepted");
  CHECK(refused.error().contains("enemy-damage-shares.csv"));
}

TEST_CASE("Enemy part and damage-share patches precede inheritance through SQL",
          "[enemy-parts][enemy-catalog][catalog-layers]") {
  const WorkshopRecipeRoot root;
  WriteEnemies(root);
  Layers(root);
  const auto original = EnemiesFromDatabase(EnemyDatabase(root));
  Write(root.Root() / "mod" / content::kEnemyPartsPath,
        "id,enemy,part,hp\n"
        "stats.training.head,enemy.training,head,80000\n"
        "stats.child.head,enemy.child,head,0\n");
  Write(root.Root() / "mod" / content::kEnemyDamageSharesPath,
        "id,percent\nshare.head.core,0\n");
  const auto changed = EnemiesFromDatabase(EnemyDatabase(root));
  CHECK(EnemyPart(original, "enemy.training", "head").hp == 70000);
  CHECK(EnemyPart(changed, "enemy.training", "head").hp == 80000);
  CHECK(EnemyPart(changed, "enemy.child", "head").hp == 0);
  const auto& shares = EnemyPart(changed, "enemy.child", "head").damage_shares;
  if (shares.size() != 2) FAIL("Inherited share map is incomplete");
  CHECK(shares[0].percent == 0);
  CHECK(shares[1].percent == 100);
}

TEST_CASE(
    "Enemy scalars inherit without narrow storage and preserve explicit zeros",
    "[enemy-catalog]") {
  const auto catalog = Enemies(EnemyRows());
  const auto& base = Enemy(catalog, "enemy.training");
  const auto& child = Enemy(catalog, "enemy.child");
  CHECK(base.stats.hp == 70000);
  CHECK(base.stats.reach == 33);
  CHECK(base.movement.walk_speed == 300);
  CHECK(child.stats.hp == 0);
  CHECK(child.stats.mp == 0);
  CHECK(child.stats.strength == 400);
  CHECK(child.movement.walk_speed == base.movement.walk_speed);
}

TEST_CASE(
    "Enemy AI parameters inherit explicit quantities beyond preset widths",
    "[enemy-ai][enemy-catalog]") {
  const auto catalog = Enemies(EnemyRows());
  const auto& base = Enemy(catalog, "enemy.training").ai;
  CHECK(Enemy(catalog, "enemy.child").ai == base);
  CHECK(base.facing_turn_scale == 300);
  CHECK(base.wander_move_period == 70000);
  CHECK(base.step_height == 70000);
  CHECK(base.tile_step_limit == 7);
  CHECK(base.view_angle == 190);
  CHECK(base.perception_range_squared == 3211264);
  CHECK(base.wander_restart_exponent == 8);
}

TEST_CASE("Enemy AI overrides keep zero and disabled distinct from inheritance",
          "[enemy-ai][enemy-catalog]") {
  auto rows = EnemyRows();
  SetEnemyCell(rows[0], "facing_turn_scale", "0");
  SetEnemyCell(rows[0], "wander_move_period", "0");
  SetEnemyCell(rows[0], "walks_to_waypoints", "disabled");
  SetEnemyCell(rows[0], "avoided_trap_marks", "none");
  SetEnemyCell(rows[0], "relation_category", "ashley-ally");
  SetEnemyCell(rows[0], "flee_rule", "never");
  const auto catalog = Enemies(rows);
  const auto& ai = Enemy(catalog, "enemy.child").ai;
  CHECK(ai.facing_turn_scale == 0);
  CHECK(ai.wander_move_period == 0);
  CHECK_FALSE(ai.walks_to_waypoints);
  CHECK(ai.avoided_trap_marks == 0);
  CHECK(ai.relation_category == 3);
  CHECK(ai.flee_rule == 0);
  CHECK(ai.hostile_on_harm);
  CHECK(ai.wander_rest_period == 30);
}

TEST_CASE("Orbiting AI policy is explicit without original subtype provenance",
          "[enemy-ai][enemy-catalog]") {
  auto rows = EnemyRows();
  const auto original = Enemies(rows);
  CHECK(Enemy(original, "enemy.child").ai.orbiting_boss);
  CHECK(Enemy(original, "enemy.child").imports.empty());
  SetEnemyCell(rows[0], "orbiting_boss", "disabled");
  const auto changed = Enemies(rows);
  CHECK_FALSE(Enemy(changed, "enemy.child").ai.orbiting_boss);
  CHECK(Enemy(changed, "enemy.training").ai.orbiting_boss);
}

TEST_CASE("Enemy AI requires complete meaningful domains",
          "[enemy-ai][enemy-catalog]") {
  const auto [column, value] = GENERATE(table<std::string, std::string>({
      {"facing_turn_scale", ""},
      {"wander_move_period", "-1"},
      {"wander_restart_exponent", "31"},
      {"tile_step_limit", "0"},
      {"view_angle", "361"},
      {"perception_range_squared", "4294967296"},
      {"relation_category", "unknown"},
      {"flee_rule", "unknown"},
      {"avoided_trap_marks", "flag_400"},
      {"walks_to_waypoints", "sometimes"},
      {"can_ally_with_ashley", ""},
      {"orbiting_boss", ""},
      {"orbiting_boss", "sometimes"},
  }));
  auto rows = EnemyRows();
  SetEnemyCell(rows[1], column, value);
  const auto refused = content::EnemyCatalog::Parse(
      EnemyViews(EnemyFixture(rows)), EnemyDependencies(), SpeciesNames(),
      SpeciesBody);
  if (refused) FAIL("Invalid AI parameter was accepted");
  CHECK(refused.error().contains(column));
  CHECK(refused.error().contains("enemies.csv"));
}

TEST_CASE("AI field patches preserve explicit switches through SQL inheritance",
          "[enemy-ai][enemy-catalog][catalog-layers]") {
  const WorkshopRecipeRoot root;
  WriteEnemies(root);
  Layers(root);
  const auto original = EnemiesFromDatabase(EnemyDatabase(root));
  Write(root.Root() / "mod" / content::kEnemiesPath,
        "id,walks_to_waypoints,perception_range_squared,avoided_trap_marks\n"
        "enemy.training,disabled,0,flag_200\n");
  const auto changed = EnemiesFromDatabase(EnemyDatabase(root));
  const auto& ai = Enemy(changed, "enemy.child").ai;
  CHECK_FALSE(ai.walks_to_waypoints);
  CHECK(ai.perception_range_squared == 0);
  CHECK(ai.avoided_trap_marks == 2);
  CHECK(Enemy(original, "enemy.child").ai.walks_to_waypoints);
  CHECK(Enemy(original, "enemy.child").ai.avoided_trap_marks == 5);
}

TEST_CASE("Enemy names archetypes and flags resolve after inheritance",
          "[enemy-catalog]") {
  const auto catalog = Enemies(EnemyRows());
  const auto& base = Enemy(catalog, "enemy.training");
  const auto& child = Enemy(catalog, "enemy.child");
  CHECK(base.name == "text.species.training");
  CHECK_FALSE(child.name);
  CHECK(base.archetype == "archetype.training");
  CHECK(base.movement.movement_class == 0x12);
  CHECK(child.movement.movement_class == 0);
  CHECK(child.movement.gait_class == 4);
  CHECK(base.status_immunities == 0x80004000U);
  CHECK(child.status_immunities == 0);
}

TEST_CASE("Enemy definitions own their relational catalogs and scoped handles",
          "[enemy-catalog]") {
  const auto catalog = Enemies(EnemyRows());
  const auto copy = catalog;
  const auto other = Enemies(EnemyRows());
  const auto ref = catalog.Find("enemy.training");
  if (!ref) FAIL("Missing enemy");
  CHECK(copy.Get(*ref) != nullptr);
  CHECK(other.Get(*ref) == nullptr);
  CHECK(catalog.Get({}) == nullptr);
  const auto& definition = Enemy(copy, "enemy.training");
  CHECK(copy.Dependencies().species.Get(definition.species) != nullptr);
  CHECK(copy.Dependencies().loadouts.Get(definition.loadout) != nullptr);
  CHECK(copy.Dependencies().loot.Get(definition.loot) != nullptr);
}

TEST_CASE("Enemy loading rejects incomplete invalid and missing dependencies",
          "[enemy-catalog]") {
  const auto [column, value] = GENERATE(table<std::string, std::string>({
      {"hp", ""},
      {"hp", "-1"},
      {"hp", "4294967296"},
      {"extends", "enemy.training"},
      {"extends", "enemy.deleted"},
      {"id", "enemy.child"},
      {"species", "species.deleted"},
      {"loadout", "loadout.deleted"},
      {"loot", "loot.deleted"},
      {"name", "text.deleted"},
      {"archetype", "archetype.deleted"},
      {"movement_class", "missing-capability"},
      {"status_immunities", "missing-status"},
  }));
  auto rows = EnemyRows();
  SetEnemyCell(rows[1], column, value);
  const auto refused = content::EnemyCatalog::Parse(
      EnemyViews(EnemyFixture(rows)), EnemyDependencies(), SpeciesNames(),
      SpeciesBody);
  if (refused) FAIL("Invalid enemy was accepted");
  CHECK(refused.error().contains(column));
  CHECK(refused.error().contains("enemies.csv"));
}

TEST_CASE("Enemy binding validates the current body and equipment graph",
          "[enemy-catalog]") {
  auto rows = EnemyRows();
  SetEnemyCell(rows[0], "archetype", "archetype.altered");
  const auto overridden = Enemies(rows);
  CHECK(Enemy(overridden, "enemy.child").archetype == "archetype.altered");
  const auto refused = content::EnemyCatalog::Parse(
      EnemyViews(EnemyFixture(rows)), EnemyDependencies(), SpeciesNames(),
      [](std::string_view id) -> std::expected<std::size_t, std::string> {
        if (id == "archetype.altered") return 2;
        return SpeciesBody(id);
      });
  if (refused) FAIL("Incompatible archetype override was accepted");
  CHECK(refused.error().contains("archetype"));
  auto dependencies = EnemyDependencies();
  auto texts = AssemblyFixture();
  texts[0].replace(texts[0].find("weapon.training"),
                   std::string_view("weapon.training").size(), "weapon.other");
  dependencies.equipment = Assemblies(texts);
  const auto stale = content::EnemyCatalog::Parse(
      EnemyViews(EnemyFixture(EnemyRows())), std::move(dependencies),
      SpeciesNames(), SpeciesBody);
  if (stale) FAIL("Stale loadout was accepted by the enemy loader");
  CHECK(stale.error().contains("weapon.training"));
}

TEST_CASE(
    "Enemy SQL layers expand before typed publication and keep old snapshots",
    "[enemy-catalog][catalog-layers]") {
  const WorkshopRecipeRoot root;
  WriteEnemies(root);
  Layers(root);
  auto first_database = EnemyDatabase(root);
  const auto first = EnemiesFromDatabase(first_database);
  Publish(first_database);
  Write(root.Root() / "mod" / content::kEnemiesPath,
        "id,hp\nenemy.training,90000\nenemy.child,1200\n");
  const auto second_database = EnemyDatabase(root);
  const auto second = EnemiesFromDatabase(second_database);
  CHECK(Enemy(first, "enemy.training").stats.hp == 70000);
  CHECK(Enemy(second, "enemy.training").stats.hp == 90000);
  CHECK(Enemy(second, "enemy.child").stats.hp == 1200);
}

TEST_CASE("Cached enemy scalars still require current text and body validation",
          "[enemy-catalog][catalog-cache]") {
  const WorkshopRecipeRoot root;
  WriteEnemies(root);
  auto database = EnemyDatabase(root);
  static_cast<void>(EnemiesFromDatabase(database));
  Publish(database);
  const auto cached = EnemyDatabase(root);
  CHECK(cached.CacheHit());
  const auto names_missing =
      content::EnemyCatalog::Load(cached, EnemyDependencies(), {}, SpeciesBody);
  if (names_missing) FAIL("Cached enemy accepted missing name");
  CHECK(names_missing.error().contains("name"));
  const auto body_missing = content::EnemyCatalog::Load(
      cached, EnemyDependencies(), SpeciesNames(),
      [](std::string_view) -> std::expected<std::size_t, std::string> {
        return std::unexpected("body dependency deleted");
      });
  if (body_missing) FAIL("Cached enemy accepted missing body");
  CHECK(body_missing.error().contains("body dependency deleted"));
}

TEST_CASE("Enemy equipment binding retains zero-chance absent slots",
          "[enemy-equipment-binding]") {
  const auto equipment = Assemblies();
  const auto plans = BodyPlans();
  const auto loadouts = AssemblyLoadouts(equipment);
  const auto loot_catalog = LootCatalog();
  auto loadout = Loadout(loadouts, "loadout.training");
  auto loot = LootDefinition(loot_catalog, "loot.training");
  CHECK(equipment
            .ValidateEnemyBinding(loadout, BodyPlan(plans, "bodyplan.training"),
                                  loot)
            .has_value());
  loadout.weapon.reset();
  loadout.shield.reset();
  loadout.accessory.reset();
  loadout.armor.clear();
  for (auto& roll : loot.rolls) roll.chance.numerator = 0;
  CHECK(equipment
            .ValidateEnemyBinding(loadout, BodyPlan(plans, "bodyplan.training"),
                                  loot)
            .has_value());
}

TEST_CASE(
    "Enemy binding refuses positive drops from each absent equipment family",
    "[enemy-equipment-binding]") {
  const auto source = GENERATE(
      content::EnemyLootSource::kWeapon, content::EnemyLootSource::kShield,
      content::EnemyLootSource::kAccessory, content::EnemyLootSource::kArmor);
  const auto equipment = Assemblies();
  const auto plans = BodyPlans();
  const auto loot_catalog = LootCatalog();
  auto loot = LootDefinition(loot_catalog, "loot.training");
  for (auto& roll : loot.rolls) {
    roll.chance.numerator = roll.source == source ? 1 : 0;
  }
  const content::LoadoutDefinition empty{.id = "loadout.empty",
                                         .weapon = {},
                                         .shield = {},
                                         .accessory = {},
                                         .armor = {},
                                         .unarmed_name = {}};
  const auto refused = equipment.ValidateEnemyBinding(
      empty, BodyPlan(plans, "bodyplan.training"), loot);
  if (refused) FAIL("Positive absent-equipment drop was accepted");
  CHECK(refused.error().contains("positive drop chance from absent equipment"));
  CHECK(refused.error().contains("loot.training"));
}

TEST_CASE("Enemy binding validates loadout and zero-chance loot body parts",
          "[enemy-equipment-binding]") {
  const bool invalid_armor_binding = GENERATE(false, true);
  const auto equipment = Assemblies();
  const auto plans = BodyPlans();
  const auto loadouts = AssemblyLoadouts(equipment);
  const auto loot_catalog = LootCatalog();
  auto loadout = Loadout(loadouts, "loadout.training");
  auto loot = LootDefinition(loot_catalog, "loot.training");
  if (invalid_armor_binding) {
    loadout.armor.front().part = "missing-part";
  } else {
    loot.rolls.back().limb = "missing-part";
  }
  loot.rolls.back().chance.numerator = 0;
  const auto refused = equipment.ValidateEnemyBinding(
      loadout, BodyPlan(plans, "bodyplan.training"), loot);
  if (refused) FAIL("Unknown loot part was accepted");
  CHECK(refused.error().contains("missing-part"));
  CHECK(refused.error().contains("bodyplan.training"));
}

TEST_CASE("Blade-only cinematic equipment requires a zero weapon-drop chance",
          "[enemy-equipment-binding]") {
  auto texts = AssemblyFixture();
  texts[0] += "weapon.cinematic,weapon.training,,none,none,none\n";
  const auto equipment = Assemblies(texts);
  const auto plans = BodyPlans();
  const auto loadouts = AssemblyLoadouts(equipment, "weapon.cinematic");
  const auto loot_catalog = LootCatalog();
  auto loot = LootDefinition(loot_catalog, "loot.training");
  const auto& loadout = Loadout(loadouts, "loadout.training");
  const auto& plan = BodyPlan(plans, "bodyplan.training");
  const auto refused = equipment.ValidateEnemyBinding(loadout, plan, loot);
  if (refused) FAIL("Dropping blade-only weapon was accepted");
  CHECK(refused.error().contains("blade-only weapon"));
  loot.rolls.front().chance.numerator = 0;
  CHECK(equipment.ValidateEnemyBinding(loadout, plan, loot).has_value());
}

TEST_CASE("Enemy binding refuses stale loadouts against replacement equipment",
          "[enemy-equipment-binding]") {
  const auto original = Assemblies();
  const auto loadouts = AssemblyLoadouts(original);
  auto texts = AssemblyFixture();
  texts[0].replace(texts[0].find("weapon.training"),
                   std::string_view("weapon.training").size(), "weapon.other");
  const auto replacement = Assemblies(texts);
  const auto plans = BodyPlans();
  const auto loot_catalog = LootCatalog();
  const auto refused = replacement.ValidateEnemyBinding(
      Loadout(loadouts, "loadout.training"),
      BodyPlan(plans, "bodyplan.training"),
      LootDefinition(loot_catalog, "loot.empty"));
  if (refused) FAIL("Stale loadout was accepted without loot rolls");
  CHECK(refused.error().contains("weapon.training"));
  CHECK(refused.error().contains("loadout.training"));
}

TEST_CASE(
    "Weapon and shield assemblies own resolved components and ordered sockets",
    "[equipment-template-catalog]") {
  const auto catalog = Assemblies();
  const auto& weapon = AssembledWeapon(catalog);
  CHECK(catalog.Components().Blade(weapon.blade) != nullptr);
  CHECK(weapon.name == "text.weapon.training");
  if (!weapon.grip || weapon.gems.size() != 3) {
    FAIL("Incomplete weapon assembly");
  }
  CHECK(catalog.Components().Grip(*weapon.grip) != nullptr);
  CHECK_FALSE(weapon.gems[1]);
  CHECK(weapon.gems[0] == weapon.gems[2]);
  const auto* shield = catalog.Shield(AssemblyRef(
      catalog, content::LoadoutEquipmentKind::kShield, "shield.training"));
  if (shield == nullptr) FAIL("Invalid shield reference");
  CHECK(catalog.ArmorTemplates().Get(shield->base) != nullptr);
  CHECK(shield->gems == weapon.gems);
}

TEST_CASE(
    "Assembly inheritance replaces whole socket arrays and clears optional "
    "references",
    "[equipment-template-catalog][catalog-inheritance]") {
  auto texts = AssemblyFixture();
  texts[0] +=
      "weapon.child,weapon.training,,,,gems.replacement\n"
      "weapon.empty,weapon.training,,,,gems.empty\n"
      "weapon.cinematic,weapon.child,,none,none,none\n";
  texts[1] += "shield.child,shield.training,,none\n";
  const auto catalog = Assemblies(texts);
  CHECK(AssembledWeapon(catalog).gems.size() == 3);
  CHECK(AssembledWeapon(catalog, "weapon.child").gems.size() == 1);
  CHECK(AssembledWeapon(catalog, "weapon.empty").gems.empty());
  const auto& cinematic = AssembledWeapon(catalog, "weapon.cinematic");
  CHECK_FALSE(cinematic.grip);
  CHECK_FALSE(cinematic.name);
  CHECK(cinematic.gems.empty());
  const auto* shield = catalog.Shield(AssemblyRef(
      catalog, content::LoadoutEquipmentKind::kShield, "shield.child"));
  if (shield == nullptr) FAIL("Missing inherited shield");
  CHECK(shield->gems.empty());
}

TEST_CASE("Assembly validation rejects incompatible grips and excess sockets",
          "[equipment-template-catalog]") {
  ComponentFixture components;
  components.Set(1, "category", "crossbow-grip");
  const auto incompatible = ParseAssemblies(AssemblyFixture(), components);
  if (incompatible) FAIL("Incompatible grip was accepted");
  CHECK(incompatible.error().contains("incompatible blade and grip"));
  components.Set(1, "category", "short-grip");
  components.Set(1, "gem_capacity", "2");
  const auto excess = ParseAssemblies(AssemblyFixture(), components);
  if (excess) FAIL("Excess sockets were accepted");
  CHECK(excess.error().contains("socket array exceeds"));
}

TEST_CASE(
    "Socket arrays reject missing owners gems duplicates and gaps without "
    "allocating gaps",
    "[equipment-template-catalog]") {
  const auto [rows, column] = GENERATE(table<std::string, std::string>({
      {"socket.a,missing,0,gem.training\n", "set"},
      {"socket.a,gems.training,0,gem.missing\n", "gem"},
      {"socket.a,gems.training,0,\n", "gem"},
      {"socket.a,gems.training,4294967295,gem.training\n", "socket"},
      {"socket.a,gems.training,0,none\nsocket.b,gems.training,0,none\n",
       "socket"},
  }));
  auto texts = AssemblyFixture();
  texts[3] = "id,set,socket,gem\n" + rows;
  const auto parsed = ParseAssemblies(texts);
  if (parsed) FAIL("Malformed socket array was accepted");
  CHECK(parsed.error().contains(column));
}

TEST_CASE(
    "Assemblies require complete typed dependencies and valid inheritance",
    "[equipment-template-catalog]") {
  const auto [table_index, rows,
              column] = GENERATE(table<std::size_t, std::string, std::string>({
      {0, "weapon.training,,,grip.training,,none\n", "blade"},
      {0, "weapon.training,,blade.training,grip.deleted,,none\n", "grip"},
      {0, "weapon.training,,blade.training,grip.training,text.deleted,none\n",
       "name"},
      {0, "weapon.training,,blade.training,grip.training,,gems.deleted\n",
       "gems"},
      {0,
       "weapon.training,weapon.training,blade.training,grip.training,,none\n",
       "cycle"},
      {1, "shield.training,,armor.training,none\n", "base"},
      {1, "shield.training,shield.missing,,none\n", "extends"},
  }));
  auto texts = AssemblyFixture();
  const auto header_end = texts[table_index].find('\n') + 1;
  texts[table_index] = texts[table_index].substr(0, header_end) + rows;
  const auto parsed = ParseAssemblies(texts);
  if (parsed) FAIL("Invalid assembly was accepted");
  CHECK(parsed.error().contains(column));
}

TEST_CASE(
    "Equipment resolver connects real assembly and armor catalogs to loadouts",
    "[equipment-template-catalog][loadout-catalog]") {
  const auto equipment = Assemblies();
  const auto loadouts = AssemblyLoadouts(equipment);
  CHECK(loadouts.Find("loadout.training").has_value());
  CHECK_FALSE(equipment.Validate(content::LoadoutEquipmentKind::kArmor,
                                 "accessory.training"));
  CHECK_FALSE(equipment.Validate(content::LoadoutEquipmentKind::kAccessory,
                                 "armor.training"));
  CHECK_FALSE(equipment.Validate(content::LoadoutEquipmentKind::kShield,
                                 "shield.base"));
}

TEST_CASE("Assembly handles and component ownership survive catalog copies",
          "[equipment-template-catalog]") {
  const auto catalog = Assemblies();
  const auto copy = catalog;
  const auto other = Assemblies();
  const auto ref = AssemblyRef(catalog, content::LoadoutEquipmentKind::kWeapon,
                               "weapon.training");
  CHECK(other.Weapon(ref) == nullptr);
  CHECK(copy.Weapon(ref) != nullptr);
  CHECK(copy.Shield(ref) == nullptr);
  CHECK(copy.Armor(ref) == nullptr);
  CHECK(copy.Components().Blade(AssembledWeapon(copy).blade) != nullptr);
}

TEST_CASE(
    "Layered equipment graphs retain snapshots and revalidate cached text",
    "[equipment-template-catalog][catalog-cache][catalog-layers]") {
  WorkshopRecipeRoot root;
  WriteAssemblies(root, AssemblyFixture());
  const auto database = AssemblyDatabase(root);
  const auto original = AssembliesFromDatabase(database);
  Publish(database);
  const auto cached = AssemblyDatabase(root);
  CHECK(cached.CacheHit());
  const auto refused = content::EquipmentTemplateCatalog::Load(
      cached, ComponentsFromDatabase(cached),
      ArmorTemplatesFromDatabase(cached), {});
  if (refused) FAIL("Deleted name was accepted");
  CHECK(refused.error().contains("text.weapon.training"));
  Layers(root);
  Write(root.Root() / "mod" / "catalogs" / "items" / "weapon-loadouts.csv",
        "id,gems\nweapon.training,none\n");
  const auto patched = AssembliesFromDatabase(AssemblyDatabase(root));
  CHECK(AssembledWeapon(patched).gems.empty());
  CHECK(AssembledWeapon(original).gems.size() == 3);
}

TEST_CASE("Blade templates separate appearance and retain wide field units",
          "[weapon-component-catalog]") {
  const auto catalog = Components(ComponentFixture{});
  const auto& blade = ComponentBlade(catalog);
  const auto* item = catalog.Items().Get(blade.item);
  if (item == nullptr) FAIL("Unowned blade item reference");
  CHECK(item->id == "blade.training");
  CHECK(blade.model == "model.training-blade");
  CHECK(blade.material == "material.iron");
  CHECK(blade.durability == content::EquipmentDurability{70000, 90000, 5, 15});
  CHECK(blade.range == content::EquipmentRange{400, 300, 200, 1, 31});
  CHECK(blade.recovery_delay == 600);
}

TEST_CASE("Equipment templates resolve native material appearances by identity",
          "[weapon-component-catalog][native-materials]") {
  ComponentFixture fixture;
  fixture.Set(0, "material", "material.mithril");
  auto materials = ArmorMaterials();
  materials.push_back({.id = "material.mithril",
                       .legacy_id = std::nullopt,
                       .name = "Mithril",
                       .appearance = "material.silver"});
  std::vector<std::string> appearances;
  const auto catalog = content::WeaponComponentCatalog::Parse(
      fixture.Text(0), fixture.Text(1), fixture.Text(2), ComponentItems(),
      materials, [&](std::string_view model, std::string_view appearance) {
        appearances.emplace_back(appearance);
        return ComponentAppearance(model, appearance);
      });
  if (!catalog) FAIL(catalog.error());
  CHECK(ComponentBlade(*catalog).material == "material.mithril");
  CHECK(appearances == std::vector<std::string>{"material.silver"});
  const auto* material = catalog->Items().Material("material.mithril");
  if (material == nullptr) FAIL("material snapshot was not retained");
  CHECK(material->name == "Mithril");
  CHECK_FALSE(material->legacy_id);
}

TEST_CASE("Blade templates preserve named attack fields and signed ratings",
          "[weapon-component-catalog]") {
  const auto catalog = Components(ComponentFixture{});
  const auto& blade = ComponentBlade(catalog);
  CHECK(blade.attributes == content::EquipmentAttributes{450, -320, 130});
  CHECK(blade.category == 2);
  CHECK(blade.damage_type == 2);
  CHECK(blade.cost_type == 2);
  CHECK(blade.cost == 500);
  CHECK(blade.classes[5] == -800);
  CHECK(blade.affinities[6] == 900);
}

TEST_CASE("Grip and gem templates preserve their distinct complete payloads",
          "[weapon-component-catalog]") {
  const auto catalog = Components(ComponentFixture{});
  const auto* grip = catalog.Grip(ComponentRef(
      catalog, content::WeaponComponentKind::kGrip, "grip.training"));
  const auto* gem = catalog.Gem(ComponentRef(
      catalog, content::WeaponComponentKind::kGem, "gem.training"));
  if (grip == nullptr || gem == nullptr) FAIL("Invalid component reference");
  CHECK(grip->attributes == content::EquipmentAttributes{450, -320, 130});
  CHECK(grip->category == 1);
  CHECK(grip->gem_capacity == 5);
  CHECK(grip->types[2] == -700);
  CHECK(gem->attributes == content::EquipmentAttributes{450, -320, 130});
  CHECK(gem->effect == 21);
  CHECK(gem->classes[4] == 800);
  CHECK(gem->affinities[5] == -900);
}

TEST_CASE("Every component family expands inherited zero and named overrides",
          "[weapon-component-catalog][catalog-inheritance]") {
  ComponentFixture fixture;
  for (std::size_t table = 0; table < fixture.tables.size(); ++table) {
    ArmorCells child(fixture.tables[table][0].size());
    child[0] = "component.child";
    child[1] = fixture.tables[table][0][0];
    fixture.tables[table].insert(fixture.tables[table].begin(),
                                 std::move(child));
    fixture.Set(table, "strength", "0");
  }
  fixture.Set(0, "material", "material.silver");
  fixture.Set(2, "effect", "none");
  const auto catalog = Components(fixture);
  CHECK(ComponentBlade(catalog, "component.child").attributes.strength == 0);
  CHECK(ComponentBlade(catalog, "component.child").material ==
        "material.silver");
  CHECK(ComponentBlade(catalog).attributes.strength == 450);
  const auto* gem = catalog.Gem(ComponentRef(
      catalog, content::WeaponComponentKind::kGem, "component.child"));
  const auto* grip = catalog.Grip(ComponentRef(
      catalog, content::WeaponComponentKind::kGrip, "component.child"));
  if (gem == nullptr || grip == nullptr) FAIL("Missing inherited component");
  CHECK(gem->effect == 0);
  CHECK(grip->attributes.strength == 0);
}

TEST_CASE("Component templates reject incomplete and invalid typed values",
          "[weapon-component-catalog]") {
  const auto [table_index, column, value] =
      GENERATE(table<std::size_t, std::string, std::string>(
          {{0, "model", ""},
           {0, "material", "material.missing"},
           {0, "current_dp", "90001"},
           {0, "current_pp", "16"},
           {0, "cost_type", "none"},
           {0, "attack_pitch", "32"},
           {0, "strength", "2147483648"},
           {0, "range_x", "-1"},
           {1, "category", "sword"},
           {1, "gem_capacity", ""},
           {2, "effect", "20"},
           {2, "affinity_dark", ""}}));
  ComponentFixture fixture;
  fixture.Set(table_index, column, value);
  const auto parsed = fixture.Parse();
  if (parsed) FAIL("Invalid component was accepted");
  CHECK(parsed.error().contains(column == "cost_type" ? "cost" : column));
}

TEST_CASE("Component references resolve against the current matching item kind",
          "[weapon-component-catalog]") {
  const auto table = GENERATE(std::size_t{0}, std::size_t{1}, std::size_t{2});
  ComponentFixture fixture;
  fixture.Set(table, "item", table == 0 ? "grip.training" : "blade.training");
  CHECK_FALSE(fixture.Parse());
  fixture.Set(table, "item", "item.deleted");
  const auto missing = fixture.Parse();
  if (missing) FAIL("Deleted item was accepted");
  CHECK(missing.error().contains("item"));
}

TEST_CASE("Blade appearance validation is required and reused only per pair",
          "[weapon-component-catalog]") {
  ComponentFixture fixture;
  auto duplicate = fixture.tables[0][0];
  duplicate[0] = "blade.other";
  fixture.tables[0].push_back(std::move(duplicate));
  std::size_t calls = 0;
  const auto valid =
      fixture.Parse([&](std::string_view,
                        std::string_view) -> std::expected<void, std::string> {
        ++calls;
        return {};
      });
  CHECK(valid.has_value());
  CHECK(calls == 1);
  CHECK_FALSE(fixture.Parse({}));
  fixture.Set(0, "model", "model.deleted");
  CHECK_FALSE(fixture.Parse());
  fixture.tables[0].clear();
  CHECK(fixture.Parse({}).has_value());
}

TEST_CASE("Component handles reject foreign owners and wrong families",
          "[weapon-component-catalog]") {
  const auto catalog = Components(ComponentFixture{});
  const auto other = Components(ComponentFixture{});
  const auto ref = ComponentRef(catalog, content::WeaponComponentKind::kBlade,
                                "blade.training");
  CHECK(other.Blade(ref) == nullptr);
  CHECK(catalog.Grip(ref) == nullptr);
  CHECK(catalog.Gem(ref) == nullptr);
  CHECK(catalog.Blade({}) == nullptr);
  CHECK_FALSE(
      catalog.Find(content::WeaponComponentKind::kGem, "blade.training"));
}

TEST_CASE("Component cache hits revalidate their appearance dependencies",
          "[weapon-component-catalog][catalog-cache]") {
  WorkshopRecipeRoot root;
  WriteComponents(root, ComponentFixture{});
  const auto database = ComponentDatabase(root);
  ComponentsFromDatabase(database);
  Publish(database);
  const auto cached = ComponentDatabase(root);
  CHECK(cached.CacheHit());
  const auto refused = content::WeaponComponentCatalog::Load(
      cached, ComponentItems(), ArmorMaterials(),
      [](std::string_view,
         std::string_view) -> std::expected<void, std::string> {
        return std::unexpected("palette dependency was deleted");
      });
  if (refused) FAIL("Stale blade appearance was accepted");
  CHECK(refused.error().contains("palette dependency was deleted"));
}

TEST_CASE("Component layers preserve earlier typed snapshots",
          "[weapon-component-catalog][catalog-layers][catalog-cache]") {
  WorkshopRecipeRoot root;
  WriteComponents(root, ComponentFixture{});
  const auto database = ComponentDatabase(root);
  const auto original = ComponentsFromDatabase(database);
  Publish(database);
  Layers(root);
  Write(root.Root() / "mod" / "catalogs" / "items" / "blade-loadouts.csv",
        "id,strength\nblade.training,0\n");
  const auto changed = ComponentDatabase(root);
  CHECK_FALSE(changed.CacheHit());
  const auto patched = ComponentsFromDatabase(changed);
  CHECK(ComponentBlade(patched).attributes.strength == 0);
  CHECK(ComponentBlade(original).attributes.strength == 450);
}

TEST_CASE(
    "Armor templates retain wide initial values and semantic item identity",
    "[armor-template-catalog]") {
  const std::array rows{ArmorTemplateCells()};
  const auto catalog = ArmorTemplates(rows);
  const auto& definition = ArmorTemplate(catalog, "armor.training");
  const auto* item = catalog.Items().Get(definition.item);
  if (item == nullptr) FAIL("Unowned item reference");
  CHECK(item->id == "armor.helm");
  CHECK(definition.category == 2);
  CHECK(definition.durability.dp == 70000);
  CHECK(definition.durability.max_dp == 90000);
  CHECK(definition.durability.pp == 7);
  CHECK(definition.durability.max_pp == 12);
}

TEST_CASE("Armor templates preserve signed attributes and rating widths",
          "[armor-template-catalog]") {
  const std::array rows{ArmorTemplateCells()};
  const auto catalog = ArmorTemplates(rows);
  const auto& definition = ArmorTemplate(catalog, "armor.training");
  CHECK(definition.attributes == content::EquipmentAttributes{400, -350, 125});
  CHECK(definition.types.at(2) == -1000);
  CHECK(definition.classes.at(4) == 800);
  CHECK(definition.affinities.at(6) == -900);
}

TEST_CASE("Armor templates inherit complete values and retain explicit zero",
          "[armor-template-catalog][catalog-inheritance]") {
  auto child = ArmorCells(content::ArmorTemplateTableSpec().columns.size());
  SetArmorCell(child, "id", "armor.child");
  SetArmorCell(child, "extends", "armor.training");
  SetArmorCell(child, "strength", "0");
  SetArmorCell(child, "material", "material.wood");
  SetArmorCell(child, "item", "accessory.charm");
  const std::array rows{child, ArmorTemplateCells()};
  const auto catalog = ArmorTemplates(rows);
  const auto& definition = ArmorTemplate(catalog, "armor.child");
  CHECK(definition.attributes.strength == 0);
  CHECK(definition.durability.dp == 70000);
  CHECK(definition.material == "material.wood");
  CHECK(definition.category == 7);
  CHECK_FALSE(definition.model);
  CHECK(ArmorTemplate(catalog, "armor.training").attributes.strength == 400);
}

TEST_CASE("Armor templates reject incomplete or incompatible payloads",
          "[armor-template-catalog]") {
  auto row = ArmorTemplateCells();
  SECTION("Required final field") { SetArmorCell(row, "strength", ""); }
  SECTION("Negative durability") { SetArmorCell(row, "current_dp", "-1"); }
  SECTION("DP above maximum") { SetArmorCell(row, "current_dp", "90001"); }
  SECTION("PP above maximum") { SetArmorCell(row, "current_pp", "13"); }
  SECTION("Wrong item kind") { SetArmorCell(row, "item", "blade.training"); }
  SECTION("Missing item") { SetArmorCell(row, "item", "armor.missing"); }
  SECTION("Missing material") {
    SetArmorCell(row, "material", "material.missing");
  }
  SECTION("Non-shield model") {
    SetArmorCell(row, "model", "model.training-shield");
  }
  SECTION("Non-shield sockets") { SetArmorCell(row, "gem_capacity", "1"); }
  const std::array rows{row};
  const auto refused = content::ArmorTemplateCatalog::Parse(
      ArmorTemplateText(rows), ArmorItems(), ArmorMaterials(), ArmorAppearance);
  if (refused) FAIL("Invalid armor payload was accepted");
  CHECK(refused.error().contains("armor-loadouts.csv:"));
}

TEST_CASE(
    "Shield bases require independently validated model and material bindings",
    "[armor-template-catalog]") {
  auto row = ShieldTemplateCells();
  SetArmorCell(row, "gem_capacity", "5");
  std::array rows{row, row, row};
  SetArmorCell(rows[1], "id", "armor.copy");
  SetArmorCell(rows[2], "id", "armor.silver");
  SetArmorCell(rows[2], "material", "material.silver");
  int resolutions = 0;
  const auto catalog = content::ArmorTemplateCatalog::Parse(
      ArmorTemplateText(rows), ArmorItems(), ArmorMaterials(),
      [&](std::string_view model, std::string_view material) {
        ++resolutions;
        return ArmorAppearance(model, material);
      });
  if (!catalog) FAIL(catalog.error());
  CHECK(resolutions == 2);
  const auto& definition = ArmorTemplate(*catalog, "armor.training");
  CHECK(definition.model == "model.training-shield");
  CHECK(definition.category == 1);
  CHECK(definition.gem_capacity == 5);
  CHECK(definition.attributes.strength == 400);
}

TEST_CASE("Shield bases refuse absent and broken appearance producers",
          "[armor-template-catalog]") {
  auto row = ArmorTemplateCells();
  SetArmorCell(row, "item", "shield.round");
  content::EquipmentAppearanceResolver resolve = ArmorAppearance;
  SECTION("Absent model") {}
  SECTION("Missing model") { SetArmorCell(row, "model", "model.missing"); }
  SECTION("Missing resolver") {
    SetArmorCell(row, "model", "model.training-shield");
    resolve = {};
  }
  const std::array rows{row};
  const auto refused = content::ArmorTemplateCatalog::Parse(
      ArmorTemplateText(rows), ArmorItems(), ArmorMaterials(), resolve);
  if (refused) FAIL("Invalid shield appearance was accepted");
  CHECK(refused.error().contains("column 'model'"));
}

TEST_CASE("Armor templates use catalog-owned item and template references",
          "[armor-template-catalog]") {
  const std::array rows{ArmorTemplateCells()};
  const auto catalog = ArmorTemplates(rows);
  const auto ref = catalog.Find("armor.training");
  if (!ref) FAIL("Missing armor template");
  CHECK(catalog.Get(*ref) != nullptr);
  CHECK(ArmorTemplates(rows).Get(*ref) == nullptr);
  CHECK(catalog.Get({}) == nullptr);
  CHECK_FALSE(catalog.Find("armor.missing"));
  CHECK(ArmorItems().Get(ArmorTemplate(catalog, "armor.training").item) ==
        nullptr);
}

TEST_CASE("Armor payloads revalidate cache-hit appearance dependencies",
          "[armor-template-catalog][catalog-cache]") {
  WorkshopRecipeRoot root;
  const std::array rows{ShieldTemplateCells()};
  WriteArmorTemplates(root, rows);
  const auto database = ArmorDatabase(root);
  ArmorTemplatesFromDatabase(database);
  Publish(database);
  const auto cached = ArmorDatabase(root);
  CHECK(cached.CacheHit());
  const auto refused = content::ArmorTemplateCatalog::Load(
      cached, ArmorItems(), ArmorMaterials(),
      [](std::string_view,
         std::string_view) -> std::expected<void, std::string> {
        return std::unexpected("palette dependency was deleted");
      });
  if (refused) FAIL("Stale appearance was accepted");
  CHECK(refused.error().contains("palette dependency was deleted"));
}

TEST_CASE("Armor payload layers retain independent typed snapshots",
          "[armor-template-catalog][catalog-layers][catalog-cache]") {
  WorkshopRecipeRoot root;
  const std::array rows{ShieldTemplateCells()};
  WriteArmorTemplates(root, rows);
  const auto database = ArmorDatabase(root);
  const auto original = ArmorTemplatesFromDatabase(database);
  Publish(database);
  Layers(root);
  Write(root.Root() / "mod" /
            VS::Platform::Utf8Path(content::kArmorTemplatesPath),
        "id,strength\narmor.training,0\n");
  const auto changed = ArmorDatabase(root);
  CHECK_FALSE(changed.CacheHit());
  const auto patched = ArmorTemplatesFromDatabase(changed);
  CHECK(ArmorTemplate(patched, "armor.training").attributes.strength == 0);
  CHECK(ArmorTemplate(original, "armor.training").attributes.strength == 400);
}

TEST_CASE("Loadouts inherit scalars and merge named armor maps",
          "[loadout-catalog][catalog-inheritance]") {
  const auto catalog = Loadouts();
  const auto& base = Loadout(catalog, "loadout.base");
  const auto& child = Loadout(catalog, "loadout.child");
  const auto& grandchild = Loadout(catalog, "loadout.grandchild");
  CHECK(child.weapon == base.weapon);
  CHECK_FALSE(child.shield);
  CHECK(child.accessory == base.accessory);
  CHECK(child.armor == std::vector<content::LoadoutArmorBinding>{
                           {"head", "armor.crown"}, {"legs", "armor.greaves"}});
  CHECK(base.armor == std::vector<content::LoadoutArmorBinding>{
                          {"body", "armor.coat"}, {"head", "armor.helm"}});
  CHECK_FALSE(grandchild.weapon);
  CHECK(grandchild.armor ==
        std::vector<content::LoadoutArmorBinding>{{"head", "armor.crown"}});
}

TEST_CASE("Loadouts can restore equipment after inherited removal",
          "[loadout-catalog]") {
  const auto catalog = Loadouts();
  const auto& rearmed = Loadout(catalog, "loadout.rearmed");
  const auto& bare = Loadout(catalog, "loadout.bare");
  CHECK(rearmed.weapon == "weapon.training");
  CHECK(rearmed.shield == "shield.training");
  CHECK_FALSE(rearmed.accessory);
  CHECK(rearmed.armor.size() == 2);
  CHECK_FALSE(bare.weapon);
  CHECK_FALSE(bare.shield);
  CHECK_FALSE(bare.accessory);
  CHECK(bare.armor.empty());
}

TEST_CASE("Loadout references and equipment validation are catalog scoped",
          "[loadout-catalog]") {
  int resolutions = 0;
  auto catalog =
      content::LoadoutCatalog::Parse(kLoadoutRows, kArmorRows,
                                     [&](auto kind, std::string_view id) {
                                       ++resolutions;
                                       return LoadoutEquipment(kind, id);
                                     },
                                     {});
  if (!catalog) FAIL(catalog.error());
  CHECK(resolutions == 7);
  const auto reference = catalog->Find("loadout.base");
  if (!reference) FAIL("Missing loadout");
  CHECK(catalog->Get(*reference) != nullptr);
  CHECK(Loadouts().Get(*reference) == nullptr);
  CHECK(catalog->Get({}) == nullptr);
  CHECK_FALSE(catalog->Find("loadout.missing"));
  CHECK_FALSE(content::LoadoutCatalog::Parse(kLoadoutRows, kArmorRows, {}, {}));
}

TEST_CASE("Loadouts reject invalid inheritance and armor ownership",
          "[loadout-catalog]") {
  std::string loadouts(kLoadoutRows);
  std::string armor(kArmorRows);
  SECTION("Cycle") { loadouts += "loadout.loop,loadout.loop,,,,\n"; }
  SECTION("Missing parent") {
    loadouts += "loadout.orphan,loadout.missing,,,,\n";
  }
  SECTION("Duplicate identity") { loadouts += "loadout.bare,,,,,\n"; }
  SECTION("Duplicate semantic part") {
    armor += "binding.duplicate,loadout.child,head,armor.helm\n";
  }
  SECTION("Missing armor owner") {
    armor += "binding.orphan,loadout.missing,head,armor.helm\n";
  }
  const auto refused =
      content::LoadoutCatalog::Parse(loadouts, armor, LoadoutEquipment, {});
  if (refused) FAIL("Invalid loadout composition was accepted");
  CHECK(refused.error().contains(".csv:"));
}

TEST_CASE("Loadouts validate equipment kinds with source diagnostics",
          "[loadout-catalog]") {
  const auto loadouts =
      GENERATE("loadout.bad,,weapon.missing,,,",
               "loadout.bad,,,weapon.training,,", "loadout.bad,,,,armor.helm,");
  const auto refused = content::LoadoutCatalog::Parse(
      std::string(kLoadoutRows) + loadouts + "\n", kArmorRows, LoadoutEquipment,
      {});
  if (refused) FAIL("Invalid equipment was accepted");
  CHECK(refused.error().contains("loadouts.csv:"));
  CHECK(refused.error().contains("missing template or wrong equipment kind"));
  const auto armor = content::LoadoutCatalog::Parse(
      kLoadoutRows,
      std::string(kArmorRows) + "binding.wrong,loadout.bare,head,armor.charm\n",
      LoadoutEquipment, {});
  CHECK_FALSE(armor);
}

TEST_CASE("Loadout armor binding checks semantic body parts without a slot cap",
          "[loadout-catalog]") {
  constexpr std::array kParts{"head", "body", "left-arm",  "right-arm",
                              "legs", "tail", "left-wing", "right-wing"};
  content::BodyPlanDefinition plan{.id = "bodyplan.synthetic", .parts = {}};
  std::string armor = "id,loadout,part,armor\n";
  for (const auto* part : kParts) {
    plan.parts.push_back(
        {.id = std::string("part.") + part,
         .part = part,
         .order = static_cast<std::uint32_t>(plan.parts.size()),
         .name = part});
    armor += std::string("binding.") + part + ",loadout.bare," + part +
             ",armor.helm\n";
  }
  const auto catalog =
      content::LoadoutCatalog::Parse(kLoadoutRows, armor, LoadoutEquipment, {});
  if (!catalog) FAIL(catalog.error());
  const auto& loadout = Loadout(*catalog, "loadout.bare");
  CHECK(loadout.armor.size() == kParts.size());
  CHECK(content::ValidateLoadoutBodyPlan(loadout, plan));
  plan.parts.pop_back();
  const auto refused = content::ValidateLoadoutBodyPlan(loadout, plan);
  if (refused) FAIL("Missing body part was accepted");
  CHECK(refused.error().contains("right-wing"));
}

TEST_CASE("Loadout layers preserve inherited maps and independent snapshots",
          "[loadout-catalog][catalog-layers][catalog-cache]") {
  WorkshopRecipeRoot root;
  WriteLoadouts(root);
  const auto database = LoadLoadoutDatabase(root);
  const auto original = LoadoutsFromDatabase(database);
  Publish(database);
  const auto cached = LoadLoadoutDatabase(root);
  CHECK(cached.CacheHit());
  CHECK(Loadout(LoadoutsFromDatabase(cached), "loadout.child") ==
        Loadout(original, "loadout.child"));
  Layers(root);
  const auto patch =
      root.Root() / "mod" / VS::Platform::Utf8Path(content::kLoadoutArmorPath);
  Write(patch, "id,armor\nbinding.child.head,none\n");
  const auto cleared = LoadLoadoutDatabase(root);
  CHECK_FALSE(cleared.CacheHit());
  CHECK(Loadout(LoadoutsFromDatabase(cleared), "loadout.grandchild")
            .armor.empty());
  Write(patch, "id,_op\nbinding.child.head,remove\n");
  const auto restored = LoadoutsFromDatabase(LoadLoadoutDatabase(root));
  CHECK(Loadout(restored, "loadout.grandchild").armor ==
        std::vector<content::LoadoutArmorBinding>{{"head", "armor.helm"}});
  CHECK(Loadout(original, "loadout.grandchild").armor ==
        std::vector<content::LoadoutArmorBinding>{{"head", "armor.crown"}});
}

TEST_CASE("Loadouts revalidate equipment producers even on cache hits",
          "[loadout-catalog][catalog-cache]") {
  WorkshopRecipeRoot root;
  WriteLoadouts(root);
  const auto database = LoadLoadoutDatabase(root);
  Publish(database);
  const auto cached = LoadLoadoutDatabase(root);
  CHECK(cached.CacheHit());
  const auto refused = content::LoadoutCatalog::Load(
      cached,
      [](auto, std::string_view) -> std::expected<void, std::string> {
        return std::unexpected("equipment dependency was deleted");
      },
      {});
  if (refused) FAIL("Stale equipment producer was accepted");
  CHECK(refused.error().contains("equipment dependency was deleted"));
  CHECK(refused.error().contains(".csv:"));
}

TEST_CASE("Unarmed labels inherit and clear without creating equipment",
          "[loadout-catalog]") {
  const std::string rows =
      std::string(kLoadoutRows) +
      "loadout.unarmed,loadout.bare,,,,text.unarmed\n"
      "loadout.named-child,loadout.unarmed,,,,\n"
      "loadout.armed-child,loadout.unarmed,weapon.training,,,none\n";
  const auto catalog = content::LoadoutCatalog::Parse(
      rows, kArmorRows, LoadoutEquipment, UnarmedNames());
  if (!catalog) FAIL(catalog.error());
  const auto& child = Loadout(*catalog, "loadout.named-child");
  CHECK_FALSE(child.weapon);
  CHECK(child.unarmed_name == "text.unarmed");
  const auto& armed = Loadout(*catalog, "loadout.armed-child");
  CHECK(armed.weapon == "weapon.training");
  CHECK_FALSE(armed.unarmed_name);
}

TEST_CASE("Unarmed labels refuse absent text and equipped weapons",
          "[loadout-catalog]") {
  const auto parent = GENERATE("loadout.bare", "loadout.base");
  auto names = UnarmedNames();
  if (std::string_view(parent) == "loadout.bare") names.strings.clear();
  const auto catalog = content::LoadoutCatalog::Parse(
      std::string(kLoadoutRows) + "loadout.invalid," + parent +
          ",,,,text.unarmed\n",
      kArmorRows, LoadoutEquipment, names);
  if (catalog) FAIL("Invalid unarmed label accepted");
  CHECK(catalog.error().contains("column 'unarmed_name'"));
}

TEST_CASE("Cached loadouts revalidate unarmed labels",
          "[loadout-catalog][catalog-cache]") {
  WorkshopRecipeRoot root;
  WriteLoadouts(root);
  Write(root.Root() / VS::Platform::Utf8Path(content::kLoadoutsPath),
        std::string(kLoadoutRows) +
            "loadout.unarmed,loadout.bare,,,,text.unarmed\n");
  const auto database = LoadLoadoutDatabase(root);
  const auto names = UnarmedNames();
  REQUIRE(content::LoadoutCatalog::Load(database, LoadoutEquipment, names));
  Publish(database);
  const auto cached = LoadLoadoutDatabase(root);
  CHECK(cached.CacheHit());
  const auto refused =
      content::LoadoutCatalog::Load(cached, LoadoutEquipment, {});
  if (refused) FAIL("Deleted unarmed name accepted");
  CHECK(refused.error().contains("text.unarmed"));
  const auto loaded =
      content::LoadoutCatalog::Load(cached, LoadoutEquipment, names);
  if (!loaded) FAIL(loaded.error());
  CHECK(Loadout(*loaded, "loadout.unarmed").unarmed_name == "text.unarmed");
}

TEST_CASE("Explicit none references replace rather than inherit",
          "[catalog-none][catalog-inheritance]") {
  auto rows = content::ReadTable(kClearReferenceSpec, kClearRows,
                                 "reference-overrides.csv");
  if (!rows) FAIL(rows.error());
  const auto expanded =
      content::ExpandTableInheritance(kClearReferenceSpec, *rows);
  if (!expanded) FAIL(expanded.error());
  CHECK(expanded->at(1).cells.at(2) == "loot.training");
  CHECK(expanded->at(2).cells.at(2) == "none");
  CHECK(expanded->at(3).cells.at(2) == "none");
  CHECK(expanded->at(4).cells.at(2) == "loot.empty");
  CHECK(expanded->at(5).cells.at(2).empty());
  CHECK(rows->at(1).cells.at(2).empty());
}

TEST_CASE("Explicit none survives SQL NULL and cache reloads",
          "[catalog-none][catalog-cache]") {
  WorkshopRecipeRoot root;
  WriteClearReferences(root);
  const auto database = LoadClearReferences(root);
  CHECK(ClearReferenceRows(database, false).at(1).cells.at(2).empty());
  CHECK(ClearReferenceRows(database, false).at(2).cells.at(2) == "none");
  Publish(database);
  const auto cached = LoadClearReferences(root);
  CHECK(cached.CacheHit());
  CHECK(ClearReferenceRows(cached, true).at(3).cells.at(2) == "none");
  const auto path = root.Root() / ".cache" / "catalog.sqlite";
  CHECK(CacheInteger(path, R"(SELECT count(*) FROM "reference-overrides"
                             WHERE gear IS NULL)") == 4);
  CHECK(CacheInteger(path, R"(SELECT sum(__none_gear + __none_second +
                             __none_extends) FROM "reference-overrides")") ==
        3);
  CHECK(CacheInteger(path, "SELECT count(*) FROM pragma_foreign_key_check") ==
        0);
  CHECK(CacheInteger(path,
                     "SELECT count(*) FROM "
                     "pragma_foreign_key_list('reference-overrides')") == 4);
}

TEST_CASE(
    "Reference none syntax is opt-in and does not disable real references",
    "[catalog-none][catalog-layers]") {
  WorkshopRecipeRoot root;
  WriteClearReferences(root);
  const auto database = LoadClearReferences(root);
  Publish(database);
  const auto path = root.Root() / ".cache" / "catalog.sqlite";
  CHECK(CacheInteger(path, R"(SELECT count(*) FROM "reference-overrides"
                             WHERE extra='none')") == 1);
  Layers(root);
  SECTION("A nonexistent present reference is refused") {
    Write(root.Root() / "mod" / "reference-overrides.csv",
          "id,gear\nloadout.clear,loot.missing\n");
  }
  SECTION("An ordinary reference named none still needs a real target") {
    Write(root.Root() / "mod" / content::kEnemyLootPath,
          "id,_op\nnone,remove\n");
  }
  const auto refused =
      content::CatalogDatabase::Load(root.Root(), ClearReferenceSources());
  if (refused) FAIL("Dangling reference was accepted");
  CHECK(refused.error().contains("reference-overrides.csv"));
}

TEST_CASE("Layers can switch explicit removal back to inheritance",
          "[catalog-none][catalog-layers][catalog-cache]") {
  WorkshopRecipeRoot root;
  WriteClearReferences(root);
  Layers(root);
  const auto patch = root.Root() / "mod" / "reference-overrides.csv";
  Write(patch, "id,gear\nloadout.inherit,none\n");
  const auto removed = LoadClearReferences(root);
  CHECK(ClearReferenceRows(removed, true).at(1).cells.at(2) == "none");
  Publish(removed);
  const auto cached = LoadClearReferences(root);
  CHECK(cached.CacheHit());
  CHECK(ClearReferenceRows(cached, false).at(1).cells.at(2) == "none");
  Write(patch, "id,gear\nloadout.inherit,\n");
  const auto restored = LoadClearReferences(root);
  CHECK_FALSE(restored.CacheHit());
  CHECK(ClearReferenceRows(restored, true).at(1).cells.at(2) ==
        "loot.training");
  CHECK(ClearReferenceRows(removed, true).at(1).cells.at(2) == "none");
}

TEST_CASE("Explicit none requires an optional reference schema",
          "[catalog-none]") {
  auto columns = kClearReferenceColumns;
  SECTION("Required references cannot be cleared") {
    columns[2].optional = false;
  }
  SECTION("Text columns cannot opt in to reference syntax") {
    columns[2].type = content::ColumnType::kText;
  }
  auto spec = kClearReferenceSpec;
  spec.columns = columns;
  const auto rows =
      content::ReadTable(spec, kClearRows, "reference-overrides.csv");
  if (rows) FAIL("Invalid clearable column schema was accepted");
  CHECK(rows.error().contains("allow_none requires an optional reference"));
}

TEST_CASE("Corrupt explicit-none metadata cannot change authored references",
          "[catalog-none][catalog-cache]") {
  WorkshopRecipeRoot root;
  WriteClearReferences(root);
  const auto original = LoadClearReferences(root);
  Publish(original);
  const auto sql = GENERATE(
      R"(UPDATE "reference-overrides" SET __none_gear=2
         WHERE id='loadout.base')",
      R"(UPDATE "reference-overrides" SET __none_gear=1
         WHERE id='loadout.base')");
  EditCache(root.Root() / ".cache" / "catalog.sqlite",
            ("PRAGMA ignore_check_constraints=ON;" + std::string(sql)).c_str());
  const auto reloaded = LoadClearReferences(root);
  CHECK_FALSE(reloaded.CacheHit());
  CHECK(ClearReferenceRows(reloaded, true).at(0).cells.at(2) ==
        "loot.training");
  CHECK(ClearReferenceRows(reloaded, true).at(2).cells.at(2) == "none");
}

TEST_CASE(
    "Catalog external identities retain SQL foreign keys and own snapshots",
    "[catalog-identities][catalog-layers][catalog-cache]") {
  WorkshopRecipeRoot root;
  WriteAssetReferences(root);
  auto identities = AssetIdentities();
  const auto database = LoadAssetReferences(root, identities);
  identities.clear();
  CHECK(ReferencedArchetype(database) == "archetype.wolf");
  Publish(database);
  const auto cache = root.Root() / ".cache/catalog.sqlite";
  CHECK(CacheInteger(cache, "SELECT count(*) FROM archetypes") == 2);
  CHECK(CacheInteger(
            cache,
            "SELECT count(*) FROM pragma_foreign_key_list('enemy-assets') "
            "WHERE \"table\"='archetypes'") == 1);
  CHECK(CacheInteger(cache, "SELECT count(*) FROM pragma_foreign_key_check") ==
        0);
  const auto reloaded = LoadAssetReferences(root, AssetIdentities());
  CHECK(reloaded.CacheHit());
}

TEST_CASE(
    "Catalog identity fingerprints ignore ordering but detect new identities",
    "[catalog-identities][catalog-cache]") {
  WorkshopRecipeRoot root;
  WriteAssetReferences(root);
  auto identities = AssetIdentities();
  identities.push_back({"rooms", {"room.training"}});
  const auto database = LoadAssetReferences(root, identities);
  Publish(database);
  auto reordered = identities;
  std::swap(reordered[0].ids[0], reordered[0].ids[1]);
  std::swap(reordered[0], reordered[1]);
  CHECK(LoadAssetReferences(root, reordered).CacheHit());
  reordered[1].ids.push_back("archetype.new-native-variant");
  const auto changed = LoadAssetReferences(root, reordered);
  CHECK_FALSE(changed.CacheHit());
  CHECK(ReferencedArchetype(changed) == "archetype.wolf");
}

TEST_CASE("Deleting external identities cannot reuse a valid old catalog cache",
          "[catalog-identities][catalog-cache]") {
  WorkshopRecipeRoot root;
  WriteAssetReferences(root);
  const auto database = LoadAssetReferences(root, AssetIdentities());
  Publish(database);
  const std::array removed{
      content::CatalogIdentitySource{"archetypes", {"archetype.dragon"}}};
  const auto changed = content::CatalogDatabase::Load(
      root.Root(), AssetReferenceSources(), true, removed);
  if (changed) FAIL("A deleted referenced identity was accepted");
  CHECK(changed.error().contains("enemy-assets.csv:2: column 'archetype'"));
  CHECK(
      changed.error().contains("'archetype.wolf' names no row of archetypes"));
  CHECK(ReferencedArchetype(database) == "archetype.wolf");
  CHECK(LoadAssetReferences(root, AssetIdentities()).CacheHit());
}

TEST_CASE("External identity sets have one validated producer per table",
          "[catalog-identities]") {
  using Sets = std::vector<content::CatalogIdentitySource>;
  const auto identities =
      GENERATE(Sets{{"archetypes", {"archetype.wolf", "archetype.wolf"}}},
               Sets{{"archetypes", {"Archetype Invalid"}}},
               Sets{{"enemy-assets", {"archetype.wolf"}}},
               Sets{{"archetypes", {}}, {"archetypes", {}}},
               Sets{{"__catalog_cache", {}}}, Sets{{"sqlite_master", {}}},
               Sets{{"invalid table", {}}});
  WorkshopRecipeRoot root;
  WriteAssetReferences(root);
  const auto database = content::CatalogDatabase::Load(
      root.Root(), AssetReferenceSources(), true, identities);
  if (database) FAIL("Invalid external identities were accepted");
  CHECK(database.error().contains("catalog identities"));
}

TEST_CASE("Catalog layers can reference but cannot author external identities",
          "[catalog-identities][catalog-layers]") {
  WorkshopRecipeRoot root;
  WriteAssetReferences(root);
  Layers(root);
  SECTION("A valid reference can be changed by a mod") {
    Write(root.Root() / "mod/catalogs/enemy-assets.csv",
          "id,archetype\nenemy.wolf,archetype.dragon\n");
    const auto database = LoadAssetReferences(root, AssetIdentities());
    CHECK(ReferencedArchetype(database) == "archetype.dragon");
  }
  SECTION("A missing reference names the patch location") {
    Write(root.Root() / "mod/catalogs/enemy-assets.csv",
          "id,archetype\nenemy.wolf,archetype.missing\n");
    const auto database = content::CatalogDatabase::Load(
        root.Root(), AssetReferenceSources(), true, AssetIdentities());
    if (database) FAIL("An unknown patch reference was accepted");
    CHECK(database.error().contains("enemy-assets.csv:2: column 'archetype'"));
  }
  SECTION("External producers cannot be shadowed by another CSV table") {
    Write(root.Root() / "mod/catalogs/archetypes.csv", "id\narchetype.new\n");
    CHECK_FALSE(content::CatalogDatabase::Load(root.Root(),
                                               AssetReferenceSources(), true,
                                               AssetIdentities())
                    .has_value());
  }
}

TEST_CASE(
    "Species retain distinct identity despite shared names and source kinds",
    "[species-catalog]") {
  const auto catalog = Species();
  const auto& original = SpeciesDefinition(catalog, "species.training");
  const auto& split = SpeciesDefinition(catalog, "species.split");
  CHECK(catalog.Definitions().size() == 3);
  CHECK(original.name == split.name);
  CHECK(original.legacy_kind == 0);
  CHECK(original.legacy_kind == split.legacy_kind);
  CHECK(original.archetype != split.archetype);
  CHECK(original.enemy_class == content::EnemyClass::kBeast);
  CHECK(split.enemy_class == content::EnemyClass::kPhantom);
  CHECK_FALSE(
      SpeciesDefinition(catalog, "species.new").legacy_kind.has_value());
}

TEST_CASE("Species own resolved body plans and catalog-scoped references",
          "[species-catalog]") {
  const auto catalog = Species();
  const auto other = Species();
  const auto reference = catalog.Find("species.training");
  if (!reference) FAIL("Missing species");
  const auto& definition = SpeciesDefinition(catalog, "species.training");
  const auto* plan = catalog.BodyPlans().Get(definition.body_plan);
  if (plan == nullptr) FAIL("Resolved plan did not survive its input lifetime");
  CHECK(plan->id == "bodyplan.training");
  CHECK(plan->parts.at(2).bone == 257);
  CHECK(other.BodyPlans().Get(definition.body_plan) == nullptr);
  CHECK(other.Get(*reference) == nullptr);
  CHECK(catalog.Get({}) == nullptr);
  CHECK(catalog.Get({.index = 3, .catalog = reference->catalog}) == nullptr);
}

TEST_CASE("Species validate each shared archetype once per load",
          "[species-catalog]") {
  std::size_t calls = 0;
  const auto resolve = [&](std::string_view id) {
    ++calls;
    return SpeciesBody(id);
  };
  const auto catalog = content::SpeciesCatalog::Parse(
      std::string(kSpeciesHeader) + std::string(kSpeciesRows), BodyPlans(),
      resolve, SpeciesNames());
  if (!catalog) FAIL(catalog.error());
  CHECK(calls == 2);
  CHECK(catalog->Definitions().size() == 3);
}

TEST_CASE("Species reject unresolved references and unknown class names",
          "[species-catalog]") {
  const auto row = GENERATE(
      "species.bad,text.species.training,beast,bodyplan.absent,archetype."
      "training,\n",
      "species.bad,text.species.training,beast,bodyplan.training,archetype."
      "absent,\n",
      "species.bad,text.species.absent,beast,bodyplan.training,archetype."
      "training,\n",
      "species.bad,text.species.training,unknown,bodyplan.training,archetype."
      "training,\n",
      "species.bad,text.species.training,beast,bodyplan.training,archetype."
      "training,65536\n");
  const auto catalog =
      content::SpeciesCatalog::Parse(std::string(kSpeciesHeader) + row,
                                     BodyPlans(), SpeciesBody, SpeciesNames());
  if (catalog) FAIL("Invalid species was accepted");
  CHECK(catalog.error().contains("species.csv:2: column"));
}

TEST_CASE("Species reject incompatible bodies and propagate producer failures",
          "[species-catalog]") {
  content::SpeciesBodyResolver resolve;
  SECTION("A resolved body must contain every part's anchor") {
    resolve = [](std::string_view) -> std::expected<std::size_t, std::string> {
      return 257;
    };
  }
  SECTION("A stale producer must not become an empty or default body") {
    resolve = [](std::string_view) -> std::expected<std::size_t, std::string> {
      return std::unexpected("stale body model");
    };
  }
  const auto catalog = content::SpeciesCatalog::Parse(
      std::string(kSpeciesHeader) + std::string(kSpeciesRows), BodyPlans(),
      resolve, SpeciesNames());
  if (catalog) FAIL("Invalid body was accepted");
  CHECK(catalog.error().contains("species.csv:"));
  CHECK(catalog.error().contains("archetype.training"));
  CHECK((catalog.error().contains("bone 257") ||
         catalog.error().contains("stale body model")));
}

TEST_CASE("Species reject duplicate identities and an absent body producer",
          "[species-catalog]") {
  constexpr std::string_view kRow{
      "species.same,text.species.training,beast,bodyplan.training,archetype."
      "training,\n",
  };
  const auto duplicate = content::SpeciesCatalog::Parse(
      std::string(kSpeciesHeader) + std::string(kRow) + std::string(kRow),
      BodyPlans(), SpeciesBody, SpeciesNames());
  CHECK_FALSE(duplicate.has_value());
  const auto unconfigured = content::SpeciesCatalog::Parse(
      std::string(kSpeciesHeader) + std::string(kSpeciesRows), BodyPlans(), {},
      SpeciesNames());
  if (unconfigured) FAIL("Missing producer was accepted");
  CHECK(unconfigured.error() == "species: missing body resolver");
}

TEST_CASE(
    "Species layers resolve body plans and external identities from SQLite",
    "[species-catalog][catalog-layers][catalog-cache]") {
  WorkshopRecipeRoot root;
  WriteSpecies(root);
  Layers(root);
  Write(root.Root() / "mod" / content::kSpeciesPath,
        "id,class,archetype,legacy_kind\n"
        "species.training,evil,archetype.altered,\n");
  const auto database = LoadSpeciesDatabase(root);
  const auto catalog = SpeciesFromDatabase(database);
  const auto& definition = SpeciesDefinition(catalog, "species.training");
  CHECK(definition.enemy_class == content::EnemyClass::kEvil);
  CHECK(definition.archetype == "archetype.altered");
  CHECK_FALSE(definition.legacy_kind.has_value());
  Publish(database);
  const auto cached = LoadSpeciesDatabase(root);
  CHECK(cached.CacheHit());
  const auto reloaded = SpeciesFromDatabase(cached);
  CHECK(SpeciesDefinition(reloaded, "species.training").enemy_class ==
        definition.enemy_class);
}

TEST_CASE(
    "Species revalidate bodies and text even when the SQL cache is current",
    "[species-catalog][catalog-cache]") {
  WorkshopRecipeRoot root;
  WriteSpecies(root);
  const auto database = LoadSpeciesDatabase(root);
  const auto catalog = SpeciesFromDatabase(database);
  CHECK(catalog.Definitions().size() == 3);
  Publish(database);
  const auto cached = LoadSpeciesDatabase(root);
  CHECK(cached.CacheHit());
  SECTION("An archetype can retain its ID while its body changes") {
    const auto changed = content::SpeciesCatalog::Load(
        cached, BodyPlansFromDatabase(cached),
        [](std::string_view) -> std::expected<std::size_t, std::string> {
          return 257;
        },
        SpeciesNames());
    if (changed) FAIL("Incompatible updated body was accepted");
    CHECK(changed.error().contains("bone 257"));
  }
  SECTION("Deleted name text must not survive through cached rows") {
    const auto changed = content::SpeciesCatalog::Load(
        cached, BodyPlansFromDatabase(cached), SpeciesBody, {});
    if (changed) FAIL("Missing updated text was accepted");
    CHECK(changed.error().contains("column 'name'"));
  }
}

TEST_CASE("Species report patched binding failures at the authoring row",
          "[species-catalog][catalog-layers]") {
  WorkshopRecipeRoot root;
  WriteSpecies(root);
  Layers(root);
  Write(root.Root() / "mod" / content::kSpeciesPath,
        "id,name\nspecies.training,text.species.absent\n");
  const auto database = LoadSpeciesDatabase(root);
  const auto catalog = content::SpeciesCatalog::Load(
      database, BodyPlansFromDatabase(database), SpeciesBody, SpeciesNames());
  if (catalog) FAIL("Missing patched text was accepted");
  CHECK(catalog.error().contains("species.csv:2: column 'name'"));
  CHECK(catalog.error().contains("mod"));
}

TEST_CASE("Body plans retain ordered semantic parts and explicit root bindings",
          "[body-plan-catalog]") {
  const auto catalog = BodyPlans();
  const auto& plan = BodyPlan(catalog, "bodyplan.training");
  REQUIRE(plan.parts.size() == 3);
  CHECK(plan.parts[0].part == "core");
  CHECK(plan.parts[1].part == "sense");
  CHECK(plan.parts[1].name.empty());
  CHECK(plan.parts[1].bone == plan.parts[0].bone);
  CHECK(plan.parts[2].bone == 257);
  CHECK(BodyPlan(catalog, "bodyplan.empty").parts.empty());
}

TEST_CASE("Body-plan references and part lookup are catalog-owned",
          "[body-plan-catalog]") {
  const auto catalog = BodyPlans();
  const auto other = BodyPlans();
  const auto reference = catalog.Find("bodyplan.training");
  if (!reference) FAIL("Missing body plan");
  CHECK(catalog.FindPart(*reference, "sense") != nullptr);
  CHECK(catalog.FindPart(*reference, "absent") == nullptr);
  CHECK(other.FindPart(*reference, "sense") == nullptr);
  CHECK(other.Get(*reference) == nullptr);
  CHECK(catalog.Get({}) == nullptr);
  CHECK(catalog.Get({.index = 2, .catalog = reference->catalog}) == nullptr);
}

TEST_CASE("Body plans validate bindings against the selected skeleton",
          "[body-plan-catalog]") {
  const auto catalog = BodyPlans();
  const auto& plan = BodyPlan(catalog, "bodyplan.training");
  CHECK(content::ValidateBodyPlanSkeleton(plan, 258).has_value());
  const auto boundary = content::ValidateBodyPlanSkeleton(plan, 257);
  if (boundary) FAIL("Out-of-bounds bone was accepted");
  CHECK(boundary.error().contains("bodyplan.training/part head: bone 257"));
  const auto absent = content::ValidateBodyPlanSkeleton(plan, 0);
  if (absent) FAIL("Absent body was accepted");
  CHECK(absent.error().contains("part core: bone 0"));
}

TEST_CASE("Native body plans own more than six parts without truncating text",
          "[body-plan-catalog]") {
  content::BodyPlanDefinition definition{.id = "bodyplan.branching",
                                         .parts = {}};
  for (std::uint32_t index = 0; index < 8; ++index) {
    const auto key = "branch-" + std::to_string(index);
    definition.parts.push_back(
        {.id = "bodypart.branching." + key,
         .part = key,
         .order = index,
         .bone = 0,
         .name = "A deliberately long branch display name"});
  }
  auto catalog = content::BodyPlanCatalog::Create({definition});
  if (!catalog) FAIL(catalog.error());
  definition.parts.clear();
  const auto& owned = BodyPlan(*catalog, "bodyplan.branching");
  REQUIRE(owned.parts.size() == 8);
  CHECK(owned.parts.back().part == "branch-7");
  CHECK(owned.parts.back().name == "A deliberately long branch display name");
  CHECK(content::ValidateBodyPlanSkeleton(owned, 1).has_value());
}

TEST_CASE("Body plans refuse malformed parts with source diagnostics",
          "[body-plan-catalog][catalog-layers]") {
  const auto row =
      GENERATE("part.bad,bodyplan.training,Head?,0,0,Head\n",
               "part.bad,bodyplan.missing,head,0,0,Head\n",
               "part.bad,bodyplan.training,head,0,-1,Head\n",
               "part.bad,bodyplan.training,head,0,4294967296,Head\n",
               "part.bad,bodyplan.training,head,1,0,Head\n",
               "part.bad,bodyplan.training,head,0,0,Head\tname\n");
  const auto catalog =
      content::ParseBodyPlans(kBodyPlans, std::string(kBodyPartHeader) + row);
  if (catalog) FAIL("Invalid body part was accepted");
  CHECK(catalog.error().contains("body-parts.csv:2: column"));
}

TEST_CASE("Body plans refuse duplicate keys orders and global identities",
          "[body-plan-catalog]") {
  const auto rows = GENERATE(
      "part.same,bodyplan.training,head,0,0,Head\n"
      "part.same,bodyplan.training,core,1,0,Core\n",
      "part.a,bodyplan.training,head,0,0,Head\n"
      "part.b,bodyplan.training,head,1,0,Head\n",
      "part.a,bodyplan.training,head,0,0,Head\n"
      "part.b,bodyplan.training,core,0,0,Core\n");
  CHECK_FALSE(
      content::ParseBodyPlans(kBodyPlans, std::string(kBodyPartHeader) + rows)
          .has_value());
  const auto catalog = BodyPlans();
  auto plan = BodyPlan(catalog, "bodyplan.training");
  auto duplicate = plan;
  duplicate.id = "bodyplan.other";
  CHECK_FALSE(content::BodyPlanCatalog::Create({plan, duplicate}).has_value());
  plan.parts.clear();
  CHECK_FALSE(content::BodyPlanCatalog::Create({plan, plan}).has_value());
  plan.parts.push_back({.id = "part.bad", .part = "head", .name = "Bad\nname"});
  CHECK_FALSE(content::BodyPlanCatalog::Create({plan}).has_value());
}

TEST_CASE("Body-plan layers preserve named bindings through SQLite",
          "[body-plan-catalog][catalog-layers][catalog-cache]") {
  WorkshopRecipeRoot root;
  WriteBodyPlans(root);
  Layers(root);
  Write(root.Root() / "patch" / content::kBodyPartsPath,
        "id,bone,name\nbodypart.training.head,300,Crown\n");
  const auto database = LoadBodyPlanDatabase(root);
  const auto catalog = BodyPlansFromDatabase(database);
  const auto& plan = BodyPlan(catalog, "bodyplan.training");
  CHECK(plan.parts.at(2).bone == 300);
  CHECK(plan.parts.at(2).name == "Crown");
  Publish(database);
  const auto cached = LoadBodyPlanDatabase(root);
  CHECK(cached.CacheHit());
  const auto reloaded = BodyPlansFromDatabase(cached);
  CHECK(BodyPlan(reloaded, "bodyplan.training") == plan);
}

TEST_CASE("Body-plan layers refuse orphan parts and invalid merged order",
          "[body-plan-catalog][catalog-layers]") {
  WorkshopRecipeRoot root;
  WriteBodyPlans(root);
  Layers(root);
  SECTION("Removing a referenced plan preserves foreign-key enforcement") {
    Write(root.Root() / "mod" / content::kBodyPlansPath,
          "id,_op\nbodyplan.training,remove\n");
    CHECK_FALSE(content::CatalogDatabase::Load(
                    root.Root(), content::BodyPlanCatalogSources())
                    .has_value());
  }
  SECTION("The typed loader validates merged order before cache publication") {
    Write(root.Root() / "mod" / content::kBodyPartsPath,
          "id,order\nbodypart.training.head,4\n");
    const auto database = LoadBodyPlanDatabase(root);
    const auto catalog = content::LoadBodyPlans(database);
    if (catalog) FAIL("Gapped body-part order was accepted");
    CHECK(catalog.error().contains("body-parts.csv:2: column 'order'"));
    CHECK(catalog.error().contains("order must be contiguous from zero"));
  }
}

TEST_CASE("Enemy loot retains exact probabilities in explicit draw order",
          "[enemy-loot-catalog][catalog-layers]") {
  const auto catalog = LootCatalog();
  const auto& definition = LootDefinition(catalog, "loot.training");
  CHECK(definition.rolls.size() == 4);
  CHECK(definition.rolls.at(0).id == "loot.training.weapon");
  CHECK(definition.rolls.at(0).chance == content::DropProbability{37, 255});
  CHECK(definition.rolls.at(1).chance == content::DropProbability{0, 255});
  CHECK(definition.rolls.at(3).chance == content::DropProbability{255, 255});
  CHECK(definition.rolls.at(3).limb == "head");
  CHECK(definition.rolls.at(3).source == content::EnemyLootSource::kArmor);
  CHECK(LootDefinition(catalog, "loot.empty").rolls.empty());
}

TEST_CASE("Enemy loot references belong to their immutable catalog",
          "[enemy-loot-catalog]") {
  const auto catalog = LootCatalog();
  const auto other = LootCatalog();
  const auto reference = catalog.Find("loot.training");
  if (!reference) FAIL("Missing loot definition");
  CHECK(catalog.Get(*reference) != nullptr);
  CHECK(other.Get(*reference) == nullptr);
  CHECK(catalog.Get({}) == nullptr);
  CHECK(catalog.Get({.index = 2, .catalog = reference->catalog}) == nullptr);
  CHECK_FALSE(catalog.Find("loot.missing").has_value());
}

TEST_CASE(
    "Programmatic enemy loot validates chances and global roll identities",
    "[enemy-loot-catalog]") {
  const auto catalog = LootCatalog();
  auto definition = LootDefinition(catalog, "loot.training");
  SECTION("Invalid draw bounds cannot bypass CSV validation") {
    definition.rolls[0].chance =
        GENERATE(content::DropProbability{1, 0}, content::DropProbability{2, 1},
                 content::DropProbability{0, 0x80000000U});
    CHECK_FALSE(content::EnemyLootCatalog::Create({definition}).has_value());
  }
  SECTION("Sharing a roll identity across tables is refused") {
    auto duplicate = definition;
    duplicate.id = "loot.other";
    CHECK_FALSE(
        content::EnemyLootCatalog::Create({definition, duplicate}).has_value());
  }
  SECTION("Sharing a table identity is refused even without rolls") {
    CHECK_FALSE(
        content::EnemyLootCatalog::Create({{.id = "loot.same", .rolls = {}},
                                           {.id = "loot.same", .rolls = {}}})
            .has_value());
  }
}

TEST_CASE("Enemy loot rejects invalid probabilities and equipment references",
          "[enemy-loot-catalog][catalog-layers]") {
  const auto row =
      GENERATE("roll.bad,loot.training,0,equipped-weapon,,1,0\n",
               "roll.bad,loot.training,0,equipped-weapon,,256,255\n",
               "roll.bad,loot.training,0,equipped-weapon,head,1,255\n",
               "roll.bad,loot.training,0,equipped-armor,,1,255\n",
               "roll.bad,loot.training,0,equipped-armor,Head?,1,255\n",
               "roll.bad,loot.training,0,missing-source,,1,255\n",
               "roll.bad,loot.missing,0,equipped-weapon,,1,255\n",
               "roll.bad,loot.training,1,equipped-weapon,,1,255\n");
  const auto catalog =
      content::ParseEnemyLoot(kLootTables, std::string(kLootRollHeader) + row);
  if (catalog) FAIL("Invalid loot was accepted");
  CHECK((catalog.error().contains("roll.bad") ||
         catalog.error().contains("loot-rolls.csv:2:")));
}

TEST_CASE("Enemy loot rejects duplicate identities and draw positions",
          "[enemy-loot-catalog][catalog-layers]") {
  const auto rows = GENERATE(
      "roll.same,loot.training,0,equipped-weapon,,1,255\n"
      "roll.same,loot.training,1,equipped-shield,,1,255\n",
      "roll.a,loot.training,0,equipped-weapon,,1,255\n"
      "roll.b,loot.training,0,equipped-shield,,1,255\n");
  CHECK_FALSE(
      content::ParseEnemyLoot(kLootTables, std::string(kLootRollHeader) + rows)
          .has_value());
  CHECK_FALSE(
      content::ParseEnemyLoot("id\nloot.same\nloot.same\n", kLootRollHeader)
          .has_value());
}

TEST_CASE("Enemy loot patches validate and round trip through SQLite",
          "[enemy-loot-catalog][catalog-layers][catalog-cache]") {
  WorkshopRecipeRoot root;
  WriteLoot(root);
  Layers(root);
  Write(root.Root() / "patch" / content::kEnemyLootRollsPath,
        "id,chance_num\nloot.training.weapon,128\n");
  Write(root.Root() / "mod" / content::kEnemyLootRollsPath,
        "id,chance_num,chance_den\nloot.training.weapon,1024,2048\n");
  const auto database = LoadLootDatabase(root);
  const auto catalog = LoadLoot(database);
  CHECK(LootDefinition(catalog, "loot.training").rolls.at(0).chance ==
        content::DropProbability{1024, 2048});
  CHECK(database.Conflicts().size() == 1);
  Publish(database);
  const auto cached = LoadLootDatabase(root);
  CHECK(cached.CacheHit());
  const auto reloaded = LoadLoot(cached);
  CHECK(LootDefinition(reloaded, "loot.training") ==
        LootDefinition(catalog, "loot.training"));
}

TEST_CASE("Enemy loot layers refuse missing tables and invalid typed chances",
          "[enemy-loot-catalog][catalog-layers]") {
  WorkshopRecipeRoot root;
  WriteLoot(root);
  Layers(root);
  SECTION("A removed table cannot leave orphan rolls") {
    Write(root.Root() / "mod" / content::kEnemyLootPath,
          "id,_op\nloot.training,remove\n");
    CHECK_FALSE(content::CatalogDatabase::Load(
                    root.Root(), content::EnemyLootCatalogSources())
                    .has_value());
  }
  SECTION("Cross-column validation runs after merging") {
    Write(root.Root() / "mod" / content::kEnemyLootRollsPath,
          "id,chance_num\nloot.training.weapon,256\n");
    const auto database = LoadLootDatabase(root);
    const auto catalog = content::LoadEnemyLoot(database);
    if (catalog) FAIL("Out-of-range rational chance was accepted");
    CHECK(catalog.error().contains("chance numerator exceeds its denominator"));
    CHECK(catalog.error().contains("loot-rolls.csv:2: column 'chance_num'"));
  }
}

TEST_CASE(
    "Inherited definitions expand forward references without sharing state",
    "[catalog-inheritance][catalog-layers]") {
  const auto rows = InheritedRows(kInheritedRows);
  auto expanded = content::ExpandTableInheritance(kInheritedSpec, rows);
  if (!expanded) FAIL(expanded.error());
  CHECK(expanded->at(0).cells == std::vector<std::string>{"enemy.child", "17",
                                                          "enabled", "enabled",
                                                          "enemy.base"});
  CHECK(expanded->at(1).cells == std::vector<std::string>{"enemy.zero", "0",
                                                          "none", "none",
                                                          "enemy.child"});
  CHECK(expanded->at(0).values.at(1) == 17);
  CHECK(expanded->at(2).cells.at(4).empty());
  CHECK(expanded->at(0).source == "enemy-variants.csv");
  CHECK(expanded->at(0).line == 2);
  expanded->at(0).cells.at(1) = "23";
  CHECK(expanded->at(2).cells.at(1) == "17");
  CHECK(rows.at(0).cells.at(1).empty());
}

TEST_CASE("Inherited definitions refuse cycles and missing parents",
          "[catalog-inheritance][catalog-layers]") {
  const auto data = GENERATE(
      "enemy.a,,,,enemy.a\n", "enemy.a,,,,enemy.b\nenemy.b,,,,enemy.a\n",
      "enemy.a,,,,enemy.b\nenemy.b,,,,enemy.c\nenemy.c,,,,enemy.b\n",
      "enemy.a,,,,enemy.missing\n");
  const auto rows =
      InheritedRows(std::string("id,hp,mode,flags,extends\n") + data);
  const auto expanded = content::ExpandTableInheritance(kInheritedSpec, rows);
  if (expanded) FAIL("Invalid inheritance was accepted");
  CHECK(expanded.error().contains("enemy-variants.csv:"));
  CHECK(expanded.error().contains("column 'extends':"));
  CHECK((expanded.error().contains("inheritance cycle") ||
         expanded.error().contains("unknown parent 'enemy.missing'")));
}

TEST_CASE("Inherited definitions reject duplicate IDs and malformed input rows",
          "[catalog-inheritance][catalog-layers]") {
  auto rows = InheritedRows(kInheritedRows);
  const auto malformed = GENERATE(0, 1, 2);
  if (malformed == 0) {
    rows.push_back(rows.back());
  } else if (malformed == 1) {
    rows.front().cells.pop_back();
  } else {
    rows.front().cells.at(1) = "1001";
  }
  const auto expanded = content::ExpandTableInheritance(kInheritedSpec, rows);
  if (expanded) FAIL("Malformed definition was accepted");
  CHECK(expanded.error().contains("enemy-variants.csv:"));
  CHECK((expanded.error().contains("duplicate id") ||
         expanded.error().contains("expected 5 cells") ||
         expanded.error().contains("column 'hp'")));
}

TEST_CASE("Inherited definitions revalidate selector-dependent merged values",
          "[catalog-inheritance][catalog-layers]") {
  const std::array<std::string_view, 1> weapon{"weapon"};
  const std::array<std::string_view, 1> shield{"shield"};
  const std::array variants{
      content::EnumVariant{.when = weapon, .values = kOverrideModes},
      content::EnumVariant{.when = shield,
                           .values = std::span(kOverrideModes).first(1)},
  };
  std::vector<content::ColumnSpec> columns(kInheritedColumns.begin(),
                                           kInheritedColumns.end());
  columns.push_back({.name = "part",
                     .type = content::ColumnType::kText,
                     .references = {},
                     .description = "Selector",
                     .optional = true});
  columns[2].selector = "part";
  columns[2].variants = variants;
  auto spec = kInheritedSpec;
  spec.columns = columns;
  const auto rows = content::ReadTable(spec,
                                       "id,hp,mode,flags,extends,part\n"
                                       "enemy.base,17,enabled,none,,weapon\n"
                                       "enemy.child,,,,enemy.base,shield\n",
                                       "selected-variants.csv");
  if (!rows) FAIL(rows.error());
  const auto expanded = content::ExpandTableInheritance(spec, *rows);
  if (expanded) FAIL("Merged value outside its selected domain was accepted");
  CHECK(expanded.error().contains("selected-variants.csv:3: column 'mode'"));
}

TEST_CASE("Inheritance chains use heap traversal rather than recursive calls",
          "[catalog-inheritance][catalog-layers]") {
  constexpr std::size_t kCount = 4096;
  std::vector<std::vector<std::string>> cells;
  cells.reserve(kCount);
  for (std::size_t index = 0; index < kCount; ++index) {
    const bool root = index + 1 == kCount;
    cells.push_back({"enemy." + std::to_string(index), root ? "17" : "",
                     root ? "enabled" : "", root ? "none" : "",
                     root ? "" : "enemy." + std::to_string(index + 1)});
  }
  const auto rows = InheritedRows(content::FormatTable(kInheritedSpec, cells));
  const auto expanded = content::ExpandTableInheritance(kInheritedSpec, rows);
  if (!expanded) FAIL(expanded.error());
  REQUIRE(expanded->size() == kCount);
  CHECK(expanded->front().values.at(1) == 17);
  CHECK(expanded->front().cells.at(2) == "enabled");
  CHECK(expanded->back().cells.at(4).empty());
}

TEST_CASE(
    "Layered inherited definitions and cache reload use the patched parent",
    "[catalog-inheritance][catalog-cache]") {
  WorkshopRecipeRoot root;
  WriteInherited(root);
  Layers(root);
  Write(root.Root() / "mod" / "enemy-variants.csv", "id,hp\nenemy.base,43\n");
  auto database = LoadInherited(root);
  const auto expanded = ExpandedRows(database);
  CHECK(expanded.at(0).values.at(1) == 43);
  CHECK(expanded.at(1).values.at(1) == 0);
  Publish(database);
  database = LoadInherited(root);
  CHECK(database.CacheHit());
  const auto rows = database.Read(kInheritedSpec);
  if (!rows) FAIL(rows.error());
  CHECK(ExpandedRows(database).at(0).values.at(1) == 43);
  CHECK(rows->at(0).cells.at(1).empty());
  CHECK(Read(root.Root() / "enemy-variants.csv") == kInheritedRows);
}

TEST_CASE(
    "Optional references can be cleared and omitted through cached layers",
    "[catalog-references][catalog-cache][catalog-layers]") {
  WorkshopRecipeRoot root;
  WriteInherited(root);
  Layers(root);
  Write(root.Root() / "patch" / "enemy-variants.csv",
        "id,extends\nenemy.child,\n");
  Write(root.Root() / "mod" / "enemy-variants.csv", "id,hp\nenemy.child,31\n");
  auto database = LoadInherited(root);
  const auto expanded = ExpandedRows(database);
  CHECK(expanded.at(0).cells.at(4).empty());
  CHECK(expanded.at(0).values.at(1) == 31);
  CHECK(expanded.at(1).cells.at(4) == "enemy.child");
  Publish(database);
  database = LoadInherited(root);
  CHECK(database.CacheHit());
  CHECK(ExpandedRows(database).at(0).cells.at(4).empty());
  CHECK(CacheInteger(root.Root() / ".cache" / "catalog.sqlite",
                     "SELECT \"extends\" IS NULL FROM \"enemy-variants\" "
                     "WHERE id='enemy.child'") == 1);
  CHECK(Read(root.Root() / "enemy-variants.csv") == kInheritedRows);
}

TEST_CASE(
    "Catalog references still refuse missing targets and required empties",
    "[catalog-references][catalog-layers]") {
  WorkshopRecipeRoot root;
  const bool required = GENERATE(false, true);
  auto columns = kInheritedColumns;
  columns[4].optional = !required;
  auto spec = kInheritedSpec;
  spec.columns = columns;
  Write(root.Root() / "enemy-variants.csv",
        std::string("id,hp,mode,flags,extends\nenemy.base,17,enabled,none,") +
            (required ? "\n" : "enemy.missing\n"));
  Write(root.Root() / "enemy-variants.schema.json",
        content::FormatTableSchema(spec));
  const std::array sources{
      content::CatalogTableSource{spec, "enemy-variants.csv"}};
  const auto database = content::CatalogDatabase::Load(root.Root(), sources);
  if (database) FAIL("Invalid reference was accepted");
  CHECK(database.error().contains("enemy-variants.csv:2: column 'extends':"));
  CHECK_FALSE(fs::exists(root.Root() / ".cache" / "catalog.sqlite"));
}

TEST_CASE("Optional catalog scalars retain absence during normalization",
          "[catalog-optionals][catalog-layers]") {
  const auto normalized = content::NormalizeTableText(
      kOverrideSpec,
      "id,hp,mode,flags\nenemy.inherited,,,\nenemy.cleared,0,0,none\n",
      "enemy-overrides.csv");
  if (!normalized) FAIL(normalized.error());
  CHECK(normalized->text ==
        "id,hp,mode,flags\nenemy.inherited,,,\nenemy.cleared,0,none,none\n");
  const auto text = content::FormatTableSchema(kOverrideSpec);
  const auto schema = content::ParseJsonText(std::as_bytes(std::span(text)),
                                             "enemy-overrides.schema.json");
  if (!schema) FAIL(schema.error());
  for (std::size_t column = 1; column < kOverrideColumns.size(); ++column) {
    CHECK(schema->at("columns").at(column).at("optional") == true);
  }
}

TEST_CASE("Optional catalog scalars reject present invalid values",
          "[catalog-optionals][catalog-layers]") {
  const auto row = GENERATE("enemy.bad,1001,,\n", "enemy.bad, ,, \n",
                            "enemy.bad,,unknown,\n", "enemy.bad,,,unknown\n",
                            ",0,none,none\n");
  const auto parsed =
      content::ReadTable(kOverrideSpec, std::string("id,hp,mode,flags\n") + row,
                         "enemy-overrides.csv");
  if (parsed) FAIL("Invalid optional scalar was accepted");
  CHECK(parsed.error().contains("enemy-overrides.csv:2: column"));
}

TEST_CASE("Required catalog scalars still reject empty cells",
          "[catalog-optionals][catalog-layers]") {
  const auto column = GENERATE(1U, 2U, 3U);
  auto columns = kOverrideColumns;
  columns[column].optional = false;
  auto spec = kOverrideSpec;
  spec.columns = columns;
  const auto parsed = content::ReadTable(
      spec, "id,hp,mode,flags\nenemy.inherited,,,\n", "enemy-overrides.csv");
  if (parsed) FAIL("Required scalar was accepted as absent");
  CHECK(parsed.error().contains(std::string("column '") +
                                std::string(columns[column].name) + "'"));
}

TEST_CASE("Absent selected enums need no selector until a value is supplied",
          "[catalog-optionals][catalog-layers]") {
  const std::array<std::string_view, 1> when{"weapon"};
  const std::array variants{
      content::EnumVariant{.when = when, .values = kOverrideModes}};
  std::vector<content::ColumnSpec> columns(kOverrideColumns.begin(),
                                           kOverrideColumns.end());
  columns.push_back({.name = "part",
                     .type = content::ColumnType::kText,
                     .references = {},
                     .description = "Optional selector",
                     .optional = true});
  columns[2].selector = "part";
  columns[2].variants = variants;
  auto spec = kOverrideSpec;
  spec.columns = columns;
  CHECK(content::ReadTable(spec, "id,hp,mode,flags,part\nenemy.inherited,,,,\n",
                           "overrides.csv"));
  CHECK(content::ReadTable(
      spec, "id,hp,mode,flags,part\nenemy.child,,enabled,,weapon\n",
      "overrides.csv"));
  CHECK_FALSE(content::ReadTable(
      spec, "id,hp,mode,flags,part\nenemy.child,,enabled,,\n",
      "overrides.csv"));
}

TEST_CASE("SQLite and cache reload preserve absent and explicit zero overrides",
          "[catalog-optionals][catalog-cache]") {
  WorkshopRecipeRoot root;
  WriteOverrides(root);
  const auto first = LoadOverrides(root);
  const auto rows = OverrideRows(first);
  CHECK(rows.at(1).cells ==
        std::vector<std::string>{"enemy.inherited", "", "", ""});
  CHECK(rows.at(2).cells ==
        std::vector<std::string>{"enemy.cleared", "0", "none", "none"});
  const auto published = first.PublishCache();
  if (!published) FAIL(published.error());
  const auto second = LoadOverrides(root);
  CHECK(second.CacheHit());
  CHECK(OverrideRows(second).at(1).cells == rows.at(1).cells);
  CHECK(CacheInteger(root.Root() / ".cache" / "catalog.sqlite",
                     "SELECT hp IS NULL FROM \"enemy-overrides\" "
                     "WHERE id='enemy.inherited'") == 1);
}

TEST_CASE(
    "Layers can set and clear typed scalar overrides without touching base",
    "[catalog-optionals][catalog-layers]") {
  WorkshopRecipeRoot root;
  WriteOverrides(root);
  Layers(root);
  Write(root.Root() / "patch" / "enemy-overrides.csv",
        "id,hp,mode,flags\nenemy.inherited,23,enabled,enabled\n");
  Write(root.Root() / "mod" / "enemy-overrides.csv",
        "id,hp,flags\nenemy.inherited,,none\n");
  const auto database = LoadOverrides(root);
  CHECK(OverrideRows(database).at(1).cells ==
        std::vector<std::string>{"enemy.inherited", "", "enabled", "none"});
  CHECK(database.Conflicts().size() == 1);
  CHECK(Read(root.Root() / "enemy-overrides.csv") == kOverrideRows);
}

TEST_CASE(
    "Bestiary text references resolve shared IDs and identify bad layer cells",
    "[catalog-layers][bestiary]") {
  WorkshopRecipeRoot root;
  content::BestiaryCatalog catalog;
  for (unsigned i = 0; i < 8; ++i) {
    catalog.push_back({"bestiary.notes-" + std::to_string(i), -1, i + 1,
                       content::BestiaryClass::kHuman, 0,
                       content::BestiaryUnlock::kAlways, 0, 0,
                       "text.catalog.note", "text.catalog.note"});
  }
  const auto csv = content::FormatBestiary(catalog);
  const auto path = root.Root() / content::kBestiaryPath;
  Write(path, csv);
  Write(root.Root() / content::kBestiarySchemaPath,
        content::FormatTableSchema(content::BestiaryTableSpec()));
  const std::array sources{content::BestiaryCatalogSource()};
  auto database = content::CatalogDatabase::Load(root.Root(), sources);
  INFO((database ? "" : database.error()));
  REQUIRE(database);
  content::NativeTextCatalog text{"font.test", 1, {{"text.catalog.note", {}}}};
  CHECK(content::ValidateBestiaryTextReferences(*database, text));
  Write(root.Root() / "mod" / content::kBestiaryPath,
        "id,name\nbestiary.notes-0,text.catalog.missing\n");
  Write(
      root.Root() / "catalog-layers.json",
      R"({"schema":"vs.catalog-layers","schema_version":1,"layers":["mod"]})");
  database = content::CatalogDatabase::Load(root.Root(), sources);
  INFO((database ? "" : database.error()));
  REQUIRE(database);
  const auto checked = content::ValidateBestiaryTextReferences(*database, text);
  REQUIRE_FALSE(checked);
  CHECK(checked.error().find(":2: column 'name'") != std::string::npos);
  CHECK(checked.error().find("mod") != std::string::npos);
  CHECK(Read(path) == csv);
}

namespace {

VS::Actors::CharacterInit EquipmentImportFixture() {
  VS::Actors::CharacterInit source;
  auto& blade = source.weapon.blade;
  blade.id = 1;
  blade.sub_id = 1;
  blade.weapon_model_id = 2;
  blade.category = 2;
  blade.strength = -7;
  blade.intelligence = 9;
  blade.current_dp = 123;
  blade.max_dp = 456;
  blade.max_pp = 12;
  blade.damage_type = 2;
  blade.cost_type = 2;
  blade.cost = 5;
  blade.recovery_delay = 11;
  blade.range.range = 3;
  blade.range.range_y = 4;
  blade.range.range_z = 5;
  blade.range.SetAttackShape(1);
  blade.range.SetAttackShapeAngle(7);
  blade.classes[5] = -31;
  blade.affinities[6] = 47;
  source.weapon.material = 4;
  source.weapon.drop_rate = 255;
  source.weapon.grip.id = 96;
  source.weapon.grip.sub_id = 1;
  source.weapon.grip.category = 1;
  source.weapon.grip.gem_slots = 3;
  source.weapon.grip.types[2] = -13;
  auto& gem = source.weapon.gems[1];
  gem.id = 261;
  gem.sub_id = 1;
  gem.strength = 4;
  gem.gem_effects = 18;
  gem.affinities[4] = -9;
  auto& shield = source.shield.base;
  shield.id = 127;
  shield.sub_id = 1;
  shield.weapon_model_id = 3;
  shield.category = 1;
  shield.gem_slots = 2;
  source.shield.material = 6;
  source.shield.gems[0] = gem;
  source.accessory.equipment.id = 207;
  source.accessory.equipment.sub_id = 81;
  source.accessory.equipment.category = 7;
  source.accessory.equipment.agility = -8;
  auto& armor = source.limbs[2].armor;
  armor.equipment.id = 143;
  armor.equipment.sub_id = 17;
  armor.equipment.category = 2;
  armor.equipment.max_dp = 987;
  armor.equipment.types[1] = -17;
  armor.material = 3;
  armor.drop_rate = 128;
  return source;
}

content::BodyPlanDefinition EquipmentImportBody() {
  content::BodyPlanDefinition body{.id = "bodyplan.fixture", .parts = {}};
  constexpr std::array<std::string_view, 6> kParts{
      "head", "torso", "left-arm", "right-arm", "left-leg", "right-leg"};
  for (const auto part : kParts) {
    body.parts.push_back(
        {.id = "part.fixture." + std::string(part),
         .part = std::string(part),
         .order = static_cast<std::uint32_t>(body.parts.size()),
         .bone = 0,
         .name = {}});
  }
  return body;
}

content::ItemCatalog EquipmentImportItems() {
  const auto armor = ArmorItems();
  const auto definitions = armor.Definitions();
  std::vector<content::ItemDefinition> items(definitions.begin(),
                                             definitions.end());
  items.push_back({"grip.training", 96, content::ItemKind::kGrip});
  items.push_back({"gem.training", 261, content::ItemKind::kGem});
  return VS::test_support::Required(
      content::ItemCatalog::Create(std::move(items)));
}

content::ZoneEnemyFields EquipmentSourceFields(
    const VS::Actors::CharacterInit& source,
    const content::ZoneTableReader& read = {}) {
  auto bytes = std::bit_cast<content::ZndTemplate>(source);
  VS::test_support::UseReservedBytes(bytes);
  const std::array zones{
      content::ZoneRecord{.id = "zone.fixture",
                          .music_id = 0,
                          .music = {},
                          .wave_bank = {},
                          .rooms = {},
                          .textures = {},
                          .enemies = {{.id = "source.fixture",
                                       .archetype = "archetype.fixture",
                                       .data = bytes}}}};
  auto fields = content::DecodeZoneEnemyFields(zones, read);
  if (!fields) FAIL(fields.error());
  return std::move(fields->at(0));
}

VS::Extract::EnemyEquipmentBinding EquipmentImportBinding() {
  return {.enemy = "enemy.training-guard",
          .weapon_model = "model.obj.02.wep",
          .shield_model = "model.obj.03.wep"};
}

// The conversions of the fixture's weapon and shield models, which give the
// live template their disc numbers.
content::ConversionManifest EquipmentImportModels() {
  content::ConversionManifest manifest;
  for (const auto& [id, source] :
       {std::pair{"model.obj.02.wep", "OBJ/02.WEP"},
        std::pair{"model.obj.03.wep", "OBJ/03.WEP"}}) {
    content::ConversionOutput output;
    output.id = id;
    output.source = source;
    output.converter = content::kWepModelConverterName;
    manifest.outputs.push_back(std::move(output));
  }
  return manifest;
}

VS::Extract::ImportedEnemyEquipment ImportedEquipment(
    const VS::Actors::CharacterInit& source = EquipmentImportFixture()) {
  return VS::test_support::Required(VS::Extract::ImportEnemyEquipment(
      EquipmentSourceFields(source), EquipmentImportBinding(),
      EquipmentImportBody(), EquipmentImportItems()));
}

std::string ImportedTable(std::span<const VS::Extract::EnemySourceTable> tables,
                          std::string_view name) {
  for (const auto& table : tables) {
    if (table.source.spec.name == name) {
      return content::FormatTable(table.source.spec, table.rows);
    }
  }
  FAIL("Missing emitted table");
  return {};
}

std::string ImportedTable(const VS::Extract::ImportedEnemyEquipment& imported,
                          std::string_view name) {
  return ImportedTable(imported.tables, name);
}

content::NativeTextCatalog ImportedNames(
    const VS::Extract::ImportedEnemyEquipment& imported) {
  content::NativeTextCatalog names;
  for (const auto& [id, text] : imported.strings) {
    names.strings.emplace(
        id, VS::test_support::Required(content::ParseNativeText(text, id)));
  }
  return names;
}

content::EquipmentTemplateCatalog ReadImportedEquipment(
    const VS::Extract::ImportedEnemyEquipment& imported,
    const content::ItemCatalog& items,
    const content::MaterialCatalog& materials,
    const content::EquipmentAppearanceResolver& appearance) {
  auto components = content::WeaponComponentCatalog::Parse(
      ImportedTable(imported, "blade-loadouts"),
      ImportedTable(imported, "grip-loadouts"),
      ImportedTable(imported, "gem-loadouts"), items, materials, appearance);
  if (!components) FAIL(components.error());
  auto armor = content::ArmorTemplateCatalog::Parse(
      ImportedTable(imported, "armor-loadouts"), items, materials, appearance);
  if (!armor) FAIL(armor.error());
  const auto names = ImportedNames(imported);
  AssemblyTexts texts;
  const auto sources = content::EquipmentTemplateCatalogSources();
  for (std::size_t at = 0; at < texts.size(); ++at) {
    texts[at] = ImportedTable(imported, sources[at].spec.name);
  }
  auto equipment = content::EquipmentTemplateCatalog::Parse(
      {texts[0], texts[1], texts[2], texts[3]}, std::move(*components),
      std::move(*armor), names);
  if (!equipment) FAIL(equipment.error());
  return std::move(*equipment);
}

content::EquipmentTemplateCatalog ReadImportedEquipment(
    const VS::Extract::ImportedEnemyEquipment& imported,
    const content::ItemCatalog& items = EquipmentImportItems()) {
  return ReadImportedEquipment(
      imported, items, ArmorMaterials(),
      [](std::string_view model,
         std::string_view material) -> std::expected<void, std::string> {
        if (model == "model.obj.02.wep") {
          CHECK(material == "material.iron");
          return {};
        }
        if (model == "model.obj.03.wep") {
          CHECK(material == "material.silver");
          return {};
        }
        return std::unexpected("unknown fixture appearance");
      });
}

void CheckImportedPartValues(const content::EquipmentAttributes& attributes,
                             const VS::Items::EquipmentPart& source) {
  CHECK(attributes == content::EquipmentAttributes{source.strength,
                                                   source.intelligence,
                                                   source.agility});
}

void CheckImportedDurability(const content::EquipmentDurability& durability,
                             const VS::Items::EquipmentPart& source) {
  CHECK(durability ==
        content::EquipmentDurability{source.current_dp, source.max_dp,
                                     source.current_pp, source.max_pp});
}

void CheckImportedRatings(std::span<const std::int32_t> native,
                          std::span<const std::int8_t> source) {
  REQUIRE(native.size() <= source.size());
  for (std::size_t at = 0; at < native.size(); ++at) {
    CHECK(native[at] == source[at]);
  }
}

void CheckImportedItem(const content::ItemCatalog& items, content::ItemRef ref,
                       const VS::Items::EquipmentPart& source) {
  const auto* item = items.Get(ref);
  if (item == nullptr) FAIL("Missing imported item");
  CHECK(item->legacy_id == source.id);
}

void CheckImportedBlade(const content::BladeTemplateDefinition& blade,
                        const VS::Items::EquipmentPart& source) {
  CheckImportedPartValues(blade.attributes, source);
  CheckImportedDurability(blade.durability, source);
  CheckImportedRatings(blade.classes, source.classes);
  CheckImportedRatings(blade.affinities, source.affinities);
  CHECK(blade.category == source.category);
  CHECK(blade.damage_type == source.damage_type);
  CHECK(blade.cost_type == source.cost_type);
  CHECK(blade.cost == source.cost);
  CHECK(blade.recovery_delay == source.recovery_delay);
  CHECK(blade.range == content::EquipmentRange{
                           source.range.range, source.range.range_y,
                           source.range.range_z, source.range.AttackShape(),
                           source.range.AttackShapeAngle()});
}

void CheckImportedGems(const content::WeaponComponentCatalog& components,
                       const content::TemplateGemSockets& gems,
                       std::span<const VS::Items::EquipmentPart> source) {
  REQUIRE(gems.size() <= source.size());
  for (std::size_t at = 0; at < source.size(); ++at) {
    if (at >= gems.size() || !gems[at]) {
      CHECK(source[at].id == 0);
      continue;
    }
    const auto* gem = components.Gem(*gems[at]);
    if (gem == nullptr) FAIL("Missing imported gem");
    CheckImportedItem(components.Items(), gem->item, source[at]);
    CheckImportedPartValues(gem->attributes, source[at]);
    CheckImportedRatings(gem->classes, source[at].classes);
    CheckImportedRatings(gem->affinities, source[at].affinities);
    CHECK(gem->effect == source[at].gem_effects);
  }
}

void CheckImportedGrip(const content::WeaponComponentCatalog& components,
                       const content::WeaponTemplateDefinition& weapon,
                       const VS::Items::EquipmentPart& source) {
  if (!weapon.grip) {
    CHECK(source.id == 0);
    return;
  }
  const auto* grip = components.Grip(*weapon.grip);
  if (grip == nullptr) FAIL("Missing imported grip");
  CheckImportedItem(components.Items(), grip->item, source);
  CheckImportedPartValues(grip->attributes, source);
  CheckImportedRatings(grip->types, source.types);
  CHECK(grip->category == source.category);
  CHECK(grip->gem_capacity == source.gem_slots);
}

void CheckImportedWeapon(const content::EquipmentTemplateCatalog& equipment,
                         const content::LoadoutDefinition& loadout,
                         const VS::Items::WeaponSpawnLoadout& source) {
  if (!loadout.weapon) {
    CHECK(source.blade.id == 0);
    return;
  }
  const auto& weapon = AssembledWeapon(equipment, *loadout.weapon);
  const auto& components = equipment.Components();
  const auto* blade = components.Blade(weapon.blade);
  if (blade == nullptr) FAIL("Missing imported blade");
  CheckImportedItem(components.Items(), blade->item, source.blade);
  CheckImportedBlade(*blade, source.blade);
  CHECK(blade->material == content::kMaterialIds.at(source.material));
  CHECK(weapon.gems.size() == source.grip.gem_slots);
  CheckImportedGems(components, weapon.gems, source.gems);
  CheckImportedGrip(components, weapon, source.grip);
}

void CheckImportedWorn(const content::ArmorTemplateCatalog& catalog,
                       const content::ArmorTemplateDefinition& armor,
                       const VS::Items::EquipmentPart& source,
                       std::uint8_t material) {
  CheckImportedItem(catalog.Items(), armor.item, source);
  CheckImportedPartValues(armor.attributes, source);
  CheckImportedDurability(armor.durability, source);
  CheckImportedRatings(armor.types, source.types);
  CheckImportedRatings(armor.classes, source.classes);
  CheckImportedRatings(armor.affinities, source.affinities);
  CHECK(armor.material == content::kMaterialIds.at(material));
  CHECK(armor.category == source.category);
  CHECK(armor.gem_capacity == source.gem_slots);
}

void CheckImportedShield(const content::EquipmentTemplateCatalog& equipment,
                         const content::LoadoutDefinition& loadout,
                         const VS::Items::ShieldSpawnLoadout& source) {
  if (!loadout.shield) {
    CHECK(source.base.id == 0);
    return;
  }
  const auto ref =
      equipment.Find(content::LoadoutEquipmentKind::kShield, *loadout.shield);
  if (!ref) FAIL("Missing imported shield");
  const auto* shield = equipment.Shield(*ref);
  if (shield == nullptr) FAIL("Invalid imported shield");
  const auto* base = equipment.ArmorTemplates().Get(shield->base);
  if (base == nullptr) FAIL("Missing imported shield base");
  CheckImportedWorn(equipment.ArmorTemplates(), *base, source.base,
                    source.material);
  CHECK(shield->gems.size() == source.base.gem_slots);
  CheckImportedGems(equipment.Components(), shield->gems, source.gems);
}

void CheckImportedArmor(const content::EquipmentTemplateCatalog& equipment,
                        const content::LoadoutDefinition& loadout,
                        const VS::Actors::CharacterInit& source,
                        const content::BodyPlanDefinition& body) {
  const auto& armor = equipment.ArmorTemplates();
  if (loadout.accessory) {
    CheckImportedWorn(armor, ArmorTemplate(armor, *loadout.accessory),
                      VS::Items::records::Decode(source.accessory.equipment),
                      source.accessory.equipment.material);
  } else {
    CHECK(source.accessory.equipment.id == 0);
  }
  for (std::size_t at = 0; at < body.parts.size(); ++at) {
    const auto found = std::ranges::find(loadout.armor, body.parts[at].part,
                                         &content::LoadoutArmorBinding::part);
    const auto& expected = source.limbs[at].armor;
    if (found == loadout.armor.end()) {
      CHECK(expected.equipment.id == 0);
      continue;
    }
    CheckImportedWorn(armor, ArmorTemplate(armor, found->armor),
                      VS::Items::records::Decode(expected.equipment),
                      expected.material);
  }
}

void CheckImportedDropDefinition(
    const content::EnemyLootDefinition& drops,
    const content::EquipmentTemplateCatalog& equipment,
    const content::LoadoutDefinition& loadout,
    const VS::Actors::CharacterInit& source,
    const content::BodyPlanDefinition& body) {
  CHECK(equipment.ValidateEnemyBinding(loadout, body, drops));
  const std::array<std::uint8_t, 9> chances{
      source.weapon.drop_rate,         source.shield.drop_rate,
      source.accessory.drop_rate,      source.limbs[0].armor.drop_rate,
      source.limbs[1].armor.drop_rate, source.limbs[2].armor.drop_rate,
      source.limbs[3].armor.drop_rate, source.limbs[4].armor.drop_rate,
      source.limbs[5].armor.drop_rate};
  REQUIRE(drops.rolls.size() == chances.size());
  constexpr std::array kSources{content::EnemyLootSource::kWeapon,
                                content::EnemyLootSource::kShield,
                                content::EnemyLootSource::kAccessory};
  for (std::size_t at = 0; at < chances.size(); ++at) {
    CHECK(drops.rolls.at(at).source ==
          (at < kSources.size() ? kSources.at(at)
                                : content::EnemyLootSource::kArmor));
    CHECK(drops.rolls.at(at).chance ==
          content::DropProbability{chances[at], 255});
    if (at >= 3) CHECK(drops.rolls.at(at).limb == body.parts.at(at - 3).part);
  }
}

void CheckImportedDrops(const VS::Extract::ImportedEnemyEquipment& imported,
                        const content::EquipmentTemplateCatalog& equipment,
                        const content::LoadoutDefinition& loadout,
                        const VS::Actors::CharacterInit& source,
                        const content::BodyPlanDefinition& body) {
  const auto loot = VS::test_support::Required(content::ParseEnemyLoot(
      ImportedTable(imported, "loot"), ImportedTable(imported, "loot-rolls")));
  CheckImportedDropDefinition(LootDefinition(loot, imported.loot), equipment,
                              loadout, source, body);
}

void CheckImportedWeaponName(
    const std::map<std::string, std::string, std::less<>>& strings,
    const content::EquipmentTemplateCatalog& equipment,
    const content::LoadoutDefinition& loadout,
    const VS::Actors::CharacterInit& source) {
  const auto expected_name = VS::test_support::Required(content::ZoneNameText(
      std::as_bytes(std::span(source.weapon.name)), "weapon name"));
  const auto name = loadout.weapon
                        ? AssembledWeapon(equipment, *loadout.weapon).name
                        : loadout.unarmed_name;
  CHECK(name.has_value() == !expected_name.empty());
  if (name) CHECK(strings.at(*name) == expected_name);
}

void CheckImportedEquipmentGraph(
    const VS::Extract::ImportedEnemyEquipment& imported,
    const content::EquipmentTemplateCatalog& equipment,
    const VS::Actors::CharacterInit& source,
    const content::BodyPlanDefinition& body = EquipmentImportBody()) {
  const auto loadouts =
      VS::test_support::Required(content::LoadoutCatalog::Parse(
          ImportedTable(imported, "loadouts"),
          ImportedTable(imported, "loadout-armor"),
          [&equipment](content::LoadoutEquipmentKind kind,
                       std::string_view id) {
            return equipment.Validate(kind, id);
          },
          ImportedNames(imported)));
  const auto& loadout = Loadout(loadouts, imported.loadout);
  CheckImportedWeapon(equipment, loadout,
                      VS::Items::records::Decode(source.weapon));
  CheckImportedShield(equipment, loadout,
                      VS::Items::records::Decode(source.shield));
  CheckImportedArmor(equipment, loadout, source, body);
  CheckImportedDrops(imported, equipment, loadout, source, body);
  CheckImportedWeaponName(imported.strings, equipment, loadout, source);
}

void CheckSourceEquipmentModels(
    const content::EquipmentTemplateCatalog& equipment,
    const VS::Actors::CharacterInit& source,
    const content::ConversionManifest& manifest) {
  const auto model_of = [&manifest](std::uint8_t number) {
    const auto* output = manifest.FindSource(
        content::kWepModelConverterName, std::format("OBJ/{:02X}.WEP", number));
    if (output == nullptr) FAIL("Missing weapon model output");
    return output->id;
  };
  if (source.weapon.blade.id != 0) {
    const auto& blade = ComponentBlade(
        equipment.Components(), "blade-loadouts.enemy.fixture.weapon.blade");
    CHECK(blade.model == model_of(static_cast<std::uint8_t>(
                             source.weapon.blade.weapon_model_id)));
  }
  if (source.shield.base.id != 0) {
    const auto& shield = ArmorTemplate(equipment.ArmorTemplates(),
                                       "armor-loadouts.enemy.fixture.shield");
    CHECK(shield.model == model_of(static_cast<std::uint8_t>(
                              source.shield.base.weapon_model_id)));
  }
}

content::NativeTextCatalog DefinitionNames(
    const VS::Extract::ImportedEnemyDefinition& imported,
    const VS::Extract::ImportedEnemyEquipment& equipment) {
  auto names = ImportedNames(equipment);
  names.strings.emplace("text.species.fixture", content::NativeText{});
  for (const auto& [id, text] : imported.strings) {
    names.strings.emplace(
        id, VS::test_support::Required(content::ParseNativeText(text, id)));
  }
  return names;
}

content::EnemyCatalog ReadImportedDefinition(
    const VS::Extract::ImportedEnemyDefinition& imported,
    const VS::Extract::ImportedEnemyEquipment& equipment,
    content::EnemyCatalogDependencies dependencies,
    const content::SpeciesBodyResolver& body,
    const content::EnemyAnimationResolver& animation = {},
    const content::EnemySecondaryBodyResolver& secondary = {}) {
  EnemyTexts texts;
  const auto sources = content::EnemyCatalogSources();
  for (std::size_t at = 0; at < texts.size(); ++at) {
    texts[at] = ImportedTable(imported.tables, sources[at].spec.name);
  }
  return VS::test_support::Required(content::EnemyCatalog::Parse(
      EnemyViews(texts), std::move(dependencies),
      DefinitionNames(imported, equipment), body, animation, secondary));
}

content::EnemyCatalogDependencies DefinitionDependencies(
    const VS::Extract::ImportedEnemyEquipment& imported,
    const content::EquipmentTemplateCatalog& equipment,
    const content::EnemyClass enemy_class,
    const VS::Extract::EnemyDefinitionResources& resources,
    const content::BodyPlanDefinition& body = EquipmentImportBody(),
    const std::string& legacy_kind = {}) {
  const auto names = ImportedNames(imported);
  auto loadouts = VS::test_support::Required(content::LoadoutCatalog::Parse(
      ImportedTable(imported, "loadouts"),
      ImportedTable(imported, "loadout-armor"),
      [&equipment](content::LoadoutEquipmentKind kind, std::string_view id) {
        return equipment.Validate(kind, id);
      },
      names));
  auto loot = VS::test_support::Required(content::ParseEnemyLoot(
      ImportedTable(imported, "loot"), ImportedTable(imported, "loot-rolls")));
  const auto plans =
      VS::test_support::Required(content::BodyPlanCatalog::Create({body}));
  const std::array rows{
      ArmorCells{"species.fixture", "text.species.fixture",
                 std::string(content::kEnemyClasses
                                 .at(static_cast<std::size_t>(enemy_class))
                                 .name),
                 "bodyplan.fixture", resources.archetype.id, legacy_kind}};
  content::NativeTextCatalog species_names;
  species_names.strings.emplace("text.species.fixture", content::NativeText{});
  auto species = VS::test_support::Required(content::SpeciesCatalog::Parse(
      content::FormatTable(content::SpeciesTableSpec(), rows), plans,
      [&resources](
          std::string_view) -> std::expected<std::size_t, std::string> {
        return resources.archetype.body->shp.bones.size();
      },
      species_names));
  return {.species = std::move(species),
          .equipment = equipment,
          .loadouts = std::move(loadouts),
          .loot = std::move(loot),
          .actions = resources.actions};
}

void CheckDefinitionScalars(const content::EnemyDefinition& definition,
                            const VS::Actors::CharacterInit& source,
                            const content::BodyPlanDefinition& body) {
  CHECK(definition.stats ==
        content::EnemyInitialStats{static_cast<std::uint32_t>(source.hp),
                                   static_cast<std::uint32_t>(source.mp),
                                   source.strength, source.intelligence,
                                   source.agility, source.reach,
                                   source.recovery_delay_bonus});
  CHECK(definition.movement ==
        content::EnemyMovement{source.material, source.walk_speed,
                               source.gait_class, source.run_speed});
  CHECK(definition.status_immunities ==
        std::bit_cast<std::uint32_t>(source.status_immunities));
  CHECK(definition.default_target_part ==
        body.parts.at(source.default_target_limb).part);
  REQUIRE(definition.mobility.size() == source.mobility_limbs.size());
  for (std::size_t at = 0; at < source.mobility_limbs.size(); ++at) {
    const auto limb = source.mobility_limbs.at(at);
    CHECK(definition.mobility.at(at) ==
          content::EnemyMobilityPart{body.parts.at(limb).part, limb != 0});
  }
}

void CheckDefinitionPart(const content::EnemyPartDefinition& part,
                         const VS::Actors::LimbInit& source,
                         const content::BodyPlanDefinition& body) {
  CHECK(part.hp == source.hp);
  CHECK(part.agility_defense_bonus ==
        std::bit_cast<std::int8_t>(source.agility_defense_bonus));
  CHECK(part.chain_evasion == source.chain_evasion);
  CheckImportedRatings(part.types, source.types);
  CheckImportedRatings(part.affinities, source.affinities);
  REQUIRE(part.damage_shares.size() == source.dp_splash.size());
  for (std::size_t at = 0; at < source.dp_splash.size(); ++at) {
    CHECK(part.damage_shares.at(at) ==
          content::EnemyDamageShare{body.parts.at(at).part,
                                    source.dp_splash.at(at)});
  }
}

void CheckDefinitionActions(
    const content::EnemyPartDefinition& part,
    const VS::Actors::LimbInit& source, const VS::Actors::CharacterInit& actor,
    const VS::Extract::EnemyDefinitionResources& resources) {
  REQUIRE(part.actions.size() == source.actions.size());
  const auto category = actor.weapon.blade.weapon_model_id == 0
                            ? VS::Actors::kUnarmedWeaponCategory
                            : actor.weapon.blade.category;
  for (std::size_t at = 0; at < source.actions.size(); ++at) {
    const auto& action = source.actions.at(at);
    const auto& binding = part.actions.at(at);
    CHECK(binding.action.value_or("") ==
          (action.action_id == 0
               ? ""
               : resources.actions.actions.at(action.action_id).id));
    const auto imported =
        VS::test_support::Required(VS::Extract::ImportEnemyAnimationBinding(
            resources.battle, resources.files, resources.manifest,
            resources.archetype, actor.model_id,
            static_cast<std::uint8_t>(category), action.action_id,
            action.effect_model));
    CHECK(binding.animation == imported.animation);
    CHECK(binding.refuse_animation == imported.refuse_animation);
  }
}

void CheckDefinition(
    const content::EnemyDefinition& definition,
    const VS::Actors::CharacterInit& source,
    const VS::Extract::EnemyDefinitionResources& resources,
    const content::BodyPlanDefinition& body = EquipmentImportBody()) {
  CheckDefinitionScalars(definition, source, body);
  CHECK(definition.ai ==
        VS::test_support::Required(VS::Extract::ImportEnemyAiParameters(
            resources.battle, std::bit_cast<std::uint32_t>(source.ai_settings),
            source.sub_type)));
  const auto actor =
      VS::test_support::Required(VS::Extract::ImportEnemyActorBinding(
          resources.battle, resources.executable, resources.files,
          resources.manifest, source.model_id));
  CHECK(definition.actor == actor.actor);
  REQUIRE(definition.parts.size() == source.limbs.size());
  for (std::size_t at = 0; at < source.limbs.size(); ++at) {
    CheckDefinitionPart(definition.parts.at(at), source.limbs.at(at), body);
    CheckDefinitionActions(definition.parts.at(at), source.limbs.at(at), source,
                           resources);
  }
}

void CheckOriginalDefinition(
    content::EnemyCatalogResourceScope& scope,
    const content::ZoneEnemyFields& fields,
    const VS::Extract::EnemyDefinitionBinding& binding,
    const VS::Extract::ImportedEnemyEquipment& imported_equipment,
    const content::EquipmentTemplateCatalog& equipment,
    const VS::Actors::CharacterInit& source,
    const VS::Extract::EnemyDefinitionResources& resources,
    const content::BodyPlanDefinition& plan) {
  const auto imported = VS::test_support::Required(
      VS::Extract::ImportEnemyDefinition(fields, binding, plan, resources));
  const auto catalog = ReadImportedDefinition(
      imported, imported_equipment,
      DefinitionDependencies(
          imported_equipment, equipment,
          static_cast<content::EnemyClass>(source.enemy_class), resources,
          plan),
      [&scope](std::string_view id) { return scope.BodyBoneCount(id); },
      [&scope](std::string_view body, std::string_view animation) {
        return scope.ValidateAnimation(body, animation);
      },
      [&scope](std::string_view id) { return scope.ValidateCharacter(id); });
  const auto& definition = Enemy(catalog, binding.enemy);
  CheckDefinition(definition, source, resources, plan);
  CHECK(definition.imports ==
        std::vector<content::EnemyImportProvenance>{binding.import});
  const auto name = VS::test_support::Required(content::ZoneNameText(
      std::as_bytes(std::span(source.name)), binding.enemy));
  CHECK(definition.name.has_value() == !name.empty());
  if (definition.name) CHECK(imported.strings.at(*definition.name) == name);
}

std::uint32_t CheckedTemplateOffset(const VS::Extract::SourceFile& source,
                                    const content::ZndFile& original,
                                    std::size_t index) {
  const auto offset =
      VS::test_support::Required(content::ZndTemplateOffset(original, index));
  CHECK(std::ranges::equal(
      std::span(source.bytes).subspan(offset, content::kZndTemplateBytes),
      original.enemies.at(index).data));
  return offset;
}

void CheckSourceRecord(const VS::Extract::EnemySourceRecord& record,
                       const VS::Extract::SourceFile& znd,
                       const content::ZndFile& original, std::size_t index,
                       std::uint32_t zone_index, std::string_view hash) {
  const auto& bytes = original.enemies.at(index).data;
  const auto source = std::bit_cast<VS::Actors::CharacterInit>(bytes);
  const auto offset = CheckedTemplateOffset(znd, original, index);
  CHECK(record.original == bytes);
  CHECK(record.import ==
        content::EnemyImportProvenance{
            .id = VS::test_support::Required(content::EnemyImportId(
                znd.path, static_cast<std::uint32_t>(index))),
            .source = znd.path,
            .source_sha256 = std::string(hash),
            .zone_index = zone_index,
            .template_index = static_cast<std::uint32_t>(index),
            .template_offset = offset,
            .sub_type = source.sub_type,
            .model_id = source.model_id,
            .ai_settings = std::bit_cast<std::uint32_t>(source.ai_settings)});
}

content::BodyPlanDefinition OriginalBodyPlan(
    const content::ActorArchetypeDefinition& archetype,
    std::span<const std::string> names) {
  if (!archetype.body) FAIL("Missing source body");
  return VS::test_support::Required(VS::Extract::ImportEnemyBodyPlan(
      "bodyplan.fixture", *archetype.body, names));
}

std::size_t CheckZoneEquipmentImport(const content::DataStore& store,
                                     content::EnemyCatalogResourceScope& scope,
                                     const content::ZoneRecord& zone,
                                     const content::ZoneTableReader& read,
                                     const VS::Extract::PathIdentities& names,
                                     const VS::Extract::SourceFile& battle,
                                     const VS::Extract::SourceFile& executable,
                                     std::uint32_t zone_index,
                                     std::span<const std::string> limb_names) {
  const std::string path = content::ZoneFilePath(zone.legacy_zone);
  const auto* file = store.Find(path);
  if (file == nullptr) FAIL("Missing source ZND");
  const VS::Extract::SourceFile znd{
      path, VS::test_support::ReadModel(store.FileOf(*file))};
  const auto original =
      VS::test_support::Required(content::DecodeZndFile(znd.bytes));
  const auto hash = VS::Extract::HashOf(znd);
  REQUIRE(original.enemies.size() == zone.enemies.size());
  const auto records =
      VS::test_support::Required(VS::Extract::ReadEnemySourceRecords(
          znd, zone_index, store.Entries(), names, read));
  const auto* items = store.Items();
  const auto* materials = store.Materials();
  const auto* actions = store.Actions();
  const auto* manifest = store.Conversions();
  if (items == nullptr || materials == nullptr || actions == nullptr ||
      manifest == nullptr) {
    FAIL("Missing shared item catalogs or conversion manifest");
  }
  const content::EquipmentAppearanceResolver appearance =
      [&scope](std::string_view model,
               std::string_view material) -> std::expected<void, std::string> {
    return scope.ValidateAppearance(model, material);
  };
  for (std::size_t at = 0; at < records.size(); ++at) {
    const auto& record = zone.enemies.at(at);
    const auto& imported_source = records.at(at);
    CAPTURE(record.id);
    CHECK(record.data == original.enemies.at(at).data);
    CheckSourceRecord(imported_source, znd, original, at, zone_index, hash);
    const auto archetype =
        VS::test_support::Required(scope.Archetype(record.archetype));
    const auto body = OriginalBodyPlan(*archetype, limb_names);
    const VS::Extract::EnemyEquipmentBinding binding{
        .enemy = "enemy.fixture",
        .weapon_model = archetype->weapon ? archetype->weapon->id : "",
        .shield_model = archetype->shield ? archetype->shield->id : ""};
    const auto imported =
        VS::test_support::Required(VS::Extract::ImportEnemyEquipment(
            imported_source.fields, binding, body, *items));
    const auto equipment =
        ReadImportedEquipment(imported, *items, *materials, appearance);
    const auto source =
        std::bit_cast<VS::Actors::CharacterInit>(original.enemies.at(at).data);
    CheckImportedEquipmentGraph(imported, equipment, source, body);
    CheckSourceEquipmentModels(equipment, source, *manifest);
    const VS::Extract::EnemyDefinitionBinding definition{
        .enemy = binding.enemy,
        .species = "species.fixture",
        .loadout = imported.loadout,
        .loot = imported.loot,
        .import = imported_source.import};
    CheckOriginalDefinition(
        scope, imported_source.fields, definition, imported, equipment, source,
        {battle, executable, store.Entries(), *manifest, *archetype, *actions},
        body);
  }
  return records.size();
}

}  // namespace

TEST_CASE("Enemy equipment imports complete components and sparse sockets",
          "[enemy-equipment-import]") {
  const auto imported = ImportedEquipment();
  const auto equipment = ReadImportedEquipment(imported);
  const auto& weapon =
      AssembledWeapon(equipment, "weapon-loadout.enemy.training-guard.weapon");
  const auto& blade =
      ComponentBlade(equipment.Components(),
                     "blade-loadouts.enemy.training-guard.weapon.blade");
  CHECK(blade.attributes == content::EquipmentAttributes{-7, 9, 0});
  CHECK(blade.durability == content::EquipmentDurability{123, 456, 0, 12});
  CHECK(blade.range == content::EquipmentRange{3, 4, 5, 1, 7});
  CHECK(blade.classes[5] == -31);
  CHECK(blade.affinities[6] == 47);
  REQUIRE(weapon.gems.size() == 3);
  CHECK_FALSE(weapon.gems.at(0));
  CHECK(weapon.gems.at(1).has_value());
  CHECK_FALSE(weapon.gems.at(2));
}

TEST_CASE("Enemy equipment imports named armor and exact ordered loot",
          "[enemy-equipment-import]") {
  const auto imported = ImportedEquipment();
  const auto equipment = ReadImportedEquipment(imported);
  const auto& armor =
      ArmorTemplate(equipment.ArmorTemplates(),
                    "armor-loadouts.enemy.training-guard.armor.left-arm");
  CHECK(armor.material == "material.bronze");
  CHECK(armor.durability.max_dp == 987);
  CHECK(armor.types[1] == -17);
  CheckImportedEquipmentGraph(imported, equipment, EquipmentImportFixture());
}

TEST_CASE("Enemy equipment import refuses incomplete and inconsistent sources",
          "[enemy-equipment-import]") {
  auto source = EquipmentImportFixture();
  auto binding = EquipmentImportBinding();
  SECTION("missing item") { source.weapon.blade.id = 2; }
  SECTION("mismatched sub-id") { source.weapon.grip.sub_id = 2; }
  SECTION("wrong worn category") { source.accessory.equipment.category = 1; }
  SECTION("unsupported source capacity") { source.weapon.grip.gem_slots = 4; }
  SECTION("gem beyond capacity") { source.weapon.grip.gem_slots = 1; }
  SECTION("nonempty part without identity") { source.weapon.blade.id = 0; }
  SECTION("missing appearance") { binding.weapon_model.clear(); }
  const auto imported = VS::Extract::ImportEnemyEquipment(
      EquipmentSourceFields(source), binding, EquipmentImportBody(),
      EquipmentImportItems());
  CHECK_FALSE(imported.has_value());
}

TEST_CASE("Enemy equipment import is stable and does not mutate source rows",
          "[enemy-equipment-import]") {
  const auto source = EquipmentSourceFields(EquipmentImportFixture());
  const auto before = source.parts.at(0).cells;
  const auto first = ImportedEquipment();
  const auto second =
      VS::test_support::Required(VS::Extract::ImportEnemyEquipment(
          source, EquipmentImportBinding(), EquipmentImportBody(),
          EquipmentImportItems()));
  for (const auto& table : first.tables) {
    CHECK(content::FormatTable(table.source.spec, table.rows) ==
          ImportedTable(second, table.source.spec.name));
  }
  CHECK(source.parts.at(0).cells == before);
}

TEST_CASE("Enemy equipment imports an unarmed label without an item",
          "[enemy-equipment-import]") {
  VS::Actors::CharacterInit source;
  const auto name = VS::test_support::Required(
      content::EncodeZoneName("Unarmed{spacing:6}", "text.unarmed"));
  source.weapon.name = std::bit_cast<decltype(source.weapon.name)>(name);
  const auto imported =
      VS::test_support::Required(VS::Extract::ImportEnemyEquipment(
          EquipmentSourceFields(source),
          {.enemy = "enemy.unarmed", .weapon_model = {}, .shield_model = {}},
          EquipmentImportBody(), EquipmentImportItems()));
  const auto equipment = ReadImportedEquipment(imported);
  CHECK(equipment.Weapons().empty());
  CHECK(imported.strings.at("text.enemy.unarmed.weapon-name") ==
        "Unarmed{spacing:6}");
  CheckImportedEquipmentGraph(imported, equipment, source);
}

TEST_CASE("Enemy equipment keeps blade-only assemblies and body-plan order",
          "[enemy-equipment-import]") {
  auto source = EquipmentImportFixture();
  source.weapon.grip = {};
  source.weapon.gems = {};
  source.weapon.drop_rate = 0;
  auto body = EquipmentImportBody();
  std::ranges::reverse(body.parts);
  const auto imported =
      VS::test_support::Required(VS::Extract::ImportEnemyEquipment(
          EquipmentSourceFields(source), EquipmentImportBinding(), body,
          EquipmentImportItems()));
  const auto equipment = ReadImportedEquipment(imported);
  CheckImportedEquipmentGraph(imported, equipment, source);
  CHECK_FALSE(
      AssembledWeapon(equipment, "weapon-loadout.enemy.training-guard.weapon")
          .grip);
}

TEST_CASE("Enemy equipment import rejects foreign and repeated source slots",
          "[enemy-equipment-import]") {
  auto source = EquipmentSourceFields(EquipmentImportFixture());
  SECTION("missing limb") { source.limbs.pop_back(); }
  SECTION("repeated limb") { source.limbs.at(1) = source.limbs.at(0); }
  SECTION("missing equipment") { source.parts.pop_back(); }
  SECTION("repeated equipment") { source.parts.at(1) = source.parts.at(0); }
  SECTION("foreign owner") {
    SetTemplateCell(content::ZoneTableSpec(content::ZoneTable::kParts),
                    source.parts.at(0).cells, "enemy", "source.foreign");
  }
  const auto imported = VS::Extract::ImportEnemyEquipment(
      source, EquipmentImportBinding(), EquipmentImportBody(),
      EquipmentImportItems());
  CHECK_FALSE(imported);
}

namespace {
VS::Actors::CharacterInit DefinitionImportFixture() {
  auto source = EquipmentImportFixture();
  source.sub_type = 0xAC;
  source.model_id = 9;
  source.hp = 321;
  source.mp = 0;
  source.strength = 55;
  source.intelligence = 67;
  source.agility = 31;
  source.reach = 7;
  source.recovery_delay_bonus = 211;
  source.material = 5;
  source.walk_speed = 23;
  source.gait_class = 2;
  source.run_speed = 41;
  source.ai_settings = std::bit_cast<std::int32_t>(std::uint32_t{0xFFFFFFFC});
  source.status_immunities =
      std::bit_cast<std::int32_t>(std::uint32_t{0x80000000});
  source.mobility_limbs = {0, 4};
  source.default_target_limb = 5;
  const auto name = VS::test_support::Required(
      content::EncodeZoneName("Training Guard", "fixture name"));
  source.name = std::bit_cast<decltype(source.name)>(name);
  auto& limb = source.limbs[2];
  limb.hp = 219;
  limb.agility_defense_bonus = 249;
  limb.chain_evasion = 131;
  limb.types[2] = -31;
  limb.affinities[6] = 91;
  limb.dp_splash = {0, 23, 100, 5, 255, 1};
  limb.actions[0] = {.action_id = 145, .effect_model = 0x92, .index = 0};
  limb.actions[1] = {.action_id = 165, .effect_model = 1, .index = 1};
  limb.actions[2] = {.action_id = 0, .effect_model = 2, .index = 2};
  limb.actions[3] = {.action_id = 1, .effect_model = 1, .index = 3};
  return source;
}

struct DefinitionResourcesFixture {
  VS::Extract::SourceFile battle{"BATTLE/BATTLE.PRG",
                                 std::vector<std::byte>(0x88FDC)};
  VS::Extract::SourceFile executable{"SLUS_010.40",
                                     std::vector<std::byte>(0x40788)};
  content::ConversionManifest manifest;
  content::ActorArchetypeDefinition archetype;
  content::ActionCatalog actions;

  DefinitionResourcesFixture() {
    for (std::size_t at = 0; at < actions.actions.size(); ++at) {
      actions.actions.at(at).id = "action.fixture-" + std::to_string(at);
      actions.actions.at(at).name = "Fixture Action";
    }
    auto body = std::make_shared<content::ShpModelDocument>();
    body->source = "OBJ/09.SHP";
    body->shp.bones.resize(1);
    body->sequence_bank_ids.special[1] = "animation.fixture";
    body->sequences.push_back(
        {.id = "animation.fixture",
         .animation = {.source = "OBJ/09_SP2.SEQ",
                       .source_sha256 = std::string(64, 'a'),
                       .file = {}}});
    archetype.id = "archetype.fixture";
    archetype.source = "MAP/Z001U00.ZUD";
    archetype.header.model_id = 2;
    archetype.body = std::move(body);
  }

  VS::Extract::EnemyDefinitionResources Resources() const {
    return {battle, executable, {}, manifest, archetype, actions};
  }

  std::expected<std::string, std::string> Read(std::string_view path) const {
    if (path != content::kActionsPath) {
      return std::unexpected("unexpected fixture table");
    }
    return content::FormatActions(actions);
  }

  content::ZoneEnemyFields Fields(
      const VS::Actors::CharacterInit& source) const {
    return EquipmentSourceFields(
        source, [this](std::string_view path) { return Read(path); });
  }
};

content::ZndFile DefinitionSourceZone() {
  content::ZndFile zone;
  zone.rooms.resize(7, {.sector = 99, .bytes = 2048});
  zone.textures = std::vector<std::vector<std::byte>>{{std::byte{1}}};
  for (std::size_t at = 0; at < 2; ++at) {
    auto source = DefinitionImportFixture();
    source.hp = static_cast<std::int16_t>(300 + at);
    auto bytes = std::bit_cast<content::ZndTemplate>(source);
    VS::test_support::UseReservedBytes(bytes, at);
    zone.enemies.push_back(
        {.zud = {.sector = 100, .bytes = 2048}, .data = bytes});
  }
  return zone;
}

std::vector<content::DataStore::Entry> DefinitionSourceFiles() {
  return {{.path = "MAP/Z001U00.ZUD", .lba = 100, .size = 1200, .form = "raw"}};
}

// The fixture ZUD's archetype identity.
VS::Extract::PathIdentities DefinitionArchetypes() {
  return {{"MAP/Z001U00.ZUD",
           {.id = "archetype.training-guard", .display_name = "Guard"}}};
}

VS::Extract::EnemyDefinitionBinding DefinitionBinding(
    const VS::Actors::CharacterInit& source) {
  return {.enemy = "enemy.training-guard",
          .species = "species.fixture",
          .loadout = "loadout.enemy.training-guard",
          .loot = "loot.enemy.training-guard",
          .import = {
              .id = "enemy-import.map.zone001.0",
              .source = "MAP/ZONE001.ZND",
              .source_sha256 = std::string(64, 'a'),
              .zone_index = 1,
              .template_index = 0,
              .template_offset = 52,
              .sub_type = source.sub_type,
              .model_id = source.model_id,
              .ai_settings = std::bit_cast<std::uint32_t>(source.ai_settings)}};
}

content::EnemyCatalog ReadFixtureDefinition(
    const DefinitionResourcesFixture& fixture,
    const VS::Actors::CharacterInit& source,
    const VS::Extract::ImportedEnemyDefinition& imported,
    const std::string& legacy_kind = {},
    const std::function<void(VS::Extract::ImportedEnemyEquipment&)>&
        author_equipment = {},
    const content::BodyPlanDefinition& body = EquipmentImportBody(),
    const content::ItemCatalog& items = EquipmentImportItems()) {
  auto equipment = VS::test_support::Required(VS::Extract::ImportEnemyEquipment(
      fixture.Fields(source), EquipmentImportBinding(), EquipmentImportBody(),
      EquipmentImportItems()));
  if (author_equipment) author_equipment(equipment);
  return ReadImportedDefinition(
      imported, equipment,
      DefinitionDependencies(equipment, ReadImportedEquipment(equipment, items),
                             content::EnemyClass::kHuman, fixture.Resources(),
                             body, legacy_kind),
      [](std::string_view) -> std::expected<std::size_t, std::string> {
        return 1;
      },
      [](std::string_view,
         std::string_view bank) -> std::expected<void, std::string> {
        if (bank != "animation.fixture") {
          return std::unexpected("unknown fixture bank");
        }
        return {};
      });
}

using Archetype = content::ActorArchetypeDefinition;
using Archetypes = std::vector<std::shared_ptr<const Archetype>>;

std::shared_ptr<Archetype> SharingArchetype(std::string id) {
  auto archetype =
      std::make_shared<Archetype>(DefinitionResourcesFixture{}.archetype);
  archetype->id = std::move(id);
  archetype->source_sha256 = std::string(64, 'a');
  auto weapon = std::make_shared<content::WepModelDocument>();
  weapon->id = "model.fixture-weapon";
  archetype->weapon = weapon;
  archetype->shield = weapon;
  archetype->body_model_id = "model.fixture-body";
  archetype->weapon_model_id = weapon->id;
  archetype->shield_model_id = weapon->id;
  auto animation = std::make_shared<content::SeqFile>();
  animation->bones = 1;
  archetype->common_animation = animation;
  archetype->battle_animation = animation;
  archetype->common_animation_id = "animation.fixture-common";
  archetype->battle_animation_id = "animation.fixture-battle";
  return archetype;
}

void ChangeSharingIdentity(Archetype& archetype, std::string_view change) {
  if (change == "body-alias") archetype.body_model_id = "model.alias";
  if (change == "weapon-alias") archetype.weapon_model_id = "model.alias";
  if (change == "shield-alias") archetype.shield_model_id = "model.alias";
  if (change == "common-reference") {
    archetype.common_animation_id = "animation.other";
  }
  if (change == "battle-reference") {
    archetype.battle_animation_id = "animation.other";
  }
}

void ChangeSharingResource(Archetype& archetype, std::string_view change) {
  if (!archetype.body || !archetype.weapon || !archetype.shield ||
      !archetype.common_animation) {
    FAIL("Missing sharing fixture resources");
  }
  auto body = std::make_shared<content::ShpModelDocument>(*archetype.body);
  auto weapon = std::make_shared<content::WepModelDocument>(*archetype.weapon);
  auto shield = std::make_shared<content::WepModelDocument>(*archetype.shield);
  auto animation =
      std::make_shared<content::SeqFile>(*archetype.common_animation);
  ChangeSharingIdentity(archetype, change);
  if (change == "body-reference") body->id = "model.other";
  if (change == "body-payload") body->shp.bones.at(0).tag = 1;
  if (change == "special-bank") {
    body->sequence_bank_ids.special.at(1) = "animation.other";
  }
  if (change == "weapon-reference") weapon->id = "model.other-weapon";
  if (change == "weapon-payload") weapon->wep.rotations.resize(1);
  if (change == "shield-reference") shield->id = "model.other-shield";
  if (change == "shield-payload") shield->wep.rotations.resize(1);
  if (change == "header") ++archetype.header.model_id;
  if (change == "material") ++archetype.header.weapon_material;
  archetype.body = std::move(body);
  archetype.weapon = std::move(weapon);
  archetype.shield = std::move(shield);
  ++animation->bones;
  if (change == "common-animation") archetype.common_animation = animation;
  if (change == "battle-animation") archetype.battle_animation = animation;
  if (change == "weapon-presence") {
    archetype.weapon.reset();
    archetype.weapon_model_id.reset();
  }
  if (change == "shield-presence") {
    archetype.shield.reset();
    archetype.shield_model_id.reset();
  }
  if (change == "common-presence") {
    archetype.common_animation.reset();
    archetype.common_animation_id.reset();
  }
  if (change == "battle-presence") {
    archetype.battle_animation.reset();
    archetype.battle_animation_id.reset();
  }
}

Archetypes OriginalArchetypes(const content::DataStore& store) {
  const auto zones = VS::test_support::Required(
      VS::Extract::ReadSourceZoneTemplates(store.Root(), store.Entries()));
  Archetypes archetypes;
  for (const auto& zone : zones) {
    for (const auto& enemy : zone.enemies) {
      archetypes.push_back(VS::test_support::Required(
          content::LoadActorArchetypeDefinition(store, enemy.archetype)));
    }
  }
  return archetypes;
}

std::vector<std::byte> RebuiltArchetype(
    const content::DataStore& store, const Archetype& archetype,
    std::span<const std::uint8_t> event_lengths) {
  const auto* file = store.Find(archetype.source);
  if (file == nullptr) FAIL("Missing original archetype source");
  return VS::test_support::Required(content::LoadConvertedArchetype(
      store, {.lba = file->lba,
              .rounded_size = std::uint64_t{file->SectorCount()} *
                              content::DataStore::kDataSectorBytes,
              .event_lengths = event_lengths}));
}

void CheckSharedArchetypeRebuilds(
    const content::DataStore& store, const Archetypes& archetypes,
    const std::map<std::string, std::string>& aliases,
    std::span<const std::uint8_t> event_lengths) {
  std::map<std::string, std::vector<std::byte>> owners;
  for (const auto& archetype : archetypes) {
    if (aliases.at(archetype->id) == archetype->id) {
      owners.emplace(archetype->id,
                     RebuiltArchetype(store, *archetype, event_lengths));
    }
  }
  CHECK(owners.size() < archetypes.size());
  for (const auto& archetype : archetypes) {
    CAPTURE(archetype->id, aliases.at(archetype->id));
    CHECK(RebuiltArchetype(store, *archetype, event_lengths) ==
          owners.at(aliases.at(archetype->id)));
  }
}

VS::Extract::EnemySourceCollection OriginalEnemySources(const fs::path& root) {
  const auto resources =
      VS::test_support::Required(content::DataStore::LoadResources(root));
  CHECK(resources->CatalogTables() == nullptr);
  return VS::test_support::Required(VS::Extract::ReadEnemySources(
      *resources,
      [&root](
          std::string_view path) -> std::expected<std::string, std::string> {
        if (path != content::kActionsPath && path != content::kItemTablePath) {
          return std::unexpected("unexpected source table " +
                                 std::string(path));
        }
        return Read(root / VS::Platform::Utf8Path(path));
      }));
}
}  // namespace

TEST_CASE(
    "Enemy source collection retains sorted empty inputs without catalogs",
    "[enemy-source-collection]") {
  const auto bytes = VS::test_support::Required(content::EncodeZndFile({}));
  const std::vector<VS::Extract::SourceFile> sources{
      {"MAP/ZONE002.ZND", bytes}, {"MAP/ZONE001.ZND", bytes}};
  const VS::test_support::ModelRoot root(sources);
  Write(root.Root() / "catalogs" / "world" / "zones.csv", "invalid old zones");
  Write(root.Root() / "catalogs" / "enemies" / "enemies.csv",
        "invalid old graph");
  Write(root.Root() / ".cache" / "catalog.sqlite", "unchanged cache");
  const auto* active = content::DataStore::Get();
  const auto resources = VS::test_support::Required(
      content::DataStore::LoadResources(root.Root()));
  const auto collected =
      VS::test_support::Required(VS::Extract::ReadEnemySources(*resources, {}));
  CHECK(collected.zones ==
        std::vector<content::SourceDependency>{
            {sources.at(1).path, VS::Extract::HashOf(sources.at(1))},
            {sources.at(0).path, VS::Extract::HashOf(sources.at(0))}});
  CHECK(collected.records.empty());
  CHECK(collected.archetypes.empty());
  CHECK(collected.canonical_archetypes.empty());
  CHECK(content::DataStore::Get() == active);
  CHECK(Read(root.Root() / ".cache" / "catalog.sqlite") == "unchanged cache");
}

TEST_CASE("Enemy source collection refuses malformed or missing source inputs",
          "[enemy-source-collection]") {
  VS::Extract::SourceFile source{
      "MAP/ZONE001.ZND",
      VS::test_support::Required(content::EncodeZndFile({}))};
  const std::string failure =
      GENERATE("path", "number", "overflow", "noncanonical", "truncated",
               "missing", "size", "form", "no-zones");
  CAPTURE(failure);
  if (failure == "path") source.path = "OTHER/ZONE001.ZND";
  if (failure == "number") source.path = "MAP/ZONEbad.ZND";
  if (failure == "overflow") source.path = "MAP/ZONE4294967296.ZND";
  if (failure == "noncanonical") source.path = "MAP/ZONE0001.ZND";
  if (failure == "truncated") source.bytes.pop_back();
  if (failure == "no-zones") source.path = "unrelated.bin";
  const VS::test_support::ModelRoot root({source});
  const auto file = root.Root() / "disc" / VS::Platform::Utf8Path(source.path);
  if (failure == "missing") fs::remove(file);
  if (failure == "size") Write(file, "wrong size");
  if (failure == "form") {
    Write(root.Root() / "files.tsv",
          std::format("lba\tsize\tform\tpath\n100\t{}\txa\t{}\n",
                      source.bytes.size(), source.path));
  }
  const auto resources = VS::test_support::Required(
      content::DataStore::LoadResources(root.Root()));
  CHECK_FALSE(VS::Extract::ReadEnemySources(*resources, {}));
}

TEST_CASE("Enemy source collection requires a real typed archetype producer",
          "[enemy-source-collection]") {
  const DefinitionResourcesFixture fixture;
  const VS::test_support::ModelRoot root(
      {{"MAP/Z001U00.ZUD", std::vector<std::byte>(1200)},
       {"MAP/ZONE001.ZND", VS::test_support::Required(content::EncodeZndFile(
                               DefinitionSourceZone()))}});
  const auto* active = content::DataStore::Get();
  const auto resources = VS::test_support::Required(
      content::DataStore::LoadResources(root.Root()));
  const auto collected = VS::Extract::ReadEnemySources(
      *resources,
      [&fixture](std::string_view path) { return fixture.Read(path); });
  INFO(VS::test_support::ErrorOf(collected));
  if (collected) FAIL("Unregistered archetype accepted");
  CHECK(collected.error().contains("archetype.training-guard"));
  CHECK(content::DataStore::Get() == active);
  CHECK_FALSE(fs::exists(root.Root() / ".cache" / "catalog.sqlite"));
}

TEST_CASE(
    "Enemy source collection reconciles original zones without legacy tables",
    "[enemy-source-collection][extract]") {
  const auto models = VS::test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  const auto* active = content::DataStore::Get();
  const auto collected =
      OriginalEnemySources(models->parent_path().parent_path());
  CHECK(collected.zones.size() == 256);
  CHECK(collected.records.size() == 455);
  CHECK(collected.archetypes.size() == 455);
  CHECK(std::ranges::count_if(collected.canonical_archetypes,
                              [](const auto& entry) {
                                return entry.first == entry.second;
                              }) == 335);
  CHECK(std::ranges::is_sorted(collected.records, {}, [](const auto& record) {
    return std::pair(record.import.source, record.import.template_index);
  }));
  CHECK(content::DataStore::Get() == active);
}

TEST_CASE("Enemy archetype sharing ignores only root provenance and ordering",
          "[enemy-archetype-sharing]") {
  const auto first = SharingArchetype("archetype.first");
  const auto second = SharingArchetype("archetype.second");
  second->source = "MAP/Z009U01.ZUD";
  second->source_sha256 = std::string(64, 'b');
  Archetypes inputs{second, first, second};
  const auto aliases =
      VS::test_support::Required(VS::Extract::CanonicalEnemyArchetypes(inputs));
  CHECK(aliases == std::map<std::string, std::string>{
                       {"archetype.first", "archetype.first"},
                       {"archetype.second", "archetype.first"}});
  std::ranges::reverse(inputs);
  CHECK(VS::test_support::Required(
            VS::Extract::CanonicalEnemyArchetypes(inputs)) == aliases);
  CHECK(second->id == "archetype.second");
  CHECK(second->source == "MAP/Z009U01.ZUD");
}

TEST_CASE("Enemy archetype sharing preserves every distinct resource binding",
          "[enemy-archetype-sharing]") {
  const auto first = SharingArchetype("archetype.first");
  const auto second = SharingArchetype("archetype.second");
  const std::string change = GENERATE(
      "body-reference", "body-payload", "special-bank", "weapon-reference",
      "weapon-payload", "shield-reference", "shield-payload", "header",
      "material", "common-animation", "battle-animation", "weapon-presence",
      "shield-presence", "common-presence", "battle-presence",
      "common-reference", "battle-reference", "body-alias", "weapon-alias",
      "shield-alias");
  CAPTURE(change);
  ChangeSharingResource(*second, change);
  const Archetypes inputs{first, second};
  const auto aliases =
      VS::test_support::Required(VS::Extract::CanonicalEnemyArchetypes(inputs));
  CHECK(aliases.at(first->id) != aliases.at(second->id));
}

TEST_CASE("Enemy archetype sharing refuses incomplete or conflicting snapshots",
          "[enemy-archetype-sharing]") {
  const auto first = SharingArchetype("archetype.first");
  auto second = SharingArchetype("archetype.first");
  const std::string failure =
      GENERATE("null", "id", "body", "source", "hash", "resource");
  CAPTURE(failure);
  if (failure == "id") second->id = "invalid id";
  if (failure == "body") second->body.reset();
  if (failure == "source") second->source = "MAP/Z009U01.ZUD";
  if (failure == "hash") second->source_sha256 = std::string(64, 'b');
  if (failure == "resource") ++second->header.model_id;
  if (failure == "null") second.reset();
  const Archetypes inputs{first, second};
  CHECK_FALSE(VS::Extract::CanonicalEnemyArchetypes(inputs));
}

TEST_CASE(
    "Original enemy archetype sharing preserves complete rebuilt resources",
    "[enemy-archetype-sharing][extract]") {
  const auto models = VS::test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  const auto root = models->parent_path().parent_path();
  content::DataStore::ScopedOverride restore;
  const auto opened = content::DataStore::OpenShared(root);
  if (!opened) FAIL(opened.error());
  const auto* store = content::DataStore::Get();
  if (store == nullptr) FAIL("Missing source store");
  const auto archetypes = OriginalArchetypes(*store);
  const auto aliases = VS::test_support::Required(
      VS::Extract::CanonicalEnemyArchetypes(archetypes));
  REQUIRE(archetypes.size() == 455);
  REQUIRE(aliases.size() == archetypes.size());
  CheckSharedArchetypeRebuilds(
      *store, archetypes, aliases,
      VS::test_support::ExtractedEventLengths(*models));
}

TEST_CASE("Enemy source records authenticate original fields and provenance",
          "[enemy-source-records]") {
  const DefinitionResourcesFixture fixture;
  const auto zone = DefinitionSourceZone();
  const VS::Extract::SourceFile source{
      "MAP/ZONE001.ZND",
      VS::test_support::Required(content::EncodeZndFile(zone))};
  const auto records =
      VS::test_support::Required(VS::Extract::ReadEnemySourceRecords(
          source, 1, DefinitionSourceFiles(), DefinitionArchetypes(),
          [&fixture](std::string_view path) { return fixture.Read(path); }));
  REQUIRE(records.size() == zone.enemies.size());
  for (std::size_t at = 0; at < records.size(); ++at) {
    const auto& record = records.at(at);
    auto expected = DefinitionBinding(DefinitionImportFixture()).import;
    expected.id = VS::test_support::Required(
        content::EnemyImportId(source.path, static_cast<std::uint32_t>(at)));
    expected.source_sha256 = VS::Extract::HashOf(source);
    expected.template_index = static_cast<std::uint32_t>(at);
    expected.template_offset = CheckedTemplateOffset(source, zone, at);
    CHECK(record.import == expected);
    CHECK(record.original == zone.enemies.at(at).data);
    const auto fields = VS::test_support::Required(
        VS::Extract::enemy_source::ReadSourceFields(record.fields));
    CHECK(fields.enemy.at("hp").value == 300 + static_cast<std::int64_t>(at));
    CHECK(fields.enemy.at("archetype").text == "archetype.training-guard");
  }
}

TEST_CASE("Enemy source records refuse inconsistent or unresolved originals",
          "[enemy-source-records]") {
  const DefinitionResourcesFixture fixture;
  auto zone = DefinitionSourceZone();
  auto files = DefinitionSourceFiles();
  const std::string failure =
      GENERATE("selector", "truncated", "zud", "size", "reserved", "actions");
  CAPTURE(failure);
  if (failure == "reserved") {
    VS::test_support::UseReservedBytes(zone.enemies.at(1).data, 0);
  }
  VS::Extract::SourceFile source{
      "MAP/ZONE001.ZND",
      VS::test_support::Required(content::EncodeZndFile(zone))};
  if (failure == "selector") source.path = "MAP/ZONE002.ZND";
  if (failure == "truncated") source.bytes.pop_back();
  if (failure == "zud") files.clear();
  if (failure == "size") files.front().size = 4096;
  const auto records = VS::Extract::ReadEnemySourceRecords(
      source, 1, files, DefinitionArchetypes(),
      [&fixture, &failure](
          std::string_view path) -> std::expected<std::string, std::string> {
        if (failure == "actions") {
          return std::unexpected("fixture actions unavailable");
        }
        return fixture.Read(path);
      });
  CHECK_FALSE(records);
}

TEST_CASE("Enemy source import retains an empty original zone",
          "[enemy-source-records]") {
  const VS::Extract::SourceFile source{
      "MAP/ZONE000.ZND",
      VS::test_support::Required(content::EncodeZndFile({}))};
  const auto records = VS::test_support::Required(
      VS::Extract::ReadEnemySourceRecords(source, 0, {}, {}, {}));
  CHECK(records.empty());
}

TEST_CASE(
    "Enemy definitions reload complete source values and ordered bindings",
    "[enemy-definition-import]") {
  const DefinitionResourcesFixture fixture;
  const auto source = DefinitionImportFixture();
  auto body = EquipmentImportBody();
  auto fields = fixture.Fields(source);
  std::ranges::reverse(body.parts);
  std::ranges::reverse(fields.limbs);
  std::ranges::reverse(fields.parts);
  const auto binding = DefinitionBinding(source);
  const auto imported =
      VS::test_support::Required(VS::Extract::ImportEnemyDefinition(
          fields, binding, body, fixture.Resources()));
  const auto catalog = ReadFixtureDefinition(fixture, source, imported);
  const auto& definition = Enemy(catalog, binding.enemy);
  CheckDefinition(definition, source, fixture.Resources());
  CHECK(definition.imports ==
        std::vector<content::EnemyImportProvenance>{binding.import});
  REQUIRE(definition.name);
  CHECK(imported.strings.at(*definition.name) == "Training Guard");
}

namespace {
template <typename Imported>
std::vector<ArmorCells>& ImportedRows(Imported& imported,
                                      std::string_view table) {
  const auto found = std::ranges::find_if(
      imported.tables,
      [table](const auto& rows) { return rows.source.spec.name == table; });
  if (found == imported.tables.end()) FAIL("Missing imported table");
  return found->rows;
}

std::string TemplateCell(const content::TableSpec& spec,
                         const ArmorCells& cells, std::string_view name) {
  const auto found =
      std::ranges::find(spec.columns, name, &content::ColumnSpec::name);
  if (found == spec.columns.end()) FAIL("Unknown template fixture column");
  return cells.at(static_cast<std::size_t>(found - spec.columns.begin()));
}

struct TemplateFixture {
  DefinitionResourcesFixture resources;
  VS::Actors::CharacterInit source = DefinitionImportFixture();
  VS::Extract::EnemyDefinitionBinding binding = DefinitionBinding(source);
  VS::Battle::Ai::ActorAiSettingsTables tables =
      VS::test_support::SourceSettingsTables(resources.battle.bytes);
  content::ConversionManifest models = EquipmentImportModels();
  std::string legacy_kind = "172";
  content::BodyPlanDefinition body = EquipmentImportBody();
  content::ItemCatalog items = EquipmentImportItems();

  // Every original template numbers its actions by slot and marks each limb
  // with armour material; the catalog keeps neither separately.
  TemplateFixture() {
    source.recovery_delay_bonus = 19;
    for (auto& limb : source.limbs) {
      for (std::size_t slot = 0; slot < limb.actions.size(); ++slot) {
        limb.actions[slot].index = static_cast<std::uint8_t>(slot);
      }
      limb.armor.opaque32 = static_cast<std::uint8_t>(limb.armor.material != 0);
    }
  }

  VS::Actors::EnemySpecialSlotResolver Slots() const {
    return [this](const content::EnemyDefinition& enemy, std::uint8_t category,
                  std::uint8_t slot)
               -> std::expected<VS::Actors::EnemySpecialSlot, std::string> {
      const auto bound = VS::Extract::ImportEnemyAnimationBinding(
          resources.battle, {}, {}, resources.archetype,
          enemy.actor.legacy_model_id.value_or(0), category, 141,
          static_cast<std::uint8_t>(slot + 1));
      if (!bound) return std::unexpected(bound.error());
      return VS::Actors::EnemySpecialSlot{bound->animation,
                                          bound->refuse_animation};
    };
  }

  VS::Extract::ImportedEnemyDefinition Definition() const {
    return VS::test_support::Required(VS::Extract::ImportEnemyDefinition(
        resources.Fields(source), binding, EquipmentImportBody(),
        resources.Resources()));
  }

  content::EnemyCatalog Catalog() const {
    return ReadFixtureDefinition(resources, source, Definition(), legacy_kind);
  }

  // Edits the imported rows before the catalog reads them, as an authored
  // definition the extractor could not have produced.
  std::function<void(VS::Extract::ImportedEnemyDefinition&)> author;
  std::function<void(VS::Extract::ImportedEnemyEquipment&)> author_equipment;

  std::expected<VS::Actors::CharacterTemplate, std::string> Build(
      bool with_slots = true) const {
    auto imported = Definition();
    if (author) author(imported);
    const auto equipment =
        VS::test_support::Required(VS::Extract::ImportEnemyEquipment(
            resources.Fields(source), EquipmentImportBinding(),
            EquipmentImportBody(), EquipmentImportItems()));
    const auto catalog =
        ReadFixtureDefinition(resources, source, imported, legacy_kind,
                              author_equipment, body, items);
    const auto names = DefinitionNames(imported, equipment);
    const auto ref = catalog.Find(binding.enemy);
    if (!ref) FAIL("Missing fixture enemy");
    return VS::Actors::BuildEnemyTemplate(
        {catalog, names, models, tables, with_slots ? Slots() : nullptr}, *ref);
  }
};

auto& RequiredEquipment(auto& character) {
  auto& equipment = character.equipment;
  if (!equipment) FAIL("Missing expected equipment");
  return *equipment;
}

void ResolveExpectedEquipment(VS::Actors::TemplateEquipment& equipment,
                              const content::ItemCatalog& items) {
  const auto own = [&items](VS::Items::EquipmentPart& part) {
    if (part.id == 0) return;
    const auto ref = items.FindLegacy(part.id);
    const auto* definition = ref ? items.Get(*ref) : nullptr;
    if (definition == nullptr) FAIL("Missing expected equipment identity");
    part.definition = definition->id;
    part.kind = definition->kind;
  };
  own(equipment.weapon.blade);
  const auto binding = EquipmentImportBinding();
  equipment.weapon.blade.appearance = content::EquipmentAppearance{
      binding.weapon_model, equipment.weapon.blade.material_id};
  own(equipment.weapon.grip);
  for (auto& gem : equipment.weapon.gems) own(gem);
  own(equipment.shield.base);
  equipment.shield.base.appearance = content::EquipmentAppearance{
      binding.shield_model, equipment.shield.base.material_id};
  for (auto& gem : equipment.shield.gems) own(gem);
  own(equipment.accessory.equipment);
  for (auto& armor : equipment.armor) own(armor.equipment);
}
}  // namespace

TEST_CASE("Enemy templates rebuild the source template from the catalog",
          "[enemy-templates]") {
  const TemplateFixture fixture;
  const auto built = fixture.Build();
  if (!built) FAIL(built.error());
  auto expected = VS::Actors::DecodeCharacterTemplate(fixture.source);
  const auto terminator =
      expected.name.find(std::bit_cast<char>(std::uint8_t{0xE7}));
  if (terminator != std::string::npos) expected.name.resize(terminator + 1);
  const auto ai = [&fixture](std::int32_t word) {
    return VS::test_support::Required(VS::Extract::ImportEnemyAiParameters(
        fixture.resources.battle, std::bit_cast<std::uint32_t>(word),
        fixture.source.sub_type));
  };
  CHECK(ai(built->ai_settings) == ai(expected.ai_settings));
  expected.ai_settings = built->ai_settings;
  for (auto& limb : expected.limbs) limb.affinities.back() = 0;
  for (std::size_t part = 0; part < expected.limbs.size(); ++part) {
    expected.limbs[part].anchor_bone = fixture.body.parts[part].bone;
  }
  // Action 1 plays no special animation, so its selector is not kept.
  expected.limbs[2].actions[0].effect_model = 2;
  expected.limbs[2].actions[3].effect_model = 0;
  // The spawn loads the ZUD of the archetype the catalog names.
  expected.archetype = fixture.resources.archetype.id;
  ResolveExpectedEquipment(RequiredEquipment(expected), fixture.items);
  CHECK(built->name == expected.name);
  CHECK(built->limbs == expected.limbs);
  CHECK(built->equipment == expected.equipment);
  CHECK(*built == expected);
}

TEST_CASE("An enemy model without a numbered disc path retains its appearance",
          "[enemy-templates][native-item-appearance]") {
  TemplateFixture fixture;
  auto& source = fixture.models.outputs.at(0);
  source.source = "models/training.WEP";
  const auto built = VS::test_support::Required(fixture.Build());
  const auto& blade = RequiredEquipment(built).weapon.blade;
  REQUIRE(blade.appearance);
  if (!blade.appearance) return;
  CHECK(blade.appearance->model == source.id);
  CHECK(blade.import_model == 0);
  CHECK(built.blade_category == fixture.source.weapon.blade.category);
}

TEST_CASE("Enemy templates own equipment without original item numbers",
          "[enemy-templates][native-equipment-identity]") {
  TemplateFixture fixture;
  const auto original = fixture.items.Definitions();
  std::vector<content::ItemDefinition> definitions(original.begin(),
                                                   original.end());
  for (auto& definition : definitions) definition.legacy_id.reset();
  fixture.items = VS::test_support::Required(
      content::ItemCatalog::Create(std::move(definitions)));
  const auto built = VS::test_support::Required(fixture.Build());
  const auto& gear = RequiredEquipment(built);
  CHECK(gear.weapon.blade.definition == "blade.training");
  CHECK(gear.weapon.grip.definition == "grip.training");
  CHECK(gear.weapon.gems[1].definition == "gem.training");
  CHECK(gear.shield.base.definition == "shield.round");
  CHECK(gear.accessory.equipment.definition == "accessory.charm");
  CHECK(gear.armor[2].equipment.definition == "armor.helm");
  CHECK((gear.weapon.blade.id == 0 && gear.shield.base.id == 0 &&
         gear.weapon.gems[1].id == 0));
  CHECK(
      (built.blade_model == std::bit_cast<std::uint8_t>(
                                fixture.source.weapon.blade.weapon_model_id) &&
       built.blade_category == fixture.source.weapon.blade.category &&
       built.weapon_material == fixture.source.weapon.material));
}

TEST_CASE(
    "Native enemy templates retain reach and delay beyond their original bits",
    "[enemy-templates][action-reach]") {
  TemplateFixture fixture;
  fixture.author = [](auto& imported) {
    auto& enemy = ImportedRows(imported, "enemies").at(0);
    SetEnemyCell(enemy, "reach", "33");
    SetEnemyCell(enemy, "recovery_delay_bonus", "211");
  };
  const auto built = VS::test_support::Required(fixture.Build());
  CHECK(built.reach == 33);
  CHECK(built.recovery_delay_bonus == 211);
}

TEST_CASE("Enemy templates refuse what the live template cannot hold",
          "[enemy-templates]") {
  TemplateFixture fixture;
  std::string refusal;
  bool with_slots = true;
  SECTION("weapon range plus reach cannot fit in the targeting volume") {
    fixture.author = [](auto& imported) {
      SetEnemyCell(ImportedRows(imported, "enemies").at(0), "reach", "255");
    };
    refusal = "weapon range plus reach";
  }
  SECTION("species without a legacy kind") {
    fixture.legacy_kind.clear();
    refusal = "has no legacy kind";
  }
  SECTION("orbiting boss without an orbiting kind") {
    fixture.legacy_kind = "171";
    refusal = "orbiting_boss disagrees";
  }
  SECTION("special animation without a resolver") {
    with_slots = false;
    refusal = "missing special-animation resolver";
  }
  const auto built = fixture.Build(with_slots);
  REQUIRE_FALSE(built);
  CAPTURE(built.error());
  CHECK(built.error().starts_with(fixture.binding.enemy));
  CHECK(built.error().contains(refusal));
}

TEST_CASE("Enemy templates bind a native-only action by identity",
          "[enemy-templates][enemy-actions]") {
  TemplateFixture fixture;
  auto native = fixture.resources.actions.actions.at(1);
  native.id = "action.native-strike";
  fixture.resources.actions.native_actions.push_back(native);
  fixture.author = [](auto& imported) {
    auto& rows = ImportedRows(imported, "enemy-actions");
    const auto& spec = content::EnemyActionTableSpec();
    for (auto& row : rows) {
      if (TemplateCell(spec, row, "action") == "action.fixture-1") {
        SetTemplateCell(spec, row, "action", "action.native-strike");
      }
    }
  };
  const auto built = VS::test_support::Required(fixture.Build());
  CHECK(built.limbs.at(2).actions.at(3).action_id == 256);
}

TEST_CASE("Enemy templates retain more than four actions per part",
          "[enemy-templates][actions]") {
  TemplateFixture fixture;
  fixture.author = [](auto& imported) {
    auto& rows = ImportedRows(imported, "enemy-actions");
    const auto& spec = content::EnemyActionTableSpec();
    const auto set = TemplateCell(spec, rows.at(0), "set");
    const auto held = std::ranges::count_if(rows, [&](const auto& row) {
      return TemplateCell(spec, row, "set") == set;
    });
    for (auto order = held; order <= 4; ++order) {
      auto row = rows.at(0);
      SetTemplateCell(spec, row, "id", std::format("{}.extra{}", set, order));
      SetTemplateCell(spec, row, "order", std::to_string(order));
      rows.push_back(std::move(row));
    }
  };
  const auto built = fixture.Build(true);
  REQUIRE(built);
  const auto& actions = built->limbs.at(0).actions;
  REQUIRE(actions.size() == 5);
  CHECK(actions.at(4).index == 4);
  CHECK(actions.at(4).action_id == actions.at(0).action_id);
}

namespace {
void AuthorTailPart(VS::Extract::ImportedEnemyDefinition& imported) {
  auto& rows = ImportedRows(imported, "enemy-parts");
  auto extra = rows.front();
  const auto& spec = content::EnemyPartTableSpec();
  SetTemplateCell(spec, extra, "id", "part.training-guard.tail");
  SetTemplateCell(spec, extra, "part", "tail");
  SetTemplateCell(spec, extra, "hp", "40000");
  rows.push_back(std::move(extra));
}
}  // namespace

TEST_CASE("Enemy templates retain an additional authored body part",
          "[enemy-templates][dynamic-body-plans]") {
  TemplateFixture fixture;
  fixture.body.parts.push_back({.id = "part.fixture.tail",
                                .part = "tail",
                                .order = 6,
                                .bone = 0,
                                .name = "Tail"});
  fixture.author = AuthorTailPart;
  const auto built = fixture.Build();
  const auto& character = VS::test_support::Required(built);
  REQUIRE(character.limbs.size() == 7);
  CHECK(character.limbs.back().hp == 40000);
  CHECK(character.limbs.back().anchor_bone == 0);
  CHECK_FALSE(character.limbs.back().display_name.empty());
  CHECK(character.limbs.back().compact_name == "#TAIL");
  CHECK(character.limbs.back().dp_splash.size() == 7);
  if (!character.equipment) {
    FAIL("the authored body plan must carry its equipment");
    return;
  }
  CHECK(character.equipment->armor.size() == 7);
  CHECK(character.equipment->drop_chances.armor.size() == 7);
}

TEST_CASE("Enemy templates retain names longer than the legacy name slot",
          "[enemy-templates][names]") {
  TemplateFixture fixture;
  fixture.author = [](auto& imported) {
    const auto name =
        TemplateCell(content::EnemyTableSpec(),
                     ImportedRows(imported, "enemies").at(0), "name");
    imported.strings.at(name) = std::string(30, 'A');
  };
  const auto built = fixture.Build(true);
  const auto& value = VS::test_support::Required(built);
  CHECK(value.name.size() == 31);
  CHECK(std::bit_cast<std::uint8_t>(value.name.back()) == 0xE7);
}

TEST_CASE("Enemy templates retain exact authored equipment drop chances",
          "[enemy-templates][loot]") {
  TemplateFixture fixture;
  fixture.author_equipment = [](auto& imported) {
    const auto& spec = content::EnemyLootRollTableSpec();
    auto& rolls = ImportedRows(imported, "loot-rolls");
    const auto weapon = std::ranges::find_if(rolls, [&](const auto& row) {
      return TemplateCell(spec, row, "source") == "equipped-weapon";
    });
    REQUIRE(weapon != rolls.end());
    SetTemplateCell(spec, *weapon, "chance_num", "300");
    SetTemplateCell(spec, *weapon, "chance_den", "512");
  };
  const auto built = fixture.Build(true);
  const auto& value = VS::test_support::Required(built);
  if (!value.equipment.has_value()) FAIL("Expected equipped enemy template");
  const auto& equipment = value.equipment.value();
  const VS::Items::DropChance expected{300, 512};
  CHECK(equipment.drop_chances.weapon == expected);
  CHECK(equipment.weapon.drop_rate == 0);
}

namespace {
void AuthorWideEnemyStats(VS::Extract::ImportedEnemyDefinition& imported) {
  auto& enemy = ImportedRows(imported, "enemies").at(0);
  SetEnemyCell(enemy, "hp", "40000");
  SetEnemyCell(enemy, "mp", "40000");
  SetEnemyCell(enemy, "strength", "300");
  SetEnemyCell(enemy, "intelligence", "300");
  SetEnemyCell(enemy, "agility", "300");
  SetEnemyCell(enemy, "walk_speed", "300");
  SetEnemyCell(enemy, "run_speed", "400");
  SetTemplateCell(content::EnemyPartTableSpec(),
                  ImportedRows(imported, "enemy-parts").at(0), "hp", "40000");
}
}  // namespace

TEST_CASE("Enemy templates retain authored 32-bit stats",
          "[enemy-templates][stat-values]") {
  TemplateFixture fixture;
  fixture.author = AuthorWideEnemyStats;
  const auto built = fixture.Build();
  REQUIRE(built);
  CHECK(built->hp == 40000);
  CHECK(built->mp == 40000);
  CHECK(built->strength == 300);
  CHECK(built->intelligence == 300);
  CHECK(built->agility == 300);
  CHECK(built->walk_speed == 300);
  CHECK(built->run_speed == 400);
  CHECK(built->limbs.front().hp == 40000);
}

TEST_CASE("Enemy templates refuse a reference their catalog did not issue",
          "[enemy-templates]") {
  const TemplateFixture fixture;
  const auto issuer = fixture.Catalog();
  const auto other = fixture.Catalog();
  const content::NativeTextCatalog names;
  const auto ref = issuer.Find(fixture.binding.enemy);
  REQUIRE(ref);
  const auto built = VS::Actors::BuildEnemyTemplate(
      {other, names, fixture.models, fixture.tables, fixture.Slots()}, *ref);
  REQUIRE_FALSE(built);
  CHECK(built.error().contains("did not issue"));
}

TEST_CASE(
    "Enemy definition emission retains empty actions and explicit bank "
    "refusals",
    "[enemy-definition-import]") {
  const DefinitionResourcesFixture fixture;
  const auto source = DefinitionImportFixture();
  const auto binding = DefinitionBinding(source);
  const auto imported =
      VS::test_support::Required(VS::Extract::ImportEnemyDefinition(
          fixture.Fields(source), binding, EquipmentImportBody(),
          fixture.Resources()));
  const auto catalog = ReadFixtureDefinition(fixture, source, imported);
  const auto& actions = EnemyPart(catalog, binding.enemy, "left-arm").actions;
  REQUIRE(actions.size() == 4);
  CHECK(actions[0] == content::EnemyActionBinding{"action.fixture-145",
                                                  "animation.fixture", false});
  CHECK(actions[1] ==
        content::EnemyActionBinding{"action.fixture-165", {}, true});
  CHECK(actions[2] ==
        content::EnemyActionBinding{{}, "animation.fixture", false});
  CHECK(actions[3] ==
        content::EnemyActionBinding{"action.fixture-1", {}, false});
  CHECK(std::ranges::count(imported.dependencies, "OBJ/09_SP2.SEQ") == 1);
  CHECK(std::ranges::count(imported.dependencies, "SLUS_010.40") == 1);
}

TEST_CASE("Unarmed enemy definitions select bare-hands special animation banks",
          "[enemy-definition-import][enemy-definition-unarmed]") {
  DefinitionResourcesFixture fixture;
  VS::Actors::CharacterInit source{};
  source.model_id = 2;
  source.limbs[0].actions[0].action_id = 145;
  source.limbs[0].actions[0].effect_model = 1;
  const bool fallback = GENERATE(false, true);
  for (const auto& [category, sector] :
       {std::pair{0, 7}, std::pair{2, 13}, std::pair{10, 11}}) {
    fixture.battle.bytes.at(0x806A8 + category * 8) =
        static_cast<std::byte>(sector);
    fixture.battle.bytes.at(0x806FC + category * 4) = std::byte{1};
  }
  if (fallback) fixture.battle.bytes.at(0x806FC + 10 * 4) = std::byte{};
  const std::array files{content::DataStore::Entry{.path = "OBJ/A4_SP1.SEQ",
                                                   .lba = 0x1943E + 11,
                                                   .size = 2048,
                                                   .form = "raw"},
                         content::DataStore::Entry{.path = "OBJ/A4_SP2.SEQ",
                                                   .lba = 0x1943E + 7,
                                                   .size = 2048,
                                                   .form = "raw"},
                         content::DataStore::Entry{.path = "OBJ/A4_SP3.SEQ",
                                                   .lba = 0x1943E + 13,
                                                   .size = 2048,
                                                   .form = "raw"}};
  const auto manifest = VS::test_support::DiscPathModelManifest(files);
  const auto imported =
      VS::test_support::Required(VS::Extract::ImportEnemyDefinition(
          fixture.Fields(source), DefinitionBinding(source),
          EquipmentImportBody(),
          {fixture.battle, fixture.executable, files, manifest,
           fixture.archetype, fixture.actions}));
  const auto found =
      std::ranges::find_if(imported.tables, [](const auto& table) {
        return table.source.spec.name == "enemy-actions";
      });
  if (found == imported.tables.end()) FAIL("Missing action rows");
  CHECK(found->rows.at(0).at(4) ==
        (fallback ? "animation.obj.a4_sp3" : "animation.obj.a4_sp1"));
  CHECK(std::ranges::find(imported.dependencies, "OBJ/A4_SP2.SEQ") ==
        imported.dependencies.end());
}

TEST_CASE("Enemy definition emission is stable and clears an unnamed source",
          "[enemy-definition-import]") {
  const DefinitionResourcesFixture fixture;
  auto source = DefinitionImportFixture();
  source.name = {};
  const auto fields = fixture.Fields(source);
  const auto before = fields.enemy.cells;
  const auto binding = DefinitionBinding(source);
  const auto first =
      VS::test_support::Required(VS::Extract::ImportEnemyDefinition(
          fields, binding, EquipmentImportBody(), fixture.Resources()));
  const auto second =
      VS::test_support::Required(VS::Extract::ImportEnemyDefinition(
          fields, binding, EquipmentImportBody(), fixture.Resources()));
  for (const auto& table : first.tables) {
    CHECK(content::FormatTable(table.source.spec, table.rows) ==
          ImportedTable(second.tables, table.source.spec.name));
  }
  CHECK(first.strings == second.strings);
  CHECK(first.dependencies == second.dependencies);
  CHECK(fields.enemy.cells == before);
  const auto catalog = ReadFixtureDefinition(fixture, source, first);
  CHECK_FALSE(Enemy(catalog, binding.enemy).name);
}

TEST_CASE("Enemy definition import refuses inconsistent source and provenance",
          "[enemy-definition-import]") {
  DefinitionResourcesFixture fixture;
  const auto source = DefinitionImportFixture();
  auto fields = fixture.Fields(source);
  auto binding = DefinitionBinding(source);
  SECTION("missing source limb") { fields.limbs.pop_back(); }
  SECTION("wrong kind") { ++binding.import.sub_type; }
  SECTION("wrong AI word") { ++binding.import.ai_settings; }
  SECTION("wrong template model") { ++binding.import.model_id; }
  SECTION("wrong template index") { ++binding.import.template_index; }
  SECTION("target outside body") {
    SetTemplateCell(content::ZoneTableSpec(content::ZoneTable::kEnemies),
                    fields.enemy.cells, "default_target_limb", "6");
  }
  SECTION("mobility outside body") {
    SetTemplateCell(content::ZoneTableSpec(content::ZoneTable::kEnemies),
                    fields.enemy.cells, "mobility_limb_2", "255");
  }
  SECTION("invalid output identity") { binding.enemy = "bad identity"; }
  const auto imported = VS::Extract::ImportEnemyDefinition(
      fields, binding, EquipmentImportBody(), fixture.Resources());
  CHECK_FALSE(imported);
}

TEST_CASE("Enemy definition import refuses invalid body and resource bindings",
          "[enemy-definition-import]") {
  DefinitionResourcesFixture fixture;
  const auto source = DefinitionImportFixture();
  const auto fields = fixture.Fields(source);
  const auto binding = DefinitionBinding(source);
  auto body = EquipmentImportBody();
  SECTION("wrong archetype") { fixture.archetype.id = "archetype.foreign"; }
  SECTION("missing body") { fixture.archetype.body.reset(); }
  SECTION("body missing a part") { body.parts.pop_back(); }
  SECTION("duplicate part order") { body.parts.at(1).order = 0; }
  SECTION("missing bone") { body.parts.at(1).bone = 1; }
  SECTION("missing action") { fixture.actions.actions.at(145).id.clear(); }
  SECTION("ambiguous action") {
    fixture.actions.actions.at(144).id = fixture.actions.actions.at(145).id;
  }
  SECTION("truncated presets") { fixture.battle.bytes.clear(); }
  SECTION("truncated actor policy") { fixture.executable.bytes.clear(); }
  const auto imported = VS::Extract::ImportEnemyDefinition(
      fields, binding, body, fixture.Resources());
  CHECK_FALSE(imported);
}

TEST_CASE(
    "Original enemy definitions and equipment reload through native catalogs",
    "[enemy-equipment-import][enemy-definition-import][extract]") {
  const auto models = VS::test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  const auto root = models->parent_path().parent_path();
  content::DataStore::ScopedOverride restore;
  const auto opened = content::DataStore::OpenShared(root);
  if (!opened) FAIL(opened.error());
  const auto* store = content::DataStore::Get();
  if (store == nullptr) FAIL("Missing source store");
  const auto zones = VS::test_support::Required(
      VS::Extract::ReadSourceZoneTemplates(root, store->Entries()));
  const content::ZoneTableReader read =
      [&root](
          std::string_view path) -> std::expected<std::string, std::string> {
    return Read(root / VS::Platform::Utf8Path(path));
  };
  const auto battle = VS::test_support::Required(
      VS::Extract::ReadSource(root, "BATTLE/BATTLE.PRG"));
  const auto executable =
      VS::test_support::Required(VS::Extract::ReadSource(root, "SLUS_010.40"));
  const auto limb_names =
      VS::test_support::Required(VS::Extract::ReadLimbDisplayNames(battle));
  std::size_t enemies = 0;
  content::EnemyCatalogResourceScope scope(*store);
  const auto names = VS::test_support::Required(
      VS::Extract::ReadArchetypeIdentities(root, store->Entries()));
  for (std::size_t at = 0; at < zones.size(); ++at) {
    enemies += CheckZoneEquipmentImport(*store, scope, zones.at(at), read,
                                        names, battle, executable,
                                        zones.at(at).legacy_zone, limb_names);
  }
  CHECK(zones.size() == 256);
  CHECK(enemies == 455);
}

namespace {
struct SourceGraphFixture {
  DefinitionResourcesFixture resources;
  content::ItemCatalog items = EquipmentImportItems();
  std::vector<std::string> limb_names{"", "Head"};
  VS::Extract::EnemySourceCollection sources;
  std::vector<VS::Extract::EnemyGraphIdentity> identities;

  explicit SourceGraphFixture(
      const VS::Actors::CharacterInit& second = DefinitionImportFixture()) {
    resources.archetype = *SharingArchetype("archetype.fixture");
    const auto archetype = std::make_shared<Archetype>(resources.archetype);
    sources.archetypes.emplace(archetype->id, archetype);
    sources.canonical_archetypes.emplace(archetype->id, archetype->id);
    for (const auto& source : {DefinitionImportFixture(), second}) {
      auto original = DefinitionBinding(source).import;
      original.zone_index = static_cast<std::uint32_t>(identities.size() + 1);
      original.source = std::format("MAP/ZONE{:03}.ZND", original.zone_index);
      original.id = VS::test_support::Required(
          content::EnemyImportId(original.source, original.template_index));
      sources.records.push_back({resources.Fields(source), original,
                                 std::bit_cast<content::ZndTemplate>(source)});
      sources.zones.push_back({original.source, original.source_sha256});
      identities.push_back({original.source, 0, "enemy.training-guard",
                            "species.training-guard",
                            "bodyplan.training-guard"});
    }
    sources.zones.push_back({"MAP/ZONE003.ZND", std::string(64, 'c')});
  }

  VS::Extract::EnemyGraphResources Resources() const {
    return {resources.battle,
            resources.executable,
            {},
            resources.manifest,
            items,
            resources.actions,
            limb_names};
  }

  std::expected<VS::Extract::ImportedEnemyGraph, std::string> Import() const {
    return VS::Extract::ImportEnemyGraph(sources, identities, Resources());
  }
};

std::vector<content::TableRow> GraphRows(
    const VS::Extract::ImportedEnemyGraph& graph,
    const content::TableSpec& spec) {
  return VS::test_support::Required(content::ReadTable(
      spec, ImportedTable(graph.tables, spec.name), spec.name));
}

std::vector<std::string> GraphTables(
    const VS::Extract::ImportedEnemyGraph& graph) {
  std::vector<std::string> tables;
  for (const auto& table : graph.tables) {
    tables.push_back(content::FormatTable(table.source.spec, table.rows));
  }
  return tables;
}

std::string GraphCell(const VS::Extract::ImportedEnemyGraph& graph,
                      const content::TableSpec& spec, std::string_view id,
                      std::string_view column) {
  const auto rows = GraphRows(graph, spec);
  const auto row = std::ranges::find_if(
      rows, [id](const auto& entry) { return entry.cells.front() == id; });
  const auto field =
      std::ranges::find(spec.columns, column, &content::ColumnSpec::name);
  if (row == rows.end() || field == spec.columns.end()) {
    FAIL("Missing graph row or column");
  }
  return row->cells.at(static_cast<std::size_t>(field - spec.columns.begin()));
}

void AddGraphVariant(SourceGraphFixture& fixture,
                     const VS::Actors::CharacterInit& source,
                     std::string_view enemy) {
  auto original = DefinitionBinding(source).import;
  original.zone_index =
      static_cast<std::uint32_t>(fixture.sources.zones.size() + 1);
  original.source = std::format("MAP/ZONE{:03}.ZND", original.zone_index);
  original.id = VS::test_support::Required(
      content::EnemyImportId(original.source, original.template_index));
  fixture.sources.records.push_back(
      {fixture.resources.Fields(source), original,
       std::bit_cast<content::ZndTemplate>(source)});
  fixture.sources.zones.push_back({original.source, original.source_sha256});
  auto identity = fixture.identities.front();
  identity.source = original.source;
  identity.enemy = enemy;
  fixture.identities.push_back(std::move(identity));
}

void BindLastGraphArchetype(SourceGraphFixture& fixture,
                            const std::shared_ptr<Archetype>& archetype) {
  fixture.sources.archetypes.emplace(archetype->id, archetype);
  Archetypes resources;
  for (const auto& [id, resource] : fixture.sources.archetypes) {
    resources.push_back(resource);
  }
  fixture.sources.canonical_archetypes = VS::test_support::Required(
      VS::Extract::CanonicalEnemyArchetypes(resources));
  const auto columns =
      content::ZoneTableSpec(content::ZoneTable::kEnemies).columns;
  const auto column =
      std::ranges::find(columns, "archetype", &content::ColumnSpec::name);
  if (column == columns.end()) FAIL("Missing source archetype column");
  fixture.sources.records.back().fields.enemy.cells.at(
      static_cast<std::size_t>(column - columns.begin())) = archetype->id;
}
}  // namespace

TEST_CASE("Source graphs share complete definitions without losing originals",
          "[enemy-graph-import]") {
  SourceGraphFixture fixture;
  const auto graph = VS::test_support::Required(fixture.Import());
  CHECK(GraphRows(graph, content::EnemyTableSpec()).size() == 1);
  CHECK(GraphRows(graph, content::EnemyImportTableSpec()).size() == 2);
  CHECK(GraphRows(graph, content::BodyPartTableSpec()).size() == 6);
  CHECK(GraphRows(graph, content::SpeciesTableSpec()).size() == 1);
  CHECK(std::ranges::find(graph.dependencies, "MAP/ZONE003.ZND") !=
        graph.dependencies.end());
  std::ranges::reverse(fixture.sources.records);
  std::ranges::reverse(fixture.identities);
  const auto repeated = VS::test_support::Required(fixture.Import());
  CHECK(GraphTables(graph) == GraphTables(repeated));
  CHECK(graph.strings == repeated.strings);
  CHECK(graph.dependencies == repeated.dependencies);
}

TEST_CASE("Source graphs preserve separately named variants and reject aliases",
          "[enemy-graph-import]") {
  auto changed = DefinitionImportFixture();
  const std::string difference =
      GENERATE("stats", "equipment", "drop", "action", "identity");
  if (difference == "stats") ++changed.hp;
  if (difference == "equipment") ++changed.weapon.blade.strength;
  if (difference == "drop") ++changed.shield.drop_rate;
  if (difference == "action") changed.limbs[0].actions[0].action_id = 1;
  if (difference == "identity") ++changed.model_id;
  SourceGraphFixture fixture(changed);
  const auto refused = fixture.Import();
  if (refused) FAIL("Conflicting shared enemy accepted");
  CHECK(refused.error().contains("conflicting complete enemy definitions"));
  fixture.identities.back().enemy = "enemy.training-guard.variant";
  const auto graph = VS::test_support::Required(fixture.Import());
  CHECK(GraphRows(graph, content::EnemyTableSpec()).size() == 2);
  CHECK(GraphRows(graph, content::EnemyImportTableSpec()).size() == 2);
  CHECK(GraphRows(graph, content::EnemyActorBindingTableSpec()).size() ==
        (difference == "identity" ? 2 : 1));
}

TEST_CASE("Source graphs refuse incomplete identity and resource assignments",
          "[enemy-graph-import]") {
  SourceGraphFixture fixture;
  const std::string failure =
      GENERATE("missing", "extra", "duplicate", "duplicate-record", "sharing",
               "missing-resource", "invalid-id", "species-class");
  if (failure == "missing") fixture.identities.pop_back();
  if (failure == "extra") {
    fixture.identities.push_back({"MAP/ZONE004.ZND", 0, "enemy.other",
                                  "species.other", "bodyplan.other"});
  }
  if (failure == "duplicate") {
    fixture.identities.push_back(fixture.identities[0]);
  }
  if (failure == "duplicate-record") {
    fixture.sources.records.push_back(fixture.sources.records[0]);
  }
  if (failure == "sharing") fixture.sources.canonical_archetypes.clear();
  if (failure == "missing-resource") {
    fixture.sources.archetypes.clear();
    fixture.sources.canonical_archetypes.clear();
  }
  if (failure == "invalid-id") fixture.identities.front().enemy = "invalid id";
  if (failure == "species-class") {
    auto source = DefinitionImportFixture();
    source.enemy_class = 1;
    fixture.sources.records.back().fields = fixture.resources.Fields(source);
  }
  CAPTURE(failure);
  CHECK_FALSE(fixture.Import());
  CHECK_FALSE(VS::Extract::CanonicalEnemyGraphIdentities(
      fixture.sources, fixture.identities, fixture.Resources()));
}

TEST_CASE("Source graph body sharing compares complete ordered part sets",
          "[enemy-graph-import]") {
  SourceGraphFixture fixture;
  auto archetype = SharingArchetype("archetype.changed");
  auto body = std::make_shared<content::ShpModelDocument>(*archetype->body);
  body->shp.bones.at(0).limb_ids = 1;
  body->shp.bones.at(0).tag = 1;
  archetype->body = std::move(body);
  BindLastGraphArchetype(fixture, archetype);
  const auto refused = fixture.Import();
  if (refused) FAIL("Conflicting shared body plan accepted");
  CHECK(refused.error().contains("conflicting complete body plans"));
}

TEST_CASE("Source graph variants inherit the most frequent original definition",
          "[enemy-graph-import]") {
  SourceGraphFixture fixture;
  for (auto& identity : fixture.identities) identity.enemy = "enemy.z-base";
  auto changed = DefinitionImportFixture();
  ++changed.hp;
  changed.limbs[2].hp = 0;
  changed.limbs[2].dp_splash[2] = 0;
  AddGraphVariant(fixture, changed, "enemy.a-child");
  const auto graph = VS::test_support::Required(fixture.Import());
  CHECK(GraphCell(graph, content::EnemyTableSpec(), "enemy.a-child",
                  "extends") == "enemy.z-base");
  CHECK(GraphCell(graph, content::EnemyTableSpec(), "enemy.a-child", "mp")
            .empty());
  CHECK(GraphCell(graph, content::EnemyTableSpec(), "enemy.a-child", "name")
            .empty());
  CHECK(GraphCell(graph, content::EnemyPartTableSpec(),
                  "part-stats.enemy.a-child.unlabeled-3", "hp") == "0");
  CHECK(GraphCell(graph, content::EnemyDamageShareTableSpec(),
                  "damage-share.enemy.a-child.unlabeled-3.unlabeled-3",
                  "percent") == "0");
  CHECK(GraphRows(graph, content::EnemyPartTableSpec()).size() == 7);
  CHECK(GraphRows(graph, content::EnemyActorBindingTableSpec()).size() == 1);
  CHECK(GraphRows(graph, content::EnemyImportTableSpec()).size() == 3);
}

TEST_CASE("Source graph shared arrays retain exact order and probabilities",
          "[enemy-graph-import]") {
  SourceGraphFixture fixture;
  auto changed = DefinitionImportFixture();
  ++changed.hp;
  AddGraphVariant(fixture, changed, "enemy.variant");
  const auto graph = VS::test_support::Required(fixture.Import());
  CHECK(GraphRows(graph, content::EnemyMobilitySetTableSpec()).size() == 1);
  CHECK(GraphRows(graph, content::EnemyActionSetTableSpec()).size() == 2);
  CHECK(GraphRows(graph, content::EnemyLootTableSpec()).size() == 1);
  CHECK(GraphRows(graph, content::EnemyLootRollTableSpec()).size() == 9);
  changed.weapon.drop_rate = 0;
  AddGraphVariant(fixture, changed, "enemy.without-weapon-drop");
  const auto different = VS::test_support::Required(fixture.Import());
  CHECK(GraphRows(different, content::EnemyLootTableSpec()).size() == 2);
  CHECK(GraphRows(different, content::EnemyLootRollTableSpec()).size() == 18);
}

TEST_CASE("Source graph base ties use stable enemy identity order",
          "[enemy-graph-import]") {
  SourceGraphFixture fixture;
  fixture.identities.front().enemy = "enemy.zebra";
  fixture.identities.back().enemy = "enemy.alpha";
  const auto graph = VS::test_support::Required(fixture.Import());
  CHECK(GraphCell(graph, content::EnemyTableSpec(), "enemy.zebra", "extends") ==
        "enemy.alpha");
  CHECK(GraphCell(graph, content::EnemyTableSpec(), "enemy.alpha", "extends")
            .empty());
  std::ranges::reverse(fixture.sources.records);
  std::ranges::reverse(fixture.identities);
  CHECK(GraphTables(graph) ==
        GraphTables(VS::test_support::Required(fixture.Import())));
}

TEST_CASE("Source graphs share complete equipment across distinct enemies",
          "[enemy-graph-import]") {
  SourceGraphFixture fixture;
  auto changed = DefinitionImportFixture();
  ++changed.hp;
  AddGraphVariant(fixture, changed, "enemy.variant");
  const auto graph = VS::test_support::Required(fixture.Import());
  CHECK(GraphRows(graph, content::BladeTemplateTableSpec()).size() == 1);
  CHECK(GraphRows(graph, content::GripTemplateTableSpec()).size() == 1);
  CHECK(GraphRows(graph, content::GemTemplateTableSpec()).size() == 1);
  const auto equipment = content::EquipmentTemplateCatalogSources();
  CHECK(GraphRows(graph, equipment.front().spec).size() == 1);
  CHECK(GraphRows(graph, content::LoadoutTableSpec()).size() == 1);
  CHECK(GraphRows(graph, content::LoadoutArmorTableSpec()).size() == 1);
  CHECK(GraphCell(graph, content::EnemyTableSpec(), "enemy.variant", "loadout")
            .empty());
}

TEST_CASE("Source equipment sharing retains payload and armor-map distinctions",
          "[enemy-graph-import]") {
  SourceGraphFixture fixture;
  auto changed = DefinitionImportFixture();
  const std::string difference = GENERATE("stats", "durability", "socket",
                                          "armor-part", "armor-value", "name");
  if (difference == "stats") ++changed.weapon.blade.strength;
  if (difference == "durability") ++changed.weapon.blade.current_dp;
  if (difference == "socket") {
    std::swap(changed.weapon.gems[0], changed.weapon.gems[1]);
  }
  if (difference == "armor-part") {
    std::swap(changed.limbs[0].armor, changed.limbs[2].armor);
  }
  if (difference == "armor-value") {
    ++changed.limbs[2].armor.equipment.current_dp;
  }
  if (difference == "name") {
    changed.weapon.name =
        std::bit_cast<decltype(changed.weapon.name)>(VS::test_support::Required(
            content::EncodeZoneName("Other Sword", "name")));
  }
  AddGraphVariant(fixture, changed, "enemy.variant");
  CAPTURE(difference);
  const auto graph = VS::test_support::Required(fixture.Import());
  CHECK(GraphRows(graph, content::LoadoutTableSpec()).size() == 2);
  CHECK_FALSE(
      GraphCell(graph, content::EnemyTableSpec(), "enemy.variant", "loadout")
          .empty());
}

TEST_CASE("Source equipment sharing retains distinct appearance identities",
          "[enemy-graph-import]") {
  const bool alias = GENERATE(false, true);
  SourceGraphFixture fixture;
  fixture.identities.back().enemy = "enemy.variant";
  auto archetype = SharingArchetype("archetype.variant");
  if (!archetype->weapon) FAIL("Missing weapon fixture");
  auto weapon = std::make_shared<content::WepModelDocument>(*archetype->weapon);
  if (!alias) weapon->id = "model.variant-weapon";
  archetype->weapon_model_id = "model.variant-weapon";
  archetype->weapon = std::move(weapon);
  BindLastGraphArchetype(fixture, archetype);
  const auto graph = VS::test_support::Required(fixture.Import());
  CHECK(GraphRows(graph, content::BladeTemplateTableSpec()).size() == 2);
  CHECK(GraphRows(graph, content::LoadoutTableSpec()).size() == 2);
  const auto identities =
      VS::test_support::Required(VS::Extract::CanonicalEnemyGraphIdentities(
          fixture.sources, fixture.identities, fixture.Resources()));
  CHECK(identities.front().enemy != identities.back().enemy);
}

TEST_CASE("Source equipment refuses inconsistent declared binding snapshots",
          "[enemy-graph-import]") {
  const bool missing_id = GENERATE(false, true);
  SourceGraphFixture fixture;
  auto archetype = SharingArchetype("archetype.variant");
  if (missing_id) {
    archetype->weapon_model_id.reset();
  } else {
    archetype->shield.reset();
  }
  BindLastGraphArchetype(fixture, archetype);
  const auto refused = fixture.Import();
  if (refused) FAIL("Incomplete equipment snapshot accepted");
  CHECK(refused.error().contains("incomplete named equipment bindings"));
}

TEST_CASE("Complete enemy grouping retains origins and combined base frequency",
          "[enemy-graph-import]") {
  SourceGraphFixture fixture;
  fixture.identities.front().enemy = "enemy.z-base";
  fixture.identities.back().enemy = "enemy.z-duplicate";
  auto changed = DefinitionImportFixture();
  ++changed.hp;
  AddGraphVariant(fixture, changed, "enemy.a-variant");
  const auto identities =
      VS::test_support::Required(VS::Extract::CanonicalEnemyGraphIdentities(
          fixture.sources, fixture.identities, fixture.Resources()));
  CHECK(identities.size() == 3);
  CHECK(identities.at(0).enemy == "enemy.z-base");
  CHECK(identities.at(1).enemy == "enemy.z-base");
  fixture.identities = identities;
  const auto graph = VS::test_support::Required(fixture.Import());
  CHECK(GraphRows(graph, content::EnemyTableSpec()).size() == 2);
  CHECK(GraphRows(graph, content::EnemyImportTableSpec()).size() == 3);
  CHECK(GraphCell(graph, content::EnemyTableSpec(), "enemy.a-variant",
                  "extends") == "enemy.z-base");
  std::ranges::reverse(fixture.sources.records);
  std::ranges::reverse(fixture.identities);
  CHECK(VS::test_support::Required(VS::Extract::CanonicalEnemyGraphIdentities(
            fixture.sources, fixture.identities, fixture.Resources())) ==
        identities);
}

TEST_CASE("Complete enemy grouping preserves same-name payload distinctions",
          "[enemy-graph-import]") {
  auto changed = DefinitionImportFixture();
  const std::string difference =
      GENERATE("stats", "drop", "action", "name", "socket", "actor", "species");
  if (difference == "stats") ++changed.hp;
  if (difference == "drop") changed.weapon.drop_rate = 0;
  if (difference == "action") changed.limbs[0].actions[0].action_id = 1;
  if (difference == "socket") {
    std::swap(changed.weapon.gems[0], changed.weapon.gems[1]);
  }
  if (difference == "actor") ++changed.model_id;
  if (difference == "name") {
    changed.name =
        std::bit_cast<decltype(changed.name)>(VS::test_support::Required(
            content::EncodeZoneName("Other Guard", "name")));
  }
  SourceGraphFixture fixture(changed);
  fixture.identities.back().enemy = "enemy.variant";
  if (difference == "species") {
    fixture.identities.back().species = "species.variant";
  }
  CAPTURE(difference);
  const auto identities =
      VS::test_support::Required(VS::Extract::CanonicalEnemyGraphIdentities(
          fixture.sources, fixture.identities, fixture.Resources()));
  CHECK(identities == fixture.identities);
}

namespace {
content::EnemyCatalog ReloadSourceGraph(
    const content::DataStore& store,
    const VS::Extract::ImportedEnemyGraph& graph) {
  auto tables = content::EnemyCatalogGraphSources();
  std::vector<content::PendingCatalogTable> pending;
  for (const auto& table : graph.tables) {
    pending.push_back({table.source.file,
                       content::FormatTable(table.source.spec, table.rows)});
  }
  tables.push_back(content::ItemCatalogSource());
  tables.push_back(content::MaterialCatalogSource());
  for (const auto& source : content::ActionCategoryCatalogSources()) {
    tables.push_back(source);
  }
  for (const auto& source : content::ActionCatalogSources()) {
    tables.push_back(source);
  }
  const auto resources = VS::test_support::Required(
      content::EnemyCatalogResourceIdentities(store));
  const auto database =
      VS::test_support::Required(content::CatalogDatabase::Preview(
          store.Root(), tables, pending, resources));
  content::NativeTextCatalog names;
  for (const auto& [id, text] : graph.strings) {
    names.strings.emplace(
        id, VS::test_support::Required(content::ParseNativeText(text, id)));
  }
  return VS::test_support::Required(content::LoadEnemyCatalogGraph(
      database, store, names,
      VS::test_support::Required(content::LoadItems(database)),
      VS::test_support::Required(content::LoadMaterials(database)),
      VS::test_support::Required(content::LoadActionCatalog(database))));
}

void CheckSourceGraphAppearance(
    const content::EquipmentTemplateCatalog& equipment,
    const content::LoadoutDefinition& loadout,
    const content::ActorArchetypeDefinition& archetype) {
  if (loadout.weapon) {
    const auto& weapon = AssembledWeapon(equipment, *loadout.weapon);
    const auto* blade = equipment.Components().Blade(weapon.blade);
    if (blade == nullptr || !archetype.weapon) FAIL("Missing source weapon");
    CHECK(blade->model == archetype.weapon_model_id);
  }
  if (loadout.shield) {
    const auto ref =
        equipment.Find(content::LoadoutEquipmentKind::kShield, *loadout.shield);
    if (!ref) FAIL("Missing source shield");
    const auto* shield = equipment.Shield(*ref);
    if (shield == nullptr || !archetype.shield) {
      FAIL("Missing source shield body");
    }
    const auto* armor = equipment.ArmorTemplates().Get(shield->base);
    if (armor == nullptr) FAIL("Missing source shield template");
    CHECK(armor->model == archetype.shield_model_id);
  }
}

void CheckSourceGraphRecord(
    const content::EnemyCatalog& graph,
    const VS::Extract::EnemySourceRecord& record,
    const VS::Extract::EnemyGraphIdentity& identity,
    const VS::Extract::EnemyDefinitionResources& resources,
    const std::map<std::string, std::string, std::less<>>& strings) {
  const auto& enemy = Enemy(graph, identity.enemy);
  const auto& dependencies = graph.Dependencies();
  const auto* species = dependencies.species.Get(enemy.species);
  if (species == nullptr) FAIL("Missing species");
  const auto* body = dependencies.species.BodyPlans().Get(species->body_plan);
  const auto* loadout = dependencies.loadouts.Get(enemy.loadout);
  const auto* loot = dependencies.loot.Get(enemy.loot);
  if (body == nullptr || loadout == nullptr || loot == nullptr) {
    FAIL("Missing source graph dependency");
  }
  const auto source = std::bit_cast<VS::Actors::CharacterInit>(record.original);
  CheckDefinition(enemy, source, resources, *body);
  const auto& equipment = dependencies.equipment;
  CheckImportedWeapon(equipment, *loadout,
                      VS::Items::records::Decode(source.weapon));
  CheckImportedShield(equipment, *loadout,
                      VS::Items::records::Decode(source.shield));
  CheckImportedArmor(equipment, *loadout, source, *body);
  CheckImportedDropDefinition(*loot, equipment, *loadout, source, *body);
  CheckImportedWeaponName(strings, equipment, *loadout, source);
  CheckSourceGraphAppearance(equipment, *loadout, resources.archetype);
  CHECK(std::ranges::find(enemy.imports, record.import) != enemy.imports.end());
  CHECK(species->enemy_class ==
        static_cast<content::EnemyClass>(source.enemy_class));
  const auto expected = VS::test_support::Required(content::ZoneNameText(
      std::as_bytes(std::span(source.name)), identity.enemy));
  CHECK(enemy.name.has_value() == !expected.empty());
  if (enemy.name) CHECK(strings.at(*enemy.name) == expected);
}

void CheckGraphSourceDependencies(
    const content::DataStore& store,
    const VS::Extract::EnemySourceCollection& sources,
    const VS::Extract::EnemyGraphResources& resources,
    const VS::Extract::ImportedEnemyGraph& imported) {
  const auto dependencies =
      VS::test_support::Required(VS::Extract::CollectEnemyGraphDependencies(
          store, sources, resources, imported));
  for (const auto& zone : sources.zones) {
    CHECK(std::ranges::find(dependencies, zone) != dependencies.end());
  }
}

// The corpus before its enemy graph is published: VS.Extract extract publishes
// the graph, which the clone leaves out so publishing writes it again.
void ClonePublicationStore(const content::DataStore& store,
                           const fs::path& target) {
  const auto* manifest = store.Conversions();
  if (manifest == nullptr) FAIL("Missing corpus manifest");
  std::set<fs::path> files{"files.tsv", "manifest.json", "catalogs/assets.json",
                           "catalogs/audio.json"};
  for (const auto& entry : store.Entries()) {
    if (entry.form == "raw") {
      files.insert(store.FileOf(entry).lexically_relative(store.Root()));
    }
  }
  for (const auto& output : manifest->outputs) {
    if (output.id == content::kEnemyCatalogOutputId) continue;
    for (const auto& file : output.files) {
      files.insert(VS::Platform::Utf8Path(file));
    }
  }
  for (const auto& file : files) {
    const auto destination = target / file;
    fs::create_directories(destination.parent_path());
    // Raw/resource payloads are read-only; publication replaces only owned
    // graph/text files. Copy authored text and metadata so the corpus is
    // isolated.
    if (file.extension() == ".json" || file.extension() == ".csv" ||
        file.extension() == ".tsv") {
      fs::copy_file(store.Root() / file, destination);
    } else {
      fs::create_hard_link(store.Root() / file, destination);
    }
  }
  content::ConversionManifest unpublished = *manifest;
  std::erase_if(unpublished.outputs,
                [](const content::ConversionOutput& output) {
                  return output.id == content::kEnemyCatalogOutputId;
                });
  unpublished.converters.erase(
      std::string(content::kEnemyCatalogConverter.name));
  VS::test_support::Required(
      VS::Extract::WriteConversionManifest(target, unpublished));
}

void CheckPublishedGraphRepeat(
    const fs::path& root, const VS::Extract::EnemySourceCollection& sources,
    std::span<const VS::Extract::EnemyGraphIdentity> identities,
    const VS::Extract::EnemyGraphResources& resources) {
  const auto manifest = Read(root / "manifest.json");
  const auto store =
      VS::test_support::Required(content::DataStore::LoadResources(root));
  const auto* conversions = store->Conversions();
  if (conversions == nullptr) FAIL("Missing published manifest");
  std::map<fs::path, std::pair<std::string, fs::file_time_type>> before;
  for (const auto id :
       {content::kEnemyCatalogOutputId, content::kNativeTextCatalogId}) {
    const auto* output = conversions->Find(id);
    if (output == nullptr) FAIL("Missing published output");
    for (const auto& file : output->files) {
      const auto path = root / VS::Platform::Utf8Path(file);
      before.emplace(path, std::pair{Read(path), fs::last_write_time(path)});
    }
  }
  CHECK(VS::test_support::Required(
            VS::Extract::ConvertEnemyGraph(*store, sources, identities,
                                           resources, false))
            .unchanged == 1);
  CHECK(Read(root / "manifest.json") == manifest);
  for (const auto& [path, original] : before) {
    CHECK(Read(path) == original.first);
    CHECK(fs::last_write_time(path) == original.second);
  }
}

// Each templated enemy placement names its zone template's import row and the
// semantic enemy that row's binding gives; untemplated placements spawn plain
// actors.
void CheckPlacementBindings(
    const fs::path& root,
    std::span<const VS::Extract::EnemyGraphIdentity> identities) {
  std::map<std::string, std::string, std::less<>> enemy_of;
  for (const auto& identity : identities) {
    enemy_of.emplace(VS::test_support::Required(content::EnemyImportId(
                         identity.source, identity.template_index)),
                     identity.enemy);
  }
  std::size_t placements = 0;
  std::set<std::string, std::less<>> templates;
  for (const auto& room : fs::directory_iterator(root / "rooms")) {
    const auto text = Read(room.path() / "room.json");
    const auto json = VS::test_support::Required(content::ParseJsonText(
        std::as_bytes(std::span(text)), room.path().string()));
    for (const auto& placement : json.at("gameplay").at("placements")) {
      if (placement.at("kind") != "enemy" || placement.at("enemy").is_null()) {
        continue;
      }
      const auto id = placement.at("template").get<std::string>();
      CAPTURE(id);
      const auto bound = enemy_of.find(id);
      REQUIRE(bound != enemy_of.end());
      CHECK(placement.at("enemy") == bound->second);
      ++placements;
      templates.insert(id);
    }
  }
  CHECK(placements == 692);
  CHECK(templates.size() == 385);
}

// The policy's identities follow the original records in order, are already
// canonical, give each original kind one species and bind every templated
// placement.
void CheckAssignedIdentities(
    const fs::path& root, const VS::Extract::EnemySourceCollection& sources,
    const std::vector<VS::Extract::EnemyGraphIdentity>& identities,
    const VS::Extract::EnemyGraphResources& resources,
    const content::EnemyCatalog& graph) {
  REQUIRE(identities.size() == sources.records.size());
  std::set<std::uint32_t> kinds;
  for (std::size_t at = 0; at < identities.size(); ++at) {
    const auto& original = sources.records.at(at).import;
    CHECK(identities.at(at).source == original.source);
    CHECK(identities.at(at).template_index == original.template_index);
    kinds.insert(original.sub_type);
  }
  CHECK(VS::test_support::Required(VS::Extract::CanonicalEnemyGraphIdentities(
            sources, identities, resources)) == identities);
  CHECK(graph.Dependencies().species.Definitions().size() == kinds.size());
  CheckPlacementBindings(root, identities);
}

// Generates the corpus bindings under the identity policy; an unchanged
// repeat leaves them untouched.
fs::path GenerateCorpusBindings(const fs::path& root) {
  const auto bindings = root / "source-bindings.csv";
  const auto generated = VS::test_support::Required(
      VS::Extract::WriteDiscEnemyBindings(root, bindings, false));
  CHECK(generated.written);
  CHECK(generated.bindings == 455);
  CHECK_FALSE(VS::test_support::Required(
                  VS::Extract::WriteDiscEnemyBindings(root, bindings, false))
                  .written);
  return bindings;
}

// The corpus inputs a source graph import reads under `root`.
struct CorpusGraphInputs {
  VS::Extract::SourceFile battle;
  VS::Extract::SourceFile executable;
  std::vector<std::string> limb_names;
  content::ItemCatalog items;
  content::ActionCatalog actions;

  // The import resources over `store`, whose manifest holds the models and
  // banks the bindings name.
  [[nodiscard]] VS::Extract::EnemyGraphResources Resources(
      const content::DataStore& store) const {
    const content::ConversionManifest* manifest = store.Conversions();
    if (manifest == nullptr) throw std::logic_error("Missing corpus manifest");
    return {battle, executable, store.Entries(), *manifest,
            items,  actions,    limb_names};
  }
};

CorpusGraphInputs ReadCorpusGraphInputs(const std::filesystem::path& root) {
  using VS::test_support::Required;
  auto battle = Required(VS::Extract::ReadSource(root, "BATTLE/BATTLE.PRG"));
  auto limb_names = Required(VS::Extract::ReadLimbDisplayNames(battle));
  return {.battle = std::move(battle),
          .executable = Required(VS::Extract::ReadSource(root, "SLUS_010.40")),
          .limb_names = std::move(limb_names),
          .items = Required(content::ParseItems(
              Read(root / "catalogs" / "items" / "items.csv"))),
          .actions = Required(content::ParseActionCatalog(
              Read(root / VS::Platform::Utf8Path(content::kActionsPath)),
              Read(root / VS::Platform::Utf8Path(content::kActionHitsPath))))};
}
}  // namespace

TEST_CASE("Complete original source graphs reload through native producers",
          "[enemy-graph-import][extract]") {
  const auto models = VS::test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  const auto root = models->parent_path().parent_path();
  const auto store =
      VS::test_support::Required(content::DataStore::LoadResources(root));
  const auto sources = OriginalEnemySources(root);
  const CorpusGraphInputs inputs = ReadCorpusGraphInputs(root);
  const VS::Extract::EnemyGraphResources resources = inputs.Resources(*store);
  const auto identities = VS::test_support::Required(
      VS::Extract::AssignEnemyGraphIdentities(sources, resources));
  const auto imported = VS::test_support::Required(
      VS::Extract::ImportEnemyGraph(sources, identities, resources));
  CheckGraphSourceDependencies(*store, sources, resources, imported);
  const auto graph = ReloadSourceGraph(*store, imported);
  CHECK(graph.Definitions().size() < 455);
  CHECK(GraphRows(imported, content::EnemyImportTableSpec()).size() == 455);
  CHECK(sources.zones.size() == 256);
  CheckAssignedIdentities(root, sources, identities, resources, graph);
  for (std::size_t at = 0; at < sources.records.size(); ++at) {
    const auto& record = sources.records.at(at);
    const auto fields = VS::test_support::Required(
        VS::Extract::enemy_source::ReadSourceFields(record.fields));
    const auto& archetype =
        sources.archetypes.at(fields.enemy.at("archetype").text);
    CheckSourceGraphRecord(graph, record, identities.at(at),
                           {inputs.battle, inputs.executable, store->Entries(),
                            resources.manifest, *archetype, inputs.actions},
                           imported.strings);
    CHECK(Enemy(graph, identities.at(at).enemy).archetype ==
          sources.canonical_archetypes.at(archetype->id));
  }
}

TEST_CASE("Complete source graphs publish and repeat through the native store",
          "[enemy-graph-publication][extract]") {
  const auto models = VS::test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  const auto original = models->parent_path().parent_path();
  const auto original_store =
      VS::test_support::Required(content::DataStore::LoadResources(original));
  VS::test_support::ScratchDataRoot scratch("enemy-graph-publication");
  ClonePublicationStore(*original_store, scratch.Root());
  const auto store = VS::test_support::Required(
      content::DataStore::LoadResources(scratch.Root()));
  const auto sources = OriginalEnemySources(scratch.Root());
  const CorpusGraphInputs inputs = ReadCorpusGraphInputs(scratch.Root());
  const VS::Extract::EnemyGraphResources resources = inputs.Resources(*store);
  const auto bindings = GenerateCorpusBindings(scratch.Root());
  const auto identities =
      VS::test_support::Required(VS::Extract::ParseEnemyGraphIdentities(
          Read(bindings), "source-bindings.csv"));
  CHECK(VS::test_support::Required(
            VS::Extract::ConvertDiscEnemies(scratch.Root(), bindings, false))
            .converted == 1);
  scratch.Open();
  const auto* active = content::DataStore::Get();
  if (active == nullptr || active->Enemies() == nullptr) {
    FAIL("Published corpus has no enemy catalog");
  }
  CHECK(active->Enemies()->Definitions().size() < sources.records.size());
  CHECK(sources.records.size() == 455);
  CHECK(sources.zones.size() == 256);
  CheckPublishedGraphRepeat(scratch.Root(), sources, identities, resources);
  CHECK(content::DataStore::Get() == active);
}

TEST_CASE("Layer headers resolve legacy column aliases without ambiguity",
          "[catalog-layers]") {
  const bool duplicate = GENERATE(false, true);
  WorkshopRecipeRoot root;
  Prepare(root);
  Layers(root);
  auto sources = content::WorkshopCatalogSources();
  std::vector<content::ColumnSpec> columns(sources.front().spec.columns.begin(),
                                           sources.front().spec.columns.end());
  for (auto& column : columns) {
    if (column.name == "strength") column.legacy_name = "str";
  }
  sources.front().spec.columns = columns;
  Patch(root, "mod", WorkshopTablePart::kResults,
        duplicate ? "id,str,strength\nblade.battle-knife,25,26\n"
                  : "id,str\nblade.battle-knife,25\n");
  const std::array identities{content::OriginalWorkshopMaterialIdentities()};
  auto database =
      content::CatalogDatabase::Load(root.Root(), sources, true, identities);
  if (duplicate) {
    REQUIRE_FALSE(database.has_value());
    CHECK(database.error().contains("duplicate aliased column"));
  } else {
    if (!database) FAIL(database.error());
    CHECK(Recipes(*database)
              .Of(WorkshopKind::kBlade)
              .blades.at(1)
              .stats.strength == 25);
  }
}

TEST_CASE("SQLite catalogs preserve base records and directed recipes",
          "[catalog-layers][workshop]") {
  WorkshopRecipeRoot root;
  Prepare(root);
  const auto base = content::LoadWorkshopRecipes(root.Root());
  if (!base) FAIL(base.error());
  const auto database = Load(root);
  CHECK(Recipes(database).tables == base->tables);
  CHECK(database.Conflicts().empty());
  const auto& spec = content::WorkshopTableSpec(WorkshopKind::kBlade,
                                                WorkshopTablePart::kResults);
  const auto rows = database.Read(spec);
  if (!rows) FAIL(rows.error());
  const auto strength =
      std::ranges::find(spec.columns, "strength", &content::ColumnSpec::name);
  if (strength == spec.columns.end()) FAIL("missing workshop strength column");
  const auto column = static_cast<std::size_t>(strength - spec.columns.begin());
  CHECK(rows->at(1).cells.at(0) == "blade.battle-knife");
  CHECK(rows->at(1).values.at(column) == 10);
}

TEST_CASE(
    "Validated catalogs persist as readable SQLite and reopen without "
    "compilation",
    "[catalog-cache]") {
  WorkshopRecipeRoot root;
  Prepare(root);
  const auto first = Load(root);
  CHECK_FALSE(first.CacheHit());
  Persist(first);
  const auto file = root.Root() / ".cache" / "catalog.sqlite";
  CHECK(Read(file).starts_with("SQLite format 3"));
  const auto stamp = fs::last_write_time(file);
  const auto second = Load(root);
  CHECK(second.CacheHit());
  CHECK(Recipes(second).tables == Recipes(first).tables);
  Persist(second);
  CHECK(fs::last_write_time(file) == stamp);
}

TEST_CASE(
    "Catalog fingerprints use CSV contents even when size and time are "
    "preserved",
    "[catalog-cache]") {
  WorkshopRecipeRoot root;
  Prepare(root);
  Persist(Load(root));
  const auto path =
      root.TableFile(WorkshopKind::kBlade, WorkshopTablePart::kResults);
  const auto stamp = fs::last_write_time(path);
  const auto size = fs::file_size(path);
  root.Table(WorkshopKind::kBlade).blades[1].stats.strength = 11;
  Write(path,
        content::FormatWorkshopTables(root.Table(WorkshopKind::kBlade))[0]);
  fs::last_write_time(path, stamp);
  REQUIRE(fs::file_size(path) == size);
  const auto changed = Load(root);
  CHECK_FALSE(changed.CacheHit());
  CHECK(Recipes(changed).Of(WorkshopKind::kBlade).blades[1].stats.strength ==
        11);
  Persist(changed);
  CHECK(Load(root).CacheHit());
}

TEST_CASE("Catalog cache invalidates on external and compiled schema changes",
          "[catalog-cache]") {
  const bool compiled_contract = GENERATE(false, true);
  WorkshopRecipeRoot root;
  Prepare(root);
  Persist(Load(root));
  auto sources = content::WorkshopCatalogSources();
  std::vector<content::ColumnSpec> columns(sources.front().spec.columns.begin(),
                                           sources.front().spec.columns.end());
  if (compiled_contract) {
    columns.front().description = "A changed compiler contract";
    sources.front().spec.columns = columns;
  } else {
    const auto schema =
        root.Root() / content::WorkshopSchemaPath(WorkshopKind::kBlade,
                                                  WorkshopTablePart::kResults);
    const auto stamp = fs::last_write_time(schema);
    auto text = Read(schema);
    const auto description = columns.front().description;
    REQUIRE_FALSE(description.empty());
    const auto at = text.find(description);
    REQUIRE(at != std::string::npos);
    text.at(at) = text.at(at) == 'X' ? 'Y' : 'X';
    Write(schema, text);
    fs::last_write_time(schema, stamp);
  }
  const std::array identities{content::OriginalWorkshopMaterialIdentities()};
  auto changed =
      content::CatalogDatabase::Load(root.Root(), sources, true, identities);
  if (!changed) FAIL(changed.error());
  CHECK_FALSE(changed->CacheHit());
}

TEST_CASE(
    "Catalog cache tracks layer additions deletion order and conflict reports",
    "[catalog-cache]") {
  WorkshopRecipeRoot root;
  Prepare(root);
  Persist(Load(root));
  Layers(root);
  Patch(root, "patch", WorkshopTablePart::kResults,
        "id,strength\nblade.battle-knife,20\n");
  Patch(root, "mod", WorkshopTablePart::kResults,
        "id,strength\nblade.battle-knife,30\n");
  const auto layered = Load(root);
  CHECK_FALSE(layered.CacheHit());
  Persist(layered);
  const auto hit = Load(root);
  CHECK(hit.CacheHit());
  REQUIRE(hit.Conflicts().size() == 1);
  CHECK(hit.Conflicts()[0].winning_source ==
        layered.Conflicts()[0].winning_source);
  Write(
      root.Root() / "catalog-layers.json",
      R"({"schema":"vs.catalog-layers","schema_version":1,"layers":["mod","patch"]})");
  const auto reordered = Load(root);
  CHECK_FALSE(reordered.CacheHit());
  CHECK(Recipes(reordered).Of(WorkshopKind::kBlade).blades[1].stats.strength ==
        20);
  Persist(reordered);
  const auto file = root.Root() / "patch" /
                    content::WorkshopTablePath(WorkshopKind::kBlade,
                                               WorkshopTablePart::kResults);
  REQUIRE(fs::remove(file));
  CHECK_FALSE(Load(root).CacheHit());
}

TEST_CASE("Malformed compiled databases rebuild from validated CSV sources",
          "[catalog-cache]") {
  WorkshopRecipeRoot root;
  Prepare(root);
  Persist(Load(root));
  const auto file = root.Root() / ".cache" / "catalog.sqlite";
  Write(file, "broken database");
  const auto recovered = Load(root);
  CHECK_FALSE(recovered.CacheHit());
  CHECK(Recipes(recovered).Of(WorkshopKind::kBlade).blades[1].stats.strength ==
        10);
  Persist(recovered);
  CHECK(Load(root).CacheHit());
}

TEST_CASE("Failed typed catalog validation cannot replace the persistent cache",
          "[catalog-cache]") {
  content::DataStore::ScopedOverride restore;
  WorkshopRecipeRoot root;
  Prepare(root);
  REQUIRE(content::DataStore::Open(root.Root()).has_value());
  const auto file = root.Root() / ".cache" / "catalog.sqlite";
  const auto before = Read(file);
  const auto* previous = content::DataStore::Get();
  Layers(root);
  Patch(root, "mod", WorkshopTablePart::kResults,
        "id,cost\nblade.battle-knife,5\n");
  const auto rejected = content::DataStore::Open(root.Root());
  REQUIRE_FALSE(rejected.has_value());
  CHECK(rejected.error().contains("none cost_type requires zero cost"));
  CHECK(Read(file) == before);
  CHECK(content::DataStore::Get() == previous);
}

TEST_CASE("Catalog publication refuses inputs changed after compilation",
          "[catalog-cache]") {
  WorkshopRecipeRoot root;
  Prepare(root);
  Persist(Load(root));
  const auto file = root.Root() / ".cache" / "catalog.sqlite";
  const auto before = Read(file);
  const std::array identities{content::OriginalWorkshopMaterialIdentities()};
  auto pending = content::CatalogDatabase::Load(
      root.Root(), content::WorkshopCatalogSources(), false, identities);
  if (!pending) FAIL(pending.error());
  Layers(root);
  const auto published = pending->PublishCache();
  REQUIRE_FALSE(published.has_value());
  CHECK(published.error().contains("inputs changed"));
  CHECK(Read(file) == before);
}

TEST_CASE(
    "Obsolete cache compiler versions rebuild without touching source files",
    "[catalog-cache]") {
  WorkshopRecipeRoot root;
  Prepare(root);
  Persist(Load(root));
  EditCache(root.Root() / ".cache" / "catalog.sqlite",
            "UPDATE __catalog_cache SET version=999");
  const auto rebuilt = Load(root);
  CHECK_FALSE(rebuilt.CacheHit());
  CHECK(Recipes(rebuilt).Of(WorkshopKind::kBlade).blades[1].stats.strength ==
        10);
}

TEST_CASE(
    "Typed validation rejects damaged cache records and recompiles their "
    "source",
    "[catalog-cache]") {
  content::DataStore::ScopedOverride restore;
  WorkshopRecipeRoot root;
  Prepare(root);
  Persist(Load(root));
  EditCache(root.Root() / ".cache" / "catalog.sqlite",
            "UPDATE \"combination-blade-results\" SET cost=5 WHERE "
            "id='blade.battle-knife'");
  const auto opened = content::DataStore::Open(root.Root());
  if (!opened) FAIL(opened.error());
  const auto* store = content::DataStore::Get();
  REQUIRE(store != nullptr);
  REQUIRE(store->CatalogTables() != nullptr);
  CHECK_FALSE(store->CatalogTables()->CacheHit());
  CHECK(store->WorkshopRecipes()->Of(WorkshopKind::kBlade).blades[1].cost == 0);
}

TEST_CASE("An unavailable cache location does not reject valid catalogs",
          "[catalog-cache]") {
  content::DataStore::ScopedOverride restore;
  WorkshopRecipeRoot root;
  Prepare(root);
  Write(root.Root() / ".cache", "not a directory");
  const auto opened = content::DataStore::Open(root.Root());
  if (!opened) FAIL(opened.error());
  CHECK(Read(root.Root() / ".cache") == "not a directory");
  CHECK(content::DataStore::Get()
            ->WorkshopRecipes()
            ->Of(WorkshopKind::kBlade)
            .blades[1]
            .stats.strength == 10);
}

TEST_CASE("Layers merge fields by legacy aliases and report precedence",
          "[catalog-layers][workshop]") {
  WorkshopRecipeRoot root;
  Prepare(root);
  Layers(root);
  const auto path =
      root.TableFile(WorkshopKind::kBlade, WorkshopTablePart::kResults);
  const auto before = Read(path);
  Patch(root, "patch", WorkshopTablePart::kResults,
        "id,strength\nblade-001,25\n");
  Patch(root, "mod", WorkshopTablePart::kResults,
        "id,strength,damage_type\nblade.battle-knife,37,edged\n");
  const auto database = Load(root);
  const auto recipes = Recipes(database);
  const auto& blade = recipes.Of(WorkshopKind::kBlade).blades.at(1);
  CHECK(blade.id == "blade.battle-knife");
  CHECK(blade.stats.strength == 37);
  CHECK(blade.damage_type == 2);
  REQUIRE(database.Conflicts().size() == 1);
  CHECK(database.Conflicts().front().key == "blade.battle-knife");
  CHECK(Read(path) == before);
  CHECK(Recipes(Load(root)).tables == recipes.tables);
}

TEST_CASE("Layered workshop results without aliases coexist with record zero",
          "[catalog-layers][workshop][native-item-identity]") {
  WorkshopRecipeRoot root;
  Prepare(root);
  Layers(root);
  Patch(root, "patch", WorkshopTablePart::kResults,
        "id,category,damage_type,cost_type,cost,recovery_delay,strength,"
        "intelligence,agility,range,range_y,range_z,attack_shape,attack_angle,_"
        "op\n"
        "blade.zinc,dagger,edged,risk,1,0,42,0,0,1,0,1,ellipsoid,0,add\n"
        "blade.ash,dagger,edged,risk,1,0,37,0,0,1,0,1,ellipsoid,0,add\n");
  Patch(root, "mod", WorkshopTablePart::kPairs,
        "first,second,result,_op\nblade-001,blade.zinc,blade.ash,add\n");
  const auto recipes = Recipes(Load(root));
  const auto& table = recipes.Of(WorkshopKind::kBlade);
  REQUIRE(table.blades.size() >= 3);
  CHECK(table.blades.front().legacy_id == 0);
  CHECK(table.blades[table.blades.size() - 2].id == "blade.zinc");
  CHECK(table.blades.back().id == "blade.ash");
  CHECK_FALSE(table.blades.back().legacy_id);
  const auto book = setup::BuildRecipeBook(table);
  if (!book) FAIL(book.error());
  CHECK(book->results.at({"blade.battle-knife", "blade.zinc"}) == "blade.ash");
  CHECK(book->blades.at("blade.ash").strength == 37);
  CHECK(Recipes(Load(root)).tables == recipes.tables);
}

TEST_CASE("A layered recipe reaches the production workshop book",
          "[catalog-layers][workshop]") {
  content::DataStore::ScopedOverride restore;
  setup::Session session;
  WorkshopRecipeRoot root;
  Prepare(root);
  Layers(root);
  Patch(root, "mod", WorkshopTablePart::kResults,
        "id,strength\nblade.battle-knife,37\n");
  Patch(root, "mod", WorkshopTablePart::kPairs,
        "first,second,result,_op\nblade.scramasax,blade.battle-knife,blade."
        "battle-knife,add\n");
  const auto opened = content::DataStore::Open(root.Root());
  if (!opened) FAIL(opened.error());
  setup::RunLiveSetup(session, [](setup::Context& context) {
    context.host.StartRecipeLoad(setup::RecipeKind::kBlade);
    context.host.ReleaseRecipeRequest();
    return 0;
  });
  REQUIRE(session.recipes.book.has_value());
  if (!session.recipes.book.has_value()) return;
  const setup::RecipeBook& book = *session.recipes.book;
  CHECK(book.blades.at("blade.battle-knife").strength == 37);
  CHECK(book.results.at({"blade.scramasax", "blade.battle-knife"}) ==
        "blade.battle-knife");
  CHECK(book.results.at({"blade.battle-knife", "blade.scramasax"}) ==
        "blade.scramasax");
}

TEST_CASE("Remove and replace require existing rows without modifying the base",
          "[catalog-layers][workshop]") {
  WorkshopRecipeRoot root;
  Prepare(root);
  Layers(root);
  const auto path =
      root.TableFile(WorkshopKind::kBlade, WorkshopTablePart::kPairs);
  const auto before = Read(path);
  Patch(root, "patch", WorkshopTablePart::kPairs,
        "first,second,result,_op\nblade-001,blade-002,blade-001,replace\n");
  Patch(root, "mod", WorkshopTablePart::kPairs,
        "first,second,_op\nblade.battle-knife,blade.scramasax,remove\n");
  const auto database = Load(root);
  CHECK(Recipes(database).Of(WorkshopKind::kBlade).pairs.empty());
  CHECK(database.Conflicts().size() == 1);
  CHECK(Read(path) == before);
}

TEST_CASE("Invalid layered definitions report the exact patch location",
          "[catalog-layers][workshop]") {
  const auto text = GENERATE(
      "id,strength\nblade.battle-knife,2147483648\n",
      "id,strenght\nblade.battle-knife,12\n",
      "id,_op\nblade.battle-knife,add\n",
      "id,strength,_op\nblade.new,10,replace\n", "id,strength\nblade.new,10\n",
      "id,strength\nblade.battle-knife,12\nblade-001,13\n");
  WorkshopRecipeRoot root;
  Prepare(root);
  Layers(root);
  Patch(root, "mod", WorkshopTablePart::kResults, text);
  const std::array identities{content::OriginalWorkshopMaterialIdentities()};
  const auto database = content::CatalogDatabase::Load(
      root.Root(), content::WorkshopCatalogSources(), true, identities);
  REQUIRE_FALSE(database.has_value());
  CHECK(database.error().find("combination-blade-results.csv:") !=
        std::string::npos);
}

TEST_CASE("Recipe upgrades refuse legacy model edits in a selected layer",
          "[catalog-layers][workshop][workshop-authoring]") {
  WorkshopRecipeRoot root;
  Prepare(root);
  Layers(root);
  const auto path =
      root.TableFile(WorkshopKind::kBlade, WorkshopTablePart::kResults);
  const auto original = Read(path);
  const auto manifest = Read(root.Root() / "manifest.json");
  const std::string patch = "id,model\nblade.battle-knife,42\n";
  Patch(root, "mod", WorkshopTablePart::kResults, patch);
  const auto upgraded = VS::Extract::UpgradeWorkshopRecipeSchema(root.Root());
  REQUIRE_FALSE(upgraded);
  CHECK(upgraded.error().contains("items.csv"));
  CHECK(Read(path) == original);
  CHECK(Read(root.Root() / "manifest.json") == manifest);
  CHECK(Read(root.Root() / "mod" /
             content::WorkshopTablePath(WorkshopKind::kBlade,
                                        WorkshopTablePart::kResults)) == patch);
}

TEST_CASE("Material alias upgrades retain ordered layer operations",
          "[catalog-layers][workshop]") {
  WorkshopRecipeRoot root;
  Prepare(root);
  Layers(root);
  Patch(
      root, "patch", WorkshopTablePart::kMaterials,
      "first_material,first_category,second_material,second_category,material\n"
      "3,1,4,2,3\n");
  Patch(
      root, "mod", WorkshopTablePart::kMaterials,
      "first_material,first_category,second_material,second_category,material\n"
      "bronze,dagger,iron,sword,damascus\n");
  const auto upgraded = VS::Extract::UpgradeWorkshopRecipeSchema(root.Root());
  if (!upgraded) FAIL(upgraded.error());
  const auto database = Load(root);
  const auto rules = Recipes(database).Of(WorkshopKind::kBlade).materials;
  REQUIRE(rules.size() == 1);
  CHECK(rules.front().material == "material.damascus");
  CHECK(database.Conflicts().size() == 1);
}

TEST_CASE(
    "Layered native materials and wide recipe fields reach semantic books",
    "[catalog-layers][workshop][recipes]") {
  WorkshopRecipeRoot root;
  const auto database = LoadNativeRecipeLayers(root);
  const auto recipes = Recipes(database);
  const auto book = setup::BuildRecipeBook(recipes.Of(WorkshopKind::kBlade));
  if (!book) FAIL(book.error());
  CHECK(book->blades.at("blade.battle-knife").strength == 40000);
  CHECK(book->blades.at("blade.battle-knife").recovery_delay == 60000);
  CHECK(book->materials.at({"material.adamant", 1, "material.bronze", 2}) ==
        "material.adamant");
  const auto materials = content::LoadMaterials(database);
  if (!materials) FAIL(materials.error());
  const auto* material = content::FindMaterial(*materials, "material.adamant");
  if (material == nullptr) FAIL("missing layered material");
  CHECK_FALSE(material->legacy_id.has_value());
  CHECK(material->strength == 70000);
}

TEST_CASE("Broken layered references cannot replace the published store",
          "[catalog-layers][workshop]") {
  content::DataStore::ScopedOverride restore;
  WorkshopRecipeRoot root;
  Prepare(root);
  const auto opened = content::DataStore::Open(root.Root());
  if (!opened) FAIL(opened.error());
  const auto* previous = content::DataStore::Get();
  Layers(root);
  Patch(root, "mod", WorkshopTablePart::kPairs,
        "first,second,result\nblade.battle-knife,blade.scramasax,blade."
        "missing\n");
  const auto refused = content::DataStore::Open(root.Root());
  REQUIRE_FALSE(refused.has_value());
  CHECK(
      refused.error().find("combination-blade-pairs.csv:2: column 'result'") !=
      std::string::npos);
  CHECK(content::DataStore::Get() == previous);
  CHECK(previous->WorkshopRecipes()
            ->Of(WorkshopKind::kBlade)
            .blades.at(1)
            .stats.strength == 10);
}

TEST_CASE("Layer roots reject missing and repeated directories",
          "[catalog-layers]") {
  const auto layers =
      GENERATE(R"(["absent"])", R"(["patch","patch"])", R"(["."])");
  WorkshopRecipeRoot root;
  Prepare(root);
  fs::create_directories(root.Root() / "patch");
  Write(root.Root() / "catalog-layers.json",
        std::string(
            R"({"schema":"vs.catalog-layers","schema_version":1,"layers":)") +
            layers + "}");
  const std::array identities{content::OriginalWorkshopMaterialIdentities()};
  const auto database = content::CatalogDatabase::Load(
      root.Root(), content::WorkshopCatalogSources(), true, identities);
  REQUIRE_FALSE(database.has_value());
  CHECK(database.error().find("catalog-layers.json") != std::string::npos);
}

TEST_CASE("Unsupported layer tables fail rather than silently losing edits",
          "[catalog-layers]") {
  WorkshopRecipeRoot root;
  Prepare(root);
  Layers(root);
  Write(root.Root() / "mod" / "catalogs" / "items" / "unknown.csv",
        "id,strength\nblade.battle-knife,25\n");
  const std::array identities{content::OriginalWorkshopMaterialIdentities()};
  const auto database = content::CatalogDatabase::Load(
      root.Root(), content::WorkshopCatalogSources(), true, identities);
  REQUIRE_FALSE(database.has_value());
  CHECK(database.error().find("unsupported layered catalog table") !=
        std::string::npos);
}

TEST_CASE(
    "Layer paths support spaces and Unicode independently of working directory",
    "[catalog-layers]") {
  WorkshopRecipeRoot root;
  Prepare(root);
  const fs::path layer = root.Root() / fs::path(L"patch \u00e9");
  fs::create_directories(layer);
  const content::JsonDocument config{
      {"schema", "vs.catalog-layers"},
      {"schema_version", 1},
      {"layers", {VS::Platform::PathText(layer.filename())}}};
  Write(root.Root() / "catalog-layers.json", content::FormatJsonText(config));
  Write(layer / content::WorkshopTablePath(WorkshopKind::kBlade,
                                           WorkshopTablePart::kResults),
        "id,strength\nblade.battle-knife,25\n");
  const auto recipes = Recipes(Load(root));
  CHECK(recipes.Of(WorkshopKind::kBlade).blades.at(1).stats.strength == 25);
}
