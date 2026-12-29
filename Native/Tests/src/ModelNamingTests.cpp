#include <array>
#include <cstddef>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/ActorArchetype.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/ConvertedModels.hpp"
#include "Content/DataStore.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Content/WepModelFiles.hpp"
#include "Extract/ModelNaming.hpp"
#include "Extract/RoomNaming.hpp"
#include "TestSupport/ModelFixtures.hpp"

namespace {

namespace content = VS::Content;
namespace extract = VS::Extract;
using VS::test_support::ErrorOf;
using VS::test_support::Required;

TEST_CASE("Models take the first template or workshop name that shows them",
          "[content-models][model-naming]") {
  const std::vector<std::string> characters{
      "OBJ/1B.SHP", "OBJ/04.SHP", "OBJ/03.SHP", "OBJ/02.SHP", "OBJ/01.SHP"};
  const std::vector<std::string> weapons{"OBJ/0A.WEP", "OBJ/02.WEP",
                                         "OBJ/01.WEP"};
  // Zone and template order: the first template that shows a model names it.
  // A control-code placeholder names nothing, and the workshop names a weapon
  // before any template does.
  const std::vector<extract::TemplateModels> templates{
      {.name = "Guildenstern",
       .weapon_name = "Holy Win",
       .body = "OBJ/01.SHP",
       .weapon = "OBJ/01.WEP"},
      {.name = "[control 0xE7]",
       .weapon_name = "",
       .body = "OBJ/03.SHP",
       .weapon = ""},
      {.name = "Ogre",
       .weapon_name = "Axe",
       .body = "OBJ/01.SHP",
       .weapon = "OBJ/02.WEP"},
      {.name = "Guildenstern",
       .weapon_name = "",
       .body = "OBJ/02.SHP",
       .weapon = ""}};
  const std::vector<extract::WorkshopModelName> workshop{
      {.name = "Battle Knife", .weapon = "OBJ/02.WEP"}};

  const extract::ModelIdentities named =
      Required(extract::NameModels(characters, weapons, templates, workshop));
  // A repeated name takes -2 in path order; an unnamed model is untitled after
  // its hexadecimal stem in decimal.
  const extract::PathIdentities expected_characters{
      {"OBJ/01.SHP",
       {.id = "model.character.guildenstern", .display_name = "Guildenstern"}},
      {"OBJ/02.SHP",
       {.id = "model.character.guildenstern-2",
        .display_name = "Guildenstern"}},
      {"OBJ/03.SHP",
       {.id = "model.character.untitled-003", .display_name = ""}},
      {"OBJ/04.SHP",
       {.id = "model.character.untitled-004", .display_name = ""}},
      {"OBJ/1B.SHP",
       {.id = "model.character.untitled-027", .display_name = ""}}};
  const extract::PathIdentities expected_weapons{
      {"OBJ/01.WEP",
       {.id = "model.weapon.holy-win", .display_name = "Holy Win"}},
      {"OBJ/02.WEP",
       {.id = "model.weapon.battle-knife", .display_name = "Battle Knife"}},
      {"OBJ/0A.WEP", {.id = "model.weapon.untitled-010", .display_name = ""}}};
  CHECK(named.characters == expected_characters);
  CHECK(named.weapons == expected_weapons);

  CHECK(ErrorOf(extract::IdentityOf(named.characters, "OBJ/09.SHP")) ==
        "OBJ/09.SHP has no semantic model id");
  CHECK(extract::ModelFileStem("model.character.guildenstern-2") ==
        "guildenstern-2");
  CHECK(extract::ModelImageId("model.weapon.battle-knife") ==
        "image.weapon.battle-knife");
  CHECK(extract::SequenceBankId("model.character.ashley-riot", "dagger") ==
        "animation.ashley-riot.dagger");
}

TEST_CASE("Archetypes take the first template name that loads them",
          "[content-models][model-naming]") {
  const std::vector<std::string> zuds{"MAP/Z009U17.ZUD", "MAP/Z009U16.ZUD",
                                      "MAP/Z003U00.ZUD", "MAP/Z001U00.ZUD"};
  // A placeholder names nothing, nor does a template without a ZUD; a
  // repeated name takes -2 in path order.
  const std::vector<extract::TemplateArchetype> templates{
      {.name = "Guildenstern", .zud = "MAP/Z001U00.ZUD"},
      {.name = "[control 0xE7]", .zud = "MAP/Z003U00.ZUD"},
      {.name = "Zombie", .zud = "MAP/Z009U17.ZUD"},
      {.name = "Ogre", .zud = "MAP/Z001U00.ZUD"},
      {.name = "Zombie", .zud = "MAP/Z009U16.ZUD"},
      {.name = "Wraith", .zud = ""}};

  const extract::PathIdentities expected{
      {"MAP/Z001U00.ZUD",
       {.id = "archetype.guildenstern", .display_name = "Guildenstern"}},
      {"MAP/Z003U00.ZUD",
       {.id = "archetype.untitled-z003u00", .display_name = ""}},
      {"MAP/Z009U16.ZUD", {.id = "archetype.zombie", .display_name = "Zombie"}},
      {"MAP/Z009U17.ZUD",
       {.id = "archetype.zombie-2", .display_name = "Zombie"}}};
  CHECK(Required(extract::NameArchetypes(zuds, templates)) == expected);
  CHECK(extract::ModelFileStem("archetype.zombie-2") == "zombie-2");
}

// `legacy` is a fileless alias whose files are those of `id`.
void CheckAlias(const content::ConversionManifest& conversions,
                std::string_view legacy, std::string_view id) {
  CAPTURE(legacy);
  const content::ConversionOutput* alias = conversions.Find(legacy);
  const content::ConversionOutput* named = conversions.Find(id);
  REQUIRE(alias != nullptr);
  REQUIRE(named != nullptr);
  CHECK(alias->alias_of == id);
  CHECK(alias->files.empty());
  CHECK(conversions.FilesOf(*alias) == named);
  CHECK_FALSE(named->files.empty());
}

TEST_CASE("Extracted models are named and keep their disc ids as aliases",
          "[content-models][model-naming][extract]") {
  const auto models = VS::test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  content::DataStore::ScopedOverride restore;
  const content::DataStore& store =
      VS::test_support::ExtractedSharedStore(*models);
  const content::ConversionManifest* conversions = store.Conversions();
  if (conversions == nullptr) FAIL("missing conversion manifest");

  // Each pair: a disc-path id and the semantic id it aliases.
  constexpr std::array<std::pair<std::string_view, std::string_view>, 10>
      kAliases{{{"model.obj.00", "model.character.ashley-riot"},
                {"model.obj.83", "model.character.sydney"},
                {"model.obj.1b", "model.character.ghost-secondary-body"},
                {"model.character.untitled-145",
                 "model.character.picnic-vision-texture-borrower"},
                {"animation.untitled-145.sword",
                 "animation.picnic-vision-texture-borrower.sword"},
                {"animation.obj.00_bt1", "animation.ashley-riot.dagger"},
                {"animation.obj.83_bt2", "animation.sydney.sword"},
                {"model.obj.4f.wep", "model.weapon.voulge"},
                {"archetype.map.z001u00", "archetype.guildenstern"},
                {"archetype.map.z009u16", "archetype.zombie-2"}}};
  for (const auto& [legacy, id] : kAliases) {
    CheckAlias(*conversions, legacy, id);
  }
  // A typed load through the alias reads the named model.
  CHECK(Required(content::LoadWeaponModelDefinition(store, "model.obj.4f.wep"))
            ->wep == Required(content::LoadWeaponModelDefinition(
                                  store, "model.weapon.voulge"))
                         ->wep);
}

TEST_CASE(
    "Unassigned weapon shapes retain independent appearances and selectors",
    "[content-models][model-naming][wep][extract]") {
  const auto models = VS::test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  content::DataStore::ScopedOverride restore;
  const auto& store = VS::test_support::ExtractedSharedStore(*models);
  const auto* manifest = store.Conversions();
  if (!manifest) FAIL("missing model registrations");
  const auto read = [&store](std::string_view id) {
    return Required(content::LoadWeaponModelDefinition(store, id));
  };
  CheckAlias(*manifest, "model.weapon.untitled-091",
             "model.weapon.arbalest-shape");
  CheckAlias(*manifest, "model.obj.7e.wep",
             "model.weapon.gastraph-bow-shape-15");
  CHECK(read("model.weapon.arbalest-shape")->wep ==
        read("model.weapon.arbalest")->wep);
  const auto base = read("model.weapon.gastraph-bow");
  const auto variant = read("model.weapon.untitled-126");
  CHECK(static_cast<const content::ShpModel&>(base->wep) ==
        static_cast<const content::ShpModel&>(variant->wep));
  CHECK(base->wep.rotations == variant->wep.rotations);
  CHECK(base->wep.texture != variant->wep.texture);
  CHECK(Required(content::ImportedWeaponModelId(*manifest, 126)) ==
        "model.weapon.gastraph-bow-shape-15");
}

TEST_CASE("Extracted models leave only the unnamed ones untitled",
          "[content-models][model-naming][extract]") {
  const auto models = VS::test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  content::DataStore::ScopedOverride restore;
  const content::ConversionManifest* conversions =
      VS::test_support::ExtractedSharedStore(*models).Conversions();
  if (conversions == nullptr) FAIL("missing conversion manifest");

  // All disc-path aliases remain. Newly identified shapes also retain their
  // previous authoring identities.
  std::map<std::string, std::size_t, std::less<>> untitled;
  std::map<std::string, std::size_t, std::less<>> aliases;
  const std::map<std::string_view, std::string_view> prefixes{
      {content::kShpModelConverterName, extract::kCharacterModelIdPrefix},
      {content::kWepModelConverterName, extract::kWeaponModelIdPrefix},
      {content::kSeqAnimationConverterName, extract::kSequenceBankIdPrefix},
      {content::kZudArchetypeConverterName, extract::kArchetypeIdPrefix}};
  for (const content::ConversionOutput& output : conversions->outputs) {
    const auto prefix = prefixes.find(output.converter);
    if (prefix == prefixes.end()) continue;
    CAPTURE(output.id);
    if (!output.alias_of.empty()) {
      ++aliases[output.converter];
      continue;
    }
    CHECK(output.id.starts_with(prefix->second));
    if (output.id.contains(".untitled-")) ++untitled[output.converter];
  }
  const std::map<std::string, std::size_t, std::less<>> expected_untitled{
      {std::string(content::kZudArchetypeConverterName), 12}};
  const std::map<std::string, std::size_t, std::less<>> expected_aliases{
      {std::string(content::kSeqAnimationConverterName), 913},
      {std::string(content::kShpModelConverterName), 296},
      {std::string(content::kWepModelConverterName), 148},
      {std::string(content::kZudArchetypeConverterName), 455}};
  CHECK(untitled == expected_untitled);
  CHECK(aliases == expected_aliases);
}

}  // namespace
