#pragma once

#include "Menu/BattleAbilitiesTerminal.hpp"
#include "Menu/Container/ContainerListTransfer.hpp"
#include "Menu/Loot/LootTerminal.hpp"
#include "Menu/Results/ResultsScreenLive.hpp"
#include "Menu/Score/GazetteTerminal.hpp"
#include "Menu/Setup/SetupLive.hpp"

// The framework-owned screens (Screen.hpp) whose state outlives a visit, as
// their programs' statics did. Each accessor is null before the screen's first
// frame and after its program's completed load or a teardown ends it.
namespace VS::Menu::Framework {
// The Battle Abilities screen's rows, lists and learned actions (MENU2.PRG).
[[nodiscard]] const VS::Menu::BattleAbilities::AbilityScreenState*
LiveBattleAbilitiesScreen();
// The workshop session (MENUC.PRG).
[[nodiscard]] VS::Menu::Setup::Session* LiveSetupSession();
// The container transfer screen's controllers (MENUD.PRG).
[[nodiscard]] VS::Menu::container::TransferScreenState* LiveContainerScreen();
// The loot screen's nested controllers (MENUB.PRG).
[[nodiscard]] VS::Menu::Loot::LootControllers* LiveLootScreen();
// The score screen's controller state (MENU9.PRG).
[[nodiscard]] VS::Menu::Score::GazetteScreenInstance* LiveScoreScreen();
// The results screen's presentation record and load owners (MENUF.PRG).
[[nodiscard]] VS::Menu::Results::ResultsScreen* LiveResultsScreen();
// Releases the results screen's load owners and keeps its record; false when
// a load cannot be cancelled yet. True when no results screen exists.
[[nodiscard]] bool CleanupLiveResultsScreen();
}  // namespace VS::Menu::Framework
