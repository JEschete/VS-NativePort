#include "Content/EnemyCatalogLoading.hpp"

#include <array>
#include <cstddef>
#include <expected>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/ActorArchetype.hpp"
#include "Content/ConvertedModels.hpp"
#include "Content/DataStore.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Content/WepModelFiles.hpp"

namespace VS::Content {
namespace {

void Append(std::vector<CatalogTableSource>& destination,
            std::span<const CatalogTableSource> sources) {
  destination.insert(destination.end(), sources.begin(), sources.end());
}

auto LoadResource(auto& definitions, const DataStore& store,
                  std::string_view id, auto load) -> decltype(load(store, id)) {
  const auto found = definitions.find(id);
  if (found != definitions.end()) return found->second;
  auto definition = load(store, id);
  if (definition) definitions.emplace(id, *definition);
  return definition;
}

std::expected<EquipmentTemplateCatalog, std::string> LoadEquipment(
    const CatalogDatabase& database, EnemyCatalogResourceScope& resources,
    const NativeTextCatalog& names, const ItemCatalog& items,
    const MaterialCatalog& materials) {
  const EquipmentAppearanceResolver appearance =
      [&resources](
          std::string_view model,
          std::string_view material) -> std::expected<void, std::string> {
    return resources.ValidateAppearance(model, material);
  };
  auto components =
      WeaponComponentCatalog::Load(database, items, materials, appearance);
  if (!components) return std::unexpected(components.error());
  auto armor =
      ArmorTemplateCatalog::Load(database, items, materials, appearance);
  if (!armor) return std::unexpected(armor.error());
  return EquipmentTemplateCatalog::Load(database, std::move(*components),
                                        std::move(*armor), names);
}

}  // namespace

std::expected<std::shared_ptr<const ActorArchetypeDefinition>, std::string>
EnemyCatalogResourceScope::Archetype(std::string_view id) {
  return LoadResource(archetypes_, store_, id, LoadActorArchetypeDefinition);
}

std::expected<std::size_t, std::string>
EnemyCatalogResourceScope::BodyBoneCount(std::string_view id) {
  auto body = Archetype(id);
  if (!body) return std::unexpected(body.error());
  return (*body)->body->shp.bones.size();
}

std::expected<void, std::string> EnemyCatalogResourceScope::ValidateAnimation(
    std::string_view archetype, std::string_view animation) {
  auto binding = std::pair{std::string(archetype), std::string(animation)};
  if (animation_bindings_.contains(binding)) return {};
  auto body = Archetype(archetype);
  if (!body) return std::unexpected(body.error());
  auto bank = LoadResource(animations_, store_, animation,
                           LoadCharacterAnimationDefinition);
  if (!bank) return std::unexpected(bank.error());
  auto valid = ValidateActorAnimationBinding(**body, (*bank)->animation.file);
  if (valid) animation_bindings_.insert(std::move(binding));
  return valid;
}

std::expected<void, std::string> EnemyCatalogResourceScope::ValidateCharacter(
    std::string_view id) {
  auto model =
      LoadResource(characters_, store_, id, LoadCharacterModelDefinition);
  if (!model) return std::unexpected(model.error());
  return {};
}

std::expected<void, std::string> EnemyCatalogResourceScope::ValidateAppearance(
    std::string_view model, std::string_view material) {
  auto document =
      LoadResource(weapons_, store_, model, LoadWeaponModelDefinition);
  if (!document) return std::unexpected(document.error());
  auto palette = ResolveWeaponMaterialPalette(**document, material);
  if (!palette) return std::unexpected(palette.error());
  return {};
}

std::vector<CatalogTableSource> EnemyCatalogGraphSources() {
  std::vector<CatalogTableSource> sources;
  Append(sources, BodyPlanCatalogSources());
  sources.push_back(SpeciesCatalogSource());
  Append(sources, WeaponComponentCatalogSources());
  sources.push_back(ArmorTemplateCatalogSource());
  Append(sources, EquipmentTemplateCatalogSources());
  Append(sources, LoadoutCatalogSources());
  Append(sources, EnemyLootCatalogSources());
  Append(sources, EnemyCatalogSources());
  return sources;
}

std::expected<std::vector<CatalogIdentitySource>, std::string>
EnemyCatalogResourceIdentities(const DataStore& store) {
  const auto* manifest = store.Conversions();
  if (manifest == nullptr) {
    return std::unexpected("enemy catalogs: missing conversion manifest");
  }
  constexpr std::array kResources{
      std::pair{"archetypes", ConverterVersion{kZudArchetypeConverterName,
                                               kZudArchetypeConverterVersion}},
      std::pair{"animations", ConverterVersion{kSeqAnimationConverterName,
                                               kSeqAnimationConverterVersion}},
      std::pair{
          "character-models",
          ConverterVersion{kShpModelConverterName, kShpModelConverterVersion}},
      std::pair{"weapon-models", ConverterVersion{kWepModelConverterName,
                                                  kWepModelConverterVersion}}};
  std::vector<CatalogIdentitySource> identities;
  std::vector<ConversionRequirement> required;
  for (const auto& [table, converter] : kResources) {
    CatalogIdentitySource identity{.table = table, .ids = {}};
    for (const auto& output : manifest->outputs) {
      if (output.converter != converter.name) continue;
      required.push_back({output.id, converter});
      identity.ids.push_back(output.id);
    }
    identities.push_back(std::move(identity));
  }
  if (auto valid = store.RequireConversionOutputs(required); !valid) {
    return std::unexpected(valid.error());
  }
  return identities;
}

std::expected<EnemyCatalog, std::string> LoadEnemyCatalogGraph(
    const CatalogDatabase& database, const DataStore& store,
    const NativeTextCatalog& names, const ItemCatalog& items,
    const MaterialCatalog& materials, const ActionCatalog& actions) {
  EnemyCatalogResourceScope resources(store);
  const SpeciesBodyResolver body = [&resources](std::string_view id) {
    return resources.BodyBoneCount(id);
  };
  auto plans = LoadBodyPlans(database);
  if (!plans) return std::unexpected(plans.error());
  auto species = SpeciesCatalog::Load(database, std::move(*plans), body, names);
  if (!species) return std::unexpected(species.error());
  auto equipment = LoadEquipment(database, resources, names, items, materials);
  if (!equipment) return std::unexpected(equipment.error());
  const auto& templates = *equipment;
  auto loadouts = LoadoutCatalog::Load(
      database,
      [&templates](LoadoutEquipmentKind kind, std::string_view id) {
        return templates.Validate(kind, id);
      },
      names);
  if (!loadouts) return std::unexpected(loadouts.error());
  auto loot = LoadEnemyLoot(database);
  if (!loot) return std::unexpected(loot.error());
  return EnemyCatalog::Load(
      database,
      {.species = std::move(*species),
       .equipment = std::move(*equipment),
       .loadouts = std::move(*loadouts),
       .loot = std::move(*loot),
       .actions = actions},
      names, body,
      [&resources](std::string_view archetype, std::string_view animation) {
        return resources.ValidateAnimation(archetype, animation);
      },
      [&resources](std::string_view model) {
        return resources.ValidateCharacter(model);
      });
}

}  // namespace VS::Content
