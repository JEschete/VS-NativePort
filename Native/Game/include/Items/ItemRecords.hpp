#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include "Items/ItemHandle.hpp"

namespace VS::Content {
enum class ActionCategoryPolicy : std::uint8_t;
enum class ItemKind : std::uint8_t;
}  // namespace VS::Content

// Native equipment values and combat loadouts, plus explicit legacy inventory
// import/export layouts. Loadouts own native identities and do not share the
// saved records' byte-layout or trivial-copy contract.
namespace VS::Items {
// Record extents.
inline constexpr std::size_t kNameBytes = 24;
inline constexpr std::size_t kPartTypeSlots = 4;
inline constexpr std::size_t kPartClassSlots = 8;
inline constexpr std::size_t kPartAffinitySlots = 8;
// The classes (human .. evil) and affinities (physical .. dark) the game uses
// of each eight-entry table.
inline constexpr std::size_t kClassCount = 6;
inline constexpr std::size_t kAffinityCount = 7;
inline constexpr std::size_t kWeaponGemCount = 3;
inline constexpr std::size_t kShieldGemSlots = 4;
inline constexpr std::size_t kLimbCount = 6;

// Rows of ClassAffinityCurrent: the totals with temporary modifiers applied,
// and the equipment's own totals.
inline constexpr std::size_t kEffectiveRow = 0;
inline constexpr std::size_t kEquipmentRow = 1;

// Inventory table extents, in ItemCategory order.
inline constexpr std::size_t kWeaponSlots = 8;
inline constexpr std::size_t kShieldSlots = 8;
inline constexpr std::size_t kBladeSlots = 16;
inline constexpr std::size_t kGripSlots = 16;
inline constexpr std::size_t kArmorSlots = 16;
inline constexpr std::size_t kGemSlots = 48;
inline constexpr std::size_t kMiscSlots = 64;

// The inventory and menu categories (MAINMENU.PRG item lists).
enum class ItemCategory : std::uint8_t {
  kWeapon,
  kBlade,
  kGrip,
  kShield,
  kArmor,
  kGem,
  kMisc,
  // The manage-equipment row; it has two list entries and no item table.
  kManage,
};
inline constexpr std::size_t kItemCategoryCount = 8;

// Slots per category; the menus list the inventory tables with these counts
// (MAINMENU.PRG vs_mainMenu_inventoryItemCapacities). The manage row lists two
// entries.
inline constexpr std::size_t kManageEntries = 2;
using CategoryCounts = std::array<std::uint8_t, kItemCategoryCount>;
inline constexpr CategoryCounts kCategoryCapacities{
    kWeaponSlots, kBladeSlots, kGripSlots, kShieldSlots,
    kArmorSlots,  kGemSlots,   kMiscSlots, kManageEntries,
};

// Why an operation refused (part of) its work. Every refused case is one the
// original would have resolved by reading or writing outside the records the
// operation was given.
enum class ItemsStatus : std::uint8_t {
  kOk,
  kDamageTypeOutOfRange,
  kPartReferenceOutOfRange,
  kBodyPartOutOfRange,
  kHitLimbOutOfRange,
  kHitIndexOutOfRange,
  kAffinityOutOfRange,
  kClassOutOfRange,
  kCategoryOutOfRange,
  kSlotOutOfRange,
  kDisplayEntryOutOfRange,
  kNoChests,
  kActorOutOfRange,
};

[[nodiscard]] constexpr std::string_view Describe(ItemsStatus status) {
  switch (status) {
    case ItemsStatus::kOk:
      return "ok";
    case ItemsStatus::kDamageTypeOutOfRange:
      return "blade damage type outside the grip's type tables";
    case ItemsStatus::kPartReferenceOutOfRange:
      return "part reference outside its inventory table";
    case ItemsStatus::kBodyPartOutOfRange:
      return "body part outside the limb table";
    case ItemsStatus::kHitLimbOutOfRange:
      return "hit limb outside the limb table";
    case ItemsStatus::kHitIndexOutOfRange:
      return "hit index outside the action's two hits";
    case ItemsStatus::kAffinityOutOfRange:
      return "affinity outside physical..dark";
    case ItemsStatus::kClassOutOfRange:
      return "class outside human..evil";
    case ItemsStatus::kCategoryOutOfRange:
      return "item category outside the inventory tables";
    case ItemsStatus::kSlotOutOfRange:
      return "slot outside its inventory table";
    case ItemsStatus::kDisplayEntryOutOfRange:
      return "display entry outside its inventory table";
    case ItemsStatus::kNoChests:
      return "room has no treasure chest";
    case ItemsStatus::kActorOutOfRange:
      return "actor outside the battle actor table";
  }
  return "unknown";
}

// Keeps the first refusal of a multi-part operation.
constexpr void KeepFirstRefusal(ItemsStatus& status, ItemsStatus next) {
  if (status == ItemsStatus::kOk) status = next;
}

// The game's random draws (SLUS_010.40 vs_main_getRand and
// vs_main_getRandSmoothed) that item rules consume.
class ItemRandom {
 public:
  ItemRandom() = default;
  ItemRandom(const ItemRandom&) = delete;
  ItemRandom& operator=(const ItemRandom&) = delete;
  ItemRandom(ItemRandom&&) = delete;
  ItemRandom& operator=(ItemRandom&&) = delete;
  virtual ~ItemRandom() = default;

  // A draw in [0, bound).
  [[nodiscard]] virtual std::int32_t NextBounded(std::int32_t bound) = 0;
  // The mean of twelve NextBounded(bound) draws.
  [[nodiscard]] virtual std::int32_t NextAveraged(std::int32_t bound) = 0;
};

// The record a 1-based part reference names: null for 0 ("none") and for a
// reference past the table.
template <typename Table>
[[nodiscard]] constexpr auto* ReferencedSlot(Table& table,
                                             std::uint32_t reference) {
  using Element = std::remove_reference_t<decltype(table[0])>;
  return reference >= 1 && reference <= table.size()
             ? &table[reference - 1]
             : static_cast<Element*>(nullptr);
}

// A weapon's reach: three ranges and the attack shape packed in the fourth
// byte (shape in bits 0-2, angle in bits 3-7).
// decomp: vs_battle_range_t (src/BATTLE/BATTLE.PRG/func_8006B57C_t.h:9)
inline constexpr std::uint8_t kAttackShapeBitsMask = 0x07;
inline constexpr int kAttackShapeAngleShift = 3;
struct WeaponRange {
  std::uint8_t range{};
  std::uint8_t range_y{};
  std::uint8_t range_z{};
  std::uint8_t shape_bits{};
  [[nodiscard]] constexpr std::uint8_t AttackShape() const {
    return static_cast<std::uint8_t>(shape_bits & kAttackShapeBitsMask);
  }
  [[nodiscard]] constexpr std::uint8_t AttackShapeAngle() const {
    return static_cast<std::uint8_t>(shape_bits >> kAttackShapeAngleShift);
  }
  constexpr void SetAttackShape(std::uint8_t shape) {
    shape_bits = static_cast<std::uint8_t>(
        (shape_bits & ~kAttackShapeBitsMask) | (shape & kAttackShapeBitsMask));
  }
  // The angle keeps its low five bits, as the five-bit field does.
  constexpr void SetAttackShapeAngle(std::uint8_t angle) {
    shape_bits = static_cast<std::uint8_t>((shape_bits & kAttackShapeBitsMask) |
                                           (angle << kAttackShapeAngleShift));
  }
  friend bool operator==(const WeaponRange&, const WeaponRange&) = default;
};

// The targeting volume takes byte extents; never wrap a combined axis.
[[nodiscard]] constexpr std::optional<WeaponRange> WithActorReach(
    WeaponRange range, std::uint8_t reach) {
  const int limit = UINT8_MAX - reach;
  if (range.range > limit || range.range_y > limit || range.range_z > limit) {
    return std::nullopt;
  }
  range.range += reach;
  range.range_y += reach;
  range.range_z += reach;
  return range;
}

using PartTypes = std::array<std::int8_t, kPartTypeSlots>;
using PartClasses = std::array<std::int8_t, kPartClassSlots>;
using PartAffinities = std::array<std::int8_t, kPartAffinitySlots>;
using ItemName = std::array<char, kNameBytes>;

// decomp: vs_battle_uiEquipment (src/BATTLE/BATTLE.PRG/146C.h:326): one blade,
// grip, gem, shield, armour or accessory as a loadout holds it.
struct EquipmentPart {
  // Original import mappings only. Zero means no mapping, not no equipment.
  std::uint16_t id{};
  std::int8_t sub_id{};
  std::int8_t weapon_model_id{};
  std::uint8_t category{};
  std::int32_t strength{};
  std::int32_t intelligence{};
  std::int32_t agility{};
  std::uint16_t current_dp{};
  std::uint16_t max_dp{};
  std::uint16_t current_pp{};
  std::uint16_t max_pp{};
  std::uint8_t damage_type{};
  std::uint8_t cost_type{};
  std::uint8_t cost{};
  std::uint8_t material{};
  std::uint16_t recovery_delay{};
  std::uint8_t gem_slots{};
  std::uint8_t gem_effects{};
  std::optional<ItemHandle> inventory_item{};
  WeaponRange range{};
  PartTypes types{};
  PartClasses classes{};
  PartAffinities affinities{};
  // Native identity is independent of the palette appearance in material.
  // Empty is reserved for values decoded from the original equipment layout.
  std::string material_id{};
  // Native parts bind both fields through their catalog; imported parts leave
  // them empty until resolved at a native boundary.
  std::string definition{};
  std::optional<Content::ItemKind> kind{};
  friend bool operator==(const EquipmentPart&, const EquipmentPart&) = default;
};

[[nodiscard]] constexpr bool HasEquipment(const EquipmentPart& part) {
  return !part.definition.empty() || part.kind.has_value() || part.id != 0;
}

// Imported parts have no semantic identity until they cross a catalog boundary.
[[nodiscard]] std::optional<Content::ItemKind> EquipmentKind(
    const EquipmentPart& part);

using ClassTotals = std::array<std::int16_t, kPartClassSlots>;
using AffinityTotals = std::array<std::int16_t, kPartAffinitySlots>;

struct ClassAffinityCurrent {
  std::array<ClassTotals, 2> classes{};
  std::array<AffinityTotals, 2> affinities{};
  friend bool operator==(const ClassAffinityCurrent&,
                         const ClassAffinityCurrent&) = default;
};

struct ClassAffinityBaseline {
  ClassTotals classes{};
  std::array<std::uint16_t, kPartAffinitySlots> affinities{};
  friend bool operator==(const ClassAffinityBaseline&,
                         const ClassAffinityBaseline&) = default;
};

// The strength, intelligence and agility a loadout carries: current values
// (after boosts) and equipment totals.
struct LoadoutAttributes {
  std::int32_t current_strength{};
  std::int32_t base_strength{};
  std::int32_t current_intelligence{};
  std::int32_t base_intelligence{};
  std::int32_t current_agility{};
  std::int32_t base_agility{};
  friend bool operator==(const LoadoutAttributes&,
                         const LoadoutAttributes&) = default;
};

// decomp: vs_battle_weaponInfo: an actor's assembled weapon.
struct WeaponLoadout {
  ItemName name{};
  EquipmentPart blade{};
  EquipmentPart grip{};
  std::array<EquipmentPart, kWeaponGemCount> gems{};
  std::uint8_t weapon_model_id{};
  std::uint8_t damage_type_value{};
  std::uint8_t risk{};
  std::uint16_t recovery_delay{};
  std::uint8_t drop_rate{};
  std::optional<ItemHandle> inventory_item{};
  std::uint8_t damage_type{};
  std::uint8_t action_type{};
  std::uint16_t current_pp{};
  std::uint16_t max_pp{};
  std::uint16_t current_dp{};
  std::uint16_t max_dp{};
  LoadoutAttributes attributes{};
  WeaponRange range{};
  ClassAffinityCurrent class_affinity{};
  AffinityTotals affinity_modifiers{};
  ClassAffinityBaseline baseline{};
  friend bool operator==(const WeaponLoadout&, const WeaponLoadout&) = default;
};

// decomp: vs_battle_shieldInfo. It starts with words the items code does not
// use.
inline constexpr std::size_t kShieldHeaderWords = 6;
struct ShieldLoadout {
  std::array<std::int32_t, kShieldHeaderWords> reserved0{};
  EquipmentPart base{};
  std::array<EquipmentPart, kWeaponGemCount> gems{};
  std::uint8_t weapon_model_id{};
  std::uint8_t drop_rate{};
  std::optional<ItemHandle> inventory_item{};
  std::uint8_t reserved_db{};
  std::uint16_t current_pp{};
  std::uint16_t max_pp{};
  std::uint16_t current_dp{};
  std::uint16_t max_dp{};
  LoadoutAttributes attributes{};
  std::array<std::uint8_t, kPartTypeSlots> types{};
  ClassAffinityCurrent class_affinity{};
  AffinityTotals affinity_modifiers{};
  ClassAffinityBaseline baseline{};
  friend bool operator==(const ShieldLoadout&, const ShieldLoadout&) = default;
};

// decomp: vs_battle_armorInfo: one limb's armour.
struct ArmorLoadout {
  EquipmentPart armor{};
  std::uint16_t current_dp{};
  std::uint16_t max_dp{};
  LoadoutAttributes attributes{};
  std::array<std::uint16_t, kPartTypeSlots> types{};
  ClassAffinityCurrent class_affinity{};
  AffinityTotals affinity_modifiers{};
  std::uint8_t drop_rate{};
  std::uint8_t opaque99{};
  std::optional<ItemHandle> inventory_item{};
  std::uint8_t reserved9b{};
  ClassAffinityBaseline baseline{};
  friend bool operator==(const ArmorLoadout&, const ArmorLoadout&) = default;
};

// decomp: vs_battle_accessoryInfo.
struct AccessorySpawnLoadout {
  EquipmentPart accessory{};
  std::int32_t current_strength{};
  std::int32_t current_intelligence{};
  std::int32_t current_agility{};
  std::uint8_t drop_rate{};
  std::optional<ItemHandle> inventory_item{};
  std::array<std::uint16_t, kPartTypeSlots> types{};
  std::array<std::uint16_t, kPartClassSlots> classes{};
  std::array<std::uint16_t, kPartAffinitySlots> affinities{};
  friend bool operator==(const AccessorySpawnLoadout&,
                         const AccessorySpawnLoadout&) = default;
};

// The part records an actor's weapon, shield, armour and accessory are built
// from (ZND enemy equipment, or the parts read from the inventory).
struct WeaponSpawnLoadout {
  EquipmentPart blade{};
  EquipmentPart grip{};
  std::array<EquipmentPart, kWeaponGemCount> gems{};
  std::uint8_t material{};
  std::uint8_t drop_rate{};
  std::optional<ItemHandle> inventory_item{};
  ItemName name{};
  bool operator==(const WeaponSpawnLoadout&) const = default;
};

struct ShieldSpawnLoadout {
  EquipmentPart base{};
  std::array<EquipmentPart, kWeaponGemCount> gems{};
  std::uint8_t material{};
  std::uint8_t drop_rate{};
  std::optional<ItemHandle> inventory_item{};
  bool operator==(const ShieldSpawnLoadout&) const = default;
};

// decomp: _armorIntermediate (src/BATTLE/BATTLE.PRG/146C.h:826)
struct ArmorInit {
  EquipmentPart equipment{};
  std::uint8_t material{};
  std::uint8_t drop_rate{};
  std::uint8_t opaque32{};
  std::optional<ItemHandle> inventory_item{};
  bool operator==(const ArmorInit&) const = default;
};

// decomp: _accessoryIntermediate (src/BATTLE/BATTLE.PRG/146C.h:834)
struct AccessoryInit {
  EquipmentPart equipment{};
  std::uint8_t drop_rate{};
  std::optional<ItemHandle> inventory_item{};
  std::uint8_t reserved32{};
  std::uint8_t reserved33{};
  bool operator==(const AccessoryInit&) const = default;
};

// Inventory records (decomp: vs_Inventory* in src/SLUS_010.40/inventory.h).
struct InventoryArmor {
  std::uint8_t id{};
  std::uint8_t sub_id{};
  std::uint8_t weapon_model_id{};
  std::uint8_t category{};
  std::uint16_t max_dp{};
  std::uint16_t max_pp{};
  std::uint16_t current_dp{};
  std::uint16_t current_pp{};
  std::uint8_t gem_slots{};
  std::int8_t strength{};
  std::int8_t intelligence{};
  std::int8_t agility{};
  PartTypes types{};
  PartClasses classes{};
  PartAffinities affinities{};
  std::uint16_t material{};
  std::uint8_t limb{};
  std::uint8_t index{};
  friend bool operator==(const InventoryArmor&,
                         const InventoryArmor&) = default;
};

// The blade's damage type (bits 0-1) and cost type (bits 2-4) share a byte
// with three bits (5-7, decomp unk10_5) the game never reads.
inline constexpr std::uint8_t kBladeDamageTypeMask = 0x3;
inline constexpr int kBladeCostTypeShift = 2;
inline constexpr std::uint8_t kBladeCostTypeMask = 0x7;
inline constexpr int kBladeReservedBitsShift = 5;
inline constexpr std::uint8_t kBladeReservedBitsMask = 0x7;

// `bits` with the `mask`-wide field at `shift` replaced by the low bits of
// `value`.
[[nodiscard]] constexpr std::uint8_t ReplaceBits(std::uint8_t bits,
                                                 std::uint8_t value, int shift,
                                                 std::uint8_t mask) {
  const auto field = static_cast<unsigned>(mask) << shift;
  return static_cast<std::uint8_t>((bits & ~field) | ((value & mask) << shift));
}

// decomp: vs_InventoryBlade (src/SLUS_010.40/inventory.h:36)
struct InventoryBlade {
  std::uint8_t id{};
  std::uint8_t sub_id{};
  std::uint8_t weapon_model_id{};
  std::uint8_t category{};
  std::uint16_t max_dp{};
  std::uint16_t max_pp{};
  std::uint16_t current_dp{};
  std::uint16_t current_pp{};
  std::int8_t strength{};
  std::int8_t intelligence{};
  std::int8_t agility{};
  std::uint8_t cost{};
  std::uint8_t type_bits{};
  std::uint8_t reserved11{};
  // decomp: unk12, which the equipment part's recovery delay (unk14) is
  // copied to and from (src/BATTLE/BATTLE.PRG/146C.c:815, 1103).
  std::uint16_t recovery_delay{};
  WeaponRange range{};
  PartClasses classes{};
  PartAffinities affinities{};
  std::uint16_t material{};
  std::uint8_t assembled_weapon_index{};
  std::uint8_t index{};
  [[nodiscard]] constexpr std::uint8_t DamageType() const {
    return type_bits & kBladeDamageTypeMask;
  }
  [[nodiscard]] constexpr std::uint8_t CostType() const {
    return (type_bits >> kBladeCostTypeShift) & kBladeCostTypeMask;
  }
  [[nodiscard]] constexpr std::uint8_t ReservedBits() const {
    return (type_bits >> kBladeReservedBitsShift) & kBladeReservedBitsMask;
  }
  // Each setter keeps the low bits of its value, as the bitfields do.
  constexpr void SetDamageType(std::uint8_t value) {
    type_bits = ReplaceBits(type_bits, value, 0, kBladeDamageTypeMask);
  }
  constexpr void SetCostType(std::uint8_t value) {
    type_bits =
        ReplaceBits(type_bits, value, kBladeCostTypeShift, kBladeCostTypeMask);
  }
  constexpr void SetReservedBits(std::uint8_t value) {
    type_bits = ReplaceBits(type_bits, value, kBladeReservedBitsShift,
                            kBladeReservedBitsMask);
  }
  friend bool operator==(const InventoryBlade&,
                         const InventoryBlade&) = default;
};

struct InventoryGem {
  std::uint16_t id{};
  std::uint8_t sub_id{};
  std::uint8_t reserved3{};
  std::uint8_t gem_effects{};
  std::int8_t strength{};
  std::int8_t intelligence{};
  std::int8_t agility{};
  PartClasses classes{};
  PartAffinities affinities{};
  std::uint16_t set_item_index{};
  std::int16_t index{};
  friend bool operator==(const InventoryGem&, const InventoryGem&) = default;
};

struct InventoryGrip {
  std::uint16_t id{};
  std::uint8_t sub_id{};
  std::uint8_t category{};
  std::uint8_t gem_slots{};
  std::int8_t strength{};
  std::int8_t intelligence{};
  std::int8_t agility{};
  PartTypes types{};
  std::uint16_t assembled_weapon_index{};
  std::uint16_t index{};
  friend bool operator==(const InventoryGrip&, const InventoryGrip&) = default;
};

struct InventoryMisc {
  std::uint16_t id{};
  std::uint8_t count{};
  std::uint8_t index{};
  friend bool operator==(const InventoryMisc&, const InventoryMisc&) = default;
};

// A gem set in a shield names its owner with kShieldGemFlag over the shield's
// 1-based slot; loading a shield masks its gem references with
// kShieldGemSlotMask.
// decomp: vs_gemTargets (src/SLUS_010.40/inventory.h:167)
inline constexpr std::uint8_t kShieldGemFlag = 0x80;
inline constexpr std::uint8_t kShieldGemSlotMask = 0x7F;

struct InventoryShield {
  std::uint8_t index{};
  std::uint8_t is_equipped{};
  std::int16_t reserved2{};
  InventoryArmor base{};
  std::array<std::uint8_t, kShieldGemSlots> gems{};
  friend bool operator==(const InventoryShield&,
                         const InventoryShield&) = default;
};

// Part references are 1-based slots of the inventory tables; 0 is "none".
struct InventoryWeapon {
  std::uint8_t index{};
  std::uint8_t blade{};
  std::uint8_t grip{};
  std::uint8_t is_equipped{};
  std::array<std::uint8_t, kShieldGemSlots> gems{};
  ItemName name{};
  friend bool operator==(const InventoryWeapon&,
                         const InventoryWeapon&) = default;
};

// Fixed-layout inventory for legacy saves and the built-in new-game template.
// decomp: vs_Inventory (src/SLUS_010.40/gameState.h:123)
struct InventoryContents {
  std::array<InventoryWeapon, kWeaponSlots> weapons{};
  std::array<InventoryShield, kShieldSlots> shields{};
  std::array<InventoryBlade, kBladeSlots> blades{};
  std::array<InventoryGrip, kGripSlots> grips{};
  std::array<InventoryArmor, kArmorSlots> armor{};
  std::array<InventoryGem, kGemSlots> gems{};
  std::array<InventoryMisc, kMiscSlots> misc{};
  friend bool operator==(const InventoryContents&,
                         const InventoryContents&) = default;
};

// Legacy save display order: per category, 1-based slots and 0 for an empty
// row. decomp: vs_InventoryIndices (src/SLUS_010.40/inventory.h:143)
struct InventoryIndices {
  std::array<std::uint8_t, kWeaponSlots> weapons{};
  std::array<std::uint8_t, kBladeSlots> blades{};
  std::array<std::uint8_t, kGripSlots> grips{};
  std::array<std::uint8_t, kShieldSlots> shields{};
  std::array<std::uint8_t, kArmorSlots> armor{};
  std::array<std::uint8_t, kGemSlots> gems{};
  std::array<std::uint8_t, kMiscSlots> misc{};
  friend bool operator==(const InventoryIndices&,
                         const InventoryIndices&) = default;
};

// Legacy storage save records, never the live chest owner or its UI ordering.
// decomp: vs_ContainerData, vs_ContainerIndices and vs_Container
// (src/SLUS_010.40/inventory.h:130, 128, 133)
inline constexpr std::size_t kContainerWeapons = 32;
inline constexpr std::size_t kContainerShields = 32;
inline constexpr std::size_t kContainerBlades = 64;
inline constexpr std::size_t kContainerGrips = 64;
inline constexpr std::size_t kContainerArmor = 64;
inline constexpr std::size_t kContainerGems = 192;
inline constexpr std::size_t kContainerMisc = 256;
inline constexpr std::size_t kContainerSections = 7;
struct ContainerData {
  std::array<InventoryWeapon, kContainerWeapons> weapons{};
  std::array<InventoryShield, kContainerShields> shields{};
  std::array<InventoryBlade, kContainerBlades> blades{};
  std::array<InventoryGrip, kContainerGrips> grips{};
  std::array<InventoryArmor, kContainerArmor> armor{};
  std::array<InventoryGem, kContainerGems> gems{};
  std::array<InventoryMisc, kContainerMisc> misc{};
  friend bool operator==(const ContainerData&, const ContainerData&) = default;
};

// An enemy's guaranteed drop and its random drop chance.
// decomp: UiMisc and UiMiscRand (src/BATTLE/BATTLE.PRG/uiEquipment.h:153, 157)
struct MiscItemStack {
  std::uint16_t id{};
  std::uint8_t count{};
  std::uint8_t reserved03{};
  friend bool operator==(const MiscItemStack&, const MiscItemStack&) = default;
};

struct MiscItemDrop {
  std::uint16_t id{};
  std::uint8_t drop_rate{};
  std::uint8_t reserved03{};
  friend bool operator==(const MiscItemDrop&, const MiscItemDrop&) = default;
};

inline constexpr std::uint32_t kLegacyDropChanceDenominator = 255;

struct DropChance {
  std::uint32_t numerator = 0;
  std::uint32_t denominator = kLegacyDropChanceDenominator;
  friend bool operator==(const DropChance&, const DropChance&) = default;
};

struct EquipmentDropChances {
  DropChance weapon{};
  DropChance shield{};
  DropChance accessory{};
  std::vector<DropChance> armor = std::vector<DropChance>(kLimbCount);
  friend bool operator==(const EquipmentDropChances&,
                         const EquipmentDropChances&) = default;
};

inline constexpr std::size_t kLootArmorSlots = 2;
inline constexpr std::size_t kLootItemSlots = 3;
// The two guaranteed drops fill item slots 0-1 and the random drop slot 2.
inline constexpr std::size_t kGuaranteedDropCount = 2;
inline constexpr std::size_t kRandomDropSlot = 2;

// What item rules read of a battle action (decomp: vs_action_t).
inline constexpr std::uint8_t kSpellActionType = 1;

struct ItemAction {
  std::uint8_t type{};
  Content::ActionCategoryPolicy category{};
  // The first hit's affinity, 1-based (physical .. dark); 0 for none.
  std::uint8_t first_hit_affinity{};
  [[nodiscard]] constexpr bool IsSpell() const {
    return type == kSpellActionType;
  }
};

// The equipment of an actor that is hit (decomp: vs_battle_actorStats).
struct DefenderLimb {
  std::int32_t max_hp{};
  // The limb's name, which also labels its armour's stat-change notices.
  std::uint8_t name_index{};
  ArmorLoadout armor{};
};

struct DefenderEquipment {
  ShieldLoadout shield{};
  std::vector<DefenderLimb> limbs = std::vector<DefenderLimb>(kLimbCount);
  // Whether the actor holds its weapon (and so its shield) up; empty when
  // the actor is not in the battle actor table.
  std::optional<bool> weapon_drawn{};
  // Stat-change notices are shown for Ashley's equipment only.
  bool shows_notices{};
};

// The byte sizes and field offsets the game stores these records with.
namespace layout {
inline constexpr std::size_t kWeaponRangeBytes = 0x4;
static_assert(sizeof(WeaponRange) == kWeaponRangeBytes);
inline constexpr std::size_t kClassAffinityCurrentBytes = 0x40;
static_assert(sizeof(ClassAffinityCurrent) == kClassAffinityCurrentBytes);
inline constexpr std::size_t kClassAffinityBaselineBytes = 0x20;
static_assert(sizeof(ClassAffinityBaseline) == kClassAffinityBaselineBytes);
inline constexpr std::size_t kInventoryArmorBytes = 0x28;
static_assert(sizeof(InventoryArmor) == kInventoryArmorBytes);
inline constexpr std::size_t kInventoryArmorTypesOffset = 0x10;
static_assert(offsetof(InventoryArmor, types) == kInventoryArmorTypesOffset);
inline constexpr std::size_t kInventoryArmorMaterialOffset = 0x24;
static_assert(offsetof(InventoryArmor, material) ==
              kInventoryArmorMaterialOffset);
inline constexpr std::size_t kInventoryBladeBytes = 0x2C;
static_assert(sizeof(InventoryBlade) == kInventoryBladeBytes);
inline constexpr std::size_t kInventoryBladeTypeBitsOffset = 0x10;
static_assert(offsetof(InventoryBlade, type_bits) ==
              kInventoryBladeTypeBitsOffset);
inline constexpr std::size_t kInventoryBladeRangeOffset = 0x14;
static_assert(offsetof(InventoryBlade, range) == kInventoryBladeRangeOffset);
inline constexpr std::size_t kInventoryBladeMaterialOffset = 0x28;
static_assert(offsetof(InventoryBlade, material) ==
              kInventoryBladeMaterialOffset);
inline constexpr std::size_t kInventoryGemBytes = 0x1C;
static_assert(sizeof(InventoryGem) == kInventoryGemBytes);
inline constexpr std::size_t kInventoryGemSetItemIndexOffset = 0x18;
static_assert(offsetof(InventoryGem, set_item_index) ==
              kInventoryGemSetItemIndexOffset);
inline constexpr std::size_t kInventoryGripBytes = 0x10;
static_assert(sizeof(InventoryGrip) == kInventoryGripBytes);
inline constexpr std::size_t kInventoryGripAssembledWeaponIndexOffset = 0xC;
static_assert(offsetof(InventoryGrip, assembled_weapon_index) ==
              kInventoryGripAssembledWeaponIndexOffset);
inline constexpr std::size_t kInventoryMiscBytes = 0x4;
static_assert(sizeof(InventoryMisc) == kInventoryMiscBytes);
inline constexpr std::size_t kInventoryShieldBytes = 0x30;
static_assert(sizeof(InventoryShield) == kInventoryShieldBytes);
inline constexpr std::size_t kInventoryShieldGemsOffset = 0x2C;
static_assert(offsetof(InventoryShield, gems) == kInventoryShieldGemsOffset);
inline constexpr std::size_t kInventoryWeaponBytes = 0x20;
static_assert(sizeof(InventoryWeapon) == kInventoryWeaponBytes);
inline constexpr std::size_t kInventoryContentsBytes = 0xF00;
static_assert(sizeof(InventoryContents) == kInventoryContentsBytes);
inline constexpr std::size_t kInventoryContentsShieldsOffset = 0x100;
static_assert(offsetof(InventoryContents, shields) ==
              kInventoryContentsShieldsOffset);
inline constexpr std::size_t kInventoryContentsBladesOffset = 0x280;
static_assert(offsetof(InventoryContents, blades) ==
              kInventoryContentsBladesOffset);
inline constexpr std::size_t kInventoryContentsGripsOffset = 0x540;
static_assert(offsetof(InventoryContents, grips) ==
              kInventoryContentsGripsOffset);
inline constexpr std::size_t kInventoryContentsArmorOffset = 0x640;
static_assert(offsetof(InventoryContents, armor) ==
              kInventoryContentsArmorOffset);
inline constexpr std::size_t kInventoryContentsGemsOffset = 0x8C0;
static_assert(offsetof(InventoryContents, gems) ==
              kInventoryContentsGemsOffset);
inline constexpr std::size_t kInventoryContentsMiscOffset = 0xE00;
static_assert(offsetof(InventoryContents, misc) ==
              kInventoryContentsMiscOffset);
inline constexpr std::size_t kInventoryIndicesBytes = 0xB0;
static_assert(sizeof(InventoryIndices) == kInventoryIndicesBytes);
inline constexpr std::size_t kContainerDataBytes = 0x3C00;
static_assert(sizeof(ContainerData) == kContainerDataBytes);
inline constexpr std::size_t kContainerDataBladesOffset = 0xA00;
static_assert(offsetof(ContainerData, blades) == kContainerDataBladesOffset);
inline constexpr std::size_t kContainerDataMiscOffset = 0x3800;
static_assert(offsetof(ContainerData, misc) == kContainerDataMiscOffset);
inline constexpr std::size_t kMiscItemStackBytes = 0x4;
static_assert(sizeof(MiscItemStack) == kMiscItemStackBytes);
inline constexpr std::size_t kMiscItemDropBytes = 0x4;
static_assert(sizeof(MiscItemDrop) == kMiscItemDropBytes);
inline constexpr std::size_t kLootedWeaponBytes = 0xAC;
inline constexpr std::size_t kLootedBladeBytes = 0x30;
inline constexpr std::size_t kLootedGripBytes = 0x14;
inline constexpr std::size_t kLootedShieldBytes = 0x80;
inline constexpr std::size_t kLootedArmorBytes = 0x2C;
inline constexpr std::size_t kLootedGemBytes = 0x20;
inline constexpr std::size_t kLootedItemBytes = 0x4;
inline constexpr std::size_t kBattleLootBytes = 0x220;
inline constexpr std::size_t kBattleLootShieldOffset = 0xF0;
inline constexpr std::size_t kBattleLootArmorOffset = 0x170;
inline constexpr std::size_t kBattleLootAccessoryOffset = 0x1C8;
inline constexpr std::size_t kBattleLootGemOffset = 0x1F4;
inline constexpr std::size_t kBattleLootMiscOffset = 0x214;
inline constexpr std::size_t kTreasureChestBytes = 0x234;
inline constexpr std::size_t kTreasureChestLootOffset = 0x14;
}  // namespace layout
}  // namespace VS::Items
