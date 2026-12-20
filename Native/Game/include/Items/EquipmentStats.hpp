#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>

#include "Items/InventoryModel.hpp"
#include "Items/ItemRecords.hpp"

// Equipment statistics: building an actor's weapon, shield, armour and
// accessory loadouts from native parts, transferring values through checked
// inventory handles, and equipping Ashley. EquipStatusHost applies the
// status effects that a successful equipment change clears.
namespace VS::Items {
// Bind a native identity and its optional import mapping, leaving the part
// unchanged on refusal. The shield family also accepts worn armour/accessories.
[[nodiscard]] std::expected<void, std::string> ReadEquipmentIdentity(
    EquipmentPart& target, std::string_view id, Content::ItemKind family,
    const Content::ItemCatalog& catalog);
// Validate owned identity/kind/import mappings, or resolve an imported part.
[[nodiscard]] std::expected<std::string, std::string> EquipmentDefinition(
    const EquipmentPart& source, const Content::ItemCatalog& catalog,
    Content::ItemKind family);

// Builds a weapon loadout from its blade, grip and gems. A blade damage type
// past the grip's type, class and affinity tables leaves damage_type_value 0
// and returns kDamageTypeOutOfRange.
[[nodiscard]] ItemsStatus BuildWeaponStatsFromParts(
    WeaponLoadout& target, const WeaponSpawnLoadout& source);
void BuildShieldStatsFromParts(ShieldLoadout& target,
                               const ShieldSpawnLoadout& source);
void BuildAccessoryStatsFromPart(AccessorySpawnLoadout& target,
                                 const AccessoryInit& source);
void BuildArmorStatsFromPart(ArmorLoadout& target, const ArmorInit& source);

[[nodiscard]] std::expected<void, std::string> ReadInventoryBladeStats(
    EquipmentPart& target, const BladeItem& source,
    const Content::ItemCatalog& catalog);
[[nodiscard]] std::expected<void, std::string> ReadInventoryGripStats(
    EquipmentPart& target, const GripItem& source,
    const Content::ItemCatalog& catalog);
[[nodiscard]] std::expected<void, std::string> ReadInventoryArmorStats(
    EquipmentPart& target, const ArmorItem& source,
    const Content::ItemCatalog& catalog);
[[nodiscard]] std::expected<void, std::string> ReadInventoryGemStats(
    EquipmentPart& target, const GemItem& source,
    const Content::ItemCatalog& catalog);

// Rebuild from checked instance handles. No handle builds an empty loadout;
// invalid references leave the destination unchanged.
[[nodiscard]] std::expected<void, std::string> LoadInventoryWeaponStats(
    WeaponLoadout& target, std::optional<ItemHandle> source,
    const InventoryModel& inventory);
[[nodiscard]] std::expected<void, std::string> LoadInventoryShieldStats(
    ShieldLoadout& target, std::optional<ItemHandle> source,
    const InventoryModel& inventory);
[[nodiscard]] std::expected<void, std::string> LoadInventoryArmorStats(
    ArmorLoadout& target, std::optional<ItemHandle> source,
    const InventoryModel& inventory);
[[nodiscard]] std::expected<void, std::string> LoadInventoryAccessoryStats(
    AccessorySpawnLoadout& target, std::optional<ItemHandle> source,
    const InventoryModel& inventory);

// Ashley's status effects that a change of equipment ends.
class EquipStatusHost {
 public:
  EquipStatusHost() = default;
  EquipStatusHost(const EquipStatusHost&) = delete;
  EquipStatusHost& operator=(const EquipStatusHost&) = delete;
  EquipStatusHost(EquipStatusHost&&) = delete;
  EquipStatusHost& operator=(EquipStatusHost&&) = delete;
  virtual ~EquipStatusHost() = default;

  // The equip functions call the host after they have written the new
  // equipment: a host that keeps statuses next to the equipment applies the
  // equipment before it answers or removes anything.
  [[nodiscard]] virtual std::int32_t AshleyStatuses() = 0;
  // Queues the "status ended" labels for `statuses` over Ashley.
  virtual void QueueStatusLabels(std::int32_t statuses) = 0;
  virtual void RemoveStatuses(std::int32_t statuses) = 0;
};

// Status masks that equipping ends.
inline constexpr std::int32_t kEquipmentBoostStatus = 0x100000;
inline constexpr std::int32_t kWeaponEnchantmentStatuses = 0x01E00000;
inline constexpr std::int32_t kArmorEnchantmentStatuses = 0x1E000000;

void RemoveEquipmentBoostOnEquip(EquipStatusHost& host);
void RemoveWeaponEnchantmentOnEquip(EquipStatusHost& host);
void RemoveArmorEnchantmentOnEquip(EquipStatusHost& host);

// Ashley's weapon and the reach fields equipping it derives.
struct AshleyWeaponState {
  WeaponLoadout weapon{};
  // Ashley's 5-bit reach bonus.
  std::uint8_t reach{};
  std::uint8_t equipped_weapon_category{};
  std::uint8_t current_range{};
  std::uint8_t current_range_y{};
  std::uint8_t current_range_z{};
  std::uint8_t current_attack_shape{};
  std::uint8_t current_attack_shape_angle{};
};

// Weapon category of an unarmed actor.
inline constexpr std::uint8_t kUnarmedWeaponCategory = 10;

// Publish equipment and inventory placement before ending its status effects.
[[nodiscard]] std::expected<void, std::string> EquipAshleyWeapon(
    AshleyWeaponState& ashley, std::optional<ItemHandle> weapon,
    InventoryModel& inventory, EquipStatusHost& host);
[[nodiscard]] std::expected<void, std::string> EquipAshleyShield(
    ShieldLoadout& target, std::optional<ItemHandle> shield,
    InventoryModel& inventory, EquipStatusHost& host);
// `limb_armor` holds each limb's armour; a body part outside it changes
// nothing and returns kBodyPartOutOfRange.
[[nodiscard]] std::expected<void, std::string> EquipAshleyArmor(
    std::span<ArmorLoadout> limb_armor, std::int32_t body_part,
    std::optional<ItemHandle> armor, InventoryModel& inventory,
    EquipStatusHost& host);
[[nodiscard]] std::expected<void, std::string> EquipAshleyAccessory(
    AccessorySpawnLoadout& target, std::optional<ItemHandle> accessory,
    InventoryModel& inventory, EquipStatusHost& host);

// Project a loadout part into a native item value before model validation.
[[nodiscard]] std::expected<void, std::string> WriteInventoryBladeStats(
    BladeItem& target, const EquipmentPart& source,
    const Content::ItemCatalog& catalog);
[[nodiscard]] std::expected<void, std::string> WriteInventoryGripStats(
    GripItem& target, const EquipmentPart& source,
    const Content::ItemCatalog& catalog);
[[nodiscard]] std::expected<void, std::string> WriteInventoryGemStats(
    GemItem& target, const EquipmentPart& source,
    const Content::ItemCatalog& catalog);
[[nodiscard]] std::expected<void, std::string> WriteInventoryArmorStats(
    ArmorItem& target, const EquipmentPart& source,
    const Content::ItemCatalog& catalog);

// Store mutable loadout values atomically, retaining native item identities.
[[nodiscard]] std::expected<void, std::string> StoreInventoryWeaponStats(
    ItemHandle target, WeaponLoadout& source, InventoryModel& inventory);
[[nodiscard]] std::expected<void, std::string> StoreInventoryShieldStats(
    ItemHandle target, ShieldLoadout& source, InventoryModel& inventory);
[[nodiscard]] std::expected<void, std::string> StoreInventoryArmorStats(
    ItemHandle target, ArmorLoadout& source, InventoryModel& inventory);
[[nodiscard]] std::expected<void, std::string> StoreInventoryAccessoryStats(
    ItemHandle target, const AccessorySpawnLoadout& source,
    InventoryModel& inventory);
}  // namespace VS::Items
