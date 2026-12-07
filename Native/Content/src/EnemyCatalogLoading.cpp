#include "Content/EnemyCatalogLoading.hpp"

#include <array>
#include <cstddef>
#include <expected>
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

std::expected<EquipmentTemplateCatalog, std::string> LoadEquipment(
    const CatalogDatabase& database, const DataStore& store,
    const NativeTextCatalog& names, const ItemCatalog& items,
    const MaterialCatalog& materials) {
  const EquipmentAppearanceResolver appearance =
      [&store](std::string_view model,
               std::string_view material) -> std::expected<void, std::string> {
    auto document = LoadWeaponModelDefinition(store, model);
    if (!document) return std::unexpected(document.error());
    auto palette = ResolveWeaponMaterialPalette(**document, material);
    if (!palette) return std::unexpected(palette.error());
    return {};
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

std::expected<void, std::string> ValidateAnimation(const DataStore& store,
                                                   std::string_view archetype,
                                                   std::string_view animation) {
  auto body = LoadActorArchetypeDefinition(store, archetype);
  if (!body) return std::unexpected(body.error());
  auto bank = LoadCharacterAnimationDefinition(store, animation);
  if (!bank) return std::unexpected(bank.error());
  return ValidateActorAnimationBinding(**body, (*bank)->animation.file);
}

}  // namespace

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
  for (const auto& [table, converter] : kResources) {
    CatalogIdentitySource identity{.table = table, .ids = {}};
    for (const auto& output : manifest->outputs) {
      if (output.converter != converter.name) continue;
      if (auto valid = store.RequireConversion(output.id, converter); !valid) {
        return std::unexpected(valid.error());
      }
      identity.ids.push_back(output.id);
    }
    identities.push_back(std::move(identity));
  }
  return identities;
}

std::expected<EnemyCatalog, std::string> LoadEnemyCatalogGraph(
    const CatalogDatabase& database, const DataStore& store,
    const NativeTextCatalog& names, const ItemCatalog& items,
    const MaterialCatalog& materials, const ActionCatalog& actions) {
  const SpeciesBodyResolver body =
      [&store](std::string_view id) -> std::expected<std::size_t, std::string> {
    auto definition = LoadActorArchetypeDefinition(store, id);
    if (!definition) return std::unexpected(definition.error());
    return (*definition)->body->shp.bones.size();
  };
  auto plans = LoadBodyPlans(database);
  if (!plans) return std::unexpected(plans.error());
  auto species = SpeciesCatalog::Load(database, std::move(*plans), body, names);
  if (!species) return std::unexpected(species.error());
  auto equipment = LoadEquipment(database, store, names, items, materials);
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
      [&store](std::string_view archetype, std::string_view animation) {
        return ValidateAnimation(store, archetype, animation);
      },
      [&store](std::string_view model) -> std::expected<void, std::string> {
        auto definition = LoadCharacterModelDefinition(store, model);
        if (!definition) return std::unexpected(definition.error());
        return {};
      });
}

}  // namespace VS::Content
