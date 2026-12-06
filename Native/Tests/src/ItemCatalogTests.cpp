#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Content/CatalogTable.hpp"
#include "Content/DataStore.hpp"
#include "Content/ItemCatalog.hpp"
#include "Extract/ItemConversion.hpp"
#include "TestSupport/ModelFixtures.hpp"

namespace {
namespace content = VS::Content;
namespace extract = VS::Extract;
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
  const auto again = RequireValue(extract::ConvertDiscItems(root, false));
  CHECK(again.unchanged == 1);
  CHECK(again.converted == 0);
  const auto provenance = Read(root / content::kItemImportPath);
  CHECK(provenance.find("\"definitions\": 2") != std::string::npos);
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

TEST_CASE("Item catalog refuses malformed definitions", "[item-catalog]") {
  using Definitions = std::vector<content::ItemDefinition>;
  const auto definitions =
      GENERATE(Definitions{{.id = "Blade Knife", .legacy_id = 1}},
               Definitions{{.id = "", .legacy_id = 1}},
               Definitions{{.id = "blade.a", .legacy_id = 0}},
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
  const VS::test_support::ModelRoot root(
      {{.path = std::string(content::kItemSource), .bytes = NameFile(kNamed)}});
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

TEST_CASE("Extracted item definitions keep the workshop result ids",
          "[item-catalog][content-tables]") {
  if (!content::DataStore::OpenShared("Native\\data")) {
    SKIP("Extracted Native/data is unavailable");
  }
  const auto* store = content::DataStore::Get();
  const auto* items = store == nullptr ? nullptr : store->Items();
  REQUIRE(items != nullptr);
  if (items == nullptr) return;
  CHECK(items->Definitions().size() == 394);
  struct Results {
    const char* path;
    std::uint32_t offset;
  };
  constexpr std::array kResults{Results{"combination-blade-results.csv", 0},
                                Results{"combination-armor-results.csv", 126},
                                Results{"combination-shield-results.csv", 126}};
  std::size_t checked = 0;
  for (const auto& results : kResults) {
    const auto rows = RequireValue(content::ParseCsv(
        Read(fs::path("Native") / "data" / "catalogs" / "menu" / results.path),
        results.path));
    for (std::size_t line = 1; line < rows.size(); ++line) {
      const auto& fields = rows[line].fields;
      const auto legacy = static_cast<std::uint32_t>(std::stoul(fields.at(2)));
      if (legacy == 0) continue;
      INFO(results.path << " " << fields.at(0));
      const auto ref = items->FindLegacy(legacy + results.offset);
      REQUIRE(ref.has_value());
      if (ref) CHECK(items->Get(*ref)->id == fields.at(0));
      ++checked;
    }
  }
  CHECK(checked == 186);
}
