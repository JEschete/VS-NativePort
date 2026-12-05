#include "Items/ChestLoot.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "Content/RoomGameplay.hpp"
#include "Items/ItemRecords.hpp"

namespace VS::Items {
namespace {
static_assert(Content::kRoomLootClasses == kPartClassSlots);
static_assert(Content::kRoomLootAffinities == kPartAffinitySlots);
static_assert(Content::kRoomLootTypes == kPartTypeSlots);

template <typename To, typename From>
constexpr To Low(From value) {
  return static_cast<To>(value);
}

// Converts `from` into the first slots of `slots`; the rest stay empty.
template <typename From, typename To, std::size_t kSlots, typename Convert>
void Fill(const std::vector<From>& from, std::array<To, kSlots>& slots,
          Convert convert) {
  const std::span<const From> filled = from;
  std::ranges::transform(filled.first(std::min(filled.size(), kSlots)),
                         slots.begin(), convert);
}

template <std::size_t kCount>
std::array<std::int8_t, kCount> SignedBytes(
    const std::array<std::int32_t, kCount>& values) {
  std::array<std::int8_t, kCount> bytes{};
  std::ranges::transform(values, bytes.begin(), Low<std::int8_t, std::int32_t>);
  return bytes;
}

LootHeader Header(std::uint32_t difficulty_flags) {
  return {.difficulty_flags = Low<std::uint8_t>(difficulty_flags)};
}

InventoryBlade BladeRecord(const Content::RoomLootBlade& from) {
  InventoryBlade blade{
      .id = Low<std::uint8_t>(from.item),
      .sub_id = Low<std::uint8_t>(from.sub_id),
      .weapon_model_id = Low<std::uint8_t>(from.weapon_model),
      .category = Low<std::uint8_t>(from.category),
      .max_dp = Low<std::uint16_t>(from.max_dp),
      .max_pp = Low<std::uint16_t>(from.max_pp),
      .current_dp = Low<std::uint16_t>(from.dp),
      .current_pp = Low<std::uint16_t>(from.pp),
      .strength = Low<std::int8_t>(from.strength),
      .intelligence = Low<std::int8_t>(from.intelligence),
      .agility = Low<std::int8_t>(from.agility),
      .cost = Low<std::uint8_t>(from.cost),
      .recovery_delay = Low<std::uint16_t>(from.recovery_delay),
      .range = {.range = Low<std::uint8_t>(from.range),
                .range_y = Low<std::uint8_t>(from.range_y),
                .range_z = Low<std::uint8_t>(from.range_z)},
      .classes = SignedBytes(from.classes),
      .affinities = SignedBytes(from.affinities),
      .material = Low<std::uint16_t>(from.material),
      .assembled_weapon_index = Low<std::uint8_t>(from.assembled_weapon),
      .index = Low<std::uint8_t>(from.index)};
  blade.SetDamageType(Low<std::uint8_t>(from.damage_type));
  blade.SetCostType(Low<std::uint8_t>(from.cost_type));
  blade.range.SetAttackShape(Low<std::uint8_t>(from.attack_shape));
  blade.range.SetAttackShapeAngle(Low<std::uint8_t>(from.attack_angle));
  return blade;
}

InventoryGrip GripRecord(const Content::RoomLootGrip& from) {
  return {.id = Low<std::uint16_t>(from.item),
          .sub_id = Low<std::uint8_t>(from.sub_id),
          .category = Low<std::uint8_t>(from.category),
          .gem_slots = Low<std::uint8_t>(from.gem_slots),
          .strength = Low<std::int8_t>(from.strength),
          .intelligence = Low<std::int8_t>(from.intelligence),
          .agility = Low<std::int8_t>(from.agility),
          .types = SignedBytes(from.types),
          .assembled_weapon_index = Low<std::uint16_t>(from.assembled_weapon),
          .index = Low<std::uint16_t>(from.index)};
}

InventoryGem GemRecord(const Content::RoomLootGem& from) {
  return {.id = Low<std::uint16_t>(from.item),
          .sub_id = Low<std::uint8_t>(from.sub_id),
          .gem_effects = Low<std::uint8_t>(from.gem_effects),
          .strength = Low<std::int8_t>(from.strength),
          .intelligence = Low<std::int8_t>(from.intelligence),
          .agility = Low<std::int8_t>(from.agility),
          .classes = SignedBytes(from.classes),
          .affinities = SignedBytes(from.affinities),
          .set_item_index = Low<std::uint16_t>(from.set_item),
          .index = Low<std::int16_t>(from.index)};
}

InventoryArmor ArmorRecord(const Content::RoomLootArmor& from) {
  return {.id = Low<std::uint8_t>(from.item),
          .sub_id = Low<std::uint8_t>(from.sub_id),
          .weapon_model_id = Low<std::uint8_t>(from.weapon_model),
          .category = Low<std::uint8_t>(from.category),
          .max_dp = Low<std::uint16_t>(from.max_dp),
          .max_pp = Low<std::uint16_t>(from.max_pp),
          .current_dp = Low<std::uint16_t>(from.dp),
          .current_pp = Low<std::uint16_t>(from.pp),
          .gem_slots = Low<std::uint8_t>(from.gem_slots),
          .strength = Low<std::int8_t>(from.strength),
          .intelligence = Low<std::int8_t>(from.intelligence),
          .agility = Low<std::int8_t>(from.agility),
          .types = SignedBytes(from.types),
          .classes = SignedBytes(from.classes),
          .affinities = SignedBytes(from.affinities),
          .material = Low<std::uint16_t>(from.material),
          .limb = Low<std::uint8_t>(from.limb),
          .index = Low<std::uint8_t>(from.index)};
}

std::array<InventoryGem, kWeaponGemCount> Gems(
    const std::vector<std::optional<Content::RoomLootGem>>& from) {
  std::array<InventoryGem, kWeaponGemCount> gems{};
  Fill(from, gems, [](const std::optional<Content::RoomLootGem>& gem) {
    return gem ? GemRecord(*gem) : InventoryGem{};
  });
  return gems;
}

// A slot's header and record; an empty slot stays zero.
template <typename Looted, typename Record, typename Convert>
Looted Part(const std::optional<Content::RoomLootPart<Record>>& from,
            Convert convert) {
  if (!from) return {};
  return {Header(from->difficulty_flags), convert(from->record)};
}

LootedWeapon Weapon(const Content::RoomLootWeapon& from) {
  LootedWeapon weapon{.header = Header(from.difficulty_flags),
                      .blade = BladeRecord(from.blade),
                      .grip = GripRecord(from.grip),
                      .gems = Gems(from.gems)};
  Fill(from.name, weapon.name,
       [](std::uint8_t byte) { return static_cast<char>(byte); });
  return weapon;
}

LootedShield Shield(const Content::RoomLootShield& from) {
  return {.header = Header(from.difficulty_flags),
          .shield = ArmorRecord(from.shield),
          .gems = Gems(from.gems)};
}

LootedItem Item(const std::optional<Content::RoomLootItem>& from) {
  if (!from) return {};
  return {.item_id = Low<std::uint16_t>(from->item),
          .difficulty_flags = Low<std::uint8_t>(from->difficulty_flags),
          .count = Low<std::uint8_t>(from->count)};
}
}  // namespace

BattleLoot ChestLoot(const Content::RoomLoot& loot) {
  BattleLoot chest{};
  if (loot.weapon) chest.weapon = Weapon(*loot.weapon);
  chest.blade = Part<LootedBlade>(loot.blade, BladeRecord);
  chest.grip = Part<LootedGrip>(loot.grip, GripRecord);
  if (loot.shield) chest.shield = Shield(*loot.shield);
  Fill(loot.armor, chest.armor,
       [](const std::optional<Content::RoomLootPart<Content::RoomLootArmor>>&
              armor) { return Part<LootedArmor>(armor, ArmorRecord); });
  chest.accessory = Part<LootedArmor>(loot.accessory, ArmorRecord);
  chest.gem = Part<LootedGem>(loot.gem, GemRecord);
  Fill(loot.items, chest.misc, Item);
  return chest;
}
}  // namespace VS::Items
