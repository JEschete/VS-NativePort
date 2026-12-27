#pragma once

#include <cstdint>

namespace VS::Menu::Framework {
struct Context;
}  // namespace VS::Menu::Framework

// Binds the parent links and list restore to the inventory and menu rows.
// Invalid input is refused with a throttled warning.
namespace VS::Menu::Inventory {
// decomp: MENU3.PRG getParentWeaponIndex (src/MENU/items2.h:16; was
// _getParentWeaponIndex).
int LiveParentWeaponIndex(int item_category, int index);
// decomp: MENU3.PRG getParentShieldIndex (src/MENU/items2.h:43; was
// _getParentShieldIndex).
int LiveParentShieldIndex(int item_category, int item_index);

// Both screens now call BuildItemRows with their own ItemRowsContext.
// decomp: MENU3.PRG populateItemRows (src/MENU/items2.h:65; was
// _populateItemRows), with _ITEMMENU: misc rows record their actions in
// miscActions (Inventory.hpp).
// decomp: MENUB.PRG populateItemRows (src/MENU/items2.h:65; was
// _populateItemRows), without _ITEMMENU.

// decomp: MENU3.PRG restoreItemMenu (src/MENU/items2.h:180; was
// _restoreItemMenu).
void LiveRestoreItemRows(int item_category);
void RestoreOwnedItemRows(Framework::Context& framework, int item_category);
// Refusals since start-up.
[[nodiscard]] std::uint64_t ItemListRowsLiveRefusalCount() noexcept;
}  // namespace VS::Menu::Inventory
