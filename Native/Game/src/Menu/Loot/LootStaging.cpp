#include "Menu/Loot/LootStaging.hpp"

#include <utility>

#include "Items/Inventory.hpp"

namespace VS::Menu::Loot {

// decomp: MENU/MENUB.PRG copyBladeToInventory
// (src/MENU/MENUB.PRG/260.c:715-733; was _copyBladeToInventory); MIPS
// 0x80107c54-0x80107ce7.
StagedItem StageBlade(const Items::BladeItem& blade,
                      Items::InventoryModel& inventory) {
  return inventory.Add(blade);
}

// decomp: MENU/MENUB.PRG copyGripToInventory (src/MENU/MENUB.PRG/260.c:742-760;
// was _copyGripToInventory); MIPS 0x80107ce8-0x80107d7b.
StagedItem StageGrip(const Items::GripItem& grip,
                     Items::InventoryModel& inventory) {
  return inventory.Add(grip);
}

// decomp: MENU/MENUB.PRG copyGemToInventory (src/MENU/MENUB.PRG/260.c:769-787;
// was _copyGemToInventory); MIPS 0x80107d7c-0x80107e0f.
StagedItem StageGem(const Items::GemItem& gem,
                    Items::InventoryModel& inventory) {
  return inventory.Add(gem);
}

// decomp: MENU/MENUB.PRG copyWeaponToInventory
// (src/MENU/MENUB.PRG/260.c:795-823; was _copyWeaponToInventory); MIPS
// 0x80107e10-0x80107f1b.
StagedItem StageWeapon(const Items::LootedWeapon& weapon,
                       Items::InventoryModel& inventory) {
  return inventory.Deliver(Items::WeaponDelivery{.blade = weapon.blade,
                                                 .grip = weapon.grip,
                                                 .gems = weapon.gems,
                                                 .name = weapon.name});
}

// decomp: MENU/MENUB.PRG copyArmorToInventory
// (src/MENU/MENUB.PRG/260.c:830-847; was _copyArmorToInventory); MIPS
// 0x80107f1c-0x80107f9b.
StagedItem StageArmor(const Items::ArmorItem& armor,
                      Items::InventoryModel& inventory) {
  auto item = armor;
  item.worn_limb = Items::kNotWorn;
  return inventory.Add(std::move(item));
}

// decomp: MENU/MENUB.PRG copyShieldToInventory
// (src/MENU/MENUB.PRG/260.c:855-882; was _copyShieldToInventory); MIPS
// 0x80107f9c-0x8010808b.
StagedItem StageShield(const Items::LootedShield& shield,
                       Items::InventoryModel& inventory) {
  auto base = shield.shield;
  base.worn_limb = Items::kNotWorn;
  return inventory.Deliver(
      Items::ShieldDelivery{.base = std::move(base), .gems = shield.gems});
}

// decomp: MENU/MENUB.PRG copyMiscToInventory (src/MENU/MENUB.PRG/260.c:889-905;
// was _copyMiscToInventory); MIPS 0x8010808c-0x801080ef.
StagedItem StageMiscItem(const Items::LootedItem& item,
                         Items::InventoryModel& inventory) {
  return inventory.Add(item.item);
}

Items::InventoryModel::Result<void> CanClaimStagedItem(
    const Items::InventoryModel& target, Items::ItemHandle item,
    const Items::InventoryModel& staged) {
  if (&target == &staged) {
    return std::unexpected("source and target are the same inventory");
  }
  const auto parent = staged.Parent(item);
  if (!parent) return std::unexpected(parent.error());
  if (*parent) return std::unexpected("loot component is still attached");
  return Items::Inventory::CanCopyItem(target, item, staged);
}

StagedItem ClaimStagedItem(Items::InventoryModel& target,
                           Items::ItemHandle item,
                           Items::InventoryModel& staged) {
  return target.TransferFrom(staged, item);
}
}  // namespace VS::Menu::Loot
