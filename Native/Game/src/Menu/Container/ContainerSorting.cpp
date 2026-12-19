#include "Menu/Container/ContainerSorting.hpp"

#include "Menu/Framework/ItemSorting.hpp"

namespace VS::Menu::container {
// decomp: sortWeaponsByStat (src/MENU/MENUD.PRG/234.c:1307-1357; was
// _sortWeaponsByStat); original instructions 801051F8..80105377.
void SortWeapons(SortingWorld& world, std::int32_t stat) {
  Framework::sorting::SortItems(world, Items::ItemCategory::kWeapon, stat);
}

// decomp: sortShieldsByStat (src/MENU/MENUD.PRG/234.c:1389-1436; was
// _sortShieldsByStat); original instructions 80105454..801055CF.
void SortShields(SortingWorld& world, std::int32_t stat) {
  Framework::sorting::SortItems(world, Items::ItemCategory::kShield, stat);
}

// decomp: sortItemsByStat (src/MENU/MENUD.PRG/234.c:1446-1488; was
// _sortItemsByStat); original instructions 801055F0..8010574B.
void SortMisc(SortingWorld& world, std::int32_t stat) {
  Framework::sorting::SortItems(world, Items::ItemCategory::kMisc, stat);
}

bool HasEquipmentProjection(std::int32_t category) {
  return Framework::sorting::HasEquipmentProjection(category);
}

// decomp: sortEquipment (src/MENU/MENUD.PRG/234.c:1529-1548; was
// _sortEquipment); original instructions 80105844..8010592B. Both actual
// callers supply F02968's independent stack output, not byte-overlapping
// container storage.
void CopyEquipmentStats(Items::EquipmentPart& target, Items::ItemHandle source,
                        SortingWorld& world) {
  auto next = target;
  const auto projected = Framework::sorting::ProjectEquipmentStats(
      next, source, world.CurrentInventory());
  if (!projected) world.Refuse(projected.error());
  target = next;
}

// decomp: copyEquipmentByStat (src/MENU/MENUD.PRG/234.c:1550-1600; was
// _copyEquipmentByStat); original instructions 8010592C..80105ACB.
void SortEquipment(SortingWorld& world, std::int32_t category,
                   std::int32_t stat) {
  if (!HasEquipmentProjection(category)) {
    world.Refuse("sort category has no equipment projection");
  }
  Framework::sorting::SortItems(
      world, static_cast<Items::ItemCategory>(category), stat);
}
}  // namespace VS::Menu::container
