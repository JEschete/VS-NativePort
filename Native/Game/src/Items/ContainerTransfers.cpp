#include "Items/ContainerTransfers.hpp"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "Items/Inventory.hpp"

namespace VS::Items {
namespace {
std::expected<void, std::string> Transferable(const InventoryModel& source,
                                              ItemHandle item) {
  const auto parent = source.Parent(item);
  if (!parent) return std::unexpected(parent.error());
  if (*parent) return std::unexpected("attached container item cannot move");
  if (const auto* weapon = source.Weapon(item); weapon && weapon->equipped) {
    return std::unexpected("equipped container weapon cannot move");
  }
  if (const auto* shield = source.Shield(item); shield && shield->equipped) {
    return std::unexpected("equipped container shield cannot move");
  }
  if (const auto* armor = source.Armor(item);
      armor && armor->worn_limb != kNotWorn) {
    return std::unexpected("worn container armor cannot move");
  }
  return {};
}

std::expected<std::vector<ItemHandle>, std::string> TransferRoots(
    const InventoryModel& source, std::span<const ItemHandle> pending) {
  std::vector<ItemHandle> checked;
  std::vector<ItemHandle> roots;
  for (const auto item : pending) {
    const auto parent = source.Parent(item);
    if (!parent) return std::unexpected(parent.error());
    if (std::ranges::find(checked, item) != checked.end()) {
      return std::unexpected("pending container item occurs more than once");
    }
    checked.push_back(item);
    if (!*parent) {
      const auto allowed = Transferable(source, item);
      if (!allowed) return std::unexpected(allowed.error());
      roots.push_back(item);
    } else if (std::ranges::find(pending, **parent) == pending.end()) {
      return std::unexpected("pending part has no pending assembly owner");
    }
  }
  return roots;
}

std::optional<ItemHandle> ParentOfKind(ItemHandle item, InventoryTable table,
                                       ContainerWorld& world) {
  const auto parent = world.Inventory().Parent(item);
  if (!parent) world.Refuse(parent.error());
  return *parent && (**parent).table == table ? *parent : std::nullopt;
}
}  // namespace

std::expected<void, std::string> CanTransferContainerItem(
    const InventoryModel& target, ItemHandle item,
    const InventoryModel& source) {
  if (&target == &source) {
    return std::unexpected("source and target are the same inventory");
  }
  const auto allowed = Transferable(source, item);
  if (!allowed) return allowed;
  auto preview = target;
  const auto copied = preview.CopyFrom(source, item);
  if (!copied) return std::unexpected(copied.error());
  return {};
}

// decomp: copyContainerItem (src/MENU/MENUD.PRG/234.c:286; was
// _copyContainerItem)
std::expected<ItemHandle, std::string> CopyContainerItem(
    InventoryModel& target, ItemHandle item, const InventoryModel& source) {
  const auto allowed = Transferable(source, item);
  if (!allowed) return std::unexpected(allowed.error());
  return target.CopyFrom(source, item);
}

std::expected<ItemHandle, std::string> TransferContainerItem(
    InventoryModel& target, ItemHandle item, InventoryModel& source) {
  const auto allowed = Transferable(source, item);
  if (!allowed) return std::unexpected(allowed.error());
  return target.TransferFrom(source, item);
}

std::expected<InventoryModel, std::string> PreviewContainerTransfers(
    const InventoryModel& target, const InventoryModel& source,
    std::span<const ItemHandle> pending) {
  if (&target == &source) {
    return std::unexpected("source and target are the same inventory");
  }
  const auto roots = TransferRoots(source, pending);
  if (!roots) return std::unexpected(roots.error());
  auto preview = target;
  for (const auto item : *roots) {
    const auto copied = preview.CopyFrom(source, item);
    if (!copied) return std::unexpected(copied.error());
  }
  return preview;
}

std::expected<void, std::string> CommitContainerTransfers(
    InventoryModel& target, InventoryModel& source,
    std::span<const ItemHandle> pending) {
  const auto roots = TransferRoots(source, pending);
  if (!roots) return std::unexpected(roots.error());
  const auto preview = PreviewContainerTransfers(target, source, pending);
  if (!preview) return std::unexpected(preview.error());
  // Preflight every root before mutating either owner. The same deterministic
  // transfers run without callbacks, retaining unaffected target handles.
  for (const auto item : *roots) {
    const auto moved = target.TransferFrom(source, item);
    if (!moved) return std::unexpected(moved.error());
  }
  return {};
}

void RebuildPendingContainerItems(const InventoryModel& inventory,
                                  std::vector<ItemHandle>& pending) {
  std::vector<ItemHandle> rebuilt;
  for (const auto item : pending) {
    if (inventory.Check(item) &&
        std::ranges::find(rebuilt, item) == rebuilt.end()) {
      rebuilt.push_back(item);
    }
  }
  for (std::size_t value = 0; value < kInventoryTableCount; ++value) {
    for (const auto item :
         ContainerItems(static_cast<ItemCategory>(value), inventory)) {
      if (std::ranges::find(rebuilt, item) == rebuilt.end()) {
        rebuilt.push_back(item);
      }
    }
  }
  pending = std::move(rebuilt);
}

// decomp: func_801031A0 (src/MENU/MENUD.PRG/234.c:262)
void PreviewTransferredMisc(ContainerWorld& preview, ContainerWorld& other,
                            ContainerWorld& staged,
                            std::span<const ItemHandle> pending) {
  const auto roots = TransferRoots(staged.Inventory(), pending);
  if (!roots) preview.Refuse(roots.error());
  auto state = preview.Inventory().State();
  state.misc = other.Inventory().State().misc;
  state.order.misc.clear();
  if (preview.Inventory().Policy().carried) {
    state.order.misc = other.Inventory().State().order.misc;
  }
  auto next =
      InventoryModel::FromState(preview.Inventory().SharedCatalog(),
                                preview.Inventory().Policy(), std::move(state));
  if (!next) preview.Refuse(next.error());
  for (const auto item : *roots) {
    if (item.table != InventoryTable::kMisc) continue;
    const auto copied = next->CopyFrom(staged.Inventory(), item);
    if (!copied) preview.Refuse(copied.error());
  }
  preview.Inventory() = std::move(*next);
}

// decomp: func_80103270 (src/MENU/MENUD.PRG/234.c:279)
std::uint16_t RefreshMiscTransferCount(ContainerWorld& preview,
                                       ContainerWorld& other,
                                       ContainerWorld& staged,
                                       std::span<const ItemHandle> pending) {
  PreviewTransferredMisc(preview, other, staged, pending);
  return static_cast<std::uint16_t>(
      CountContainerItems(ItemCategory::kMisc, preview));
}

// decomp: defragmentContainerItems (src/MENU/MENUD.PRG/234.c:501; was
// _defragmentContainerItems)
void RebuildContainerCategoryIndices(ItemCategory category,
                                     ContainerStorage& storage) {
  storage.RebuildOrder(category);
}

// decomp: copyInventoryToContainer (src/MENU/MENUD.PRG/234.c:558; was
// _copyInventoryToContainer)
void SnapshotGadgetBag(GadgetBagWorld& world) {
  world.Bag() = ContainerStorage(world.Carried());
}

// decomp: copyContainerToInventory (src/MENU/MENUD.PRG/234.c:595; was
// _copyContainerToInventory)
void CommitGadgetBag(GadgetBagWorld& world) {
  auto& bag = world.Bag();
  if (!bag.items.Policy().carried) {
    bag.Refuse("gadget bag must use the carried inventory policy");
  }
  bag.RebuildOrders();
  for (std::size_t value = 0; value < kInventoryTableCount; ++value) {
    const auto table = static_cast<InventoryTable>(value);
    const auto stored = bag.items.SetOrder(
        table, bag.Order(ContainerCategory({.table = table})));
    if (!stored) bag.Refuse(stored.error());
  }
  world.ReplaceCarried(std::move(bag.items));
}

// decomp: getParentItemIndex (src/MENU/MENUD.PRG/234.c:628; was
// _getParentItemIndex)
std::optional<ItemHandle> ContainerParentWeaponIndex(ItemHandle item,
                                                     ContainerWorld& world) {
  return ParentOfKind(item, InventoryTable::kWeapon, world);
}

// decomp: getSetShieldIndex (src/MENU/MENUD.PRG/234.c:647; was
// _getSetShieldIndex)
std::optional<ItemHandle> ContainerParentShieldIndex(ItemHandle item,
                                                     ContainerWorld& world) {
  return ParentOfKind(item, InventoryTable::kShield, world);
}
}  // namespace VS::Items
