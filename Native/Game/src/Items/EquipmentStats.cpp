// Hand-maintained (tools/port/owned.csv).
#include "Items/EquipmentStats.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "Battle/StatValues.hpp"
#include "Content/MaterialCatalog.hpp"
#include "Items/Inventory.hpp"
#include "Items/ItemRecords.hpp"

namespace VS::Items {
namespace {
// A damage type indexes the grip's types, then runs on into its classes and
// affinities, which follow the types in the part record.
constexpr std::size_t kGripTypesEnd = kPartTypeSlots;
constexpr std::size_t kGripClassesEnd = kGripTypesEnd + kPartClassSlots;
constexpr std::size_t kGripAffinitiesEnd = kGripClassesEnd + kPartAffinitySlots;

std::optional<std::uint8_t> GripTypeValue(const EquipmentPart& grip,
                                          std::size_t damage_type) {
  if (damage_type < kGripTypesEnd) {
    return static_cast<std::uint8_t>(grip.types[damage_type]);
  }
  if (damage_type < kGripClassesEnd) {
    return static_cast<std::uint8_t>(grip.classes[damage_type - kGripTypesEnd]);
  }
  if (damage_type < kGripAffinitiesEnd) {
    return static_cast<std::uint8_t>(
        grip.affinities[damage_type - kGripClassesEnd]);
  }
  return std::nullopt;
}

// Sums signed part statistics into the 16 bits a loadout stores.
template <typename... Values>
constexpr std::int16_t Total(Values... values) {
  return static_cast<std::int16_t>((static_cast<std::int32_t>(values) + ...));
}

// A signed part statistic widened as the original loads it (lb).
template <typename Wide>
constexpr Wide SignExtend(std::int8_t value) {
  return static_cast<Wide>(value);
}

struct AttributeTotals {
  std::int32_t strength{};
  std::int32_t intelligence{};
  std::int32_t agility{};
};

template <typename... Parts>
constexpr AttributeTotals SumAttributes(const Parts&... parts) {
  return {.strength = Battle::SaturateStat(
              (static_cast<std::int64_t>(parts.strength) + ...)),
          .intelligence = Battle::SaturateStat(
              (static_cast<std::int64_t>(parts.intelligence) + ...)),
          .agility = Battle::SaturateStat(
              (static_cast<std::int64_t>(parts.agility) + ...))};
}

constexpr void SetAttributes(LoadoutAttributes& attributes,
                             const AttributeTotals& totals) {
  attributes.base_strength = totals.strength;
  attributes.current_strength = totals.strength;
  attributes.base_intelligence = totals.intelligence;
  attributes.current_intelligence = totals.intelligence;
  attributes.base_agility = totals.agility;
  attributes.current_agility = totals.agility;
}

// Writes one class total to the baseline and both current rows.
constexpr void SetClass(ClassAffinityCurrent& current,
                        ClassAffinityBaseline& baseline, std::size_t index,
                        std::int16_t total) {
  current.classes[kEquipmentRow][index] = total;
  current.classes[kEffectiveRow][index] = total;
  baseline.classes[index] = total;
}

// Writes one affinity total to the baseline and both current rows and clears
// its modifier.
constexpr void SetAffinity(ClassAffinityCurrent& current,
                           ClassAffinityBaseline& baseline,
                           AffinityTotals& modifiers, std::size_t index,
                           std::int16_t total) {
  current.affinities[kEquipmentRow][index] = total;
  current.affinities[kEffectiveRow][index] = total;
  baseline.affinities[index] = static_cast<std::uint16_t>(total);
  modifiers[index] = 0;
}

// Class and affinity totals of a part and its three gems.
void SetGemmedClassAffinity(
    const EquipmentPart& part,
    const std::array<EquipmentPart, kWeaponGemCount>& gems,
    ClassAffinityCurrent& current, ClassAffinityBaseline& baseline,
    AffinityTotals& modifiers) {
  for (std::size_t i = 0; i < kClassCount; ++i) {
    SetClass(current, baseline, i,
             Total(part.classes[i], gems[0].classes[i], gems[1].classes[i],
                   gems[2].classes[i]));
  }
  for (std::size_t i = 0; i < kAffinityCount; ++i) {
    SetAffinity(current, baseline, modifiers, i,
                Total(part.affinities[i], gems[0].affinities[i],
                      gems[1].affinities[i], gems[2].affinities[i]));
  }
}
}  // namespace

// decomp: BATTLE.PRG vs_battle_applyWeaponStats
// (src/BATTLE/BATTLE.PRG/146C.c:624)
ItemsStatus BuildWeaponStatsFromParts(WeaponLoadout& target,
                                      const WeaponSpawnLoadout& source) {
  auto status = ItemsStatus::kOk;
  target.blade = source.blade;
  target.grip = source.grip;
  target.gems = source.gems;
  target.weapon_model_id =
      static_cast<std::uint8_t>(source.blade.weapon_model_id);
  target.drop_rate = source.drop_rate;
  target.inventory_item = source.inventory_item;
  target.blade.material = source.material;
  target.damage_type = source.blade.damage_type;
  target.action_type = source.blade.cost_type;
  if (const auto value = GripTypeValue(source.grip, target.damage_type)) {
    target.damage_type_value = *value;
  } else {
    target.damage_type_value = 0;
    status = ItemsStatus::kDamageTypeOutOfRange;
  }
  target.risk = source.blade.cost;
  target.recovery_delay = source.blade.recovery_delay;
  target.range = source.blade.range;
  target.current_dp = source.blade.current_dp;
  target.max_dp = source.blade.max_dp;
  target.current_pp = source.blade.current_pp;
  target.max_pp = source.blade.max_pp;
  const auto& gems = source.gems;
  SetAttributes(target.attributes, SumAttributes(source.blade, source.grip,
                                                 gems[0], gems[1], gems[2]));
  SetGemmedClassAffinity(source.blade, gems, target.class_affinity,
                         target.baseline, target.affinity_modifiers);
  target.name = source.name;
  return status;
}

// decomp: BATTLE.PRG vs_battle_applyShieldStats
// (src/BATTLE/BATTLE.PRG/146C.c:683)
void BuildShieldStatsFromParts(ShieldLoadout& target,
                               const ShieldSpawnLoadout& source) {
  target.base = source.base;
  target.gems = source.gems;
  target.weapon_model_id =
      static_cast<std::uint8_t>(source.base.weapon_model_id);
  target.drop_rate = source.drop_rate;
  target.inventory_item = source.inventory_item;
  target.base.material = source.material;
  for (std::size_t i = 0; i < kPartTypeSlots; ++i) {
    target.types[i] = static_cast<std::uint8_t>(source.base.types[i]);
  }
  target.current_dp = source.base.current_dp;
  target.max_dp = source.base.max_dp;
  target.current_pp = source.base.current_pp;
  target.max_pp = source.base.max_pp;
  const auto& gems = source.gems;
  SetAttributes(target.attributes,
                SumAttributes(source.base, gems[0], gems[1], gems[2]));
  SetGemmedClassAffinity(source.base, gems, target.class_affinity,
                         target.baseline, target.affinity_modifiers);
}

// decomp: BATTLE.PRG applyAccessoryStats (src/BATTLE/BATTLE.PRG/146C.c:734; was
// _applyAccessoryStats)
void BuildAccessoryStatsFromPart(AccessorySpawnLoadout& target,
                                 const AccessoryInit& source) {
  const auto& part = source.equipment;
  target.accessory = part;
  target.current_strength = part.strength;
  target.current_intelligence = part.intelligence;
  target.current_agility = part.agility;
  target.drop_rate = source.drop_rate;
  target.inventory_item = source.inventory_item;
  for (std::size_t i = 0; i < kPartTypeSlots; ++i) {
    target.types[i] = SignExtend<std::uint16_t>(part.types[i]);
  }
  for (std::size_t i = 0; i < kClassCount; ++i) {
    target.classes[i] = SignExtend<std::uint16_t>(part.classes[i]);
  }
  for (std::size_t i = 0; i < kAffinityCount; ++i) {
    target.affinities[i] = SignExtend<std::uint16_t>(part.affinities[i]);
  }
}

// decomp: BATTLE.PRG applyArmorStats (src/BATTLE/BATTLE.PRG/146C.c:759; was
// _applyArmorStats)
void BuildArmorStatsFromPart(ArmorLoadout& target, const ArmorInit& source) {
  const auto& part = source.equipment;
  target.armor = part;
  target.armor.material = source.material;
  target.current_dp = part.current_dp;
  target.max_dp = part.max_dp;
  SetAttributes(target.attributes, SumAttributes(part));
  target.inventory_item = source.inventory_item;
  for (std::size_t i = 0; i < kPartTypeSlots; ++i) {
    target.types[i] = SignExtend<std::uint16_t>(part.types[i]);
  }
  for (std::size_t i = 0; i < kClassCount; ++i) {
    SetClass(target.class_affinity, target.baseline, i, part.classes[i]);
  }
  for (std::size_t i = 0; i < kAffinityCount; ++i) {
    SetAffinity(target.class_affinity, target.baseline,
                target.affinity_modifiers, i, part.affinities[i]);
  }
  target.drop_rate = source.drop_rate;
  target.opaque99 = source.opaque32;
}

namespace {
using Result = std::expected<void, std::string>;

bool KindFits(Content::ItemKind kind, Content::ItemKind family) {
  return kind == family || (family == Content::ItemKind::kShield &&
                            kind >= Content::ItemKind::kShield &&
                            kind <= Content::ItemKind::kAccessory);
}

std::int8_t ImportSubId(const Content::ItemDefinition& definition) {
  if (!definition.legacy_id) return 0;
  const auto family = definition.kind >= Content::ItemKind::kShield &&
                              definition.kind <= Content::ItemKind::kAccessory
                          ? Content::ItemKind::kShield
                          : definition.kind;
  const auto range = std::ranges::find(Content::kItemKindRanges, family,
                                       &Content::ItemKindRange::kind);
  return static_cast<std::int8_t>(*definition.legacy_id - (range->first - 1));
}
}  // namespace

std::optional<Content::ItemKind> EquipmentKind(const EquipmentPart& part) {
  return part.definition.empty() && !part.kind
             ? Content::LegacyItemKind(part.id)
             : part.kind;
}

Result ReadEquipmentIdentity(EquipmentPart& target, std::string_view id,
                             Content::ItemKind family,
                             const Content::ItemCatalog& catalog) {
  const auto reference = catalog.Find(id);
  const auto* definition = reference ? catalog.Get(*reference) : nullptr;
  if (definition == nullptr) {
    return std::unexpected(
        std::format("unknown equipment definition '{}'", id));
  }
  if (definition->kind > Content::ItemKind::kGem ||
      !KindFits(definition->kind, family)) {
    return std::unexpected(
        std::format("equipment '{}' has the wrong kind", id));
  }
  target.definition = definition->id;
  target.kind = definition->kind;
  target.id = static_cast<std::uint16_t>(definition->legacy_id.value_or(0));
  target.sub_id = ImportSubId(*definition);
  target.inventory_item.reset();
  return {};
}

std::expected<std::string, std::string> EquipmentDefinition(
    const EquipmentPart& source, const Content::ItemCatalog& catalog,
    Content::ItemKind family) {
  const auto reference = source.definition.empty()
                             ? catalog.FindLegacy(source.id)
                             : catalog.Find(source.definition);
  const auto* definition = reference ? catalog.Get(*reference) : nullptr;
  if (definition == nullptr) {
    return std::unexpected(
        std::format("equipment '{}' (import {}) has no definition",
                    source.definition, source.id));
  }
  if (definition->kind > Content::ItemKind::kGem ||
      !KindFits(definition->kind, family)) {
    return std::unexpected("equipment definition has the wrong kind");
  }
  if (!source.definition.empty() || source.kind) {
    if (source.definition != definition->id ||
        source.kind != definition->kind) {
      return std::unexpected("equipment kind disagrees with its definition");
    }
    if (source.id != definition->legacy_id.value_or(0) ||
        source.sub_id != ImportSubId(*definition)) {
      return std::unexpected(
          "equipment import mapping disagrees with its definition");
    }
  }
  return definition->id;
}

namespace {
std::expected<std::uint8_t, std::string> MaterialNumber(
    std::string_view id, const Content::ItemCatalog& catalog) {
  const auto* material = catalog.Material(id);
  const auto appearance = material == nullptr
                              ? std::nullopt
                              : Content::MaterialAppearance(*material);
  if (!appearance) {
    return std::unexpected(std::format("unknown equipment material '{}'", id));
  }
  return *appearance;
}

std::expected<std::string, std::string> MaterialIdentity(
    const EquipmentPart& source, const Content::ItemCatalog& catalog) {
  if (source.material_id.empty()) {
    if (!source.definition.empty()) {
      return std::unexpected("native equipment material identity is missing");
    }
    if (source.material >= Content::kMaterialIds.size()) {
      return std::unexpected("equipment material has no definition");
    }
    return std::string(Content::kMaterialIds[source.material]);
  }
  const auto appearance = MaterialNumber(source.material_id, catalog);
  if (!appearance) return std::unexpected(appearance.error());
  if (*appearance != source.material) {
    return std::unexpected(
        "equipment material appearance disagrees with its definition");
  }
  return source.material_id;
}

// The durability, points and attributes every part record carries.
template <typename Record>
void ReadWornStats(EquipmentPart& target, const Record& source) {
  target.current_dp = source.durability.dp;
  target.max_dp = source.durability.max_dp;
  target.current_pp = source.durability.pp;
  target.max_pp = source.durability.max_pp;
}

template <typename Record>
void ReadAttributes(EquipmentPart& target, const Record& source) {
  target.strength = source.attributes.strength;
  target.intelligence = source.attributes.intelligence;
  target.agility = source.attributes.agility;
}

template <typename Record>
void ReadClassAffinity(EquipmentPart& target, const Record& source) {
  for (std::size_t i = 0; i < kClassCount; ++i) {
    target.classes[i] = source.classes[i];
  }
  for (std::size_t i = 0; i < kAffinityCount; ++i) {
    target.affinities[i] = source.affinities[i];
  }
}

template <typename Record>
void WriteWornStats(Record& target, const EquipmentPart& source) {
  target.durability = {source.current_dp, source.max_dp, source.current_pp,
                       source.max_pp};
}

template <typename Record>
void WriteAttributes(Record& target, const EquipmentPart& source) {
  target.attributes = {source.strength, source.intelligence, source.agility};
}

template <typename Record>
void WriteClassAffinity(Record& target, const EquipmentPart& source) {
  for (std::size_t i = 0; i < kClassCount; ++i) {
    target.classes[i] = source.classes[i];
  }
  for (std::size_t i = 0; i < kAffinityCount; ++i) {
    target.affinities[i] = source.affinities[i];
  }
}
}  // namespace

// decomp: BATTLE.PRG vs_battle_copyInventoryBladeStats
// (src/BATTLE/BATTLE.PRG/146C.c:796)
std::expected<void, std::string> ReadInventoryBladeStats(
    EquipmentPart& target, const BladeItem& source,
    const Content::ItemCatalog& catalog) {
  auto part = target;
  const auto identity = ReadEquipmentIdentity(
      part, source.definition, Content::ItemKind::kBlade, catalog);
  if (!identity) return identity;
  const auto material = MaterialNumber(source.material, catalog);
  if (!material) return std::unexpected(material.error());
  part.weapon_model_id = std::bit_cast<std::int8_t>(source.model);
  part.category = source.category;
  ReadWornStats(part, source);
  ReadAttributes(part, source);
  part.cost = source.cost;
  part.damage_type = source.damage_type;
  part.cost_type = source.cost_type;
  part.recovery_delay = source.recovery_delay;
  part.range = source.range;
  ReadClassAffinity(part, source);
  part.material = *material;
  part.material_id = source.material;
  target = std::move(part);
  return {};
}

// decomp: BATTLE.PRG vs_battle_copyInventoryGripStats
// (src/BATTLE/BATTLE.PRG/146C.c:832)
std::expected<void, std::string> ReadInventoryGripStats(
    EquipmentPart& target, const GripItem& source,
    const Content::ItemCatalog& catalog) {
  auto part = target;
  const auto identity = ReadEquipmentIdentity(
      part, source.definition, Content::ItemKind::kGrip, catalog);
  if (!identity) return identity;
  part.category = source.category;
  part.gem_slots = source.gem_capacity;
  ReadAttributes(part, source);
  part.types = source.types;
  target = std::move(part);
  return {};
}

// decomp: BATTLE.PRG vs_battle_copyInventoryArmorStats
// (src/BATTLE/BATTLE.PRG/146C.c:850)
std::expected<void, std::string> ReadInventoryArmorStats(
    EquipmentPart& target, const ArmorItem& source,
    const Content::ItemCatalog& catalog) {
  auto part = target;
  const auto identity = ReadEquipmentIdentity(
      part, source.definition, Content::ItemKind::kShield, catalog);
  if (!identity) return identity;
  const auto material = MaterialNumber(source.material, catalog);
  if (!material) return std::unexpected(material.error());
  part.weapon_model_id = std::bit_cast<std::int8_t>(source.model);
  part.category = source.category;
  ReadWornStats(part, source);
  part.gem_slots = source.gem_capacity;
  ReadAttributes(part, source);
  part.types = source.types;
  ReadClassAffinity(part, source);
  part.material = *material;
  part.material_id = source.material;
  target = std::move(part);
  return {};
}

// decomp: BATTLE.PRG vs_battle_copyInventoryGemStats
// (src/BATTLE/BATTLE.PRG/146C.c:886)
std::expected<void, std::string> ReadInventoryGemStats(
    EquipmentPart& target, const GemItem& source,
    const Content::ItemCatalog& catalog) {
  auto part = target;
  const auto identity = ReadEquipmentIdentity(part, source.definition,
                                              Content::ItemKind::kGem, catalog);
  if (!identity) return identity;
  part.gem_effects = source.effects;
  ReadAttributes(part, source);
  ReadClassAffinity(part, source);
  target = std::move(part);
  return {};
}

namespace {
template <typename Item, typename Read>
Result ReadOwnedPart(EquipmentPart& target, const InventoryModel& inventory,
                     std::optional<ItemHandle> handle, const Item* item,
                     Read read) {
  if (!handle || item == nullptr) {
    return std::unexpected("missing native equipment part");
  }
  const auto valid = inventory.Check(*handle);
  if (!valid) return valid;
  const auto copied = read(target, *item, inventory.Items());
  if (copied) target.inventory_item = *handle;
  return copied;
}

Result ReadOwnedGems(std::span<EquipmentPart> target, const GemSockets& sockets,
                     const InventoryModel& inventory) {
  if (target.size() != sockets.size()) {
    return std::unexpected("equipment gem storage has the wrong size");
  }
  for (std::size_t socket = 0; socket < sockets.size(); ++socket) {
    const auto& slot = sockets[socket];
    if (!slot) continue;
    const auto handle = inventory.HandleAt(InventoryTable::kGem, *slot);
    const auto read = ReadOwnedPart(target[socket], inventory, handle,
                                    handle ? inventory.Gem(*handle) : nullptr,
                                    ReadInventoryGemStats);
    if (!read) return read;
  }
  return {};
}
}  // namespace

// decomp: BATTLE.PRG vs_battle_applyWeapon (src/BATTLE/BATTLE.PRG/146C.c:907)
// The original assembled the parts in a high-end heap block; the parts here
// are a local record.
std::expected<void, std::string> LoadInventoryWeaponStats(
    WeaponLoadout& target, std::optional<ItemHandle> source,
    const InventoryModel& inventory) {
  WeaponSpawnLoadout parts{};
  if (source) {
    const auto valid = inventory.Check(*source);
    if (!valid) return valid;
    const auto* weapon = inventory.Weapon(*source);
    if (weapon == nullptr) {
      return std::unexpected("expected an inventory weapon");
    }
    const auto blade =
        inventory.HandleAt(InventoryTable::kBlade, weapon->blade);
    auto read = ReadOwnedPart(parts.blade, inventory, blade,
                              blade ? inventory.Blade(*blade) : nullptr,
                              ReadInventoryBladeStats);
    if (!read) return read;
    const auto grip = inventory.HandleAt(InventoryTable::kGrip, weapon->grip);
    read = ReadOwnedPart(parts.grip, inventory, grip,
                         grip ? inventory.Grip(*grip) : nullptr,
                         ReadInventoryGripStats);
    if (read) read = ReadOwnedGems(parts.gems, weapon->gems, inventory);
    if (!read) return read;
    parts.inventory_item = source;
    parts.material = parts.blade.material;
    parts.name = weapon->name;
  }
  auto loadout = target;
  const auto built = BuildWeaponStatsFromParts(loadout, parts);
  if (built != ItemsStatus::kOk) {
    return std::unexpected(std::string(Describe(built)));
  }
  target = std::move(loadout);
  return {};
}

// decomp: BATTLE.PRG vs_battle_applyShield (src/BATTLE/BATTLE.PRG/146C.c:945)
std::expected<void, std::string> LoadInventoryShieldStats(
    ShieldLoadout& target, std::optional<ItemHandle> source,
    const InventoryModel& inventory) {
  ShieldSpawnLoadout parts{};
  if (source) {
    const auto valid = inventory.Check(*source);
    if (!valid) return valid;
    const auto* shield = inventory.Shield(*source);
    if (shield == nullptr) {
      return std::unexpected("expected an inventory shield");
    }
    auto read = ReadOwnedPart(parts.base, inventory, source, &shield->base,
                              ReadInventoryArmorStats);
    if (read) read = ReadOwnedGems(parts.gems, shield->gems, inventory);
    if (!read) return read;
    parts.inventory_item = source;
    parts.material = parts.base.material;
  }
  auto loadout = target;
  BuildShieldStatsFromParts(loadout, parts);
  target = std::move(loadout);
  return {};
}

// decomp: BATTLE.PRG vs_battle_applyArmor (src/BATTLE/BATTLE.PRG/146C.c:971)
std::expected<void, std::string> LoadInventoryArmorStats(
    ArmorLoadout& target, std::optional<ItemHandle> source,
    const InventoryModel& inventory) {
  ArmorInit part{};
  if (source) {
    const auto read =
        ReadOwnedPart(part.equipment, inventory, source,
                      inventory.Armor(*source), ReadInventoryArmorStats);
    if (!read) return read;
    part.inventory_item = source;
    part.material = part.equipment.material;
  }
  auto loadout = target;
  BuildArmorStatsFromPart(loadout, part);
  target = std::move(loadout);
  return {};
}

// decomp: BATTLE.PRG vs_battle_applyAccessory
// (src/BATTLE/BATTLE.PRG/146C.c:988)
std::expected<void, std::string> LoadInventoryAccessoryStats(
    AccessorySpawnLoadout& target, std::optional<ItemHandle> source,
    const InventoryModel& inventory) {
  AccessoryInit part{};
  if (source) {
    const auto read =
        ReadOwnedPart(part.equipment, inventory, source,
                      inventory.Armor(*source), ReadInventoryArmorStats);
    if (!read) return read;
    if (EquipmentKind(part.equipment) != Content::ItemKind::kAccessory) {
      return std::unexpected("expected an inventory accessory");
    }
    part.inventory_item = source;
  }
  auto loadout = target;
  BuildAccessoryStatsFromPart(loadout, part);
  target = std::move(loadout);
  return {};
}

// decomp: BATTLE.PRG func_8006B214 (src/BATTLE/BATTLE.PRG/146C.c:1005)
void RemoveEquipmentBoostOnEquip(EquipStatusHost& host) {
  if ((host.AshleyStatuses() & kEquipmentBoostStatus) != 0) {
    host.QueueStatusLabels(kEquipmentBoostStatus);
    host.RemoveStatuses(kEquipmentBoostStatus);
  }
}

namespace {
// Ends the statuses of `mask` Ashley has: the labels take the statuses read
// before queueing them and the removal those read after.
void EndStatuses(EquipStatusHost& host, std::int32_t mask) {
  const auto ended = host.AshleyStatuses() & mask;
  if (ended != 0) {
    host.QueueStatusLabels(ended);
    host.RemoveStatuses(host.AshleyStatuses() & mask);
  }
}

Result SelectEquipped(InventoryModel& inventory, InventoryTable table,
                      std::optional<ItemHandle> selected) {
  if (selected) return inventory.SetEquipped(*selected, true);
  const auto current = [](const auto& entries) -> std::optional<std::uint16_t> {
    for (const auto& entry : entries) {
      if (entry.item.equipped) return entry.slot;
    }
    return std::nullopt;
  };
  const auto slot = table == InventoryTable::kWeapon
                        ? current(inventory.State().weapons)
                        : current(inventory.State().shields);
  if (!slot) return {};
  const auto handle = inventory.HandleAt(table, *slot);
  if (!handle) return std::unexpected("equipped inventory instance is missing");
  return inventory.SetEquipped(*handle, false);
}

Result SelectWorn(InventoryModel& inventory, std::uint8_t limb,
                  std::optional<ItemHandle> selected) {
  if (selected) return inventory.Wear(*selected, limb);
  for (const auto& entry : inventory.State().armor) {
    if (entry.item.worn_limb != limb) continue;
    const auto handle = inventory.HandleAt(InventoryTable::kArmor, entry.slot);
    if (!handle) return std::unexpected("worn inventory instance is missing");
    return inventory.Wear(*handle, kNotWorn);
  }
  return {};
}
}  // namespace

// decomp: BATTLE.PRG func_8006B270 (src/BATTLE/BATTLE.PRG/146C.c:1015)
void RemoveWeaponEnchantmentOnEquip(EquipStatusHost& host) {
  EndStatuses(host, kWeaponEnchantmentStatuses);
}

// decomp: BATTLE.PRG func_8006B2D4 (src/BATTLE/BATTLE.PRG/146C.c:1025)
void RemoveArmorEnchantmentOnEquip(EquipStatusHost& host) {
  EndStatuses(host, kArmorEnchantmentStatuses);
}

// decomp: BATTLE.PRG vs_battle_equipWeapon (src/BATTLE/BATTLE.PRG/146C.c:1035)
// The actor callback the original ran after loading (vs_battle_nop0) has no
// effect.
std::expected<void, std::string> EquipAshleyWeapon(
    AshleyWeaponState& ashley, std::optional<ItemHandle> weapon,
    InventoryModel& inventory, EquipStatusHost& host) {
  auto equipped = ashley;
  auto status = LoadInventoryWeaponStats(equipped.weapon, weapon, inventory);
  if (!status) return status;
  const auto range = WithActorReach(equipped.weapon.range, equipped.reach);
  if (!range) {
    return std::unexpected(
        "weapon range plus reach exceeds the targeting volume");
  }
  status = SelectEquipped(inventory, InventoryTable::kWeapon, weapon);
  if (!status) return status;
  if (!weapon) {
    equipped.equipped_weapon_category = kUnarmedWeaponCategory;
  } else {
    equipped.equipped_weapon_category = equipped.weapon.blade.category;
  }
  equipped.current_range = range->range;
  equipped.current_range_y = range->range_y;
  equipped.current_range_z = range->range_z;
  equipped.current_attack_shape_angle = range->AttackShapeAngle();
  equipped.current_attack_shape = 1;
  ashley = std::move(equipped);
  RemoveEquipmentBoostOnEquip(host);
  RemoveWeaponEnchantmentOnEquip(host);
  return status;
}

// decomp: BATTLE.PRG vs_battle_equipShield (src/BATTLE/BATTLE.PRG/146C.c:1060)
std::expected<void, std::string> EquipAshleyShield(
    ShieldLoadout& target, std::optional<ItemHandle> shield,
    InventoryModel& inventory, EquipStatusHost& host) {
  auto equipped = target;
  auto status = LoadInventoryShieldStats(equipped, shield, inventory);
  if (status) {
    status = SelectEquipped(inventory, InventoryTable::kShield, shield);
  }
  if (!status) return status;
  target = std::move(equipped);
  RemoveEquipmentBoostOnEquip(host);
  RemoveArmorEnchantmentOnEquip(host);
  return status;
}

// decomp: BATTLE.PRG vs_battle_equipArmor (src/BATTLE/BATTLE.PRG/146C.c:1068)
std::expected<void, std::string> EquipAshleyArmor(
    std::span<ArmorLoadout> limb_armor, std::int32_t body_part,
    std::optional<ItemHandle> armor, InventoryModel& inventory,
    EquipStatusHost& host) {
  if (body_part < 0 ||
      static_cast<std::size_t>(body_part) >= limb_armor.size()) {
    return std::unexpected(
        std::string(Describe(ItemsStatus::kBodyPartOutOfRange)));
  }
  if (body_part >= static_cast<std::int32_t>(kLimbCount)) {
    return std::unexpected(
        "armor placement is outside the carried equipment policy");
  }
  auto equipped = limb_armor[static_cast<std::size_t>(body_part)];
  auto loaded = LoadInventoryArmorStats(equipped, armor, inventory);
  if (loaded &&
      EquipmentKind(equipped.armor) == Content::ItemKind::kAccessory) {
    return std::unexpected("an accessory cannot be equipped as limb armor");
  }
  if (loaded) {
    loaded =
        SelectWorn(inventory, static_cast<std::uint8_t>(body_part + 1), armor);
  }
  if (!loaded) return loaded;
  limb_armor[static_cast<std::size_t>(body_part)] = std::move(equipped);
  RemoveEquipmentBoostOnEquip(host);
  RemoveArmorEnchantmentOnEquip(host);
  return {};
}

// decomp: BATTLE.PRG vs_battle_equipAccessory
// (src/BATTLE/BATTLE.PRG/146C.c:1076)
std::expected<void, std::string> EquipAshleyAccessory(
    AccessorySpawnLoadout& target, std::optional<ItemHandle> accessory,
    InventoryModel& inventory, EquipStatusHost& host) {
  auto equipped = target;
  auto loaded = LoadInventoryAccessoryStats(equipped, accessory, inventory);
  if (loaded) loaded = SelectWorn(inventory, kAccessoryWorn, accessory);
  if (!loaded) return loaded;
  target = std::move(equipped);
  RemoveEquipmentBoostOnEquip(host);
  RemoveArmorEnchantmentOnEquip(host);
  return {};
}

// decomp: BATTLE.PRG vs_battle_copyUiBladeStats
// (src/BATTLE/BATTLE.PRG/146C.c:1084)
std::expected<void, std::string> WriteInventoryBladeStats(
    BladeItem& target, const EquipmentPart& source,
    const Content::ItemCatalog& catalog) {
  const auto definition =
      EquipmentDefinition(source, catalog, Content::ItemKind::kBlade);
  if (!definition) return std::unexpected(definition.error());
  const auto material = MaterialIdentity(source, catalog);
  if (!material) return std::unexpected(material.error());
  auto item = target;
  item.definition = *definition;
  item.model = std::bit_cast<std::uint8_t>(source.weapon_model_id);
  item.category = source.category;
  WriteWornStats(item, source);
  WriteAttributes(item, source);
  item.cost = source.cost;
  item.damage_type = source.damage_type & kBladeDamageTypeMask;
  item.cost_type = source.cost_type & kBladeCostTypeMask;
  item.recovery_delay = source.recovery_delay;
  item.range = source.range;
  WriteClassAffinity(item, source);
  item.material = *material;
  target = std::move(item);
  return {};
}

// decomp: BATTLE.PRG vs_battle_copyUiGripStats
// (src/BATTLE/BATTLE.PRG/146C.c:1119)
std::expected<void, std::string> WriteInventoryGripStats(
    GripItem& target, const EquipmentPart& source,
    const Content::ItemCatalog& catalog) {
  const auto definition =
      EquipmentDefinition(source, catalog, Content::ItemKind::kGrip);
  if (!definition) return std::unexpected(definition.error());
  auto item = target;
  item.definition = *definition;
  item.category = source.category;
  item.gem_capacity = source.gem_slots;
  WriteAttributes(item, source);
  item.types = source.types;
  target = std::move(item);
  return {};
}

// decomp: BATTLE.PRG vs_battle_copyUiGemStats
// (src/BATTLE/BATTLE.PRG/146C.c:1136)
std::expected<void, std::string> WriteInventoryGemStats(
    GemItem& target, const EquipmentPart& source,
    const Content::ItemCatalog& catalog) {
  const auto definition =
      EquipmentDefinition(source, catalog, Content::ItemKind::kGem);
  if (!definition) return std::unexpected(definition.error());
  auto item = target;
  item.definition = *definition;
  item.effects = source.gem_effects;
  WriteAttributes(item, source);
  WriteClassAffinity(item, source);
  target = std::move(item);
  return {};
}

// decomp: BATTLE.PRG copyUiEquipmentStats
// (src/BATTLE/BATTLE.PRG/146C.c:1156; was vs_battle_copyUiEquipmentStats)
std::expected<void, std::string> WriteInventoryArmorStats(
    ArmorItem& target, const EquipmentPart& source,
    const Content::ItemCatalog& catalog) {
  const auto definition =
      EquipmentDefinition(source, catalog, Content::ItemKind::kShield);
  if (!definition) return std::unexpected(definition.error());
  const auto material = MaterialIdentity(source, catalog);
  if (!material) return std::unexpected(material.error());
  auto item = target;
  item.definition = *definition;
  item.model = std::bit_cast<std::uint8_t>(source.weapon_model_id);
  item.category = source.category;
  WriteWornStats(item, source);
  item.gem_capacity = source.gem_slots;
  WriteAttributes(item, source);
  item.types = source.types;
  WriteClassAffinity(item, source);
  item.material = *material;
  target = std::move(item);
  return {};
}

namespace {
template <typename Item, typename Write>
Result AppendPartUpdate(std::vector<ItemUpdate>& updates,
                        const InventoryModel& inventory,
                        std::optional<ItemHandle> handle, const Item* before,
                        const EquipmentPart& source, Write write) {
  if (!handle || before == nullptr) {
    return std::unexpected("missing native equipment part");
  }
  if (source.inventory_item != handle) {
    return std::unexpected(
        "loadout part belongs to a different inventory instance");
  }
  auto item = *before;
  const auto copied = write(item, source, inventory.Items());
  if (!copied) return copied;
  if (item.definition != before->definition) {
    return std::unexpected(
        "loadout definition belongs to a different inventory instance");
  }
  updates.push_back({*handle, std::move(item)});
  return {};
}

Result AppendGemUpdates(
    std::vector<ItemUpdate>& updates, const InventoryModel& inventory,
    const GemSockets& sockets,
    const std::array<EquipmentPart, kWeaponGemCount>& gems) {
  for (std::size_t socket = 0; socket < sockets.size(); ++socket) {
    const auto& slot = sockets[socket];
    if (!HasEquipment(gems[socket])) {
      if (slot || gems[socket].inventory_item) {
        return std::unexpected("inventory socket has no matching loadout gem");
      }
      continue;
    }
    if (!slot) return std::unexpected("loadout gem has no inventory socket");
    const auto handle = inventory.HandleAt(InventoryTable::kGem, *slot);
    const auto appended = AppendPartUpdate(
        updates, inventory, handle, handle ? inventory.Gem(*handle) : nullptr,
        gems[socket], WriteInventoryGemStats);
    if (!appended) return appended;
  }
  return {};
}
Result AppendWeaponUpdates(std::vector<ItemUpdate>& updates, ItemHandle target,
                           const WeaponLoadout& source,
                           const InventoryModel& inventory) {
  const auto valid = inventory.Check(target);
  if (!valid) return valid;
  const auto* weapon = inventory.Weapon(target);
  if (weapon == nullptr) return std::unexpected("expected an inventory weapon");
  if (source.inventory_item != target) {
    return std::unexpected(
        "weapon loadout belongs to a different inventory instance");
  }
  auto worn = source.blade;
  worn.current_dp = source.current_dp;
  worn.current_pp = source.current_pp;
  const auto blade = inventory.HandleAt(InventoryTable::kBlade, weapon->blade);
  auto stored = AppendPartUpdate(updates, inventory, blade,
                                 blade ? inventory.Blade(*blade) : nullptr,
                                 worn, WriteInventoryBladeStats);
  if (!stored) return stored;
  const auto grip = inventory.HandleAt(InventoryTable::kGrip, weapon->grip);
  stored = AppendPartUpdate(updates, inventory, grip,
                            grip ? inventory.Grip(*grip) : nullptr, source.grip,
                            WriteInventoryGripStats);
  if (stored) {
    stored = AppendGemUpdates(updates, inventory, weapon->gems, source.gems);
  }
  if (!stored) return stored;
  updates.push_back({target, source.name});
  return {};
}

Result AppendShieldUpdates(std::vector<ItemUpdate>& updates, ItemHandle target,
                           const ShieldLoadout& source,
                           const InventoryModel& inventory) {
  const auto valid = inventory.Check(target);
  if (!valid) return valid;
  const auto* shield = inventory.Shield(target);
  if (shield == nullptr) return std::unexpected("expected an inventory shield");
  if (source.inventory_item != target) {
    return std::unexpected(
        "shield loadout belongs to a different inventory instance");
  }
  auto worn = source.base;
  worn.current_dp = source.current_dp;
  worn.current_pp = source.current_pp;
  auto stored = AppendPartUpdate(updates, inventory, target, &shield->base,
                                 worn, WriteInventoryArmorStats);
  if (stored) {
    stored = AppendGemUpdates(updates, inventory, shield->gems, source.gems);
  }
  return stored;
}

Result AppendArmorUpdates(std::vector<ItemUpdate>& updates, ItemHandle target,
                          const ArmorLoadout& source,
                          const InventoryModel& inventory) {
  const auto valid = inventory.Check(target);
  if (!valid) return valid;
  const auto* armor = inventory.Armor(target);
  if (armor == nullptr) return std::unexpected("expected inventory armor");
  if (source.inventory_item != target ||
      source.armor.inventory_item != target) {
    return std::unexpected(
        "armor loadout belongs to a different inventory instance");
  }
  auto value = *armor;
  auto worn = source.armor;
  worn.current_dp = source.current_dp;
  auto stored = WriteInventoryArmorStats(value, worn, inventory.Items());
  if (stored && value.definition != armor->definition) {
    return std::unexpected(
        "armor definition belongs to a different inventory instance");
  }
  if (stored) updates.push_back({target, std::move(value)});
  return stored;
}

Result AppendAccessoryUpdates(std::vector<ItemUpdate>& updates,
                              ItemHandle target,
                              const AccessorySpawnLoadout& source,
                              const InventoryModel& inventory) {
  const auto valid = inventory.Check(target);
  if (!valid) return valid;
  const auto* accessory = inventory.Armor(target);
  if (accessory == nullptr) {
    return std::unexpected("expected an inventory accessory");
  }
  if (source.inventory_item != target ||
      source.accessory.inventory_item != target) {
    return std::unexpected(
        "accessory loadout belongs to a different inventory instance");
  }
  auto value = *accessory;
  auto stored =
      WriteInventoryArmorStats(value, source.accessory, inventory.Items());
  if (stored && value.definition != accessory->definition) {
    return std::unexpected(
        "accessory definition belongs to a different inventory instance");
  }
  if (stored) updates.push_back({target, std::move(value)});
  return stored;
}
}  // namespace

// decomp: BATTLE.PRG vs_battle_copyUiWeaponStats
// (src/BATTLE/BATTLE.PRG/146C.c:1191)
std::expected<void, std::string> StoreInventoryWeaponStats(
    ItemHandle target, WeaponLoadout& source, InventoryModel& inventory) {
  std::vector<ItemUpdate> updates;
  auto stored = AppendWeaponUpdates(updates, target, source, inventory);
  if (stored) stored = inventory.Update(updates);
  if (stored) {
    source.blade.current_dp = source.current_dp;
    source.blade.current_pp = source.current_pp;
  }
  return stored;
}

// decomp: BATTLE.PRG vs_battle_copyUiShieldStats
// (src/BATTLE/BATTLE.PRG/146C.c:1217)
std::expected<void, std::string> StoreInventoryShieldStats(
    ItemHandle target, ShieldLoadout& source, InventoryModel& inventory) {
  std::vector<ItemUpdate> updates;
  auto stored = AppendShieldUpdates(updates, target, source, inventory);
  if (stored) stored = inventory.Update(updates);
  if (stored) {
    source.base.current_dp = source.current_dp;
    source.base.current_pp = source.current_pp;
  }
  return stored;
}

// decomp: BATTLE.PRG vs_battle_copyUiArmorStats
// (src/BATTLE/BATTLE.PRG/146C.c:1236)
std::expected<void, std::string> StoreInventoryArmorStats(
    ItemHandle target, ArmorLoadout& source, InventoryModel& inventory) {
  std::vector<ItemUpdate> updates;
  auto stored = AppendArmorUpdates(updates, target, source, inventory);
  if (stored) stored = inventory.Update(updates);
  if (stored) source.armor.current_dp = source.current_dp;
  return stored;
}

// decomp: BATTLE.PRG vs_battle_copyUiAccessoryStats
// (src/BATTLE/BATTLE.PRG/146C.c:1244)
std::expected<void, std::string> StoreInventoryAccessoryStats(
    ItemHandle target, const AccessorySpawnLoadout& source,
    InventoryModel& inventory) {
  std::vector<ItemUpdate> updates;
  auto stored = AppendAccessoryUpdates(updates, target, source, inventory);
  if (stored) stored = inventory.Update(updates);
  return stored;
}

namespace Inventory {
// decomp: MAINMENU.PRG vs_mainMenu_initInventory
// (src/MENU/MAINMENU.PRG/C48.c:51)
std::expected<void, std::string> StoreEquippedStats(EquippedLoadouts& ashley,
                                                    InventoryModel& inventory) {
  std::vector<ItemUpdate> updates;
  const auto append = [&](const auto& source, auto collect,
                          const EquipmentPart& part) -> Result {
    if (!source.inventory_item) {
      if (HasEquipment(part)) {
        return std::unexpected("equipped loadout has no inventory instance");
      }
      return {};
    }
    return collect(updates, *source.inventory_item, source, inventory);
  };
  auto stored = append(ashley.weapon, AppendWeaponUpdates, ashley.weapon.blade);
  if (stored) {
    stored = append(ashley.shield, AppendShieldUpdates, ashley.shield.base);
  }
  for (const auto& limb : ashley.limb_armor) {
    if (!stored) return stored;
    stored = append(limb, AppendArmorUpdates, limb.armor);
  }
  if (stored) {
    stored = append(ashley.accessory, AppendAccessoryUpdates,
                    ashley.accessory.accessory);
  }
  if (stored) stored = inventory.Update(updates);
  if (!stored) return stored;
  ashley.weapon.blade.current_dp = ashley.weapon.current_dp;
  ashley.weapon.blade.current_pp = ashley.weapon.current_pp;
  ashley.shield.base.current_dp = ashley.shield.current_dp;
  ashley.shield.base.current_pp = ashley.shield.current_pp;
  for (auto& limb : ashley.limb_armor) limb.armor.current_dp = limb.current_dp;
  return {};
}
}  // namespace Inventory
}  // namespace VS::Items
