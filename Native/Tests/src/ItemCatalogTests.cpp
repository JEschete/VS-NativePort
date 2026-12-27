#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Content/ActionCatalog.hpp"
#include "Content/AssetCatalog.hpp"
#include "Content/CatalogTable.hpp"
#include "Content/DataStore.hpp"
#include "Content/EquipmentDetail.hpp"
#include "Content/GameTextCodec.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/ItemHelpText.hpp"
#include "Content/MaterialCatalog.hpp"
#include "Content/NativeText.hpp"
#include "Content/TextCatalogRegistration.hpp"
#include "Content/WepModelFiles.hpp"
#include "Core/Sha256.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/ItemConversion.hpp"
#include "Extract/TextContribution.hpp"
#include "Extract/WorkshopAuthoring.hpp"
#include "TestSupport/ActionRoot.hpp"
#include "TestSupport/ItemCatalogRoot.hpp"
#include "TestSupport/ScratchDataRoot.hpp"

namespace {
namespace content = VS::Content;
namespace extract = VS::Extract;
namespace support = VS::test_support;
namespace fs = std::filesystem;
using content::ItemKind;

template <typename Value>
Value RequireValue(std::expected<Value, std::string> result) {
  if (!result) {
    FAIL(result.error());
  }
  return std::move(*result);
}

std::string Read(const fs::path& path) {
  std::ifstream file(path, std::ios::binary);
  REQUIRE(file.is_open());
  std::string text{std::istreambuf_iterator<char>(file),
                   std::istreambuf_iterator<char>()};
  std::erase(text, '\r');
  return text;
}

content::ItemCatalog Sample() {
  return RequireValue(content::ItemCatalog::Create({
      {.id = "blade.battle-knife", .legacy_id = 1, .kind = ItemKind::kBlade},
      {.id = "shield.buckler", .legacy_id = 127, .kind = ItemKind::kShield},
      {.id = "consumable.cure-root",
       .legacy_id = 323,
       .kind = ItemKind::kConsumable},
  }));
}

// 512 names of 24 bytes, every row unused except `named` ("A", "B", ...).
std::vector<std::byte> NameFile(
    std::span<const std::pair<std::uint32_t, std::uint8_t>> named) {
  constexpr std::byte kTerminator{0xE7};
  std::vector<std::byte> bytes(content::kLegacyItemEnd *
                               extract::kItemNameBytes);
  for (const auto& [legacy, glyph] : named) {
    const auto at = legacy * extract::kItemNameBytes;
    bytes.at(at) = std::byte{glyph};
    bytes.at(at + 1) = kTerminator;
  }
  return bytes;
}

content::JsonDocument AudioReferences(std::size_t count) {
  auto rows = content::JsonDocument::array();
  for (std::size_t index = 0; index < count; ++index) {
    rows.push_back({{"legacyId", index}, {"asset", "asset.title.title.prg"}});
  }
  return rows;
}

void WriteSources(const support::ScratchDataRoot& root,
                  std::span<const extract::SourceFile> sources) {
  std::vector<std::string> paths;
  for (const auto& source : sources) paths.push_back("disc/" + source.path);
  std::vector<extract::OutputBytes> files;
  std::string manifest = "lba\tsize\tform\tpath\n";
  content::JsonDocument assets{{"schema", "vs.assets"},
                               {"schema_version", 1},
                               {"assets", content::JsonDocument::array()}};
  std::size_t lba = 100;
  for (std::size_t index = 0; index < sources.size(); ++index) {
    const auto& source = sources[index];
    files.push_back({paths[index], source.bytes});
    manifest +=
        std::format("{}\t{}\traw\t{}\n", lba, source.bytes.size(), source.path);
    assets["assets"].push_back(
        {{"id", content::AssetIdForDiscPath(source.path).value_or("")},
         {"file", paths[index]},
         {"bytes", source.bytes.size()},
         {"provenance", {{"disc_path", source.path}, {"lba", lba}}}});
    constexpr auto kSector = content::DataStore::kDataSectorBytes;
    lba += (source.bytes.size() + kSector - 1) / kSector;
  }
  REQUIRE(extract::WriteOutputFiles(root.Root(), files));
  root.Write("files.tsv", manifest);
  root.Write("catalogs/assets.json", content::FormatJsonText(assets));
  root.Write("catalogs/audio.json",
             content::FormatJsonText(
                 {{"schema", "vs.audio"},
                  {"schema_version", 1},
                  {"music", AudioReferences(content::kMusicAssetCount)},
                  {"sfx_banks", AudioReferences(content::kSfxBankAssetCount)},
                  {"wave_banks", AudioReferences(content::kWaveBankAssetCount)},
                  {"menu",
                   {{"sample_banks",
                     {"asset.title.title.prg", "asset.title.title.prg"}},
                    {"effect_sample_bank", "asset.title.title.prg"},
                    {"effect_programs", "asset.title.title.prg"}}}}));
}

void WriteItemSources(const support::ScratchDataRoot& root,
                      std::span<const std::byte> items,
                      std::span<const std::byte> help = {}) {
  std::vector<std::byte> mcman(1600);
  for (const auto& [offset, label] :
       std::array{std::pair{1558, "YES"}, std::pair{1564, "NO"}}) {
    const auto encoded = RequireValue(content::EncodeGameText(label, "choice"));
    std::ranges::copy(encoded, mcman.begin() + offset);
  }
  std::vector<extract::SourceFile> sources{
      extract::SourceFile{std::string(content::kItemSource),
                          {items.begin(), items.end()}},
      extract::SourceFile{"MENU/MCMAN.BIN", std::move(mcman)},
      extract::SourceFile{"TITLE/TITLE.PRG", std::vector<std::byte>(0x54B68)}};
  if (!help.empty()) {
    sources.push_back(
        {std::string(content::kItemHelpSource), {help.begin(), help.end()}});
  }
  WriteSources(root, sources);
}

std::map<std::string, std::string> OutputHashes(const fs::path& root) {
  const auto manifest = RequireValue(content::LoadConversionManifest(root));
  if (!manifest) FAIL("missing conversion manifest");
  std::map<std::string, std::string> hashes;
  hashes["manifest.json"] = VS::Core::Sha256Hex(
      RequireValue(extract::ReadFileBytes(root / "manifest.json")));
  for (const auto& output : manifest->outputs) {
    for (const auto& file : output.files) {
      hashes[file] = VS::Core::Sha256Hex(
          RequireValue(extract::ReadFileBytes(root / file)));
    }
  }
  return hashes;
}

std::string NameOf(const content::ItemCatalog& catalog, std::string_view id) {
  const auto reference = catalog.Find(id);
  if (!reference) FAIL("missing item " << id);
  const auto* definition = catalog.Get(*reference);
  if (definition == nullptr) FAIL("unresolved item " << id);
  return definition->name;
}

void EditText(const support::ScratchDataRoot& root, std::string_view id,
              std::string_view markup) {
  auto json = RequireValue(content::ParseJsonText(
      RequireValue(
          extract::ReadFileBytes(root.Root() / content::kSaveTextPath)),
      content::kSaveTextPath));
  json["strings"][id] = markup;
  root.Write(content::kSaveTextPath, content::FormatJsonText(json) + "\n");
}

void AddForeignText(const support::ScratchDataRoot& root) {
  const auto manifest =
      RequireValue(content::LoadConversionManifest(root.Root()));
  if (!manifest) FAIL("missing conversion manifest");
  const auto source =
      RequireValue(extract::ReadSource(root.Root(), "MENU/MCMAN.BIN"));
  const auto prepared = RequireValue(extract::PrepareTextContribution(
      root.Root(), *manifest,
      {"bestiary",
       "text.bestiary.",
       {source.path, extract::HashOf(source)},
       {{"text.bestiary.fixture.name", "Foreign bestiary"}}},
      false));
  std::vector<extract::OutputBytes> files;
  for (const auto& file : prepared.files) {
    files.push_back({file.name, file.bytes});
  }
  RequireValue(extract::PublishPreparedBatches(
      root.Root(), *manifest, std::span(&prepared.batch, 1), files));
}

void CheckPublishedItems(const content::DataStore& store) {
  const auto* items = store.Items();
  REQUIRE(items != nullptr);
  if (items == nullptr) return;
  CHECK(items->Definitions().size() == 2);
  const auto shield = items->Find("shield.b");
  REQUIRE(shield.has_value());
  if (shield) CHECK(items->Get(*shield)->legacy_id == 127);
  CHECK(store.ItemsShared().get() == items);
}

void CheckItemConversionStable(const fs::path& root) {
  const auto before = OutputHashes(root);
  const auto again = RequireValue(extract::ConvertDiscItems(root, false));
  CHECK(again.unchanged == 1);
  CHECK(again.converted == 0);
  CHECK(OutputHashes(root) == before);
}

void MarkLegacyVersion(const fs::path& root, std::uint32_t version) {
  auto manifest = RequireValue(content::LoadConversionManifest(root));
  if (!manifest) {
    FAIL("item conversion did not publish its manifest");
    return;
  }
  manifest->converters.at(std::string(content::kItemConverterName)) = version;
  const auto written = extract::WriteConversionManifest(root, *manifest);
  if (!written) FAIL(written.error());
  auto spec = content::ItemTableSpec();
  std::vector<content::ColumnSpec> columns(spec.columns.begin(),
                                           spec.columns.end());
  columns.resize(version < 3 ? 3 : version + 1);
  columns.at(1).optional = version != 1;
  spec.columns = columns;
  VS::test_support::WriteTestFile(root, content::kItemSchemaPath,
                                  content::FormatTableSchema(spec));
  if (version >= 3) return;
  auto provenance = RequireValue(content::ParseJsonText(
      RequireValue(extract::ReadFileBytes(root / content::kItemImportPath)),
      content::kItemImportPath));
  provenance["schema_version"] = 1;
  provenance.erase("original_hex");
  provenance.erase("names");
  provenance["note"] = "Retained import annotation";
  support::WriteTestFile(root, content::kItemImportPath,
                         content::FormatJsonText(provenance) + "\n");
}

void SetOriginalName(std::vector<std::byte>& bytes, std::size_t row,
                     std::string_view markup, std::byte suffix) {
  const auto encoded =
      RequireValue(content::EncodeGameText(markup, "fixture name"));
  REQUIRE(encoded.size() < extract::kItemNameBytes);
  const auto at = row * extract::kItemNameBytes;
  std::ranges::copy(encoded, bytes.begin() + static_cast<std::ptrdiff_t>(at));
  bytes.at(at + extract::kItemNameBytes - 1) = suffix;
}

const content::DataStore& Store() {
  const auto* store = content::DataStore::Get();
  if (store == nullptr) FAIL("missing opened data store");
  return *store;
}

const content::ItemCatalog& StoreItems() {
  const auto* items = Store().Items();
  if (items == nullptr) FAIL("missing item catalog");
  return *items;
}

const content::NativeTextCatalog& StoreText() {
  const auto* text = Store().SaveText();
  if (text == nullptr) FAIL("missing native text assets");
  return text->catalog;
}

void WriteNativeLayer(const support::ScratchDataRoot& root,
                      std::string_view markup) {
  root.Write(
      "catalog-layers.json",
      R"({"schema":"vs.catalog-layers","schema_version":1,"layers":["mod"]})");
  support::WriteTestFile(
      root.Root() / "mod", content::kItemTablePath,
      "id,legacy_id,kind,name,_op\n"
      "blade.practice-knife,,blade,text.authored.practice,add\n");
  support::WriteTestFile(
      root.Root() / "mod", content::kSaveTextPath,
      content::FormatJsonText(
          {{"schema", "vs.strings"},
           {"schema_version", 1},
           {"font", content::kSaveFontId},
           {"scale", 1},
           {"strings", {{"text.authored.practice", markup}}}}));
}

void AddMaterialTable(const support::ScratchDataRoot& root) {
  root.Write(content::kMaterialTablePath,
             content::FormatMaterials(content::OriginalMaterialDefinitions()));
  root.Write(content::kMaterialSchemaPath,
             content::FormatTableSchema(content::MaterialTableSpec()));
  auto manifest = RequireValue(content::LoadConversionManifest(root.Root()));
  if (!manifest) FAIL("missing conversion manifest");
  manifest->converters.emplace(content::kMaterialConverterName,
                               content::kMaterialConverterVersion);
  manifest->outputs.push_back(
      {.id = std::string(content::kMaterialOutputId),
       .source = std::string(content::kMaterialSource),
       .source_sha256 = std::string(64, 'a'),
       .converter = std::string(content::kMaterialConverterName),
       .files = {std::string(content::kMaterialTablePath),
                 std::string(content::kMaterialSchemaPath)},
       .dependencies = {},
       .note = {},
       .alias_of = {}});
  REQUIRE(extract::WriteConversionManifest(root.Root(), *manifest));
}

void CheckMissingLayerName(const support::ScratchDataRoot& root) {
  const auto before = OutputHashes(root.Root());
  const auto opened = content::DataStore::Open(root.Root());
  REQUIRE_FALSE(opened);
  INFO(opened.error());
  auto diagnostic = opened.error();
  std::ranges::replace(diagnostic, '\\', '/');
  CHECK(diagnostic.find("/mod/catalogs/items/items.csv:2: column 'name': "
                        "text.authored.practice: missing string ID") !=
        std::string::npos);
  CHECK(OutputHashes(root.Root()) == before);
}

fs::path OriginalDataRoot() {
  const auto* configured = std::getenv("VS_ITEMNAME_DATA_ROOT");
  return configured != nullptr ? configured : "Native\\data";
}

std::vector<std::byte> ImportOriginalItems(const support::ScratchDataRoot& root,
                                           const fs::path& data) {
  std::array sources{
      RequireValue(extract::ReadSource(data, content::kItemSource)),
      RequireValue(extract::ReadSource(data, "MENU/MCMAN.BIN")),
      RequireValue(extract::ReadSource(data, "TITLE/TITLE.PRG")),
      RequireValue(extract::ReadSource(data, content::kItemHelpSource))};
  WriteSources(root, sources);
  const auto old = RequireValue(content::LoadConversionManifest(data));
  if (!old) FAIL("missing original item conversion");
  const auto* original_output = old->Find(content::kItemOutputId);
  if (original_output == nullptr) FAIL("missing original item output");
  content::ConversionManifest manifest;
  manifest.converters.emplace(
      content::kItemConverterName,
      old->converters.at(std::string(content::kItemConverterName)));
  manifest.outputs.push_back(*original_output);
  for (const auto& file : original_output->files) {
    root.Write(file, Read(data / file));
  }
  manifest.converters.emplace(content::kWepModelConverterName,
                              content::kWepModelConverterVersion);
  for (const auto& model : old->outputs) {
    if (model.converter != content::kWepModelConverterName ||
        !model.alias_of.empty())
      continue;
    manifest.outputs.push_back(model);
    for (const auto& file : model.files) {
      const auto path = root.Root() / file;
      fs::create_directories(path.parent_path());
      fs::copy_file(data / file, path);
    }
  }
  const auto ids =
      RequireValue(content::ReadActionIds(Read(data / content::kActionsPath)));
  auto actions = support::SyntheticActions().definitions;
  for (std::size_t index = 0; index < ids.size(); ++index) {
    actions.actions[index].id = ids[index];
    actions.actions[index].effect.clear();
  }
  support::AddActionCategoryCatalog(
      root.Root(), support::OriginalActionCategories(), manifest);
  support::AddActionCatalog(root.Root(), actions, manifest);
  REQUIRE(extract::WriteConversionManifest(root.Root(), manifest));
  RequireValue(extract::ConvertDiscItems(root.Root(), false));
  root.Open();
  return std::move(sources.front().bytes);
}

// random.Random(648).sample over the 394 shipped item rows in CSV order.
struct ItemEdit {
  std::string_view id;
  std::string_view text_source;
  std::string_view action;
};
constexpr std::array kItemEdits{
    ItemEdit{"grimoire.grimoire-egout", "grimoire.grimoire-demance",
             "action.drain-mind"},
    ItemEdit{"grip.swept-hilt", "grip.short-hilt", ""},
    ItemEdit{"consumable.alchemists-reagent", "consumable.cure-root",
             "action.recover-50-hp"},
    ItemEdit{"armor.scale-armor", "armor.jerkin", ""},
    ItemEdit{"consumable.cure-tonic", "consumable.cure-bulb",
             "action.recover-100-hp"},
};

const content::ItemDefinition& DefinitionOf(const content::ItemCatalog& catalog,
                                            std::string_view id) {
  const auto ref = catalog.Find(id);
  const auto* item = ref ? catalog.Get(*ref) : nullptr;
  if (!item) FAIL("missing item " << id);
  return *item;
}

void CheckItemEdits(const content::ItemCatalog& original) {
  const auto* actions = Store().Actions();
  if (!actions) FAIL("missing item action catalog");
  for (const auto& edit : kItemEdits) {
    CAPTURE(edit.id);
    const auto& text = DefinitionOf(original, edit.text_source);
    auto expected = DefinitionOf(original, edit.id);
    REQUIRE(expected.name != text.name);
    expected.name = text.name;
    expected.help = text.help;
    expected.use_action = edit.action;
    const auto& item = DefinitionOf(StoreItems(), edit.id);
    CHECK(item == expected);
    CHECK(StoreText().Find(item.name).has_value());
    if (!item.help.empty()) CHECK(StoreText().Find(item.help).has_value());
    if (!item.use_action.empty()) {
      const auto index = actions->RuntimeIndex(item.use_action);
      const auto* rule = index ? actions->RuleByRuntimeIndex(*index) : nullptr;
      if (!rule) FAIL("missing use action " << item.use_action);
      CHECK(rule->id == edit.action);
    }
  }
}

}  // namespace

TEST_CASE("Item catalog resolves ids and legacy numbers it issued",
          "[item-catalog]") {
  const auto catalog = Sample();
  const auto buckler = catalog.Find("shield.buckler");
  REQUIRE(buckler.has_value());
  if (!buckler) return;
  CHECK(catalog.FindLegacy(127) == buckler);
  const auto* definition = catalog.Get(*buckler);
  REQUIRE(definition != nullptr);
  if (definition == nullptr) return;
  CHECK(definition->kind == ItemKind::kShield);
  CHECK_FALSE(catalog.Find("shield.missing").has_value());
  CHECK_FALSE(catalog.FindLegacy(2).has_value());
  CHECK_FALSE(catalog.FindLegacy(content::kLegacyItemEnd).has_value());
}

TEST_CASE("Item references reject foreign catalogs and invalid slots",
          "[item-catalog]") {
  const auto catalog = Sample();
  const auto buckler = catalog.Find("shield.buckler");
  REQUIRE(buckler.has_value());
  if (!buckler) return;
  // Another catalog's reference, even to the same index, resolves to nothing.
  const auto other = Sample();
  CHECK(other.Token() != catalog.Token());
  CHECK(other.Get(*buckler) == nullptr);
  CHECK(catalog.Get(content::ItemRef{}) == nullptr);
  CHECK(catalog.Get({.index = 3, .catalog = catalog.Token()}) == nullptr);
}

TEST_CASE("Native item identities need no numeric import alias",
          "[item-catalog][native-item-identity]") {
  const auto catalog = RequireValue(content::ItemCatalog::Create({
      {.id = "blade.battle-knife", .legacy_id = 1, .kind = ItemKind::kBlade},
      {.id = "blade.practice-knife", .kind = ItemKind::kBlade},
      {.id = "shield.practice-buckler", .kind = ItemKind::kShield},
  }));
  CHECK(catalog.FindLegacy(1) == catalog.Find("blade.battle-knife"));
  CHECK_FALSE(catalog.FindLegacy(0));
  const auto knife = catalog.Find("blade.practice-knife");
  const auto shield = catalog.Find("shield.practice-buckler");
  REQUIRE(knife);
  REQUIRE(shield);
  if (!knife || !shield) return;
  const auto* knife_definition = catalog.Get(*knife);
  const auto* shield_definition = catalog.Get(*shield);
  REQUIRE(knife_definition != nullptr);
  REQUIRE(shield_definition != nullptr);
  if (knife_definition == nullptr || shield_definition == nullptr) return;
  CHECK(knife_definition->kind == ItemKind::kBlade);
  CHECK(shield_definition->kind == ItemKind::kShield);
}

TEST_CASE("Native item CSV leaves the import alias empty",
          "[item-catalog][native-item-identity][content-tables]") {
  const auto catalog = RequireValue(content::ParseItems(
      "id,legacy_id,kind,name,use_action,help,model,display_name\n"
      "blade.practice-knife,,blade,,,,model.weapon.training,Practice Knife\n"
      "shield.practice-buckler,,shield,,,,,Practice Buckler\n"));
  CHECK(catalog.Find("blade.practice-knife"));
  CHECK(catalog.Find("shield.practice-buckler"));
  CHECK_FALSE(catalog.FindLegacy(0));
  std::vector<content::ItemRow> rows;
  for (const auto& definition : catalog.Definitions()) {
    rows.push_back({.definition = definition, .display_name = "Authored"});
  }
  const auto text = content::FormatItems(rows);
  CHECK(text.find(
            "blade.practice-knife,,blade,,,,model.weapon.training,Authored") !=
        std::string::npos);
  const auto roundtrip = RequireValue(content::ParseItems(text));
  CHECK(std::ranges::equal(roundtrip.Definitions(), catalog.Definitions()));
}

TEST_CASE("Item catalog refuses malformed definitions", "[item-catalog]") {
  using Definitions = std::vector<content::ItemDefinition>;
  const auto definitions = GENERATE(
      Definitions{{.id = "Blade Knife", .legacy_id = 1}},
      Definitions{{.id = "", .legacy_id = 1}},
      Definitions{{.id = "blade.a", .name = "not a text ID"}},
      Definitions{{.id = "blade.a", .use_action = "action.heal"}},
      Definitions{{.id = "consumable.a",
                   .kind = ItemKind::kConsumable,
                   .use_action = "bad action"}},
      Definitions{{.id = "blade.a", .legacy_id = 0}},
      Definitions{{.id = "blade.a",
                   .kind = std::bit_cast<ItemKind>(std::uint8_t{255})}},
      Definitions{{.id = "material.wood", .legacy_id = 254}},
      Definitions{{.id = "blade.a", .legacy_id = 96}},
      Definitions{{.id = "blade.a", .legacy_id = 1},
                  {.id = "blade.b", .legacy_id = 1}},
      Definitions{{.id = "blade.a", .legacy_id = 1},
                  {.id = "blade.a", .legacy_id = 2}});
  CHECK_FALSE(content::ItemCatalog::Create(definitions).has_value());
}

TEST_CASE("Item import names definitions by kind and skips unused rows",
          "[item-catalog]") {
  std::vector<std::string> names(content::kLegacyItemEnd, "untitled");
  names[1] = "Battle Knife";
  names[46] = "Footman's Mace";
  names[65] = "Footman's Mace";
  names[96] = "";
  names[143] = "Bandit's Helm";
  names[254] = "Wood";
  names[459] = "Rood Inverse";
  const auto imported = RequireValue(extract::ImportItemNames(names));
  std::vector<std::string> ids;
  for (const auto& row : imported.rows) ids.push_back(row.definition.id);
  CHECK(ids == std::vector<std::string>{
                   "blade.battle-knife", "blade.footmans-mace.axe-mace",
                   "blade.footmans-mace.heavy-mace", "armor.bandits-helm",
                   "key.rood-inverse"});
  CHECK(imported.rows.at(3).definition.kind == ItemKind::kHelm);
  CHECK(imported.rows.at(3).display_name == "Bandit's Helm");
  CHECK(imported.skipped.size() + imported.rows.size() + 1 == names.size());
  const auto wood = std::ranges::find(imported.skipped, 254U,
                                      &extract::SkippedItemName::legacy_id);
  REQUIRE(wood != imported.skipped.end());
  if (wood != imported.skipped.end()) CHECK(wood->display_name == "Wood");
}

TEST_CASE("Item import refuses names that collide without an override",
          "[item-catalog]") {
  std::vector<std::string> names(content::kLegacyItemEnd, "untitled");
  names[1] = "Battle Knife";
  // Two other rows that would share an id need an explicit override.
  names[2] = "Battle Knife";
  const auto collided = extract::ImportItemNames(names);
  REQUIRE_FALSE(collided.has_value());
  CHECK(collided.error().find("blade.battle-knife") != std::string::npos);
}

TEST_CASE("An alias-free item owns the model and selects its material variant",
          "[item-catalog][native-item-appearance]") {
  auto materials = content::OriginalMaterialDefinitions();
  materials.push_back({.id = "material.practice",
                       .legacy_id = std::nullopt,
                       .name = "Practice",
                       .appearance = "material.silver"});
  const auto catalog = RequireValue(content::ItemCatalog::Create(
      {{.id = "blade.practice",
        .kind = ItemKind::kBlade,
        .model = "model.weapon.practice"},
       {.id = "shield.plain", .kind = ItemKind::kShield}},
      std::move(materials)));
  const auto blade = catalog.Find("blade.practice");
  const auto shield = catalog.Find("shield.plain");
  if (!blade || !shield) FAIL("missing appearance fixture");
  CHECK(
      RequireValue(catalog.Appearance(*blade, "material.practice")) ==
      content::EquipmentAppearance{"model.weapon.practice", "material.silver"});
  CHECK_FALSE(catalog.Appearance(*blade, "material.unknown"));
  CHECK_FALSE(catalog.Appearance(*shield, "material.iron"));
  CHECK_FALSE(Sample().Appearance(*blade, "material.iron"));
  CHECK_FALSE(
      content::ItemCatalog::Create({{.id = "gem.practice",
                                     .kind = ItemKind::kGem,
                                     .model = "model.weapon.practice"}}));
}

TEST_CASE("Item table rows parse back to the same catalog",
          "[item-catalog][content-tables]") {
  const auto catalog = Sample();
  std::vector<content::ItemRow> rows;
  for (const auto& definition : catalog.Definitions()) {
    rows.push_back({.definition = definition, .display_name = "Label, quoted"});
  }
  const auto parsed =
      RequireValue(content::ParseItems(content::FormatItems(rows)));
  CHECK(std::ranges::equal(parsed.Definitions(), catalog.Definitions()));

  auto bad = content::FormatItems(rows);
  bad.replace(bad.find("shield,"), 7, "blade,");
  CHECK_FALSE(content::ParseItems(bad).has_value());
}

TEST_CASE("Committed item schema matches the importer contract",
          "[item-catalog][content-tables]") {
  const auto path =
      fs::path("Native") / "Content" / "schemas" / content::kItemSchemaPath;
  CHECK(Read(path) == content::FormatTableSchema(content::ItemTableSpec()));
}

TEST_CASE("Item conversion publishes definitions the data store requires",
          "[item-catalog][content-tables]") {
  constexpr std::array<std::pair<std::uint32_t, std::uint8_t>, 2> kNamed{
      {{1, 0x0A}, {127, 0x0B}}};
  const support::ScratchDataRoot root("evidence-499\\item-names");
  WriteItemSources(root, NameFile(kNamed));
  const auto unconverted = content::DataStore::Open(root.Root());
  if (!unconverted) FAIL(unconverted.error());
  const auto* before = content::DataStore::Get();
  REQUIRE(before != nullptr);
  if (before == nullptr) return;
  CHECK(before->Items() == nullptr);

  const auto first =
      RequireValue(extract::ConvertDiscItems(root.Root(), false));
  CHECK(first.converted == 1);
  CheckItemConversionStable(root.Root());

  const auto opened = content::DataStore::Open(root.Root());
  if (!opened) FAIL(opened.error());
  const auto* store = content::DataStore::Get();
  REQUIRE(store != nullptr);
  if (store != nullptr) CheckPublishedItems(*store);
}

TEST_CASE(
    "Item schema upgrades preserve authored tables and provenance",
    "[item-catalog][native-item-identity][native-item-names][content-tables]") {
  constexpr std::array<std::pair<std::uint32_t, std::uint8_t>, 2> kNamed{
      {{1, 0x0A}, {127, 0x0B}}};
  const support::ScratchDataRoot root("evidence-499\\item-names");
  WriteItemSources(root, NameFile(kNamed));
  RequireValue(extract::ConvertDiscItems(root.Root(), false));
  MarkLegacyVersion(root.Root(), GENERATE(1U, 2U));
  root.Write(content::kItemTablePath,
             "kind,display_name,legacy_id,id\n"
             "shield,Authored Shield,127,shield.renamed\n"
             "blade,\"Authored Knife, kept\",001,blade.training-knife\n"
             "blade,Native label,,blade.practice-knife\n"
             "blade,Unmapped original alias,2,blade.unmapped\n");
  const auto provenance = content::JsonDocument::parse(
      Read(root.Root() / content::kItemImportPath));
  CHECK(RequireValue(extract::ConvertDiscItems(root.Root(), false)).converted ==
        1);
  CHECK(Read(root.Root() / content::kItemTablePath) ==
        "kind,display_name,legacy_id,id,name,use_action,help,model\n"
        "shield,Authored Shield,127,shield.renamed,text.item.shield.b.name,,,\n"
        "blade,\"Authored Knife, "
        "kept\",001,blade.training-knife,text.item.blade.a.name,,,\n"
        "blade,Native label,,blade.practice-knife,,,,\n"
        "blade,Unmapped original alias,2,blade.unmapped,,,,\n");
  const auto preserved = RequireValue(extract::ParseItemProvenance(RequireValue(
      extract::ReadFileBytes(root.Root() / content::kItemImportPath))));
  CHECK(preserved.provenance.at("note") == provenance.at("note"));
  CHECK(preserved.provenance.at("skipped_rows") ==
        provenance.at("skipped_rows"));
  CHECK(RequireValue(extract::ReconstructItemNames(preserved)) ==
        NameFile(kNamed));
  CheckItemConversionStable(root.Root());
}

TEST_CASE(
    "Item conversion imports named use actions and respects version three "
    "edits",
    "[item-catalog][native-item-use]") {
  constexpr std::array<std::pair<std::uint32_t, std::uint8_t>, 1> kNamed{
      {{323, 0x0A}}};
  const support::ScratchDataRoot root("test-item-action");
  WriteItemSources(root, NameFile(kNamed));
  auto actions = support::SyntheticActions().definitions;
  actions.actions.at(224).id = "action.fixture-heal";
  root.Write(content::kActionsPath, content::FormatActions(actions));
  RequireValue(extract::ConvertDiscItems(root.Root(), false));
  const auto path = root.Root() / content::kItemTablePath;
  const auto catalog = RequireValue(content::ParseItems(Read(path)));
  REQUIRE(catalog.Definitions().size() == 1);
  CHECK(catalog.Definitions().front().use_action == "action.fixture-heal");
  MarkLegacyVersion(root.Root(), 3);
  root.Write(content::kItemTablePath,
             "id,kind,legacy_id,name,display_name\n"
             "consumable.renamed,consumable,323,,Authored\n"
             "consumable.new,consumable,,,New\n");
  RequireValue(extract::ConvertDiscItems(root.Root(), false));
  CHECK(Read(path) ==
        "id,kind,legacy_id,name,display_name,use_action,help,model\n"
        "consumable.renamed,consumable,323,,Authored,action.fixture-heal,,\n"
        "consumable.new,consumable,,,New,,,\n");
  CheckItemConversionStable(root.Root());
}

TEST_CASE("Item conversion checks authored base actions before publication",
          "[item-catalog][native-item-use]") {
  constexpr std::array<std::pair<std::uint32_t, std::uint8_t>, 1> kNamed{
      {{323, 0x0A}}};
  const support::ScratchDataRoot root("test-item-action");
  WriteItemSources(root, NameFile(kNamed));
  auto actions = support::SyntheticActions().definitions;
  auto& tonic = actions.native_actions.emplace_back();
  tonic.id = "action.tonic";
  tonic.name = "Tonic";
  root.Write(content::kActionsPath, content::FormatActions(actions));
  RequireValue(extract::ConvertDiscItems(root.Root(), false));
  root.Write(content::kItemTablePath,
             "id,kind,legacy_id,name,use_action,help,model\n"
             "consumable.tonic,consumable,,,action.tonic,,\n");
  CheckItemConversionStable(root.Root());
  root.Write(content::kActionsPath, support::SyntheticActionsText());
  const auto before = OutputHashes(root.Root());
  const auto refused = extract::ConvertDiscItems(root.Root(), false);
  REQUIRE_FALSE(refused);
  CHECK(refused.error().contains("action.tonic"));
  CHECK(OutputHashes(root.Root()) == before);
}

TEST_CASE(
    "A native consumable resolves its layered action and refuses dangling "
    "bindings",
    "[item-catalog][native-item-use][catalog-layers]") {
  const support::ScratchDataRoot root("test-item-action");
  auto actions = support::SyntheticActions().definitions;
  for (auto& original : actions.actions) original.effect.clear();
  auto& rule = actions.native_actions.emplace_back();
  rule.id = "action.tonic";
  rule.name = "Tonic";
  content::ConversionManifest manifest;
  support::AddActionCategoryCatalog(
      root.Root(), support::OriginalActionCategories(), manifest);
  support::AddActionCatalog(root.Root(), actions, manifest);
  support::AddItemCatalog(root.Root(), {}, manifest);
  root.Write(
      "catalog-layers.json",
      R"({"schema":"vs.catalog-layers","schema_version":1,"layers":["mod"]})");
  const auto write = [&](std::string_view action) {
    root.Write(
        "mod/catalogs/items/items.csv",
        std::format(
            "id,kind,use_action,_op\nconsumable.tonic,consumable,{},add\n",
            action));
  };
  auto sources = content::ActionCatalogSources();
  sources.push_back(content::ActionCategoryCatalogSources().front());
  sources.push_back(content::ItemCatalogSource());
  write("action.tonic");
  const auto database =
      RequireValue(content::CatalogDatabase::Load(root.Root(), sources));
  const auto items = RequireValue(content::LoadItems(database));
  REQUIRE(items.Definitions().size() == 1);
  const auto& tonic = items.Definitions().front();
  CHECK_FALSE(tonic.legacy_id);
  CHECK(RequireValue(content::LoadActionCatalog(database))
            .RuntimeIndex(tonic.use_action) == 256);
  write("action.missing");
  const auto refused = content::CatalogDatabase::Load(root.Root(), sources);
  REQUIRE_FALSE(refused);
  CHECK(refused.error().contains("action.missing"));
}

TEST_CASE("Item schema upgrades refuse foreign ownership before writing",
          "[item-catalog][native-item-identity][content-tables]") {
  constexpr std::array<std::pair<std::uint32_t, std::uint8_t>, 1> kNamed{
      {{1, 0x0A}}};
  const support::ScratchDataRoot root("evidence-499\\item-names");
  WriteItemSources(root, NameFile(kNamed));
  RequireValue(extract::ConvertDiscItems(root.Root(), false));
  MarkLegacyVersion(root.Root(), 2);
  auto manifest = RequireValue(content::LoadConversionManifest(root.Root()));
  REQUIRE(manifest);
  if (!manifest) return;
  const auto item = std::ranges::find(manifest->outputs, content::kItemOutputId,
                                      &content::ConversionOutput::id);
  REQUIRE(item != manifest->outputs.end());
  if (item == manifest->outputs.end()) return;
  item->id = "catalog.foreign.items";
  const auto written = extract::WriteConversionManifest(root.Root(), *manifest);
  if (!written) FAIL(written.error());
  const auto schema = root.Root() / content::kItemSchemaPath;
  const auto before = RequireValue(extract::ReadFileBytes(schema));
  const auto converted =
      extract::ConvertDiscItems(root.Root(), GENERATE(false, true));
  REQUIRE_FALSE(converted);
  if (converted) return;
  CHECK(converted.error().find("another converter") != std::string::npos);
  CHECK(RequireValue(extract::ReadFileBytes(schema)) == before);
}

TEST_CASE("Layered native item definitions survive compiled cache reload",
          "[item-catalog][native-item-identity][catalog-layers]") {
  constexpr std::array<std::pair<std::uint32_t, std::uint8_t>, 1> kNamed{
      {{1, 0x0A}}};
  const support::ScratchDataRoot root("evidence-499\\item-names");
  WriteItemSources(root, NameFile(kNamed));
  RequireValue(extract::ConvertDiscItems(root.Root(), false));
  const auto base = RequireValue(
      extract::ReadFileBytes(root.Root() / content::kItemTablePath));
  VS::test_support::WriteTestFile(
      root.Root(), "catalog-layers.json",
      R"({"schema":"vs.catalog-layers","schema_version":1,"layers":["mod"]})");
  VS::test_support::WriteTestFile(root.Root() / "mod", content::kItemTablePath,
                                  "id,legacy_id,kind,name,_op\n"
                                  "blade.practice-knife,,blade,,add\n"
                                  "shield.practice-buckler,,shield,,add\n");
  const std::array sources{content::ItemCatalogSource()};
  const auto database =
      RequireValue(content::CatalogDatabase::Load(root.Root(), sources));
  const auto catalog = RequireValue(content::LoadItems(database));
  CHECK(catalog.Find("blade.practice-knife"));
  CHECK(catalog.Find("shield.practice-buckler"));
  CHECK(catalog.FindLegacy(1) == catalog.Find("blade.a"));
  const auto published = database.PublishCache();
  if (!published) FAIL(published.error());
  const auto repeated =
      RequireValue(content::CatalogDatabase::Load(root.Root(), sources));
  CHECK(repeated.CacheHit());
  CHECK(std::ranges::equal(
      RequireValue(content::LoadItems(repeated)).Definitions(),
      catalog.Definitions()));
  CHECK(RequireValue(extract::ReadFileBytes(root.Root() /
                                            content::kItemTablePath)) == base);
}

TEST_CASE(
    "Item names retain spacing and reconstruct every original byte offline",
    "[item-catalog][native-item-names][game-text-codec]") {
  constexpr std::array<std::pair<std::uint32_t, std::uint8_t>, 2> kNamed{
      {{1, 0x0A}, {127, 0x0B}}};
  auto original = NameFile(kNamed);
  SetOriginalName(original, 0, "", std::byte{0xA1});
  SetOriginalName(original, 1, "A{spacing:6}B", std::byte{0xFE});
  SetOriginalName(original, 2, "untitled", std::byte{0xA2});
  SetOriginalName(original, 254, "Wood", std::byte{0xA3});
  const auto imported = RequireValue(extract::DecodeItemNames(original));
  CHECK(imported.rows.size() == 2);
  CHECK(imported.rows.front().definition.name == "text.item.blade.a-b.name");
  CHECK(imported.strings.at("text.item.blade.a-b.name") == "A{spacing:6}B");
  CHECK(imported.other_names.at("text.equipment.material.wood") == "Wood");
  CHECK(imported.other_names.at("text.equipment.name.empty") == "");
  CHECK(imported.other_names.at(
            "text.equipment.placeholder.blade.slot-002.name") == "untitled");
  CHECK(imported.provenance.at("names").at(0).at("consumed") == 5);
  const auto serialized =
      extract::FormatItemProvenance(imported, VS::Core::Sha256Hex(original));
  auto parsed = RequireValue(
      extract::ParseItemProvenance(std::as_bytes(std::span(serialized))));
  CHECK(RequireValue(extract::ReconstructItemNames(parsed)) == original);
  parsed.other_names.erase("text.equipment.placeholder.blade.slot-002.name");
  CHECK_FALSE(extract::ReconstructItemNames(parsed));
  parsed.other_names = imported.other_names;
  parsed.other_names.at("text.equipment.material.wood") = "Oak";
  CHECK_FALSE(extract::ReconstructItemNames(parsed));
  const auto tokens = RequireValue(content::ParseNativeText(
      imported.strings.at("text.item.blade.a-b.name").get<std::string>(),
      "item"));
  CHECK(tokens.at(1).kind == content::TextTokenKind::kSpacing);
  CHECK(tokens.at(1).advance == 6);
}

TEST_CASE("Item name import refuses unterminated or unsupported native text",
          "[item-catalog][native-item-names][game-text-codec]") {
  constexpr std::array<std::pair<std::uint32_t, std::uint8_t>, 1> kNamed{
      {{1, 0x0A}}};
  auto original = NameFile(kNamed);
  if (GENERATE(false, true)) {
    std::ranges::fill(std::span(original).subspan(extract::kItemNameBytes,
                                                  extract::kItemNameBytes),
                      std::byte{0x0A});
  } else {
    SetOriginalName(original, 1, "A{page}B", std::byte{0});
  }
  const auto imported = extract::DecodeItemNames(original);
  REQUIRE_FALSE(imported);
  CHECK(imported.error().find("MENU/ITEMNAME.BIN item 1") != std::string::npos);
}

TEST_CASE("Item original reconstruction refuses corrupted provenance",
          "[item-catalog][native-item-names]") {
  constexpr std::array<std::pair<std::uint32_t, std::uint8_t>, 1> kNamed{
      {{1, 0x0A}}};
  auto imported = RequireValue(extract::DecodeItemNames(NameFile(kNamed)));
  SECTION("unknown schema") { imported.provenance["schema_version"] = 99; }
  SECTION("changed extent") { imported.provenance["names"][0]["consumed"] = 1; }
  SECTION("changed suffix") {
    auto hex = imported.provenance.at("original_hex").get<std::string>();
    hex.back() = 'f';
    imported.provenance["original_hex"] = hex;
  }
  CHECK_FALSE(extract::ReconstructItemNames(imported));
  const auto text = content::FormatJsonText(imported.provenance);
  CHECK_FALSE(extract::ParseItemProvenance(std::as_bytes(std::span(text))));
}

TEST_CASE("Original item preservation never encodes authored native names",
          "[item-catalog][native-item-names]") {
  constexpr std::array<std::pair<std::uint32_t, std::uint8_t>, 1> kNamed{
      {{1, 0x0A}}};
  auto imported = RequireValue(extract::DecodeItemNames(NameFile(kNamed)));
  imported.strings["text.item.blade.a.name"] = std::string(100, 'A');
  CHECK_FALSE(extract::ReconstructItemNames(imported));
  const auto text = content::FormatJsonText(imported.provenance);
  const auto original = RequireValue(
      extract::ParseItemProvenance(std::as_bytes(std::span(text))));
  CHECK(RequireValue(extract::ReconstructItemNames(original)) ==
        NameFile(kNamed));
}

TEST_CASE("Identity-only item tables need no native text but named rows do",
          "[item-catalog][native-item-names]") {
  const support::ScratchDataRoot root("evidence-499\\item-names");
  root.Write("files.tsv", "lba\tsize\tform\tpath\n");
  content::ConversionManifest manifest;
  std::vector<content::ItemRow> rows{
      {.definition = {.id = "blade.practice-knife"},
       .display_name = "Not a name"}};
  support::AddItemCatalog(root.Root(), rows, manifest);
  REQUIRE(extract::WriteConversionManifest(root.Root(), manifest));
  root.Open();
  CHECK(NameOf(StoreItems(), "blade.practice-knife").empty());
  rows.front().definition.name = "text.authored.practice";
  root.Write(content::kItemTablePath, content::FormatItems(rows));
  const auto missing = content::DataStore::Open(root.Root());
  REQUIRE_FALSE(missing);
  CHECK(missing.error().find("items.csv:2: column 'name'") !=
        std::string::npos);
  CHECK(missing.error().find("missing native text catalog") !=
        std::string::npos);
}

TEST_CASE(
    "Item upgrades retain authored references and other text contributors",
    "[item-catalog][native-item-names][converter-publication]") {
  constexpr std::array<std::pair<std::uint32_t, std::uint8_t>, 1> kNamed{
      {{1, 0x0A}}};
  const support::ScratchDataRoot root("evidence-499\\item-names");
  WriteItemSources(root, NameFile(kNamed));
  RequireValue(extract::ConvertDiscItems(root.Root(), false));
  AddForeignText(root);
  EditText(root, "text.item.blade.a.name", "Authored item");
  EditText(root, "text.bestiary.fixture.name", "Authored foreign name");
  MarkLegacyVersion(root.Root(), GENERATE(1U, 2U));
  const std::string csv =
      "display_name,name,id,kind,legacy_id,use_action,help,model\n"
      "Not runtime text,text.bestiary.fixture.name,blade.renamed,blade,1,,,\n";
  root.Write(content::kItemTablePath, csv);
  const auto text_before = Read(root.Root() / content::kSaveTextPath);
  RequireValue(extract::ConvertDiscItems(root.Root(), false));
  CHECK(Read(root.Root() / content::kItemTablePath) == csv);
  CHECK(Read(root.Root() / content::kSaveTextPath) == text_before);
  root.Open();
  CHECK(NameOf(StoreItems(), "blade.renamed") == "text.bestiary.fixture.name");
  CHECK_FALSE(StoreText().Find("text.item.blade.renamed.name"));
  CheckItemConversionStable(root.Root());
}

TEST_CASE("Forcing item conversion replaces only its own shared text",
          "[item-catalog][native-item-names][converter-publication]") {
  constexpr std::array<std::pair<std::uint32_t, std::uint8_t>, 1> kNamed{
      {{1, 0x0A}}};
  const support::ScratchDataRoot root("evidence-499\\item-names");
  WriteItemSources(root, NameFile(kNamed));
  RequireValue(extract::ConvertDiscItems(root.Root(), false));
  AddForeignText(root);
  EditText(root, "text.item.blade.a.name", "Authored item");
  EditText(root, "text.save.confirm.load", "Authored save");
  EditText(root, "text.bestiary.fixture.name", "Authored foreign name");
  RequireValue(extract::ConvertDiscItems(root.Root(), true));
  const auto text =
      content::JsonDocument::parse(Read(root.Root() / content::kSaveTextPath))
          .at("strings");
  CHECK(text.at("text.item.blade.a.name") == "A");
  CHECK(text.at("text.save.confirm.load") == "Authored save");
  CHECK(text.at("text.bestiary.fixture.name") == "Authored foreign name");
  const auto manifest =
      RequireValue(content::LoadConversionManifest(root.Root()));
  if (!manifest) FAIL("missing conversion manifest");
  CHECK(std::ranges::count_if(manifest->outputs, [](const auto& output) {
          return std::ranges::find(output.files, content::kSaveTextPath) !=
                 output.files.end();
        }) == 1);
  CHECK(manifest->Find(content::kNativeTextCatalogId) != nullptr);
  CheckItemConversionStable(root.Root());
}

TEST_CASE("Unknown authored item names refuse conversion before publication",
          "[item-catalog][native-item-names][converter-publication]") {
  constexpr std::array<std::pair<std::uint32_t, std::uint8_t>, 1> kNamed{
      {{1, 0x0A}}};
  const support::ScratchDataRoot root("evidence-499\\item-names");
  WriteItemSources(root, NameFile(kNamed));
  RequireValue(extract::ConvertDiscItems(root.Root(), false));
  root.Write(
      content::kItemTablePath,
      "id,legacy_id,kind,name,use_action,help,model,display_name\n"
      "blade.a,1,blade,text.item.missing.name,,,,Label is not a fallback\n");
  const auto before = OutputHashes(root.Root());
  const auto refused = extract::ConvertDiscItems(root.Root(), false);
  REQUIRE_FALSE(refused);
  CHECK(refused.error().find("items.csv:2: column 'name'") !=
        std::string::npos);
  CHECK(OutputHashes(root.Root()) == before);
  const auto opened = content::DataStore::Open(root.Root());
  REQUIRE_FALSE(opened);
  CHECK(opened.error().find("text.item.missing.name") != std::string::npos);
}

TEST_CASE("Unsupported item converter versions are not overwritten",
          "[item-catalog][native-item-names][converter-publication]") {
  constexpr std::array<std::pair<std::uint32_t, std::uint8_t>, 1> kNamed{
      {{1, 0x0A}}};
  const support::ScratchDataRoot root("evidence-499\\item-names");
  WriteItemSources(root, NameFile(kNamed));
  RequireValue(extract::ConvertDiscItems(root.Root(), false));
  auto manifest = RequireValue(content::LoadConversionManifest(root.Root()));
  if (!manifest) FAIL("missing conversion manifest");
  manifest->converters.at(std::string(content::kItemConverterName)) = 99;
  REQUIRE(extract::WriteConversionManifest(root.Root(), *manifest));
  const auto before = OutputHashes(root.Root());
  const auto refused =
      extract::ConvertDiscItems(root.Root(), GENERATE(false, true));
  REQUIRE_FALSE(refused);
  CHECK(refused.error().find("unsupported item table version") !=
        std::string::npos);
  CHECK(OutputHashes(root.Root()) == before);
}

TEST_CASE(
    "Conflicting item import metadata refuses migration without discarding "
    "edits",
    "[item-catalog][native-item-names][converter-publication]") {
  constexpr std::array<std::pair<std::uint32_t, std::uint8_t>, 1> kNamed{
      {{1, 0x0A}}};
  const support::ScratchDataRoot root("evidence-499\\item-names");
  WriteItemSources(root, NameFile(kNamed));
  RequireValue(extract::ConvertDiscItems(root.Root(), false));
  MarkLegacyVersion(root.Root(), 2);
  auto provenance = content::JsonDocument::parse(
      Read(root.Root() / content::kItemImportPath));
  provenance["original_hex"] = "Existing conflicting metadata";
  root.Write(content::kItemImportPath, content::FormatJsonText(provenance));
  const auto before = OutputHashes(root.Root());
  const auto refused = extract::ConvertDiscItems(root.Root(), false);
  REQUIRE_FALSE(refused);
  CHECK(refused.error().find("original_hex") != std::string::npos);
  CHECK(refused.error().find("refusing migration") != std::string::npos);
  CHECK(OutputHashes(root.Root()) == before);
}

TEST_CASE("Current item authoring may explicitly retain an empty native name",
          "[item-catalog][native-item-names]") {
  constexpr std::array<std::pair<std::uint32_t, std::uint8_t>, 1> kNamed{
      {{1, 0x0A}}};
  const support::ScratchDataRoot root("evidence-499\\item-names");
  WriteItemSources(root, NameFile(kNamed));
  RequireValue(extract::ConvertDiscItems(root.Root(), false));
  const std::string table =
      "id,legacy_id,kind,name,use_action,help,model,display_name\n"
      "blade.a,1,blade,,,,,Not a runtime name\n";
  root.Write(content::kItemTablePath, table);
  CheckItemConversionStable(root.Root());
  root.Open();
  CHECK(NameOf(StoreItems(), "blade.a").empty());
  CHECK(Read(root.Root() / content::kItemTablePath) == table);
}

TEST_CASE("Version four item help migration retains names, suffixes and edits",
          "[item-catalog][native-item-help]") {
  constexpr std::array<std::pair<std::uint32_t, std::uint8_t>, 1> kNamed{
      {{1, 0x0A}}};
  const support::ScratchDataRoot root("test-item-help");
  const std::vector<std::byte> help{
      std::byte{1},    std::byte{0},    std::byte{0x0B}, std::byte{0xE8},
      std::byte{0x0C}, std::byte{0xE7}, std::byte{0xEB}};
  WriteItemSources(root, NameFile(kNamed));
  RequireValue(extract::ConvertDiscItems(root.Root(), false));
  MarkLegacyVersion(root.Root(), 4);
  EditText(root, "text.item.blade.a.name", "Retained name");
  root.Write(content::kItemTablePath,
             "id,kind,legacy_id,name,use_action\n"
             "blade.renamed,blade,1,text.item.blade.a.name,\n");
  WriteItemSources(root, NameFile(kNamed), help);
  RequireValue(extract::ConvertDiscItems(root.Root(), false));
  const auto original = RequireValue(extract::ParseItemProvenance(RequireValue(
      extract::ReadFileBytes(root.Root() / content::kItemImportPath))));
  CHECK(RequireValue(extract::ReconstructItemHelp(original)) == help);
  const auto strings =
      content::JsonDocument::parse(Read(root.Root() / content::kSaveTextPath))
          .at("strings");
  CHECK(strings.at("text.item.blade.a.name") == "Retained name");
  CHECK(strings.at("text.item.blade.a.help") == "B\nC");
  EditText(root, "text.item.blade.a.help", "Authored help");
  CheckItemConversionStable(root.Root());
  root.Open();
  REQUIRE(StoreItems().Definitions().size() == 1);
  CHECK(StoreItems().Definitions().front().help == "text.item.blade.a.help");
}

TEST_CASE("Malformed help and missing text refuse before publication",
          "[item-catalog][native-item-help]") {
  constexpr std::array<std::pair<std::uint32_t, std::uint8_t>, 1> kNamed{
      {{1, 0x0A}}};
  const support::ScratchDataRoot root("test-item-help");
  WriteItemSources(root, NameFile(kNamed));
  RequireValue(extract::ConvertDiscItems(root.Root(), false));
  std::string expected;
  SECTION("bad offset") {
    const std::array help{std::byte{2}, std::byte{},     std::byte{2},
                          std::byte{},  std::byte{0xE7}, std::byte{0xEB}};
    WriteItemSources(root, NameFile(kNamed), help);
    expected = "invalid offset";
  }
  SECTION("dangling help reference") {
    root.Write(content::kItemTablePath,
               "id,kind,legacy_id,name,use_action,help,model\n"
               "blade.a,blade,1,,,text.item.missing.help,\n");
    expected = "text.item.missing.help";
  }
  SECTION("version four missing action column") {
    MarkLegacyVersion(root.Root(), 4);
    root.Write(content::kItemTablePath,
               "id,kind,legacy_id,name\nblade.a,blade,1,\n");
    expected = "use_action";
  }
  SECTION("unknown appearance") {
    root.Write(content::kItemTablePath,
               "id,kind,legacy_id,name,use_action,help,model\n"
               "blade.a,blade,1,,,,model.weapon.unknown\n");
    expected = "model.weapon.unknown";
  }
  const auto before = OutputHashes(root.Root());
  const auto refused = extract::ConvertDiscItems(root.Root(), false);
  REQUIRE_FALSE(refused);
  CHECK(refused.error().contains(expected));
  CHECK(OutputHashes(root.Root()) == before);
}

TEST_CASE(
    "Layered item help resolves independently and clears across cache reload",
    "[item-catalog][native-item-help][catalog-layers]") {
  constexpr std::array<std::pair<std::uint32_t, std::uint8_t>, 1> kNamed{
      {{1, 0x0A}}};
  const support::ScratchDataRoot root("test-item-help");
  WriteItemSources(root, NameFile(kNamed));
  RequireValue(extract::ConvertDiscItems(root.Root(), false));
  WriteNativeLayer(root, "Practice description");
  const auto bind = [&](std::string_view value) {
    support::WriteTestFile(root.Root() / "mod", content::kItemTablePath,
                           std::format("id,help\nblade.a,{}\n", value));
    root.Open();
    root.Open();
    const auto* database = Store().CatalogTables();
    if (!database) FAIL("missing item database");
    CHECK(database->CacheHit());
    return StoreItems().Definitions().front();
  };
  const auto layered = bind("text.authored.practice");
  CHECK(layered.help == "text.authored.practice");
  CHECK(layered.name == "text.item.blade.a.name");
  CHECK(bind("none").help.empty());
}

TEST_CASE("Failed item publication retains all item and shared text outputs",
          "[item-catalog][native-item-names][converter-publication]") {
  constexpr std::array<std::pair<std::uint32_t, std::uint8_t>, 1> kNamed{
      {{1, 0x0A}}};
  const support::ScratchDataRoot root("evidence-499\\item-names");
  WriteItemSources(root, NameFile(kNamed));
  RequireValue(extract::ConvertDiscItems(root.Root(), false));
  EditText(root, "text.item.blade.a.name", "Authored item");
  root.Write("manifest.json.tmp", "Existing sentinel");
  const auto before = OutputHashes(root.Root());
  const auto refused = extract::ConvertDiscItems(root.Root(), true);
  REQUIRE_FALSE(refused);
  CHECK(refused.error().find("manifest.json") != std::string::npos);
  CHECK(Read(root.Root() / "manifest.json.tmp") == "Existing sentinel");
  CHECK(OutputHashes(root.Root()) == before);
}

TEST_CASE(
    "Item conversion preserves valid layers owned by other catalog families",
    "[item-catalog][native-item-names][catalog-layers]") {
  constexpr std::array<std::pair<std::uint32_t, std::uint8_t>, 1> kNamed{
      {{1, 0x0A}}};
  const support::ScratchDataRoot root("evidence-499\\item-names");
  WriteItemSources(root, NameFile(kNamed));
  RequireValue(extract::ConvertDiscItems(root.Root(), false));
  AddMaterialTable(root);
  WriteNativeLayer(root, "Practice Knife");
  const std::string patch = "id,strength\nmaterial.iron,23\n";
  support::WriteTestFile(root.Root() / "mod", content::kMaterialTablePath,
                         patch);
  root.Open();
  const auto* iron = StoreItems().Material("material.iron");
  REQUIRE(iron != nullptr);
  if (iron != nullptr) CHECK(iron->strength == 23);
  CheckItemConversionStable(root.Root());
  CHECK(Read(root.Root() / "mod" / content::kMaterialTablePath) == patch);
}

TEST_CASE(
    "Native layered item names exceed original records and survive cached "
    "reload",
    "[item-catalog][native-item-names][catalog-layers]") {
  constexpr std::array<std::pair<std::uint32_t, std::uint8_t>, 1> kNamed{
      {{1, 0x0A}}};
  const support::ScratchDataRoot root("evidence-499\\item-names");
  WriteItemSources(root, NameFile(kNamed));
  RequireValue(extract::ConvertDiscItems(root.Root(), false));
  const std::string markup = std::string(96, 'A') + "{spacing:17}B";
  WriteNativeLayer(root, markup);
  root.Open();
  CHECK(NameOf(StoreItems(), "blade.practice-knife") ==
        "text.authored.practice");
  const auto name = RequireValue(StoreText().Find("text.authored.practice"));
  CHECK(std::ranges::equal(
      name, RequireValue(content::ParseNativeText(markup, "authored"))));
  CHECK_FALSE(StoreItems().FindLegacy(0));
  root.Open();
  const auto* database = Store().CatalogTables();
  REQUIRE(database != nullptr);
  if (database != nullptr) CHECK(database->CacheHit());
  CHECK(NameOf(StoreItems(), "blade.practice-knife") ==
        "text.authored.practice");
}

TEST_CASE(
    "Cached item rows revalidate native text references with layer context",
    "[item-catalog][native-item-names][catalog-layers]") {
  constexpr std::array<std::pair<std::uint32_t, std::uint8_t>, 1> kNamed{
      {{1, 0x0A}}};
  const support::ScratchDataRoot root("evidence-499\\item-names");
  WriteItemSources(root, NameFile(kNamed));
  RequireValue(extract::ConvertDiscItems(root.Root(), false));
  WriteNativeLayer(root, "Practice Knife");
  fs::remove(root.Root() / "mod" / content::kSaveTextPath);
  EditText(root, "text.authored.practice", "Practice Knife");
  root.Open();
  root.Open();
  const auto* database = Store().CatalogTables();
  REQUIRE(database != nullptr);
  if (database != nullptr) CHECK(database->CacheHit());
  auto text =
      content::JsonDocument::parse(Read(root.Root() / content::kSaveTextPath));
  text["strings"].erase("text.authored.practice");
  root.Write(content::kSaveTextPath, content::FormatJsonText(text));
  const std::array sources{content::ItemCatalogSource()};
  CHECK(RequireValue(content::CatalogDatabase::Load(root.Root(), sources))
            .CacheHit());
  CheckMissingLayerName(root);
}

TEST_CASE(
    "Original ITEMNAME corpus upgrades and reconstructs offline without "
    "editing real data",
    "[item-name-corpus]") {
  const support::ScratchDataRoot root("evidence-499\\item-names");
  const auto bytes = ImportOriginalItems(root, OriginalDataRoot());
  CHECK(StoreItems().Definitions().size() == 394);
  CHECK(std::ranges::all_of(StoreItems().Definitions(), [](const auto& item) {
    return !item.name.empty() && StoreText().Find(item.name).has_value();
  }));
  const auto original = RequireValue(extract::ParseItemProvenance(RequireValue(
      extract::ReadFileBytes(root.Root() / content::kItemImportPath))));
  CHECK(RequireValue(extract::ReconstructItemNames(original)) == bytes);
  CHECK(RequireValue(extract::ReconstructItemHelp(original)) ==
        RequireValue(
            extract::ReadSource(OriginalDataRoot(), content::kItemHelpSource))
            .bytes);
  CHECK(std::ranges::count_if(StoreItems().Definitions(), [](const auto& item) {
          return !item.help.empty() && StoreText().Find(item.help).has_value();
        }) == 314);
  const auto ownership = content::JsonDocument::parse(
                             Read(root.Root() / extract::kTextOwnershipPath))
                             .at("owners");
  CHECK(ownership.at("items").at("ids").size() +
            ownership.at("equipment-names").at("ids").size() ==
        512);
  CHECK(ownership.at("item-help").at("ids").size() +
            ownership.at("equipment-help").at("ids").size() ==
        679);
  REQUIRE(content::ValidateEquipmentText(StoreText()));
  const auto line = RequireValue(StoreText().Find(content::kWeaponLine));
  const auto roles =
      RequireValue(content::FormatNativeText(line, content::kWeaponLine));
  CHECK(roles ==
        "\n{value:material} "
        "{value:category}({value:damage}/{value:hands}Handed)");
  CheckItemConversionStable(root.Root());
}

TEST_CASE("Equipment roles keep independent edits and reject broken templates",
          "[item-name-corpus][item-text]") {
  const support::ScratchDataRoot root("test-equipment-roles");
  ImportOriginalItems(root, OriginalDataRoot());
  const std::array edits{
      std::pair{"text.item.gem.gervin.name", "Vigor"},
      std::pair{"text.item.grimoire.grimoire-antidote.name", "Cure Book"},
      std::pair{"text.item.grimoire.grimoire-mollesse.name", "Soft Book"},
      std::pair{"text.item.gem.hellraiser.name", "Ember"},
      std::pair{"text.item.blade.goblin-club.name",
                "A much longer training club"},
      std::pair{"text.equipment.material.wood", "Oak"},
      std::pair{"text.equipment.material.iron", "Ironwork"},
      std::pair{"text.equipment.material.leather", "Hide"},
      std::pair{"text.equipment.material.silver", "Argent"},
      std::pair{"text.equipment.material.damascus", "Folded steel"},
      std::pair{"text.item.grimoire.grimoire-parebrise.help",
                "Learn Aero Guard"},
      std::pair{"text.item.grip.short-hilt.help", "Leather wrap"},
      std::pair{"text.item.sigil.chamomile-sigil.help", "Cellar seal"},
      std::pair{"text.item.grimoire.grimoire-radius.help",
                "Learn Radial Surge"},
      std::pair{"text.item.consumable.elixir-of-kings.help", "Royal tonic"},
      std::pair{"text.equipment.sort.range.help", "Order by reach"},
      std::pair{"text.equipment.repair.ask", "Repair now?"},
      std::pair{"text.equipment.type.piercing", "Pierce"},
      std::pair{"text.equipment.sort.attack.edged.help", "Order by edge"},
      std::pair{"text.equipment.sort.attack.piercing.help",
                "Order by puncture"}};
  auto doc =
      content::JsonDocument::parse(Read(root.Root() / content::kSaveTextPath));
  for (const auto& [id, value] : edits) doc["strings"].at(id) = value;
  doc["strings"].at(content::kWeaponLine) =
      "\n{value:category} {value:material} {value:hands} {value:damage}";
  root.Write(content::kSaveTextPath, content::FormatJsonText(doc) + "\n");
  CheckItemConversionStable(root.Root());
  root.Open();
  REQUIRE(content::ValidateEquipmentText(StoreText()));
  for (const auto& [id, value] : edits) {
    const auto text = RequireValue(StoreText().Find(id));
    CHECK(RequireValue(content::FormatNativeText(text, id)) == value);
  }
  for (const auto bad : {"{value:title}", "{value:category}{value:category}",
                         "{value:grip}", "{value:material}{value:category}"}) {
    EditText(root, content::kWeaponLine, bad);
    const auto before = OutputHashes(root.Root());
    const auto refused = extract::ConvertDiscItems(root.Root(), false);
    REQUIRE_FALSE(refused);
    CHECK(refused.error().contains(content::kWeaponLine));
    CHECK(refused.error().contains("token"));
    CHECK(OutputHashes(root.Root()) == before);
  }
}

TEST_CASE("Equipment detail binds moved roles and isolates long styled names",
          "[item-text][named-equipment]") {
  content::NativeTextCatalog catalog;
  const auto bind = [&](std::string_view id, std::string_view markup) {
    catalog.strings[std::string(id)] =
        RequireValue(content::ParseNativeText(markup, id));
  };
  bind("text.part", "Blade");
  bind(content::kWeaponLine,
       "\n{value:hands}{value:damage}{value:category}{value:material}!");
  bind("text.hands", "One ");
  bind("text.damage", "Sharp ");
  bind("text.category", "Dagger ");
  const std::string material =
      "{palette:slot=1,bank=current}{spacing:256}" + std::string(110, 'x');
  const content::EquipmentDetail detail{
      .line = content::kWeaponLine,
      .category = "text.category",
      .damage = "text.damage",
      .hands = "text.hands",
      .material_name =
          RequireValue(content::ParseNativeText(material, "material.long"))};
  const auto message =
      RequireValue(content::BindEquipmentHelp(catalog, "text.part", detail));
  CHECK(RequireValue(content::FormatNativeText(message, "text.part")) ==
        "Blade\nOne Sharp Dagger " + material +
            "{palette:slot=0,bank=current}!");
  catalog.strings.erase("text.damage");
  const auto refused = content::BindEquipmentHelp(catalog, "text.part", detail);
  REQUIRE_FALSE(refused);
  CHECK(refused.error().contains("text.damage"));
}

TEST_CASE("Seeded item edits preserve identity across publication and reload",
          "[item-catalog][item-cold-read][extract]") {
  const auto data = OriginalDataRoot();
  if (!fs::exists(data / "disc" / content::kItemSource)) {
    SKIP("No extracted item catalog");
  }
  const support::ScratchDataRoot root("test-item-cold-read");
  const auto bytes = ImportOriginalItems(root, data);
  const auto original = Store().ItemsShared();
  if (!original) FAIL("missing base items");
  std::string layer = "id,name,help,use_action\n";
  for (const auto& edit : kItemEdits) {
    const auto& text = DefinitionOf(*original, edit.text_source);
    layer += std::format("{},{},{},{}\n", edit.id, text.name, text.help,
                         edit.action);
  }
  root.Write(
      "catalog-layers.json",
      R"({"schema":"vs.catalog-layers","schema_version":1,"layers":["mod"]})");
  support::WriteTestFile(root.Root() / "mod", content::kItemTablePath, layer);
  root.Open();
  CheckItemEdits(*original);
  CheckItemConversionStable(root.Root());
  root.Open();
  const auto* database = Store().CatalogTables();
  if (!database) FAIL("missing compiled item tables");
  CHECK(database->CacheHit());
  CheckItemEdits(*original);
  const auto provenance =
      RequireValue(extract::ParseItemProvenance(RequireValue(
          extract::ReadFileBytes(root.Root() / content::kItemImportPath))));
  CHECK(RequireValue(extract::ReconstructItemNames(provenance)) == bytes);
  CHECK(
      RequireValue(extract::ReconstructItemHelp(provenance)) ==
      RequireValue(extract::ReadSource(data, content::kItemHelpSource)).bytes);
}

TEST_CASE("Extracted item definitions keep the workshop result ids",
          "[item-catalog][content-tables]") {
  const auto data = OriginalDataRoot();
  if (!fs::exists(data / "disc" / "MENU" / "ITEMNAME.BIN")) {
    SKIP("Extracted Native/data is unavailable");
  }
  const support::ScratchDataRoot root("evidence-499\\item-names");
  static_cast<void>(ImportOriginalItems(root, data));
  const auto* items = Store().Items();
  REQUIRE(items != nullptr);
  if (items == nullptr) return;
  CHECK(items->Definitions().size() == 394);
  struct Results {
    const char* path;
    std::uint32_t offset;
    content::WorkshopKind kind;
  };
  constexpr std::array kResults{Results{"combination-blade-results.csv", 0,
                                        content::WorkshopKind::kBlade},
                                Results{"combination-armor-results.csv", 126,
                                        content::WorkshopKind::kArmor},
                                Results{"combination-shield-results.csv", 126,
                                        content::WorkshopKind::kShield}};
  const auto* manifest = Store().Conversions();
  if (!manifest) FAIL("missing equipment model registrations");
  std::size_t checked = 0;
  for (const auto& results : kResults) {
    const auto imported =
        RequireValue(extract::ReadWorkshopImport(data, results.kind));
    const auto rows = RequireValue(content::ParseCsv(
        Read(data / "catalogs" / "menu" / results.path), results.path));
    for (std::size_t line = 1; line < rows.size(); ++line) {
      const auto& fields = rows[line].fields;
      const auto legacy = static_cast<std::uint32_t>(std::stoul(fields.at(2)));
      if (legacy == 0) continue;
      INFO(results.path << " " << fields.at(0));
      const auto ref = items->FindLegacy(legacy + results.offset);
      REQUIRE(ref.has_value());
      if (!ref) return;
      const auto* definition = items->Get(*ref);
      if (!definition) FAIL("missing workshop definition");
      CHECK(definition->id == fields.at(0));
      if (definition->kind == ItemKind::kBlade ||
          definition->kind == ItemKind::kShield) {
        const auto* model = manifest->Find(definition->model);
        if (!model) FAIL("missing registered model " << definition->model);
        CHECK(model->alias_of.empty());
        const auto mapping = std::ranges::find_if(
            imported.reserved_bytes, [legacy](const auto& entry) {
              return entry.legacy_id == legacy &&
                     entry.offset == extract::kSydModelByte;
            });
        if (mapping == imported.reserved_bytes.end())
          FAIL("missing original model mapping");
        CHECK(model->source == std::format("OBJ/{:02X}.WEP", mapping->value));
        CHECK(items->OriginalModel(definition->id) == mapping->value);
      } else {
        CHECK(definition->model.empty());
      }
      ++checked;
    }
  }
  CHECK(checked == 186);
}
