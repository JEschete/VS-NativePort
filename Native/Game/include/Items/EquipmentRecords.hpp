#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "Content/MaterialCatalog.hpp"
#include "Items/ItemRecords.hpp"

// ZND import records, separate from the native loadouts used in combat.
namespace VS::Items::records {
inline constexpr std::size_t kPartBytes = 0x30;
inline constexpr std::size_t kWeaponBytes = 0x10C;
inline constexpr std::size_t kShieldBytes = 0xC4;
inline constexpr std::size_t kArmorBytes = 0x34;
inline constexpr std::size_t kAccessoryBytes = 0x34;
struct Part {
  std::uint16_t id{};
  std::int8_t sub_id{};
  std::int8_t weapon_model_id{};
  std::uint8_t category{};
  std::int8_t strength{};
  std::int8_t intelligence{};
  std::int8_t agility{};
  std::uint16_t current_dp{};
  std::uint16_t max_dp{};
  std::uint16_t current_pp{};
  std::uint16_t max_pp{};
  std::uint8_t damage_type{};
  std::uint8_t cost_type{};
  std::uint8_t cost{};
  std::uint8_t material{};
  std::uint8_t recovery_delay{};
  std::uint8_t gem_slots{};
  std::uint8_t gem_effects{};
  std::uint8_t index{};
  WeaponRange range{};
  PartTypes types{};
  PartClasses classes{};
  PartAffinities affinities{};
};

struct Weapon {
  Part blade{};
  Part grip{};
  std::array<Part, kWeaponGemCount> gems{};
  std::uint8_t material{};
  std::uint8_t drop_rate{};
  std::int16_t index{};
  ItemName name{};
};

struct Shield {
  Part base{};
  std::array<Part, kWeaponGemCount> gems{};
  std::uint8_t material{};
  std::uint8_t drop_rate{};
  std::int16_t index{};
};

struct Armor {
  Part equipment{};
  std::uint8_t material{};
  std::uint8_t drop_rate{};
  std::uint8_t opaque32{};
  std::uint8_t index{};
};

struct Accessory {
  Part equipment{};
  std::uint8_t drop_rate{};
  std::uint8_t index{};
  std::uint8_t reserved32{};
  std::uint8_t reserved33{};
};

static_assert(sizeof(Part) == kPartBytes);
static_assert(sizeof(Weapon) == kWeaponBytes);
static_assert(sizeof(Shield) == kShieldBytes);
static_assert(sizeof(Armor) == kArmorBytes);
static_assert(sizeof(Accessory) == kAccessoryBytes);
static_assert(std::is_trivially_copyable_v<Weapon>);

[[nodiscard]] constexpr EquipmentPart Decode(const Part& source) {
  return {.id = source.id,
          .sub_id = source.sub_id,
          .weapon_model_id = source.weapon_model_id,
          .category = source.category,
          .strength = source.strength,
          .intelligence = source.intelligence,
          .agility = source.agility,
          .current_dp = source.current_dp,
          .max_dp = source.max_dp,
          .current_pp = source.current_pp,
          .max_pp = source.max_pp,
          .damage_type = source.damage_type,
          .cost_type = source.cost_type,
          .cost = source.cost,
          .material = source.material,
          .recovery_delay = source.recovery_delay,
          .gem_slots = source.gem_slots,
          .gem_effects = source.gem_effects,
          .range = source.range,
          .types = source.types,
          .classes = source.classes,
          .affinities = source.affinities};
}

[[nodiscard]] constexpr WeaponSpawnLoadout Decode(const Weapon& source) {
  WeaponSpawnLoadout target{.blade = Decode(source.blade),
                            .grip = Decode(source.grip),
                            .material = source.material,
                            .drop_rate = source.drop_rate,
                            .name = source.name};
  if (source.blade.id != 0) {
    target.blade.material_id = Content::kMaterialIds.at(source.material);
  }
  for (std::size_t gem = 0; gem < source.gems.size(); ++gem) {
    target.gems[gem] = Decode(source.gems[gem]);
  }
  return target;
}

[[nodiscard]] constexpr ShieldSpawnLoadout Decode(const Shield& source) {
  ShieldSpawnLoadout target{.base = Decode(source.base),
                            .material = source.material,
                            .drop_rate = source.drop_rate};
  if (source.base.id != 0) {
    target.base.material_id = Content::kMaterialIds.at(source.material);
  }
  for (std::size_t gem = 0; gem < source.gems.size(); ++gem) {
    target.gems[gem] = Decode(source.gems[gem]);
  }
  return target;
}

[[nodiscard]] constexpr ArmorInit Decode(const Armor& source) {
  ArmorInit target{.equipment = Decode(source.equipment),
                   .material = source.material,
                   .drop_rate = source.drop_rate,
                   .opaque32 = source.opaque32};
  if (source.equipment.id != 0) {
    target.equipment.material_id = Content::kMaterialIds.at(source.material);
  }
  return target;
}

[[nodiscard]] constexpr AccessoryInit Decode(const Accessory& source) {
  AccessoryInit target{.equipment = Decode(source.equipment),
                       .drop_rate = source.drop_rate,
                       .reserved32 = source.reserved32,
                       .reserved33 = source.reserved33};
  if (source.equipment.id != 0) {
    target.equipment.material_id =
        Content::kMaterialIds.at(source.equipment.material);
  }
  return target;
}
}  // namespace VS::Items::records
