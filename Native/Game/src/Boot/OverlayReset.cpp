// Hand-maintained.
// Restores the statics each menu overlay's reload re-read from the disc.
#include "Boot/OverlayReset.hpp"

#include "Menu/Inventory/InventoryTerminalLive.hpp"
#include "Menu/Inventory/ItemList.hpp"

namespace VS::Boot {
// MAINMENU.PRG.
void ResetMainMenuStatics() {
  VS::Menu::Inventory::ResetItemListStatics();
  VS::Menu::Inventory::ResetMiscItemShortcutModuleData();
}
}  // namespace VS::Boot
