#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Content/CatalogTable.hpp"
#include "Content/DataStore.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/MaterialCatalog.hpp"
#include "Content/WorkshopRecipes.hpp"
#include "Extract/AreaMapConversion.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/EffectPackageConversion.hpp"
#include "Extract/EsqConversion.hpp"
#include "Extract/EtmConversion.hpp"
#include "Extract/EventScriptConversion.hpp"
#include "Extract/ImageConversion.hpp"
#include "Extract/PuzzleChallengeConversion.hpp"
#include "Extract/RoomConversion.hpp"
#include "Extract/ShpModelConversion.hpp"
#include "Extract/WepModelConversion.hpp"
#include "Extract/WorkshopAuthoring.hpp"
#include "Extract/WorkshopRecipeConversion.hpp"
#include "Extract/ZndConversion.hpp"
#include "Extract/ZudConversion.hpp"
#include "TestSupport/AudioConversionFixture.hpp"
#include "TestSupport/ItemCatalogRoot.hpp"
#include "TestSupport/WorkshopRecipeRoot.hpp"

namespace {

namespace fs = std::filesystem;
namespace content = VS::Content;
namespace extract = VS::Extract;
using content::WorkshopKind;
using content::WorkshopTablePart;
using VS::test_support::WorkshopRecipeRoot;
using VS::test_support::WorkshopResultId;

constexpr std::size_t kRecordTableWord = 8;  // the header's third offset
constexpr std::size_t kBladeShapeByte = 15;
constexpr std::uint8_t kSampleMaterial = 7;

// `kind`'s full table with every field of record 1 set, two pairs at the pair
// matrix's corners and one material rule at the material matrix's last entry.
content::WorkshopRecipeTable SampleTable(WorkshopKind kind) {
  content::WorkshopRecipeTable table =
      VS::test_support::FullWorkshopTable(kind);
  const content::WorkshopLayout& layout = content::LayoutOf(kind);
  const std::uint32_t first = layout.first_pair_id;
  const auto last = static_cast<std::uint32_t>(first + layout.pair_side - 1);
  table.pairs = {{.first = WorkshopResultId(kind, first),
                  .second = WorkshopResultId(kind, last),
                  .result = WorkshopResultId(kind, last)},
                 {.first = WorkshopResultId(kind, last),
                  .second = WorkshopResultId(kind, first),
                  .result = WorkshopResultId(kind, 1)}};
  const auto last_material = static_cast<std::uint8_t>(
      layout.material_base + layout.material_count - 1);
  const auto last_category = static_cast<std::uint8_t>(
      layout.by_category ? layout.category_base + layout.category_count - 1
                         : 0);
  table.materials = {
      {.first_material = std::string(content::kMaterialIds.at(last_material)),
       .first_category = last_category,
       .second_material = std::string(content::kMaterialIds.at(last_material)),
       .second_category = last_category,
       .material = std::string(content::kMaterialIds.at(kSampleMaterial))}};
  const content::WorkshopStats stats{
      .strength = -128, .intelligence = 127, .agility = -1};
  if (kind == WorkshopKind::kBlade) {
    content::BladeResult& blade = table.blades.at(1);
    blade.category = 9;
    blade.damage_type = 3;
    blade.cost_type = 4;
    blade.cost = 255;
    blade.recovery_delay = 200;
    blade.stats = stats;
    blade.range = 10;
    blade.range_y = 11;
    blade.range_z = 12;
    blade.attack_shape = 5;
    blade.attack_angle = 18;
  } else {
    content::PieceResult& piece = table.pieces.at(1);
    piece.category = kind == WorkshopKind::kShield ? 1 : 5;
    if (kind == WorkshopKind::kShield) piece.gem_slots = 3;
    piece.stats = stats;
  }
  return table;
}

// A non-zero value for each of `kind`'s reserved bytes in record 1.
std::vector<extract::ReservedRecordByte> SampleReserved(WorkshopKind kind) {
  std::vector<extract::ReservedRecordByte> reserved;
  for (const std::uint8_t offset : extract::ReservedRecordOffsets(kind)) {
    reserved.push_back({.legacy_id = 1,
                        .offset = offset,
                        .value = static_cast<std::uint8_t>(0xA0 + offset)});
  }
  return reserved;
}

// A sample table of `kind` encoded with SampleReserved's bytes.
struct ReservedSample {
  content::WorkshopRecipeTable table;
  std::vector<extract::ReservedRecordByte> reserved;
  std::vector<std::byte> bytes;
};

ReservedSample EncodedReservedSample(WorkshopKind kind) {
  ReservedSample sample{.table = SampleTable(kind),
                        .reserved = SampleReserved(kind),
                        .bytes = {}};
  auto bytes = extract::EncodeSydRecipes(sample.table, sample.reserved);
  REQUIRE(bytes.has_value());
  sample.bytes = std::move(*bytes);
  return sample;
}

// Converts `bytes` as `kind`'s SYD file.
extract::ConvertedTables ConvertSyd(WorkshopKind kind,
                                    std::vector<std::byte> bytes) {
  auto converted = extract::ConvertSydRecipes(
      {.path = std::string(content::LayoutOf(kind).source),
       .bytes = std::move(bytes)});
  INFO((converted ? std::string{} : converted.error()));
  REQUIRE(converted.has_value());
  return std::move(*converted);
}

// Whether `file` is `kind`'s import provenance file.
bool IsImportFile(WorkshopKind kind, const extract::TableFile& file) {
  return std::format("{}/{}", content::kWorkshopTableDirectory, file.name) ==
         extract::WorkshopImportPath(kind);
}

std::size_t WordAt(const std::vector<std::byte>& bytes, std::size_t offset) {
  std::size_t value = 0;
  for (std::size_t index = 0; index < 4; ++index) {
    value |= std::to_integer<std::size_t>(bytes.at(offset + index))
             << (index * 8);
  }
  return value;
}

std::string ReadText(const fs::path& path) {
  std::ifstream input(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(input),
          std::istreambuf_iterator<char>()};
}

void WriteText(const fs::path& path, std::string_view text) {
  std::ofstream output(path, std::ios::binary | std::ios::trunc);
  output.write(text.data(), static_cast<std::streamsize>(text.size()));
  REQUIRE(output.good());
}

// `text` with its only `from` replaced by `to`.
std::string Replaced(std::string text, std::string_view from,
                     std::string_view to) {
  const std::size_t at = text.find(from);
  REQUIRE(at != std::string::npos);
  REQUIRE(text.find(from, at + 1) == std::string::npos);
  return text.replace(at, from.size(), to);
}

// The first ancestor of the working directory holding `relative`.
std::optional<fs::path> RepositoryPath(const fs::path& relative) {
  for (auto directory = fs::current_path();
       directory.has_parent_path() && directory != directory.parent_path();
       directory = directory.parent_path()) {
    if (fs::exists(directory / relative)) return directory / relative;
  }
  return std::nullopt;
}

// A table edit and the error it must give.
struct TableEdit {
  WorkshopKind kind;
  WorkshopTablePart part;
  std::string_view from;  // the text replaced; empty replaces the whole table
  std::string_view to;
  std::string_view error;
};

constexpr std::array kTableEdits{
    TableEdit{.kind = WorkshopKind::kShield,
              .part = WorkshopTablePart::kResults,
              .from = "shield-002,2,0,0",
              .to = "shield-002,2,0,x",
              .error = "catalogs/menu/combination-shield-results.csv:4: column "
                       "'strength': 'x' is not a decimal integer"},
    TableEdit{.kind = WorkshopKind::kShield,
              .part = WorkshopTablePart::kResults,
              .from = "shield-002,2,0,0,0,0,0",
              .to = "shield-002,2,0,0,0,0,4",
              .error = "catalogs/menu/combination-shield-results.csv:4: column "
                       "'gem_slots': 4 is outside 0..3"},
    TableEdit{.kind = WorkshopKind::kShield,
              .part = WorkshopTablePart::kResults,
              .from = "shield-002,",
              .to = "Shield-002,",
              .error = "catalogs/menu/combination-shield-results.csv:4: column "
                       "'id': 'Shield-002' is not an id"},
    TableEdit{.kind = WorkshopKind::kShield,
              .part = WorkshopTablePart::kResults,
              .from = "shield-002,2,",
              .to = "shield-002,1,",
              .error = "column 'legacy_id': 1 repeats line"},
    TableEdit{.kind = WorkshopKind::kShield,
              .part = WorkshopTablePart::kResults,
              .from = "id,legacy_id",
              .to = "id,legacy",
              .error = "catalogs/menu/combination-shield-results.csv:1: "
                       "unknown column 'legacy'"},
    TableEdit{.kind = WorkshopKind::kShield,
              .part = WorkshopTablePart::kPairs,
              .from = {},
              .to = "first,second\nshield-000,shield-001\n",
              .error = "catalogs/menu/combination-shield-pairs.csv:1: missing "
                       "column 'result'"},
    TableEdit{.kind = WorkshopKind::kShield,
              .part = WorkshopTablePart::kPairs,
              .from = {},
              .to = "first,second,result\nshield-000,shield-001\n",
              .error = "catalogs/menu/combination-shield-pairs.csv:2: has 2 "
                       "fields; the header has 3"},
    TableEdit{.kind = WorkshopKind::kShield,
              .part = WorkshopTablePart::kPairs,
              .from = {},
              .to = "first,second,result\n\"shield-000,shield-001\n",
              .error = "catalogs/menu/combination-shield-pairs.csv:2: a quoted "
                       "field is not closed"},
    TableEdit{.kind = WorkshopKind::kShield,
              .part = WorkshopTablePart::kPairs,
              .from = {},
              .to = "first,second,result\nshield-000,shield-001,shield-099\n",
              .error = "catalogs/menu/combination-shield-pairs.csv:2: column "
                       "'result': 'shield-099' names no row of "
                       "combination-shield-results"},
    TableEdit{.kind = WorkshopKind::kShield,
              .part = WorkshopTablePart::kPairs,
              .from = {},
              .to = "first,second,result\nshield-000,shield-001,shield-002\n"
                    "shield-000,shield-001,shield-003\n",
              .error = "catalogs/menu/combination-shield-pairs.csv:3: repeats "
                       "the key (first=shield-000, second=shield-001) of line "
                       "2"},
    TableEdit{.kind = WorkshopKind::kShield,
              .part = WorkshopTablePart::kMaterials,
              .from = {},
              .to = "first_material,second_material,material\nmaterial.wood,"
                    "material.iron,8\n",
              .error = "catalogs/menu/combination-shield-materials.csv:2: "
                       "column 'material': expected a material ID"},
    TableEdit{.kind = WorkshopKind::kArmor,
              .part = WorkshopTablePart::kMaterials,
              .from = {},
              .to = "first_material,first_category,second_material,"
                    "second_category,material\nmaterial.none,1,material.none,2,"
                    "material.bronze\n",
              .error = "catalogs/menu/combination-armor-materials.csv:2: "
                       "column 'first_category': 1 is outside 2..5"},
    TableEdit{.kind = WorkshopKind::kArmor,
              .part = WorkshopTablePart::kMaterials,
              .from = {},
              .to = "first_material,first_category,second_material,"
                    "second_category,material\nmaterial.none,shield,material."
                    "none,helm,material.bronze\n",
              .error = "catalogs/menu/combination-armor-materials.csv:2: "
                       "column 'first_category': 'shield' is not one of "
                       "[helm, breast-armor, leggings, glove] or its legacy "
                       "code"},
    TableEdit{.kind = WorkshopKind::kBlade,
              .part = WorkshopTablePart::kResults,
              .from = "5,18\n",
              .to = "sphere,18\n",
              .error = "catalogs/menu/combination-blade-results.csv:3: "
                       "column 'attack_shape': 'sphere' is not one of [none, "
                       "ellipsoid, centered-cylinder, cylinder, cone, "
                       "reversed-cone, rectangle, diamond] or its legacy "
                       "code"},
};

// The shield results table of a converted data root, as generated and as
// edited (result 2's strength set to 42).
struct EditedResults {
  fs::path path;
  std::string generated;
  std::string edited;
};

std::string OwnerLabels(const std::string& text) {
  auto parsed = content::ParseCsv(text, "recipe fixture");
  if (!parsed) FAIL(parsed.error());
  std::vector<std::vector<std::string>> rows;
  for (std::size_t row = 0; row < parsed->size(); ++row) {
    auto cells = parsed->at(row).fields;
    cells.insert(cells.begin() + 1,
                 row == 0 ? "display_name" : "Owner caption");
    rows.push_back(std::move(cells));
  }
  return content::FormatCsv(rows);
}

auto RecipeTree(const WorkshopRecipeRoot& root) {
  std::map<fs::path, std::string> files;
  for (const auto& entry : fs::recursive_directory_iterator(root.Root())) {
    if (entry.is_regular_file()) {
      files.emplace(entry.path(), ReadText(entry.path()));
    }
  }
  return files;
}

void PrepareReservedShield(WorkshopRecipeRoot& root) {
  constexpr auto kKind = WorkshopKind::kShield;
  const auto reserved = EncodedReservedSample(kKind);
  root.Table(kKind) = reserved.table;
  root.WriteSources();
  WriteText(root.Root() / "disc" / content::LayoutOf(kKind).source,
            {reinterpret_cast<const char*>(reserved.bytes.data()),
             reserved.bytes.size()});
  REQUIRE(root.Convert(false).converted == 3);
}

void PrepareVersionOneRecipes(WorkshopRecipeRoot& root) {
  constexpr auto kKind = WorkshopKind::kShield;
  PrepareReservedShield(root);
  auto& authored = root.Table(kKind);
  authored.pieces.at(1).id = "shield.owner-custom";
  authored.pieces.at(1).stats.strength = 40000;
  WriteText(root.TableFile(kKind, WorkshopTablePart::kResults),
            OwnerLabels(content::FormatWorkshopTables(authored).at(0)));
  WriteText(root.TableFile(kKind, WorkshopTablePart::kMaterials),
            "first_material,display_name,second_material,material\n"
            "3,Owner rule,iron,hagane\n");
  auto manifest = content::LoadConversionManifest(root.Root());
  if (!manifest) FAIL(manifest.error());
  if (!*manifest) FAIL("missing recipe manifest");
  (**manifest).converters[std::string(content::kSydRecipeConverterName)] = 1;
  const auto written =
      extract::WriteConversionManifest(root.Root(), **manifest);
  if (!written) FAIL(written.error());
}

// Records the image and model converters under `root`, with nothing of theirs
// to convert there.
void ConvertImageAndModelSources(const fs::path& root) {
  REQUIRE(extract::ConvertDiscImages(root, false).has_value());
  REQUIRE(extract::ConvertDiscModels(root, false).has_value());
  REQUIRE(extract::ConvertDiscWeapons(root, false).has_value());
  REQUIRE(extract::ConvertDiscAnimationSets(root, false).has_value());
  REQUIRE(extract::ConvertDiscActorTextures(root, false).has_value());
  REQUIRE(extract::ConvertDiscArchetypes(root, false).has_value());
}

// Records every converter other than the recipe tables' under `root`, with
// nothing of theirs to convert there.
void ConvertOtherSources(const fs::path& root) {
  ConvertImageAndModelSources(root);
  REQUIRE(extract::ConvertDiscZones(root, false).has_value());
  REQUIRE(extract::ConvertDiscRooms(root, false).has_value());
  REQUIRE(extract::ConvertDiscEvents(root, false).has_value());
  REQUIRE(extract::ConvertDiscAreaMaps(root, false).has_value());
  REQUIRE(extract::ConvertDiscEffects(root, false).has_value());
  REQUIRE(extract::ConvertDiscPuzzleChallenges(root, false).has_value());
  VS::test_support::RecordAudioConversions(root);
}

// Converts SampleTable's recipe files (and the images and models, so every
// required converter has run) under `root`, then edits the shield results
// table.
EditedResults ConvertAndEditShieldResults(WorkshopRecipeRoot& root) {
  root.Table(WorkshopKind::kShield) = SampleTable(WorkshopKind::kShield);
  root.WriteSources();
  CHECK(root.Convert(false).converted == 3);
  ConvertOtherSources(root.Root());
  EditedResults results{.path = root.TableFile(WorkshopKind::kShield,
                                               WorkshopTablePart::kResults),
                        .generated = {},
                        .edited = {}};
  results.generated = ReadText(results.path);
  results.edited =
      Replaced(results.generated, "shield-002,2,0,0,", "shield-002,2,0,42,");
  WriteText(results.path, results.edited);
  return results;
}

// Checks the schemas written under `root` are the converter's.
void CheckPublishedSchemas(const fs::path& root) {
  for (const WorkshopKind kind : content::kWorkshopKinds) {
    for (const WorkshopTablePart part : content::kWorkshopTableParts) {
      CHECK(ReadText(root / content::WorkshopSchemaPath(kind, part)) ==
            content::FormatTableSchema(content::WorkshopTableSpec(kind, part)));
    }
  }
}

// Checks a store opened over `root` loads the shield tables with result 2's
// strength edited to 42.
void CheckStoreReadsEdit(const fs::path& root) {
  content::DataStore::ScopedOverride restore;
  const auto opened = content::DataStore::Open(root);
  INFO((opened ? std::string{} : opened.error()));
  REQUIRE(opened.has_value());
  const content::DataStore* store = content::DataStore::Get();
  REQUIRE(store != nullptr);
  CHECK(store->RequireConversions().has_value());
  const content::WorkshopRecipeCatalog* recipes = store->WorkshopRecipes();
  REQUIRE(recipes != nullptr);
  CHECK(recipes->Of(WorkshopKind::kShield).pieces.at(2).stats.strength == 42);
  CHECK(recipes->Of(WorkshopKind::kShield).pairs ==
        SampleTable(WorkshopKind::kShield).pairs);
}

// Why a store opened over `root` refuses its conversions (empty if it does
// not).
std::string ConversionRefusal(const fs::path& root) {
  content::DataStore::ScopedOverride restore;
  const auto opened = content::DataStore::Open(root);
  INFO((opened ? std::string{} : opened.error()));
  REQUIRE(opened.has_value());
  const auto required = content::DataStore::Get()->RequireConversions();
  return required ? std::string{} : required.error();
}

}  // namespace

TEST_CASE("Workshop recipe tables round-trip through SYD bytes and CSV text",
          "[content-tables][workshop]") {
  const WorkshopKind kind = GENERATE(
      WorkshopKind::kBlade, WorkshopKind::kShield, WorkshopKind::kArmor);
  const content::WorkshopLayout& layout = content::LayoutOf(kind);
  CAPTURE(layout.name);
  const content::WorkshopRecipeTable table = SampleTable(kind);

  const auto bytes = extract::EncodeSydRecipes(table);
  REQUIRE(bytes.has_value());
  // The original files' sizes: the layouts cover every byte.
  const std::size_t size = kind == WorkshopKind::kBlade    ? 13264
                           : kind == WorkshopKind::kShield ? 504
                                                           : 5912;
  CHECK(bytes->size() == size);
  const std::size_t record =
      WordAt(*bytes, kRecordTableWord) + layout.record_bytes;  // record 1
  CHECK(std::to_integer<int>(bytes->at(record)) == 1);
  if (kind == WorkshopKind::kBlade) {
    // shape 5 in bits 0-2, angle 18 in bits 3-7
    CHECK(std::to_integer<int>(bytes->at(record + kBladeShapeByte)) ==
          ((18 << 3) | 5));
  }
  const auto decoded = extract::DecodeSydRecipes(kind, *bytes);
  REQUIRE(decoded.has_value());
  CHECK(*decoded == table);

  const content::WorkshopTexts texts = content::FormatWorkshopTables(table);
  const auto parsed = content::ParseWorkshopTables(kind, texts);
  INFO((parsed ? std::string{} : parsed.error()));
  REQUIRE(parsed.has_value());
  CHECK(*parsed == table);
}

TEST_CASE("Workshop recipe tables read rows and columns in any order",
          "[content-tables][workshop]") {
  const content::WorkshopRecipeTable table = SampleTable(WorkshopKind::kShield);
  content::WorkshopTexts texts = content::FormatWorkshopTables(table);
  // Swap the last two result rows and the pairs' columns; add a BOM, CRLF
  // line ends and a blank line.
  std::string& results = texts[0];
  results = Replaced(results,
                     "shield-015,15,0,0,0,0,0\n"
                     "shield-016,16,0,0,0,0,0\n",
                     "shield-016,16,0,0,0,0,0\n"
                     "shield-015,15,0,0,0,0,0\n");
  texts[1] =
      "\xEF\xBB\xBF"
      "result,first,second\r\n"
      "shield-016,shield-000,shield-016\r\n\r\n"
      "shield-001,shield-016,shield-000\r\n";
  const auto parsed =
      content::ParseWorkshopTables(WorkshopKind::kShield, texts);
  INFO((parsed ? std::string{} : parsed.error()));
  REQUIRE(parsed.has_value());
  CHECK(*parsed == table);
}

TEST_CASE("Workshop recipe tables report the file, line and column of errors",
          "[content-tables][workshop]") {
  for (const TableEdit& edit : kTableEdits) {
    CAPTURE(edit.error);
    content::WorkshopTexts texts =
        content::FormatWorkshopTables(SampleTable(edit.kind));
    std::string& text = texts.at(static_cast<std::size_t>(edit.part));
    text = edit.from.empty() ? std::string(edit.to)
                             : Replaced(text, edit.from, edit.to);
    const auto parsed = content::ParseWorkshopTables(edit.kind, texts);
    REQUIRE_FALSE(parsed.has_value());
    INFO(parsed.error());
    CHECK(parsed.error().find(edit.error) != std::string::npos);
  }
}

TEST_CASE("Native recipes keep wide attributes and sparse import aliases",
          "[content-tables][workshop][recipes]") {
  content::WorkshopRecipeTable table;
  table.blades = {{.id = "blade.first", .legacy_id = 500, .stats = {}},
                  {.id = "blade.second",
                   .legacy_id = 900,
                   .recovery_delay = UINT16_MAX,
                   .stats = {.strength = 40000,
                             .intelligence = INT32_MIN,
                             .agility = INT32_MAX}}};
  table.pairs = {{"blade-500", "blade-900", "blade-900"}};
  const auto parsed = content::ParseWorkshopTables(
      table.kind, content::FormatWorkshopTables(table));
  if (!parsed) FAIL(parsed.error());
  CHECK(parsed->blades == table.blades);
  CHECK(parsed->pairs == std::vector<content::WorkshopPair>{
                             {"blade.first", "blade.second", "blade.second"}});
  CHECK_FALSE(extract::EncodeSydRecipes(*parsed).has_value());
}

TEST_CASE("Workshop and item layers publish one checked catalog graph",
          "[catalog-layers][workshop][native-item-identity]") {
  WorkshopRecipeRoot root;
  content::DataStore::ScopedOverride restore;
  root.WriteSources();
  REQUIRE(root.Convert(false).converted == 3);
  for (const auto kind : content::kWorkshopKinds) {
    content::WorkshopRecipeTable table;
    table.kind = kind;
    if (kind == WorkshopKind::kBlade) {
      table.blades.push_back(
          {.id = "blade.custom", .category = 1, .stats = {}});
    }
    WriteText(root.TableFile(kind, WorkshopTablePart::kResults),
              content::FormatWorkshopTables(table).front());
  }
  auto manifest = content::LoadConversionManifest(root.Root());
  if (!manifest) FAIL(manifest.error());
  if (!*manifest) FAIL("missing recipe manifest");
  VS::test_support::AddItemCatalog(root.Root(), {}, **manifest);
  const auto written =
      extract::WriteConversionManifest(root.Root(), **manifest);
  if (!written) FAIL(written.error());
  const auto layer = root.Root() / "mod" / content::kItemTablePath;
  fs::create_directories(layer.parent_path());
  WriteText(
      root.Root() / "catalog-layers.json",
      R"({"schema":"vs.catalog-layers","schema_version":1,"layers":["mod"]})");
  WriteText(layer, "id,kind,_op\nblade.custom,blade,add\n");
  for (const bool cached : {false, true}) {
    const auto opened = content::DataStore::Open(root.Root());
    if (!opened) FAIL(opened.error());
    const auto* store = content::DataStore::Get();
    if (!store || !store->CatalogTables()) FAIL("missing catalog database");
    CHECK(store->CatalogTables()->CacheHit() == cached);
  }
  const auto path = root.Root() / ".cache" / "catalog.sqlite";
  const auto cache = ReadText(path);
  REQUIRE_FALSE(cache.empty());
  WriteText(layer, "id,kind,_op\nblade.custom,grip,add\n");
  const auto invalid = content::DataStore::Open(root.Root());
  REQUIRE_FALSE(invalid);
  CHECK(invalid.error().contains(
      "workshop item 'blade.custom' has the wrong kind"));
  CHECK(ReadText(path) == cache);
}

TEST_CASE("Workshop item binding distinguishes metadata from ingredients",
          "[workshop][recipes][native-item-identity]") {
  const auto items = content::ItemCatalog::Create({
      {.id = "shield.spare", .kind = content::ItemKind::kShield},
      {.id = "helm.practice", .kind = content::ItemKind::kHelm},
  });
  if (!items) FAIL(items.error());
  content::WorkshopRecipeCatalog catalog;
  auto& shield = catalog.tables[1];
  shield.kind = WorkshopKind::kShield;
  shield.pieces = {{.id = "shield.spare", .category = 1, .stats = {}}};
  auto& armor = catalog.tables[2];
  armor.kind = WorkshopKind::kArmor;
  armor.pieces = shield.pieces;
  armor.pieces.push_back({.id = "helm.practice", .category = 2, .stats = {}});
  armor.pairs = {{"helm.practice", "helm.practice", "helm.practice"}};
  REQUIRE(content::CheckWorkshopItems(catalog, *items));
  SECTION("shared shield is not an armor ingredient") {
    armor.pairs.front().first = "shield.spare";
  }
  SECTION("shared shield is not an armor result") {
    armor.pairs.front().result = "shield.spare";
  }
  SECTION("unused entries must also bind") {
    armor.pieces.push_back({.id = "helm.unknown", .category = 2, .stats = {}});
  }
  SECTION("the equipment slot must match") { armor.pieces.back().category = 3; }
  SECTION("the blade book cannot redefine a helm") {
    catalog.tables[0].blades.push_back({.id = "helm.practice", .stats = {}});
  }
  SECTION("record zero cannot become a craftable item") {
    const auto shadow = content::ItemCatalog::Create({
        {.id = "blade.none", .kind = content::ItemKind::kBlade},
    });
    if (!shadow) FAIL(shadow.error());
    const auto refused = content::CheckWorkshopItems({}, *shadow);
    REQUIRE_FALSE(refused);
    CHECK(refused.error().contains("empty result"));
    return;
  }
  CHECK_FALSE(content::CheckWorkshopItems(catalog, *items));
}

TEST_CASE("A native result cannot acquire an implicit original model or number",
          "[workshop][recipes][native-item-identity]") {
  content::WorkshopRecipeTable table;
  table.blades = {{.id = "blade.practice", .category = 1, .stats = {}}};
  const auto parsed = content::CheckWorkshopRecipeTable(table);
  if (!parsed) FAIL(parsed.error());
  CHECK(parsed->blades == table.blades);
  CHECK_FALSE(extract::EncodeSydBladeRecord(parsed->blades.front()));
  CHECK_FALSE(content::DenseWorkshopTables(*parsed));
  auto texts = content::FormatWorkshopTables(table);
  texts.front() = Replaced(texts.front(), "id,legacy_id", "id,legacy_id,model");
  const auto invalid = content::ParseWorkshopTables(table.kind, texts);
  REQUIRE_FALSE(invalid);
  CHECK(invalid.error().contains("model"));
}

TEST_CASE("Native recipe field overflow is refused before narrowing",
          "[content-tables][workshop][recipes]") {
  auto texts = content::FormatWorkshopTables(SampleTable(WorkshopKind::kBlade));
  SECTION("signed attribute overflow") {
    texts[0] = Replaced(texts[0], "-128,127,-1", "2147483648,127,-1");
  }
  SECTION("recovery delay overflow") {
    texts[0] = Replaced(texts[0], "255,200,-128", "255,65536,-128");
  }
  const auto parsed = content::ParseWorkshopTables(WorkshopKind::kBlade, texts);
  REQUIRE_FALSE(parsed.has_value());
  CHECK(parsed.error().contains("outside"));
}

TEST_CASE("Shared native results do not couple per-source import aliases",
          "[content-tables][workshop][recipes]") {
  content::WorkshopRecipeCatalog catalog;
  catalog.tables[1].kind = WorkshopKind::kShield;
  catalog.tables[1].pieces = {{.id = "shield.buckler",
                               .legacy_id = 1,
                               .category = 1,
                               .stats = {.strength = 40000}}};
  catalog.tables[2].kind = WorkshopKind::kArmor;
  catalog.tables[2].pieces = catalog.tables[1].pieces;
  catalog.tables[2].pieces.front().legacy_id = 900;
  CHECK(content::CheckSharedWorkshopResults(catalog).has_value());
  catalog.tables[2].pieces.front().stats.strength = 40001;
  CHECK_FALSE(content::CheckSharedWorkshopResults(catalog).has_value());
}

TEST_CASE("Legacy recipe constraints apply only to explicit reconstruction",
          "[content-tables][workshop][recipes]") {
  auto table = SampleTable(WorkshopKind::kShield);
  SECTION("missing import record") {
    table.pieces.erase(table.pieces.begin() + 2);
  }
  SECTION("zero is not representable as an explicit result") {
    table.pairs.front().result = "shield-000";
  }
  SECTION("native material is not a palette or legacy alias") {
    table.materials.front().material = "material.adamant";
  }
  SECTION("native strength is not a signed byte") {
    table.pieces.at(1).stats.strength = 40000;
  }
  SECTION("native recovery delay is not a byte") {
    table = SampleTable(WorkshopKind::kBlade);
    table.blades.at(1).recovery_delay = 60000;
  }
  SECTION("armor ingredients need not occupy legacy matrix slots") {
    table = SampleTable(WorkshopKind::kArmor);
    table.pairs = {{"armor-003", "armor-016", "armor-017"}};
  }
  CHECK(content::CheckWorkshopRecipeTable(table).has_value());
  CHECK_FALSE(extract::EncodeSydRecipes(table).has_value());
}

TEST_CASE("Recipe-only stores validate identities without inventing bonuses",
          "[content-tables][workshop][catalog-layers]") {
  content::DataStore::ScopedOverride restore;
  WorkshopRecipeRoot root;
  root.Table(WorkshopKind::kShield) = SampleTable(WorkshopKind::kShield);
  root.WriteSources();
  static_cast<void>(root.Convert(false));
  const auto opened = content::DataStore::Open(root.Root());
  if (!opened) FAIL(opened.error());
  const auto* original = content::DataStore::Get();
  if (original == nullptr) FAIL("missing recipe store");
  CHECK(original->Materials() == nullptr);
  auto& table = root.Table(WorkshopKind::kShield);
  table.materials.front().material = "material.unregistered";
  WriteText(root.TableFile(table.kind, WorkshopTablePart::kMaterials),
            content::FormatWorkshopTables(table).at(2));
  const auto refused = content::DataStore::Open(root.Root());
  REQUIRE_FALSE(refused.has_value());
  CHECK(refused.error().contains("material.unregistered"));
  CHECK(content::DataStore::Get() == original);
}

TEST_CASE("SYD decoding refuses files outside the recipe layout",
          "[content-tables][workshop]") {
  auto encoded = extract::EncodeSydRecipes(SampleTable(WorkshopKind::kShield));
  REQUIRE(encoded.has_value());
  std::vector<std::byte> bytes = *encoded;
  std::string error;
  // SHIELD.SYD: pairs at 12 (17 x 17), padding 301-303, materials at 304 (64)
  // and records at 368 (8 bytes each).
  SECTION("a short file") {
    bytes.pop_back();
    error = "MENU/SHIELD.SYD: has 503 bytes; its layout takes 504";
  }
  SECTION("a moved table") {
    bytes[4] = std::byte{0x31};
    error = "MENU/SHIELD.SYD: table 1 starts at 305; its layout puts it at 304";
  }
  SECTION("nonzero padding") {
    bytes[302] = std::byte{1};
    error = "MENU/SHIELD.SYD: padding byte 302 is 1, not 0";
  }
  SECTION("a record out of order") {
    bytes[368 + 16] = std::byte{9};
    error = "MENU/SHIELD.SYD: record 2 starts with 9";
  }
  SECTION("a pair naming no record") {
    bytes[12] = std::byte{17};
    error = "MENU/SHIELD.SYD: pair (0, 0) names record 17 of 17";
  }
  SECTION("a material past damascus") {
    bytes[304] = std::byte{8};
    error = "MENU/SHIELD.SYD: material entry 0 is 8, past 7";
  }
  const auto decoded = extract::DecodeSydRecipes(WorkshopKind::kShield, bytes);
  REQUIRE_FALSE(decoded.has_value());
  CHECK(decoded.error() == error);
}

TEST_CASE("Reserved SYD record bytes round-trip outside the recipe tables",
          "[content-tables][workshop]") {
  const WorkshopKind kind = GENERATE(
      WorkshopKind::kBlade, WorkshopKind::kShield, WorkshopKind::kArmor);
  CAPTURE(content::LayoutOf(kind).name);
  const ReservedSample sample = EncodedReservedSample(kind);
  const auto plain = extract::EncodeSydRecipes(sample.table);
  REQUIRE(plain.has_value());
  CHECK(sample.bytes != *plain);
  const auto decoded = extract::DecodeSydRecipes(kind, sample.bytes);
  REQUIRE(decoded.has_value());
  CHECK(*decoded == sample.table);
  const auto restored = extract::DecodeSydReservedBytes(kind, sample.bytes);
  REQUIRE(restored.has_value());
  CHECK(*restored == sample.reserved);
}

TEST_CASE("SYD encoding refuses bytes outside the reserved record offsets",
          "[content-tables][workshop]") {
  const WorkshopKind kind = GENERATE(
      WorkshopKind::kBlade, WorkshopKind::kShield, WorkshopKind::kArmor);
  CAPTURE(content::LayoutOf(kind).name);
  const content::WorkshopRecipeTable table = SampleTable(kind);
  const auto records =
      static_cast<std::uint32_t>(table.blades.size() + table.pieces.size());
  const std::array misplaced{
      extract::ReservedRecordByte{.legacy_id = 1, .offset = 6, .value = 1},
      extract::ReservedRecordByte{
          .legacy_id = records, .offset = 7, .value = 1}};
  for (const extract::ReservedRecordByte& entry : misplaced) {
    const auto refused = extract::EncodeSydRecipes(table, std::span(&entry, 1));
    REQUIRE_FALSE(refused.has_value());
    CHECK(refused.error().find("is not a reserved byte") != std::string::npos);
  }
}

TEST_CASE("SYD conversion keeps non-zero reserved bytes as import provenance",
          "[content-tables][workshop]") {
  const WorkshopKind kind = GENERATE(
      WorkshopKind::kBlade, WorkshopKind::kShield, WorkshopKind::kArmor);
  CAPTURE(content::LayoutOf(kind).name);
  const ReservedSample sample = EncodedReservedSample(kind);
  const extract::ConvertedTables converted = ConvertSyd(kind, sample.bytes);
  CHECK(std::ranges::find(converted.output.files,
                          extract::WorkshopImportPath(kind)) !=
        converted.output.files.end());
  const auto file = std::ranges::find_if(converted.files,
                                         std::bind_front(IsImportFile, kind));
  REQUIRE(file != converted.files.end());
  CHECK(file->text ==
        extract::FormatWorkshopImport(
            kind, {.unused_results = {}, .reserved_bytes = sample.reserved}));
}

TEST_CASE("SYD conversion writes no import file without reserved bytes",
          "[content-tables][workshop]") {
  const WorkshopKind kind = GENERATE(
      WorkshopKind::kBlade, WorkshopKind::kShield, WorkshopKind::kArmor);
  CAPTURE(content::LayoutOf(kind).name);
  const auto plain = extract::EncodeSydRecipes(SampleTable(kind));
  REQUIRE(plain.has_value());
  const extract::ConvertedTables converted = ConvertSyd(kind, *plain);
  CHECK(std::ranges::none_of(converted.files,
                             std::bind_front(IsImportFile, kind)));
  CHECK(std::ranges::find(converted.output.files,
                          extract::WorkshopImportPath(kind)) ==
        converted.output.files.end());
}

TEST_CASE("Converted reserved bytes survive kept conversions and rebuild SYD",
          "[content-tables][workshop]") {
  WorkshopRecipeRoot root;
  root.WriteSources();
  constexpr WorkshopKind kShield = WorkshopKind::kShield;
  const content::WorkshopRecipeTable& table = root.Table(kShield);
  const std::vector<extract::ReservedRecordByte> reserved{
      {.legacy_id = 2, .offset = 7, .value = 0x5A}};
  const auto bytes = extract::EncodeSydRecipes(table, reserved);
  REQUIRE(bytes.has_value());
  {
    std::ofstream syd(
        root.Root() / "disc" / fs::path(content::LayoutOf(kShield).source),
        std::ios::binary | std::ios::trunc);
    syd.write(reinterpret_cast<const char*>(bytes->data()),
              static_cast<std::streamsize>(bytes->size()));
    REQUIRE(syd.good());
  }
  CHECK(root.Convert(false).converted == 3);
  CHECK(
      fs::is_regular_file(root.Root() / extract::WorkshopImportPath(kShield)));
  const auto kept = root.Convert(false);
  CHECK(kept.unchanged == 3);
  CHECK(kept.removed == 0);
  const auto rebuilt = extract::EncodeWorkshopAuthoring(root.Root(), table);
  REQUIRE(rebuilt.has_value());
  CHECK(*rebuilt == *bytes);
}

TEST_CASE("Converted workshop tables keep edits across conversions",
          "[content-tables][workshop]") {
  WorkshopRecipeRoot root;
  const EditedResults results = ConvertAndEditShieldResults(root);
  CheckPublishedSchemas(root.Root());
  const auto kept = root.Convert(false);
  CHECK(kept.converted == 0);
  CHECK(kept.unchanged == 3);
  CHECK(ReadText(results.path) == results.edited);
  CheckStoreReadsEdit(root.Root());
}

TEST_CASE("A missing SYD table, schema or archive cannot erase a recipe edit",
          "[content-tables][workshop][table-repair]") {
  WorkshopRecipeRoot root;
  PrepareReservedShield(root);
  const auto original = RecipeTree(root);
  constexpr auto kKind = WorkshopKind::kShield;
  const auto manifest = content::LoadConversionManifest(root.Root());
  if (!manifest || !*manifest) FAIL("missing recipe manifest");
  const auto* owner = (*manifest)->FindSource(content::kSydRecipeConverterName,
                                              content::LayoutOf(kKind).source);
  REQUIRE(owner != nullptr);
  REQUIRE(
      std::ranges::contains(owner->files, extract::WorkshopImportPath(kKind)));
  for (const auto& missing : owner->files) {
    DYNAMIC_SECTION("missing " << missing) {
      auto& table = root.Table(kKind);
      auto part = WorkshopTablePart::kResults;
      if (missing == content::WorkshopTablePath(kKind, part)) {
        part = WorkshopTablePart::kPairs;
        table.pairs.pop_back();
      } else {
        table.pieces.at(2).stats.strength = 42;
      }
      const auto texts = content::FormatWorkshopTables(table);
      REQUIRE(content::ParseWorkshopTables(kKind, texts));
      const auto edited = root.TableFile(kKind, part);
      const auto generated = ReadText(edited);
      WriteText(edited, texts.at(static_cast<std::size_t>(part)));
      REQUIRE(ReadText(edited) != generated);
      REQUIRE(fs::remove(root.Root() / missing));
      const auto before = RecipeTree(root);
      const auto refused = extract::ConvertDiscTables(root.Root(), false);
      REQUIRE_FALSE(refused);
      CHECK(refused.error().contains(missing));
      if (missing != extract::WorkshopImportPath(kKind)) {
        CHECK(
            refused.error().contains(content::WorkshopTablePath(kKind, part)));
      }
      CHECK(refused.error().contains("--force"));
      CHECK((RecipeTree(root) == before));
      CHECK(root.Convert(true).converted == 3);
      CHECK((RecipeTree(root) == original));
      CHECK(root.Convert(false).unchanged == 3);
      CHECK((RecipeTree(root) == original));
    }
  }
}

TEST_CASE("Forced SYD extraction does not claim unregistered recipe files",
          "[content-tables][workshop][table-repair]") {
  WorkshopRecipeRoot root;
  root.WriteSources();
  const auto path =
      root.TableFile(WorkshopKind::kShield, WorkshopTablePart::kResults);
  fs::create_directories(path.parent_path());
  WriteText(path, "owner's file");
  const auto before = RecipeTree(root);
  for (const bool force : {false, true}) {
    const auto refused = extract::ConvertDiscTables(root.Root(), force);
    REQUIRE_FALSE(refused);
    CHECK(refused.error().contains(path.filename().string()));
    CHECK((RecipeTree(root) == before));
  }
}

TEST_CASE("Recipe schema migration publishes layer edits and version together",
          "[workshop][workshop-authoring][table-repair]") {
  WorkshopRecipeRoot root;
  PrepareVersionOneRecipes(root);
  constexpr auto kBlade = WorkshopKind::kBlade;
  const auto results = root.TableFile(kBlade, WorkshopTablePart::kResults);
  const auto records = content::ParseCsv(ReadText(results), "blade results");
  REQUIRE(records);
  std::vector<std::vector<std::string>> rows;
  for (const auto& record : *records) {
    rows.push_back(record.fields);
    rows.back().push_back(rows.size() == 1 ? "model" : "0");
  }
  rows.at(2).back() = "7";
  WriteText(results, content::FormatCsv(rows));
  const auto archive = extract::WorkshopImportPath(kBlade);
  REQUIRE_FALSE(fs::exists(root.Root() / archive));
  WriteText(
      root.Root() / "catalog-layers.json",
      R"({"schema":"vs.catalog-layers","schema_version":1,"layers":["mod"]})");
  const auto layer = root.Root() / "mod" /
                     content::WorkshopTablePath(WorkshopKind::kShield,
                                                WorkshopTablePart::kMaterials);
  fs::create_directories(layer.parent_path());
  WriteText(layer, "first_material,second_material,material\n3,iron,hagane\n");
  const auto conflict = root.Root() / "manifest.json.bak";
  WriteText(conflict, "unrelated");
  const auto before = RecipeTree(root);
  const auto refused = extract::UpgradeWorkshopRecipeSchema(root.Root());
  REQUIRE_FALSE(refused);
  CHECK(refused.error().contains("manifest.json"));
  CHECK((RecipeTree(root) == before));
  REQUIRE(fs::remove(conflict));
  REQUIRE(extract::UpgradeWorkshopRecipeSchema(root.Root()));
  CHECK(ReadText(layer).contains(
      "material.bronze,material.iron,material.hagane"));
  const auto manifest = content::LoadConversionManifest(root.Root());
  if (!manifest || !*manifest) FAIL("missing recipe manifest");
  const auto* blade = (*manifest)->FindSource(content::kSydRecipeConverterName,
                                              content::LayoutOf(kBlade).source);
  REQUIRE(blade != nullptr);
  CHECK(std::ranges::contains(blade->files, archive));
  const auto imported = extract::ReadWorkshopImport(root.Root(), kBlade);
  REQUIRE(imported);
  REQUIRE(imported->reserved_bytes.size() == 1);
  CHECK(imported->reserved_bytes.front().value == 7);
  const auto upgraded = RecipeTree(root);
  CHECK(root.Convert(false).unchanged == 3);
  CHECK((RecipeTree(root) == upgraded));
}

TEST_CASE(
    "Recipe version upgrades preserve owned edits labels and source bytes",
    "[content-tables][workshop][workshop-authoring]") {
  WorkshopRecipeRoot root;
  PrepareVersionOneRecipes(root);
  constexpr auto kKind = WorkshopKind::kShield;
  const auto result = root.TableFile(kKind, WorkshopTablePart::kResults);
  const auto provenance = root.Root() / extract::WorkshopImportPath(kKind);
  const auto source = root.Root() / "disc" / content::LayoutOf(kKind).source;
  const auto results_before = ReadText(result);
  const auto import_before = ReadText(provenance);
  const auto source_before = ReadText(source);
  CHECK(root.Convert(false).unchanged == 3);
  CHECK(ReadText(result) == results_before);
  CHECK(ReadText(provenance) == import_before);
  CHECK(ReadText(source) == source_before);
  CHECK(ReadText(root.TableFile(kKind, WorkshopTablePart::kMaterials)) ==
        "first_material,display_name,second_material,material\n"
        "material.bronze,Owner rule,material.iron,material.hagane\n");
  const auto manifest = ReadText(root.Root() / "manifest.json");
  const auto timestamp = fs::last_write_time(result);
  CHECK(root.Convert(false).unchanged == 3);
  CHECK(ReadText(root.Root() / "manifest.json") == manifest);
  CHECK(fs::last_write_time(result) == timestamp);
}

TEST_CASE("Unsupported recipe versions never reconvert over owned edits",
          "[content-tables][workshop][workshop-authoring]") {
  WorkshopRecipeRoot root;
  PrepareVersionOneRecipes(root);
  auto manifest = content::LoadConversionManifest(root.Root());
  if (!manifest) FAIL(manifest.error());
  if (!*manifest) FAIL("missing recipe manifest");
  (**manifest).converters[std::string(content::kSydRecipeConverterName)] = 99;
  const auto written =
      extract::WriteConversionManifest(root.Root(), **manifest);
  if (!written) FAIL(written.error());
  const auto path =
      root.TableFile(WorkshopKind::kShield, WorkshopTablePart::kResults);
  const auto before = ReadText(path);
  const auto registration = ReadText(root.Root() / "manifest.json");
  const auto refused = extract::ConvertDiscTables(root.Root(), false);
  REQUIRE_FALSE(refused.has_value());
  CHECK(refused.error().contains("unsupported workshop recipe version"));
  CHECK(ReadText(path) == before);
  CHECK(ReadText(root.Root() / "manifest.json") == registration);
}

TEST_CASE("A bad workshop table edit stops the data store opening",
          "[content-tables][workshop]") {
  WorkshopRecipeRoot root;
  const EditedResults results = ConvertAndEditShieldResults(root);
  WriteText(results.path, Replaced(results.edited, "shield-002,2,0,42,",
                                   "shield-002,2,0,x,"));
  content::DataStore::ScopedOverride restore;
  const auto opened = content::DataStore::Open(root.Root());
  REQUIRE_FALSE(opened.has_value());
  CHECK(
      opened.error().find("catalogs/menu/combination-shield-results.csv:4: "
                          "column 'strength': 'x' is not a decimal integer") !=
      std::string::npos);
  CHECK(opened.error().find("re-run VS.Extract tables") != std::string::npos);
}

TEST_CASE("A forced table conversion replaces edited workshop tables",
          "[content-tables][workshop]") {
  WorkshopRecipeRoot root;
  const EditedResults results = ConvertAndEditShieldResults(root);
  CHECK(root.Convert(true).converted == 3);
  CHECK(ReadText(results.path) == results.generated);
}

TEST_CASE("A changed recipe file is stale until its tables convert again",
          "[content-tables][workshop]") {
  WorkshopRecipeRoot root;
  const EditedResults results = ConvertAndEditShieldResults(root);
  root.Table(WorkshopKind::kShield).pieces.at(3).stats.strength = 77;
  root.WriteSources();
  CHECK(ConversionRefusal(root.Root())
            .find("stale syd-recipe-csv source hash for MENU/SHIELD.SYD") !=
        std::string::npos);
  const auto changed = root.Convert(false);
  CHECK(changed.converted == 1);
  CHECK(changed.unchanged == 2);
  CHECK(ReadText(results.path) ==
        Replaced(results.generated, "shield-003,3,0,0,", "shield-003,3,0,77,"));
}

TEST_CASE("Committed workshop table schemas match the converter's",
          "[content-tables][workshop]") {
  const auto schemas = RepositoryPath(fs::path("Native") / "Content" /
                                      "schemas" / "catalogs" / "menu");
  REQUIRE(schemas.has_value());
  for (const WorkshopKind kind : content::kWorkshopKinds) {
    for (const WorkshopTablePart part : content::kWorkshopTableParts) {
      const content::TableSpec& spec = content::WorkshopTableSpec(kind, part);
      CAPTURE(spec.name);
      std::string committed =
          ReadText(*schemas / (std::string(spec.name) +
                               std::string(content::kTableSchemaSuffix)));
      std::erase(committed, '\r');
      CHECK(committed == content::FormatTableSchema(spec));
    }
  }
}

TEST_CASE(
    "Unsupported cost codes remain lossless imports but not authoring values",
    "[content-tables][workshop][workshop-authoring]") {
  auto table = SampleTable(WorkshopKind::kBlade);
  table.blades.at(1).cost_type = 7;
  const auto bytes = extract::EncodeSydRecipes(table);
  REQUIRE(bytes.has_value());
  const auto decoded = extract::DecodeSydRecipes(table.kind, *bytes);
  REQUIRE(decoded.has_value());
  CHECK(decoded->blades.at(1).cost_type == 7);
  CHECK(extract::EncodeSydRecipes(*decoded) == bytes);
  const auto converted =
      extract::ConvertSydRecipes({.path = "MENU/BLADE.SYD", .bytes = *bytes});
  REQUIRE_FALSE(converted.has_value());
  CHECK(converted.error().find("cost_type") != std::string::npos);
}

TEST_CASE("Extracted workshop recipe files convert to tables exactly",
          "[content-tables][workshop][extract]") {
  const auto data =
      RepositoryPath(fs::path("Native") / "data" / "disc" / "MENU");
  if (!data) SKIP("Extracted Native/data is unavailable");
  for (const WorkshopKind kind : content::kWorkshopKinds) {
    const content::WorkshopLayout& layout = content::LayoutOf(kind);
    CAPTURE(layout.name);
    auto bytes =
        extract::ReadFileBytes(*data / fs::path(layout.source).filename());
    REQUIRE(bytes.has_value());
    // ConvertSydRecipes requires the tables to read back to the decoded
    // recipes and those to rebuild the source bytes.
    const auto converted = extract::ConvertSydRecipes(
        {.path = std::string(layout.source), .bytes = *std::move(bytes)});
    INFO((converted ? std::string{} : converted.error()));
    REQUIRE(converted.has_value());
    REQUIRE(converted->files.size() ==
            2 * content::kWorkshopTablePartCount + 1);
    CHECK(IsImportFile(kind, converted->files.back()));
  }
}

TEST_CASE("Authored workshop corpus survives SQLite compilation exactly",
          "[catalog-layers][workshop][extract]") {
  const auto data = RepositoryPath(fs::path("Native") / "data");
  if (!data) SKIP("Extracted Native/data is unavailable");
  if (fs::exists(*data / "catalog-layers.json")) {
    SKIP("Base-only corpus comparison requires no enabled catalog layers");
  }
  const auto base = content::LoadWorkshopRecipes(*data);
  if (!base) FAIL(base.error());
  const auto items =
      content::ParseItems(ReadText(*data / content::kItemTablePath));
  if (!items) FAIL(items.error());
  auto sources = content::WorkshopCatalogSources();
  sources.push_back(content::MaterialCatalogSource());
  const auto database = content::CatalogDatabase::Load(*data, sources);
  if (!database) FAIL(database.error());
  const auto compiled = content::LoadWorkshopRecipes(*database);
  if (!compiled) FAIL(compiled.error());
  const auto bound = content::CheckWorkshopItems(*compiled, *items);
  if (!bound) FAIL(bound.error());
  for (const auto kind : content::kWorkshopKinds) {
    CAPTURE(content::LayoutOf(kind).name);
    CHECK(compiled->Of(kind) == base->Of(kind));
    const auto original =
        extract::ReadFileBytes(*data / "disc" / content::LayoutOf(kind).source);
    if (!original) FAIL(original.error());
    const auto encoded =
        extract::EncodeWorkshopAuthoring(*data, compiled->Of(kind));
    if (!encoded) FAIL(encoded.error());
    CHECK(*encoded == *original);
  }
}
