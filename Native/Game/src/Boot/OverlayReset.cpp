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
#include "Menu/Status/ActorStatus.hpp"
#include "Menu/Status/ActorSwitchingLive.hpp"
#include "Menu/Status/LimbControllersLive.hpp"
#include "Menu/Status/TerminalControllersLive.hpp"

namespace VS::Boot {
// MAINMENU.PRG.
void ResetMainMenuStatics() {
  VS::Menu::Inventory::ResetItemListStatics();
  VS::Menu::Inventory::ResetMiscItemShortcutModuleData();
}

// MENU4.PRG.
void ResetMenu4Statics() {
  VS::Menu::Status::ResetMenu4Statics();
  VS::Menu::Status::ResetLiveActorSwitchPhase();
  VS::Menu::Status::ResetLiveLimbControllersModuleData();
  VS::Menu::Status::ResetLiveTerminalControllersModuleData();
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
