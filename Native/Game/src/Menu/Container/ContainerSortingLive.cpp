#include "Menu/Container/ContainerSortingLive.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <optional>
#include <string_view>
#include <vector>

#include "Core/Diagnostics.hpp"
#include "Items/ContainerIndexingLive.hpp"
#include "Items/ContainerTransfersLive.hpp"
#include "Items/ItemRecordsLive.hpp"
#include "Menu/Container/ContainerSorting.hpp"
#include "Menu/Container/ItemView.hpp"
#include "Menu/Framework/SortingKeysLive.hpp"

namespace VS::Menu::container {
namespace {
[[noreturn]] void Refuse(std::string_view reason) {
  VS::Core::Errorf("menu.container.sorting", "Container sorting refused: %.*s",
                   static_cast<int>(reason.size()), reason.data());
  std::abort();
}

class LiveSortingWorld final : public Framework::LiveSortingKeys<SortingWorld> {
 public:
  using LiveSortingKeys::LiveSortingKeys;

  const Items::InventoryModel& CurrentInventory() override {
    if (containerData == nullptr) Refuse("missing container sorting owner");
    return containerData->items;
  }
  std::vector<Items::ItemHandle> Order(Items::ItemCategory category) override {
    if (containerData == nullptr) Refuse("missing container sorting owner");
    containerData->RebuildOrder(category);
    return containerData->Order(category);
  }
  void SetOrder(Items::ItemCategory category,
                std::span<const Items::ItemHandle> rows) override {
    if (containerData == nullptr) Refuse("missing container sorting owner");
    containerData->SetOrder(category, rows);
  }
  [[noreturn]] void Refuse(std::string_view reason) override {
    container::Refuse(reason);
  }
};

constexpr Framework::CategorySorts<SortingWorld> kCategorySorts{
    .weapons = SortWeapons,
    .shields = SortShields,
    .misc = SortMisc,
    .equipment = SortEquipment,
};
}  // namespace

// decomp: sortWeaponsByStat (src/MENU/MENUD.PRG/234.c:1307; was
// _sortWeaponsByStat).
void SortLiveWeapons(int stat) {
  LiveSortingWorld world;
  SortWeapons(world, stat);
}

// decomp: sortShieldsByStat (src/MENU/MENUD.PRG/234.c:1389; was
// _sortShieldsByStat).
void SortLiveShields(int stat) {
  LiveSortingWorld world;
  SortShields(world, stat);
}

// decomp: sortItemsByStat (src/MENU/MENUD.PRG/234.c:1446; was
// _sortItemsByStat).
void SortLiveMisc(int stat) {
  LiveSortingWorld world;
  SortMisc(world, stat);
}

// decomp: sortEquipment (src/MENU/MENUD.PRG/234.c:1529; was _sortEquipment).
void CopyLiveEquipmentStats(VS::Items::EquipmentPart* target,
                            Items::ItemHandle item) {
  if (target == nullptr) Refuse("missing equipment projection output");
  LiveSortingWorld world;
  CopyEquipmentStats(*target, item, world);
}

// decomp: copyEquipmentByStat (src/MENU/MENUD.PRG/234.c:1550; was
// _copyEquipmentByStat).
void SortLiveEquipment(int category, int stat) {
  LiveSortingWorld world;
  SortEquipment(world, category, stat);
}

void SortOwnedCategory(Framework::Context& framework,
                       Items::ItemCategory category, int stat) {
  LiveSortingWorld world(&framework);
  kCategorySorts.Sort(world, category, stat);
}
}  // namespace VS::Menu::container
