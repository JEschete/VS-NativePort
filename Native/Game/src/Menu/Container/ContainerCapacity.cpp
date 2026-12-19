#include "Menu/Container/ContainerCapacity.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "Items/ContainerGemCounts.hpp"
#include "Items/ContainerTransfers.hpp"
#include "Items/ItemRecords.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Render/GameFont.hpp"

namespace VS::Menu::container {
namespace {
constexpr std::uint32_t kCountSeparation = 32;
constexpr std::uint32_t kBelowHalfColor = 0x804020;
constexpr int kStorageHeadingX = 0x3A;
constexpr int kStorageHeadingY = 0x58;
constexpr int kStorageHeadingAdvance = 0x80;
constexpr int kFirstCategoryY = 0x64;
constexpr int kCategoryAdvance = 12;
constexpr int kBagCountX = 0x70;
constexpr int kCategoryLabelX = 0xA0;
constexpr int kContainerCountX = 0xF8;
constexpr std::size_t kRecordCategories = Items::kItemCategoryCount - 1;
}  // namespace

// decomp: func_80106464 (src/MENU/MENUD.PRG/234.c:1926)
void DrawCapacityCount(CapacityRenderer& renderer,
                       const CapacityReadout& readout) {
  renderer.DrawNumber({.value = readout.limit,
                       .position = readout.position,
                       .color = Render::kCompactTextGray});
  const auto used_position = readout.position - kCountSeparation;
  renderer.DrawLabel("/", used_position, Render::kCompactTextGray);
  const auto doubled = static_cast<std::int32_t>(
      static_cast<std::uint32_t>(readout.occupied) * 2U);
  renderer.DrawNumber({.value = readout.occupied,
                       .position = used_position,
                       .color = doubled < readout.limit
                                    ? kBelowHalfColor
                                    : Render::kCompactTextGray});
}

// decomp: func_80106504 (src/MENU/MENUD.PRG/234.c:1941)
void DrawStorageCapacities(StorageCapacityWorld& world) {
  constexpr std::array<std::string_view, 2> kStorageLabels{"GADGET BAG",
                                                           "CONTAINER"};
  constexpr std::array<std::string_view, kRecordCategories> kCategoryLabels{
      "$WEAPON", "$BLADE", "$GRIP", "$SHIELD", "$ARMOR", "$GEM", "$MISC"};
  for (std::size_t area = 0; area < kStorageLabels.size(); ++area) {
    world.DrawLabel(
        kStorageLabels[area],
        Framework::PackXy(
            kStorageHeadingX + static_cast<int>(area) * kStorageHeadingAdvance,
            kStorageHeadingY),
        Render::kCompactTextGray);
  }
  for (std::size_t value = 0; value < kRecordCategories; ++value) {
    const auto category = static_cast<Items::ItemCategory>(value);
    const auto y = kFirstCategoryY + static_cast<int>(value) * kCategoryAdvance;
    const auto bag_count = world.Occupied(StorageArea::kGadgetBag, category);
    const auto bag_limit = world.Limit(StorageArea::kGadgetBag, category);
    DrawCapacityCount(world, {.limit = bag_limit,
                              .position = Framework::PackXy(kBagCountX, y),
                              .occupied = bag_count});
    world.DrawLabel(kCategoryLabels[value],
                    Framework::PackXy(kCategoryLabelX, y),
                    Render::kCompactTextGray);
    const auto container_count =
        world.Occupied(StorageArea::kContainer, category);
    const auto container_limit = world.Limit(StorageArea::kContainer, category);
    DrawCapacityCount(world,
                      {.limit = container_limit,
                       .position = Framework::PackXy(kContainerCountX, y),
                       .occupied = container_count});
  }
}

// decomp: func_801066DC (src/MENU/MENUD.PRG/234.c:1984)
bool WouldExceedCapacity(Items::ItemCategory category, std::int32_t additional,
                         CapacityTransferWorld& world) {
  auto& receiving = world.Receiving();
  const auto destination_count =
      Items::CountContainerItems(category, receiving);
  auto& staging = world.Staging();
  const auto staged_count = Items::CountContainerItems(category, staging);
  if (additional < 0) world.Refuse("negative container capacity request");
  const auto projected =
      static_cast<std::int64_t>(additional) + destination_count + staged_count;
  return world.ReceivingLimit(category) < projected;
}

// decomp: func_80106784 (src/MENU/MENUD.PRG/234.c:1996)
TransferError TransferCapacityError(Items::ItemHandle item,
                                    CapacityTransferWorld& world) {
  auto& active = world.Active().Inventory();
  const auto checked = active.Check(item);
  if (!checked) world.Refuse(checked.error());
  auto staged = world.Staging().Inventory();
  const auto copied = Items::CopyContainerItem(staged, item, active);
  if (!copied) return TransferError::kDestinationFull;
  std::vector<Items::ItemHandle> staged_items;
  Items::RebuildPendingContainerItems(staged, staged_items);
  if (staged_items.size() > kPendingTransferEntries) {
    return TransferError::kPendingListFull;
  }
  const auto receiving = Items::PreviewContainerTransfers(
      world.Receiving().Inventory(), staged, staged_items);
  if (!receiving) return TransferError::kDestinationFull;
  return TransferError::kFits;
}

// decomp: func_801068BC (src/MENU/MENUD.PRG/234.c:2041)
void UndoPendingTransfer(std::int32_t row, CapacityTransferWorld& world) {
  auto& pending = world.PendingTransfers();
  if (row < 0 || static_cast<std::size_t>(row) >= pending.size()) {
    world.Refuse("pending-transfer row outside supplied storage");
  }
  auto& staging = world.Staging().Inventory();
  const auto moved = Items::TransferContainerItem(
      world.Active().Inventory(), pending[static_cast<std::size_t>(row)],
      staging);
  if (!moved) world.Refuse(moved.error());
  Items::RebuildPendingContainerItems(staging, pending);
}

// decomp: func_80106948 (src/MENU/MENUD.PRG/234.c:2055)
void StageItemTransfer(Items::ItemHandle item, CapacityTransferWorld& world) {
  if (TransferCapacityError(item, world) != TransferError::kFits) {
    world.Refuse("container transfer does not fit");
  }
  auto& staging = world.Staging().Inventory();
  const auto moved =
      Items::TransferContainerItem(staging, item, world.Active().Inventory());
  if (!moved) world.Refuse(moved.error());
  Items::RebuildPendingContainerItems(staging, world.PendingTransfers());
}
}  // namespace VS::Menu::container
