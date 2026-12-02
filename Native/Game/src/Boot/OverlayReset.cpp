// Hand-maintained.
// Restores the statics each menu overlay's reload re-read from the disc.
#include "Boot/OverlayReset.hpp"

#include <cstdlib>

#include "Menu/Inventory/EquipmentMenusLive.hpp"
#include "Menu/Inventory/EquipmentRowsLive.hpp"
#include "Menu/Inventory/Inventory.hpp"
#include "Menu/Inventory/InventoryTerminalLive.hpp"
#include "Menu/Inventory/ItemList.hpp"
#include "Menu/Loot/LootPoliciesLive.hpp"
#include "Menu/Loot/LootScreen.hpp"
#include "Menu/Loot/LootTerminalLive.hpp"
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

// MENU3.PRG.
void ResetMenu3Statics() {
  VS::Menu::Inventory::ResetMenu3Statics();
  VS::Menu::Inventory::ResetEquipmentRowsLive();
  VS::Menu::Inventory::ResetEquipmentMenusLive();
  VS::Menu::Inventory::ResetInventoryTerminalModuleData();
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

// MENUB.PRG.
void ResetMenubStatics() {
  VS::Menu::Inventory::ResetMenubStatics();
  VS::Menu::Loot::ResetMenubStatics();
  VS::Menu::Loot::Live::ResetPolicyStatics();
  VS::Menu::Loot::ResetLootTerminalModuleData();
  VS::Menu::Inventory::ResetLootInventoryTerminalModuleData();
}

// MENUE.PRG.
}  // namespace VS::Boot
