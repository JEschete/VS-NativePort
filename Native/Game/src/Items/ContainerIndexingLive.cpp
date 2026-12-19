#include "Items/ContainerIndexingLive.hpp"

#include <cstdlib>
#include <vector>

#include "Core/Diagnostics.hpp"

namespace VS::Items {
namespace {
[[noreturn]] void Refuse(std::string_view reason) {
  VS::Core::Errorf("items.container", "Container indexing refused: %.*s",
                   static_cast<int>(reason.size()), reason.data());
  std::abort();
}

ItemCategory Category(int category) {
  if (category < 0 ||
      static_cast<std::size_t>(category) >= kInventoryTableCount) {
    Refuse("category outside container categories");
  }
  return static_cast<ItemCategory>(category);
}

ContainerStorage& Storage(ContainerStorage* container) {
  if (container == nullptr) Refuse("missing container display owner");
  return *container;
}
}  // namespace

LiveContainerWorld::LiveContainerWorld(InventoryModel* owner) : owner_(owner) {}

InventoryModel& LiveContainerWorld::Inventory() {
  if (owner_ == nullptr) Refuse("missing container inventory owner");
  return *owner_;
}

[[noreturn]] void LiveContainerWorld::Refuse(std::string_view reason) {
  Items::Refuse(reason);
}

// decomp: getContainerIndicesOffset (src/MENU/MENUD.PRG/234.c:89; was
// _getContainerIndicesOffset)
std::vector<ItemHandle>& LiveContainerCategoryIndices(
    int category, ContainerStorage* container) {
  return ContainerCategoryIndices(Category(category), Storage(container));
}

// decomp: getContainerItemIndex (src/MENU/MENUD.PRG/234.c:101; was
// _getContainerItemIndex)
int FindLiveContainerItemRow(ItemHandle item, ContainerStorage* container) {
  auto& storage = Storage(container);
  return FindContainerItemRow(item, storage.Order(ContainerCategory(item)),
                              storage);
}

// decomp: setContainerItemIndex (src/MENU/MENUD.PRG/234.c:113; was
// _setContainerItemIndex)
void AppendLiveContainerItemIndex(ItemHandle item,
                                  ContainerStorage* container) {
  auto& storage = Storage(container);
  AppendContainerItemIndex(item, storage.Order(ContainerCategory(item)),
                           storage);
}

// decomp: initContainerObject (src/MENU/MENUD.PRG/234.c:125; was
// _initContainerObject)
void ClearLiveContainerItem(ItemHandle item, InventoryModel* container) {
  LiveContainerWorld world(container);
  ClearContainerItem(item, world);
}

// decomp: getContainerItemId (src/MENU/MENUD.PRG/234.c:194; was
// _getContainerItemId)
std::optional<ItemHandle> LiveContainerItemId(int category, std::size_t slot,
                                              InventoryModel* container) {
  LiveContainerWorld world(container);
  return ContainerItemId(Category(category), slot, world);
}

// decomp: countContainerItems (src/MENU/MENUD.PRG/234.c:224; was
// _countContainerItems)
int CountLiveContainerItems(int category, InventoryModel* container) {
  LiveContainerWorld world(container);
  return CountContainerItems(Category(category), world);
}

// decomp: getEmptyContainerSlot (src/MENU/MENUD.PRG/234.c:237; was
// _getEmptyContainerSlot)
int FindLiveEmptyContainerSlot(int category, InventoryModel* container) {
  LiveContainerWorld world(container);
  return FindEmptyContainerSlot(Category(category), world);
}
}  // namespace VS::Items
