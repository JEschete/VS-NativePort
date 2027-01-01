// Hand-maintained (tools/port/owned.csv).
#include "Items/InventoryLive.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

#include "Core/Diagnostics.hpp"
#include "Items/Inventory.hpp"
#include "Items/ItemRecordsLive.hpp"

namespace VS::Items {
namespace {
// decomp: vs_main_inventory (vs_main_inventory@SLUS_010.40)
// decomp: vs_main_inventoryIndices (vs_main_inventoryIndices@SLUS_010.40)
std::optional<InventoryModel> ownedInventory;
// decomp: vs_battle_miscItemInvoked (BATTLE/BATTLE.PRG
// src/BATTLE/BATTLE.PRG/battleUi.h:305): the misc stack slot the item menu last
// invoked; ConsumeMiscItem searches from it.
std::uint16_t invokedMiscSlot = 0;

using Live::WarnRefusal;

std::optional<ItemCategory> ToCategory(int category, const char* operation) {
  if (category < 0 ||
      static_cast<std::size_t>(category) >= kItemCategoryCount) {
    WarnRefusal(operation, ItemsStatus::kCategoryOutOfRange);
    return std::nullopt;
  }
  return static_cast<ItemCategory>(category);
}
}  // namespace

InventoryModel& LiveInventory() {
  if (!ownedInventory) {
    Core::Errorf("items", "the live inventory is not initialized");
    throw std::logic_error("the live inventory is not initialized");
  }
  return *ownedInventory;
}

std::optional<InventoryModel>& LiveInventoryOwner() noexcept {
  return ownedInventory;
}

void ReplaceLiveInventory(InventoryModel inventory) {
  if (!inventory.Policy().carried) {
    Core::Errorf("items", "the live inventory requires a carried policy");
    throw std::logic_error("the live inventory requires a carried policy");
  }
  ownedInventory = std::move(inventory);
  invokedMiscSlot = 0;
}

void ClearLiveInventoryOrder() {
  if (!ownedInventory) return;
  for (const auto table :
       {InventoryTable::kWeapon, InventoryTable::kShield,
        InventoryTable::kBlade, InventoryTable::kGrip, InventoryTable::kArmor,
        InventoryTable::kGem, InventoryTable::kMisc}) {
    const auto cleared = ownedInventory->SetOrder(table, {});
    if (!cleared) {
      Core::Errorf("items", "clear inventory order: %s",
                   cleared.error().c_str());
      throw std::logic_error(cleared.error());
    }
  }
}

std::uint16_t& LiveInvokedMiscSlot() noexcept { return invokedMiscSlot; }

// decomp: BATTLE.PRG itemIdIsInInventory
// (src/BATTLE/BATTLE.PRG/146C.c:9636; was vs_battle_itemIdIsInInventory)
int CountLiveInventoryItem(int id) {
  return id == 0 ? 1 : InventoryItemCount(id, LiveInventory());
}

// decomp: BATTLE.PRG decreaseMiscCount
// (src/BATTLE/BATTLE.PRG/5BF94.c:4020; was vs_battle_decreaseMiscCount)
int ConsumeLiveMiscItem(int id) {
  if (id == 0) return 1;
  const auto consumed = ConsumeMiscItem(id, invokedMiscSlot, LiveInventory());
  if (!consumed) {
    Core::Warnf("items", "ConsumeMiscItem refused: %s",
                consumed.error().c_str());
    return 0;
  }
  return *consumed ? 1 : 0;
}
}  // namespace VS::Items

namespace VS::Items::Inventory {
// decomp: MAINMENU.PRG vs_mainMenu_unequipWeapon
// (src/MENU/MAINMENU.PRG/2D10.c:1010)
void UnequipLiveWeapon() {
  auto* stats = Live::AshleyStats("UnequipWeapon");
  if (stats == nullptr) return;
  auto& actor = *VS::Battle::characterState;
  auto ashley = Live::ToAshleyWeapon(*stats, actor);
  Live::LiveEquipStatusHost host(
      *stats, [&] { Live::CommitAshleyWeapon(*stats, actor, ashley); });
  const auto status = UnequipWeapon(ashley, LiveInventory(), host);
  if (status) host.Finish();
  WarnRefusal("UnequipWeapon", status);
}

// decomp: MAINMENU.PRG vs_mainMenu_unequipShield
// (src/MENU/MAINMENU.PRG/2D10.c:1021)
void UnequipLiveShield() {
  auto* stats = Live::AshleyStats("UnequipShield");
  if (stats == nullptr) return;
  auto shield = stats->shield;
  Live::LiveEquipStatusHost host(*stats, [&] { stats->shield = shield; });
  const auto status = UnequipShield(shield, LiveInventory(), host);
  if (status) host.Finish();
  WarnRefusal("UnequipShield", status);
}

// decomp: MAINMENU.PRG vs_mainMenu_initItem
// (src/MENU/MAINMENU.PRG/2D10.c:1032)
void ClearLiveItemSlot(ItemHandle item) {
  WarnRefusal("ClearItemSlot", ClearItemSlot(item, LiveInventory()));
}

// decomp: MAINMENU.PRG vs_mainMenu_findItem
// (src/MENU/MAINMENU.PRG/2D10.c:1224)
int FindLiveDisplayPosition(int category, int slot) {
  const auto typed = ToCategory(category, "FindDisplayPosition");
  if (!typed) return 0;
  const auto table = TableForCategory(*typed);
  if (!table) {
    WarnRefusal("FindDisplayPosition", ItemsStatus::kCategoryOutOfRange);
    return 0;
  }
  if (slot < 0 || slot >= LiveInventory().Policy().Capacity(*table)) {
    WarnRefusal("FindDisplayPosition", ItemsStatus::kSlotOutOfRange);
    return 0;
  }
  return FindDisplayPosition(DisplayOrder(LiveInventory(), *typed),
                             static_cast<std::uint16_t>(slot));
}

// decomp: MAINMENU.PRG vs_mainMenu_rebuildInventory
// (src/MENU/MAINMENU.PRG/2D10.c:1256)
void RebuildLiveDisplayIndices(int category) {
  const auto typed = ToCategory(category, "RebuildDisplayIndices");
  if (!typed) return;
  if (!TableForCategory(*typed)) {
    WarnRefusal("RebuildDisplayIndices", ItemsStatus::kCategoryOutOfRange);
    return;
  }
  WarnRefusal("RebuildDisplayIndices",
              RebuildDisplayIndices(*typed, LiveInventory()));
}

// decomp: MAINMENU.PRG vs_mainMenu_getItemCount
// (src/MENU/MAINMENU.PRG/2D10.c:1309)
int CountLiveItems(int category, const InventoryModel* inventory) {
  const auto typed = ToCategory(category, "CountItems");
  if (!typed) return 0;
  return CountItems(*typed, inventory ? *inventory : LiveInventory());
}

// decomp: MAINMENU.PRG vs_mainMenu_getFirstEmptyItemSlot
// (src/MENU/MAINMENU.PRG/2D10.c:1323)
int FindLiveFirstEmptySlot(int category, const InventoryModel* inventory) {
  const auto typed = ToCategory(category, "FirstEmptySlot");
  if (!typed) return 0;
  return static_cast<int>(
      FirstEmptySlot(*typed, inventory ? *inventory : LiveInventory()));
}

// decomp: MAINMENU.PRG vs_mainMenu_copyItem
// (src/MENU/MAINMENU.PRG/2D10.c:1336)
std::expected<ItemHandle, std::string> CopyLiveItem(
    InventoryModel& target, ItemHandle item, const InventoryModel& source) {
  return CopyItem(target, item, source);
}

// decomp: MAINMENU.PRG vs_mainMenu_initInventory
// (src/MENU/MAINMENU.PRG/C48.c:51)
bool StoreLiveEquippedStats() {
  auto* stats = Live::AshleyStats("StoreEquippedStats");
  if (stats == nullptr) return false;
  if (stats->limbs.size() < kLimbCount) {
    WarnRefusal("StoreEquippedStats", ItemsStatus::kBodyPartOutOfRange);
    return false;
  }
  EquippedLoadouts loadouts{
      .weapon = stats->weapon,
      .shield = stats->shield,
      .limb_armor = {},
      .accessory = stats->accessory,
  };
  for (std::size_t limb = 0; limb < kLimbCount; ++limb) {
    loadouts.limb_armor[limb] = stats->limbs[limb].armor;
  }
  const auto status = StoreEquippedStats(loadouts, LiveInventory());
  if (status) {
    stats->weapon = loadouts.weapon;
    stats->shield = loadouts.shield;
    for (std::size_t limb = 0; limb < kLimbCount; ++limb) {
      stats->limbs[limb].armor = loadouts.limb_armor[limb];
    }
    stats->accessory = loadouts.accessory;
  }
  WarnRefusal("StoreEquippedStats", status);
  return status.has_value();
}
}  // namespace VS::Items::Inventory
