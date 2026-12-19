#include "Items/ContainerTransfersLive.hpp"

#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include "Battle/AbilityState.hpp"
#include "Battle/Actor.hpp"
#include "Core/Diagnostics.hpp"
#include "Items/ContainerIndexingLive.hpp"
#include "Items/InventoryLive.hpp"
#include "Menu/Container/ItemView.hpp"
#include "Menu/Container/Storage.hpp"
#include "Menu/Framework/EquipmentDetailsLiveState.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"

namespace VS::Items {
namespace {
[[noreturn]] void Refuse(std::string_view reason) {
  VS::Core::Errorf("items.container", "Container transfer refused: %.*s",
                   static_cast<int>(reason.size()), reason.data());
  std::abort();
}

VS::Menu::container::InventoryStorage& Storage() {
  auto* const storage = VS::Menu::Framework::SessionContainer().storage;
  if (storage == nullptr) Refuse("missing inventory-storage owner");
  return *storage;
}

void RebindAshley(const InventoryModel& previous) {
  auto* const actor = VS::Battle::characterState;
  if (actor == nullptr || actor->stats == nullptr) return;
  const auto rebind = [&](std::optional<ItemHandle>& item) {
    if (!item) return;
    if (!previous.Check(*item)) {
      Refuse("equipped equipment does not belong to the previous inventory");
    }
    item = LiveInventory().HandleAt(item->table, item->slot);
    if (!item) Refuse("container commit removed equipped equipment");
  };
  auto& stats = *actor->stats;
  rebind(stats.weapon.inventory_item);
  rebind(stats.weapon.blade.inventory_item);
  rebind(stats.weapon.grip.inventory_item);
  for (auto& gem : stats.weapon.gems) rebind(gem.inventory_item);
  rebind(stats.shield.inventory_item);
  rebind(stats.shield.base.inventory_item);
  for (auto& gem : stats.shield.gems) rebind(gem.inventory_item);
  for (auto& limb : stats.limbs) {
    rebind(limb.armor.inventory_item);
    rebind(limb.armor.armor.inventory_item);
  }
  rebind(stats.accessory.inventory_item);
  rebind(stats.accessory.accessory.inventory_item);
}

class LiveBag final : public GadgetBagWorld {
 public:
  ContainerStorage& Bag() override { return Storage().gadget_bag; }
  InventoryModel& Carried() override { return LiveInventory(); }
  void ReplaceCarried(InventoryModel inventory) override {
    auto& storage = Storage();
    auto previous = std::move(LiveInventory());
    VS::Menu::Framework::SessionShownItems().Clear();
    ReplaceLiveInventory(std::move(inventory));
    RebindAshley(previous);
    if (!storage.saved_inventory) {
      storage.saved_inventory.emplace(std::move(previous));
    }
  }
};

std::uint16_t Preview(bool count) {
  auto& storage = Storage();
  LiveContainerWorld preview(&storage.transfer_preview);
  LiveContainerWorld other(VS::Menu::container::otherStorage == nullptr
                               ? nullptr
                               : &VS::Menu::container::otherStorage->items);
  LiveContainerWorld staged(&storage.staged_transfer);
  if (count) {
    return RefreshMiscTransferCount(preview, other, staged,
                                    storage.items_to_transfer);
  }
  PreviewTransferredMisc(preview, other, staged, storage.items_to_transfer);
  return 0;
}
}  // namespace

std::vector<ItemHandle>& LiveContainerCategoryOrder(
    ItemCategory category, ContainerStorage* container) {
  if (container == nullptr) Refuse("missing container display owner");
  return container->Order(category);
}

// decomp: func_801031A0 (src/MENU/MENUD.PRG/234.c:262)
void PreviewLiveTransferredMisc() { static_cast<void>(Preview(false)); }

// decomp: func_80103270 (src/MENU/MENUD.PRG/234.c:279)
void RefreshLiveMiscTransferCount() {
  VS::Menu::container::transferredMiscCount = Preview(true);
}

// decomp: copyContainerItem (src/MENU/MENUD.PRG/234.c:286; was
// _copyContainerItem)
std::expected<ItemHandle, std::string> CopyLiveContainerItem(
    InventoryModel& target, ItemHandle item, const InventoryModel& source) {
  return CopyContainerItem(target, item, source);
}

// decomp: defragmentContainerItems (src/MENU/MENUD.PRG/234.c:501; was
// _defragmentContainerItems)
void RebuildLiveContainerCategoryIndices(int category,
                                         ContainerStorage* container) {
  if (container == nullptr) Refuse("missing container display owner");
  RebuildContainerCategoryIndices(static_cast<ItemCategory>(category),
                                  *container);
}

// decomp: copyInventoryToContainer (src/MENU/MENUD.PRG/234.c:558; was
// _copyInventoryToContainer)
void SnapshotLiveGadgetBag() {
  LiveBag world;
  SnapshotGadgetBag(world);
}

// decomp: copyContainerToInventory (src/MENU/MENUD.PRG/234.c:595; was
// _copyContainerToInventory)
void CommitLiveGadgetBag() {
  LiveBag world;
  CommitGadgetBag(world);
}

void RestoreLiveGadgetBag(bool rebind_actor) {
  auto& saved = Storage().saved_inventory;
  if (!saved) return;
  if (rebind_actor && !LiveInventoryOwner()) {
    Refuse("interactive container rollback has no current inventory");
  }
  auto previous = std::move(LiveInventoryOwner());
  VS::Menu::Framework::SessionShownItems().Clear();
  ReplaceLiveInventory(std::move(*saved));
  saved.reset();
  if (rebind_actor && previous) RebindAshley(*previous);
}

// decomp: getParentItemIndex (src/MENU/MENUD.PRG/234.c:628; was
// _getParentItemIndex)
std::optional<ItemHandle> LiveContainerParentWeaponIndex(
    ItemHandle item, InventoryModel* container) {
  LiveContainerWorld world(container);
  return ContainerParentWeaponIndex(item, world);
}

// decomp: getSetShieldIndex (src/MENU/MENUD.PRG/234.c:647; was
// _getSetShieldIndex)
std::optional<ItemHandle> LiveContainerParentShieldIndex(
    ItemHandle item, InventoryModel* container) {
  LiveContainerWorld world(container);
  return ContainerParentShieldIndex(item, world);
}
}  // namespace VS::Items
