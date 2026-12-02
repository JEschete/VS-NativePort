// Hand-maintained.
// Restores the statics each menu overlay's reload re-read from the disc.
#include "Boot/OverlayReset.hpp"

#include <cstdlib>

#include "Menu/Inventory/InventoryTerminalLive.hpp"
#include "Menu/Inventory/ItemList.hpp"
#include "Menu/Map.hpp"
#include "Menu/MapTerminalLive.hpp"
#include "Menu/Score/GazetteRowsLive.hpp"
#include "Menu/Score/GazetteStatisticsLive.hpp"
#include "Menu/Score/GazetteTerminalLive.hpp"
#include "Menu/Score/GazetteTimesLive.hpp"

namespace VS::Boot {
// MAINMENU.PRG.
void ResetMainMenuStatics() {
  VS::Menu::Inventory::ResetItemListStatics();
  VS::Menu::Inventory::ResetMiscItemShortcutModuleData();
}

// MENU5.PRG.
void ResetMenu5Statics() {
  if (!VS::Menu::map::ResetMapTerminalModuleData()) {
    std::abort();
  }
  VS::Menu::map::ResetMenu5Statics();
}

// MENU9.PRG.
void ResetMenu9Statics() {
  if (!VS::Menu::Score::ResetLiveGazetteTerminalModuleState()) {
    std::abort();
  }
  VS::Menu::Score::ResetGazetteRowsLive();
  VS::Menu::Score::ResetLiveGazetteStatisticsStatics();
  VS::Menu::Score::ResetLiveTimeTrialStatics();
}
}  // namespace VS::Boot
