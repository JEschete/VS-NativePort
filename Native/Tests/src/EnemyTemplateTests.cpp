#include <array>
#include <bit>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Actors/ActorSpawning.hpp"
#include "Actors/ActorSpawningLive.hpp"
#include "Actors/CharacterInit.hpp"
#include "Actors/EnemyTemplates.hpp"
#include "Actors/EnemyTemplatesLive.hpp"
#include "Actors/Spawning.hpp"
#include "Content/ActorArchetype.hpp"
#include "Content/BodyPlanCatalog.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/DataAccess.hpp"
#include "Content/DataStore.hpp"
#include "Content/EnemyCatalog.hpp"
#include "Content/EnemyCatalogLoading.hpp"
#include "Content/EquipmentTemplateCatalog.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/NativeText.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Content/ZndFile.hpp"
#include "Content/ZoneTables.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/EnemySource.hpp"
#include "TestSupport/EnemyAiTables.hpp"
#include "TestSupport/ModelFixtures.hpp"

namespace {

namespace actors = VS::Actors;
namespace content = VS::Content;
using VS::test_support::Required;

struct RealSources {
  VS::Extract::SourceFile battle;
  const content::DataStore& store;
  content::EnemyCatalogResourceScope scope;
};

actors::EnemySpecialSlotResolver SlotResolver(RealSources& sources) {
  return [&sources](const content::EnemyDefinition& enemy,
                    std::uint8_t category, std::uint8_t slot)
             -> std::expected<actors::EnemySpecialSlot, std::string> {
    auto archetype = sources.scope.Archetype(enemy.archetype);
    if (!archetype) return std::unexpected(archetype.error());
    const auto* manifest = sources.store.Conversions();
    if (manifest == nullptr) return std::unexpected("no conversion manifest");
    auto bound = VS::Extract::ImportEnemyAnimationBinding(
        sources.battle, sources.store.Entries(), *manifest, **archetype,
        enemy.actor.legacy_model_id.value_or(0), category, 141,
        static_cast<std::uint8_t>(slot + 1));
    if (!bound) return std::unexpected(bound.error());
    return actors::EnemySpecialSlot{
        .animation = bound->animation,
        .refuse_animation = bound->refuse_animation};
  };
}

// The slot the builder writes for a source selector: the first slot that
// plays what the source's slot plays, or none when it plays nothing.
std::uint8_t ExpectedSlot(const actors::EnemySpecialSlotResolver& resolve,
                          const content::EnemyDefinition& enemy,
                          std::uint8_t category, std::uint8_t effect_model) {
  const auto selected = effect_model & actors::kLimbActionFieldMask;
  if (selected == 0) return 0;
  const auto played = Required(
      resolve(enemy, category, static_cast<std::uint8_t>(selected - 1)));
  if (played == actors::EnemySpecialSlot{}) return 0;
  for (std::uint8_t slot = 0; slot < actors::kEnemySpecialSlots; ++slot) {
    if (Required(resolve(enemy, category, slot)) == played) {
      return static_cast<std::uint8_t>(slot + 1);
    }
  }
  FAIL("source slot resolves inconsistently");
  return 0;
}

// What the catalog keeps of an original template, as the live game reads it.
actors::CharacterTemplate Expected(
    const actors::CharacterInit& init, const content::EnemyDefinition& enemy,
    const actors::EnemySpecialSlotResolver& slots,
    const content::BodyPlanDefinition& body) {
  auto expected = actors::DecodeCharacterTemplate(init);
  if (expected.name.find_first_not_of('\0') == std::string::npos) {
    expected.name.clear();
  }
  const auto terminator =
      expected.name.find(std::bit_cast<char>(std::uint8_t{0xE7}));
  if (terminator != std::string::npos) expected.name.resize(terminator + 1);
  expected.archetype = enemy.archetype;
  const auto category = static_cast<std::uint8_t>(
      expected.blade_model != 0 ? expected.blade_category
                                : content::kBareHandsWeaponCategory);
  for (auto& limb : expected.limbs) {
    limb.affinities.back() = 0;
    for (auto& action : limb.actions) {
      action.effect_model =
          action.action_id != 0 &&
                  (action.action_id < 141 || action.action_id >= 224)
              ? 0
              : ExpectedSlot(slots, enemy, category, action.effect_model);
    }
  }
  REQUIRE(body.parts.size() == expected.limbs.size());
  for (std::size_t index = 0; index < body.parts.size(); ++index) {
    const auto& part = body.parts[index];
    auto& limb = expected.limbs[index];
    limb.anchor_bone = part.bone;
    if (!part.name.empty()) {
      const auto bytes =
          Required(content::EncodeZoneNameText(part.name, part.id));
      for (const auto byte : bytes) {
        limb.display_name.push_back(std::bit_cast<char>(byte));
      }
      limb.compact_name = "#";
      for (const auto symbol : part.name) {
        limb.compact_name.push_back(static_cast<char>(
            std::toupper(static_cast<unsigned char>(symbol))));
      }
    }
  }
  return expected;
}

void ResolveExpectedEquipment(actors::TemplateEquipment& equipment,
                              const content::ItemCatalog& items) {
  const auto own = [&items](VS::Items::EquipmentPart& part) {
    if (part.id == 0) return;
    const auto ref = items.FindLegacy(part.id);
    const auto* definition = ref ? items.Get(*ref) : nullptr;
    if (definition == nullptr) FAIL("Missing expected equipment identity");
    part.definition = definition->id;
    part.kind = definition->kind;
    if (!definition->model.empty()) {
      const auto* material = items.Material(part.material_id);
      if (!material) FAIL("missing imported material");
      part.appearance =
          content::EquipmentAppearance{definition->model, material->appearance};
    }
  };
  own(equipment.weapon.blade);
  own(equipment.weapon.grip);
  for (auto& gem : equipment.weapon.gems) own(gem);
  own(equipment.shield.base);
  for (auto& gem : equipment.shield.gems) own(gem);
  own(equipment.accessory.equipment);
  for (auto& armor : equipment.armor) own(armor.equipment);
}

void CheckAiWord(const VS::Extract::SourceFile& battle, std::uint32_t built,
                 std::uint32_t source, std::uint16_t sub_type) {
  const auto from_built =
      Required(VS::Extract::ImportEnemyAiParameters(battle, built, sub_type));
  const auto from_source =
      Required(VS::Extract::ImportEnemyAiParameters(battle, source, sub_type));
  CHECK(from_built == from_source);
}

void CheckEquipment(const actors::CharacterTemplate& built,
                    const actors::CharacterTemplate& expected) {
  REQUIRE(built.equipment);
  REQUIRE(expected.equipment);
  const auto& have = *built.equipment;
  const auto& want = *expected.equipment;
  CHECK(have.weapon == want.weapon);
  CHECK(have.shield == want.shield);
  CHECK(have.accessory == want.accessory);
  for (std::size_t at = 0; at < have.armor.size(); ++at) {
    CAPTURE(at);
    CHECK(have.armor.at(at) == want.armor.at(at));
  }
}

void CheckTemplate(const actors::CharacterTemplate& built,
                   actors::CharacterTemplate expected,
                   const VS::Extract::SourceFile& battle) {
  CheckAiWord(battle, std::bit_cast<std::uint32_t>(built.ai_settings),
              std::bit_cast<std::uint32_t>(expected.ai_settings),
              expected.sub_type);
  expected.ai_settings = built.ai_settings;
  CHECK(built.name == expected.name);
  for (std::size_t at = 0; at < built.limbs.size(); ++at) {
    CAPTURE(at);
    CHECK(built.limbs.at(at) == expected.limbs.at(at));
  }
  CheckEquipment(built, expected);
  CHECK(built == expected);
}

// The original templates of each zone file an import names.
class ZoneTemplates {
 public:
  explicit ZoneTemplates(std::filesystem::path root) : root_(std::move(root)) {}

  const content::ZndEnemy& At(const content::EnemyImportProvenance& import) {
    auto zone = zones_.find(import.source);
    if (zone == zones_.end()) {
      const auto file = Required(VS::Extract::ReadSource(root_, import.source));
      zone = zones_
                 .emplace(import.source,
                          Required(content::DecodeZndFile(file.bytes)))
                 .first;
    }
    return zone->second.enemies.at(import.template_index);
  }

 private:
  std::filesystem::path root_;
  std::map<std::string, content::ZndFile, std::less<>> zones_;
};

// The zone's ZUD for a template is the enemy's archetype, so a spawn loads
// the archetype the catalog names.
void CheckArchetypeZud(const content::DataStore& store,
                       const content::ZndFileEntry& source_zud,
                       const content::EnemyDefinition& enemy) {
  const auto* zud =
      store.FindBySector(static_cast<std::uint32_t>(source_zud.sector));
  REQUIRE(zud != nullptr);
  REQUIRE(store.Conversions() != nullptr);
  const auto* archetype = store.Conversions()->Find(enemy.archetype);
  REQUIRE(archetype != nullptr);
  if (archetype->source == zud->path) return;
  // A merged import's own ZUD holds the archetype's bytes.
  CAPTURE(zud->path);
  CHECK(
      Required(VS::Extract::ReadSource(store.Root(), zud->path)).bytes ==
      Required(VS::Extract::ReadSource(store.Root(), archetype->source)).bytes);
}

void CheckNativeAssets(const actors::CharacterTemplate& character,
                       const content::EnemyDefinition& enemy) {
  if (!character.native_assets) FAIL("live template has no native assets");
  const auto& assets = *character.native_assets;
  REQUIRE(assets.archetype != nullptr);
  CHECK(assets.archetype->id == enemy.archetype);
  CHECK((assets.secondary_body != nullptr) ==
        enemy.actor.secondary_body.has_value());
  CHECK(actors::LiveEnemyUsesSecondaryBody(enemy.id) ==
        (actors::usesSecondaryBodyModel.at(character.model_id) != 0));
  REQUIRE(assets.archetype->body != nullptr);
  CHECK((assets.body_texture != nullptr) ==
        assets.archetype->body->shp.lender.has_value());
  if (assets.secondary_body && enemy.actor.secondary_body) {
    CHECK(assets.secondary_body->id == *enemy.actor.secondary_body);
    CHECK((assets.secondary_texture != nullptr) ==
          assets.secondary_body->shp.lender.has_value());
  }
}

const content::BodyPlanDefinition& BodyPlanFor(
    const actors::EnemyTemplateSources& sources,
    const content::EnemyDefinition& enemy) {
  const auto& species = sources.enemies.Dependencies().species;
  const auto* definition = species.Get(enemy.species);
  REQUIRE(definition != nullptr);
  const auto* body = species.BodyPlans().Get(definition->body_plan);
  REQUIRE(body != nullptr);
  return *body;
}

// Every import of `enemy` rebuilds; returns how many it has.
std::size_t CheckImports(const actors::EnemyTemplateSources& sources,
                         const content::EnemyDefinition& enemy,
                         ZoneTemplates& zones,
                         const VS::Extract::SourceFile& battle,
                         const content::DataStore& store) {
  CAPTURE(enemy.id);
  const auto ref = sources.enemies.Find(enemy.id);
  REQUIRE(ref);
  const auto& body = BodyPlanFor(sources, enemy);
  for (const auto& import : enemy.imports) {
    CAPTURE(import.id);
    const auto& source = zones.At(import);
    CheckArchetypeZud(store, source.zud, enemy);
    const auto init = std::bit_cast<actors::CharacterInit>(source.data);
    // Each template named its own zone ZUD, so the body model the original
    // read from that ZUD's template is the template's own model.
    CHECK(init.zud_index == static_cast<std::int32_t>(import.template_index));
    auto expected = Expected(init, enemy, sources.special_slots, body);
    if (!expected.equipment) FAIL("Missing expected equipment");
    ResolveExpectedEquipment(
        *expected.equipment,
        sources.enemies.Dependencies().equipment.Components().Items());
    const auto built = actors::BuildEnemyTemplate(sources, *ref);
    if (!built) FAIL(built.error());
    auto live = actors::BuildLiveEnemyTemplate(enemy.id);
    if (!live) FAIL(live.error());
    CheckNativeAssets(*live, enemy);
    live->native_assets.reset();
    CHECK(*live == *built);
    CheckTemplate(*built, std::move(expected), battle);
  }
  return enemy.imports.size();
}

}  // namespace

TEST_CASE("Every original enemy template rebuilds from the enemy catalog",
          "[enemy-templates][extract]") {
  const auto models = VS::test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  const auto root = models->parent_path().parent_path();
  content::DataStore::ScopedOverride restore;
  const auto opened = content::DataStore::OpenShared(root);
  if (!opened) FAIL(opened.error());
  // The live builder reads the loaded AI and material-model tables.
  REQUIRE(content::LoadModuleData() == 0);
  const auto* store = content::DataStore::Get();
  if (store == nullptr || store->Enemies() == nullptr ||
      store->SaveText() == nullptr || store->Conversions() == nullptr) {
    FAIL("Missing enemy catalog, native text or conversion manifest");
  }
  RealSources sources{
      .battle = Required(VS::Extract::ReadSource(root, "BATTLE/BATTLE.PRG")),
      .store = *store,
      .scope = content::EnemyCatalogResourceScope(*store)};
  const auto tables =
      VS::test_support::SourceSettingsTables(sources.battle.bytes);
  const auto slots = SlotResolver(sources);
  const actors::EnemyTemplateSources template_sources{
      .enemies = *store->Enemies(),
      .text = store->SaveText()->catalog,
      .models = *store->Conversions(),
      .ai_tables = tables,
      .special_slots = slots};
  ZoneTemplates zones(root);
  std::size_t imports = 0;
  const auto definitions = store->Enemies()->Definitions();
  for (const auto& enemy : definitions) {
    imports +=
        CheckImports(template_sources, enemy, zones, sources.battle, *store);
  }
  CHECK(imports == 455);
  CHECK(definitions.size() < imports);
}
