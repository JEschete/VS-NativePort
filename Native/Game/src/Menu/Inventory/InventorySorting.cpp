#include "Menu/Inventory/InventorySorting.hpp"

#include "Items/Inventory.hpp"
#include "Menu/Framework/ItemSorting.hpp"

namespace VS::Menu::Inventory {
// decomp: sortWeapons (src/MENU/items1.h:736; was _sortWeapons); MENU3
// 80103CC8..80103E23.
void SortWeapons(SortingWorld& world, std::int32_t stat) {
  Framework::sorting::SortItems(world, Items::ItemCategory::kWeapon, stat);
}

// decomp: sortShields (src/MENU/items1.h:832; was _sortShields); MENU3
// 80103F00..8010406B.
void SortShields(SortingWorld& world, std::int32_t stat) {
  Framework::sorting::SortItems(world, Items::ItemCategory::kShield, stat);
}

// decomp: sortMisc (src/MENU/items1.h:904; was _sortMisc); MENU3
// 8010408C..801041CB.
void SortMisc(SortingWorld& world, std::int32_t stat) {
  Framework::sorting::SortItems(world, Items::ItemCategory::kMisc, stat);
}

bool HasEquipmentProjection(std::int32_t category) {
  return Framework::sorting::HasEquipmentProjection(category);
}

// decomp: copyEquipment (src/MENU/items1.h:999; was _copyEquipment); MENU3
// 801042C4..8010439B.
void CopyEquipmentStats(Items::EquipmentPart& target, std::int32_t category,
                        std::int32_t index, SortingWorld& world) {
  if (!HasEquipmentProjection(category)) return;
  const auto& inventory = world.CurrentInventory();
  const auto table = Items::Inventory::TableForCategory(
      static_cast<Items::ItemCategory>(category));
  if (!table || index < 0 || index >= inventory.Policy().Capacity(*table)) {
    world.Refuse("sort projection index is outside the inventory");
  }
  const auto item =
      inventory.HandleAt(*table, static_cast<std::uint16_t>(index));
  if (!item) world.Refuse("sort projection instance is missing");
  const auto read =
      Framework::sorting::ProjectEquipmentStats(target, *item, inventory);
  if (!read) world.Refuse(read.error());
}

// decomp: sortEquipment (src/MENU/items1.h:1021; was _sortEquipment); MENU3
// 8010439C..8010452F.
void SortEquipment(SortingWorld& world, std::int32_t category,
                   std::int32_t stat) {
  if (!HasEquipmentProjection(category)) {
    world.Refuse("sort category has no equipment projection");
  }
  Framework::sorting::SortItems(
      world, static_cast<Items::ItemCategory>(category), stat);
}
}  // namespace VS::Menu::Inventory
