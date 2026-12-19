#include "Menu/Inventory/InventorySortingLive.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>
#include <string_view>
#include <vector>

#include "Core/Diagnostics.hpp"
#include "Items/Inventory.hpp"
#include "Items/InventoryLive.hpp"
#include "Items/ItemRecords.hpp"
#include "Items/ItemRecordsLive.hpp"
#include "Menu/Framework/SortingKeysLive.hpp"
#include "Menu/Inventory/InventorySorting.hpp"
#include "Menu/Inventory/ItemList.hpp"

namespace VS::Menu::Inventory {
namespace {
[[noreturn]] void Refuse(std::string_view reason) {
  VS::Core::Errorf("menu.inventory.sorting", "Inventory sorting refused: %.*s",
                   static_cast<int>(reason.size()), reason.data());
  std::abort();
}

class LiveSortingWorld final : public Framework::LiveSortingKeys<SortingWorld> {
 public:
  using LiveSortingKeys::LiveSortingKeys;

  const Items::InventoryModel& CurrentInventory() override {
    return Items::LiveInventory();
  }
  std::vector<Items::ItemHandle> Order(Items::ItemCategory category) override {
    const auto table = Items::Inventory::TableForCategory(category);
    if (!table) Refuse("sort category has no inventory");
    const auto& inventory = Items::LiveInventory();
    std::vector<Items::ItemHandle> rows;
    for (const auto slot : inventory.State().order.Rows(*table)) {
      const auto item = inventory.HandleAt(*table, slot);
      if (!item) Refuse("sort order references a missing instance");
      rows.push_back(*item);
    }
    return rows;
  }
  void SetOrder(Items::ItemCategory category,
                std::span<const Items::ItemHandle> rows) override {
    const auto table = Items::Inventory::TableForCategory(category);
    if (!table) Refuse("sort category has no inventory");
    const auto stored = Items::LiveInventory().SetOrder(*table, rows);
    if (!stored) Refuse(stored.error());
  }
  [[noreturn]] void Refuse(std::string_view reason) override {
    Inventory::Refuse(reason);
  }
};

constexpr Framework::CategorySorts<SortingWorld> kCategorySorts{
    .weapons = SortWeapons,
    .shields = SortShields,
    .misc = SortMisc,
    .equipment = SortEquipment,
};
}  // namespace

// decomp: sortWeapons (src/MENU/items1.h:736; was _sortWeapons).
void SortLiveWeapons(int stat) {
  LiveSortingWorld world;
  SortWeapons(world, stat);
}

// decomp: sortShields (src/MENU/items1.h:832; was _sortShields).
void SortLiveShields(int stat) {
  LiveSortingWorld world;
  SortShields(world, stat);
}

// decomp: sortMisc (src/MENU/items1.h:904; was _sortMisc).
void SortLiveMisc(int stat) {
  LiveSortingWorld world;
  SortMisc(world, stat);
}

// decomp: copyEquipment (src/MENU/items1.h:999; was _copyEquipment).
void CopyLiveEquipmentStats(VS::Items::EquipmentPart* target, int category,
                            int index) {
  if (!HasEquipmentProjection(category)) return;
  if (target == nullptr) Refuse("missing inventory projection output");
  LiveSortingWorld world;
  auto output = *target;
  CopyEquipmentStats(output, category, index, world);
  *target = output;
}

// decomp: sortEquipment (src/MENU/items1.h:1021; was _sortEquipment).
void SortLiveEquipment(int category, int stat) {
  LiveSortingWorld world;
  SortEquipment(world, category, stat);
}

void SortOwnedCategory(Framework::Context& framework,
                       Items::ItemCategory category, int stat) {
  LiveSortingWorld world(&framework);
  kCategorySorts.Sort(world, category, stat);
}
}  // namespace VS::Menu::Inventory
