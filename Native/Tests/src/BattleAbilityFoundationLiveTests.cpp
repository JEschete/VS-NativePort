#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Battle/AbilityState.hpp"
#include "Battle/ActionCatalogLive.hpp"
#include "Battle/ActionFlow.hpp"
#include "Battle/ActionMenu.hpp"
#include "Battle/ActionOutcomesLive.hpp"
#include "Battle/ActionTable.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Damage.hpp"
#include "Boot/SessionLive.hpp"
#include "Content/DataStore.hpp"
#include "Content/DiscLayout.hpp"
#include "Content/LearningCatalog.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Diagnostics/PlayerObservation.hpp"
#include "Input/ControllerLive.hpp"
#include "Menu/BattleAbilities.hpp"
#include "Menu/BattleAbilitiesLiveState.hpp"
#include "Menu/BattleAbilitiesTerminal.hpp"
#include "Menu/EquipmentDetailControllersLiveFixture.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/OwnedScreensLive.hpp"
#include "Menu/MenuSessionRestore.hpp"
#include "Menu/OverlayLoadFixture.hpp"
#include "Menu/UnlockNotificationsLiveFixture.hpp"
#include "State/Progress.hpp"
#include "TestSupport/BattleCatalogRoot.hpp"
#include "TestSupport/LearningRoot.hpp"

using VS::Content::disc::Locate;

using VS::Battle::ActionDefinition;

namespace {
namespace abilities = VS::Menu::BattleAbilities;
namespace framework = VS::Menu::Framework;
using equipment_detail_tests::ArrayRestore;
using equipment_detail_tests::ValueRestore;
using menu_unlock_tests::UnlockNotifications;
constexpr int kAction = 24;
constexpr int kDefenseAction = 47;
constexpr int kAbilitiesState = 0;
// The main menu's Battle Abilities entry and its submenu state byte.
constexpr int kMainMenuAbilities = 3;
constexpr std::uint8_t kCategoriesPhase = 3;
constexpr std::uint32_t kAssignmentsState = 17;
constexpr std::size_t kInformationBox = 7;
constexpr int kFrameLimit = 8;

// A text header's bytes up to its NUL, as the cost panel draws them.
std::string HeaderText(const framework::TextHeader& header) {
  return {header.text.begin(), std::ranges::find(header.text, std::uint8_t{0})};
}

menu_overlay_tests::Load LoadMenu2() {
  return {3, {Locate("MENU/MENU2.PRG").lba, Locate("MENU/MENU2.PRG").size}};
}

struct LiveFoundationFixture : equipment_detail_tests::LiveFixture {
  VS::test_support::LearningRoot learning;
  std::vector<std::byte> arena = std::vector<std::byte>(0x20000);
  VS::Core::Memory::ScopedLiveGameHeap heap{arena};
  ValueRestore<decltype(VS::Battle::characterState)> saved_actor{
      VS::Battle::characterState};
  ValueRestore<decltype(VS::State::artsStatus)> saved_progress{
      VS::State::artsStatus};
  ValueRestore<decltype(VS::State::unlockedActionIds)> saved_action_unlocks{
      VS::State::unlockedActionIds};
  ArrayRestore<std::uint8_t, std::size(VS::State::learnedActionFlags)>
      saved_legacy_unlocks{VS::State::learnedActionFlags};
  ValueRestore<VS::Input::Settings> saved_settings{VS::Input::LiveSettings()};
  ArrayRestore<ActionDefinition, std::size(VS::Battle::actionDefinitions)>
      saved_actions{VS::Battle::actionDefinitions.data()};
  ValueRestore<decltype(VS::Battle::nativeActionDefinitions)>
      saved_native_actions{VS::Battle::nativeActionDefinitions};
  ArrayRestore<std::uint16_t, std::size(abilities::battleAbilityStrings)>
      saved_ability_text{abilities::battleAbilityStrings};
  ArrayRestore<std::uint16_t, std::size(abilities::battleAbilityMenuStrings)>
      saved_menu_text{abilities::battleAbilityMenuStrings};
  ValueRestore<decltype(framework::SessionState().text_headers)> saved_headers{
      framework::SessionState().text_headers};
  ValueRestore<std::uint8_t> saved_cost_display{
      framework::SessionState().main_menu.display_action_cost};
  ValueRestore<VS::Menu::Framework::TrackedItems> saved_items{
      framework::SessionItemRows()};
  ValueRestore<std::span<int>> saved_types{
      framework::SessionWorkspace().row_types};
  ValueRestore<decltype(VS::Menu::Framework::State::submenu_states)>
      saved_states{framework::SessionState().submenu_states};
  ValueRestore<decltype(framework::SessionState().shortcut_invoked)>
      saved_shortcut{framework::SessionState().shortcut_invoked};
  menu_session_tests::SavedMenuControl saved_control;
  std::array<int, framework::kRowTypeCount> types{};
  VS::Battle::Actor actor{};

  LiveFoundationFixture() {
    // Names whose single glyphs are the bytes 1 and 2.
    learning.actions.actions[kAction].name = "1";
    learning.actions.actions[kAction].cost = 255;
    learning.actions.actions[kDefenseAction].name = "2";
    learning.Publish();
    const auto actions = VS::test_support::SyntheticActions();
    const auto* store = VS::Content::DataStore::Get();
    REQUIRE(store != nullptr);
    const auto* catalog = store->Actions();
    REQUIRE(catalog != nullptr);
    REQUIRE(VS::Battle::BuildActionTable(*catalog, actions.effects,
                                         VS::Battle::actionDefinitions,
                                         VS::Battle::nativeActionDefinitions));
    VS::State::ClearActionUnlocks();
    VS::Battle::SyncLiveActionUnlockCompatibility();
    VS::Battle::characterState = &actor;
    actor.equipped_weapon_category = 1;
    VS::State::artsStatus = {};
    VS::State::artsStatus.kills.weapon_category_kills[1] = 65535;
    VS::State::artsStatus.kills.total_kills = 65535;
    VS::Input::LiveSettings().cursor_memory = 0;
    framework::SessionMenuMemory() = {};
    framework::SessionItemRows() = {};
    framework::SessionWorkspace().row_types = types;
    framework::SessionState().submenu_states.fill(0);
    std::ranges::fill(VS::Battle::actionDefinitions, ActionDefinition{});
    std::ranges::fill(abilities::battleAbilityStrings, std::uint16_t{0xE7E7});
    std::fill_n(abilities::battleAbilityStrings, 34, std::uint16_t{64});
    abilities::battleAbilityStrings[64] = 0xE702;
    std::ranges::fill(abilities::battleAbilityMenuStrings,
                      std::uint16_t{0xE7E7});
    std::fill_n(abilities::battleAbilityMenuStrings, 16, std::uint16_t{64});
    std::ranges::fill(VS::Battle::actionDefinitions[kAction].name,
                      static_cast<char>(0xE7));
    VS::Battle::actionDefinitions[kAction].name[0] = 1;
    VS::Battle::actionDefinitions[kAction].cost = 255;
  }
  LiveFoundationFixture(const LiveFoundationFixture&) = delete;
  LiveFoundationFixture& operator=(const LiveFoundationFixture&) = delete;
  ~LiveFoundationFixture() {
    framework::DestroyLiveMenuScreens();
    if (framework::SessionItemRows().items != nullptr) {
      static_cast<void>(framework::CloseLiveRowsAndRememberCursor());
    }
    framework::ClearLiveMenuExcept(framework::kNoRow);
  }
};

struct LiveTerminalFixture : LiveFoundationFixture {
  ArrayRestore<std::int8_t, std::size(VS::Battle::chainAbilityActionIds)>
      saved_chain_order{VS::Battle::chainAbilityActionIds.data()};
  ArrayRestore<std::int8_t, std::size(VS::Battle::defenseAbilityActionIds)>
      saved_defense_order{VS::Battle::defenseAbilityActionIds.data()};

  LiveTerminalFixture() {
    framework::ResetLiveMainMenuStatics();
    framework::SessionState().shortcut_invoked = 0;
    std::ranges::fill(VS::Battle::chainAbilityActionIds, char{0});
    std::ranges::fill(VS::Battle::defenseAbilityActionIds, char{0});
    VS::Battle::chainAbilityActionIds[0] = kAction;
    VS::Battle::defenseAbilityActionIds[0] = kDefenseAction;
    VS::Battle::SetLiveActionUnlocked(kAction, true);
    VS::Battle::SetLiveActionUnlocked(kDefenseAction, true);
    std::ranges::fill(VS::Battle::actionDefinitions[kDefenseAction].name,
                      static_cast<char>(0xE7));
    VS::Battle::actionDefinitions[kDefenseAction].name[0] = 2;
  }
  LiveTerminalFixture(const LiveTerminalFixture&) = delete;
  LiveTerminalFixture& operator=(const LiveTerminalFixture&) = delete;
  ~LiveTerminalFixture() {
    framework::DestroyLiveMenuScreens();
    framework::ResetLiveMainMenuStatics();
  }

  static int RunAbilities() {
    return framework::RunLiveSubmenu(
        static_cast<int>(framework::Submenu::kBattleAbilities),
        kAbilitiesState);
  }
  // Shows the categories, then picks one as the framework's row close does.
  void SelectCategory(int row) {
    framework::SessionState().submenu_states[kAbilitiesState] =
        kCategoriesPhase;
    REQUIRE(RunAbilities() == 0);
    IdleRows();
    framework::SessionState().main_menu.selected_row = row;
    static_cast<void>(framework::CloseLiveRowsAndRememberCursor());
  }
  // Runs frames, with every row settled, until the screen satisfies `done`.
  template <typename Done>
  const abilities::AbilityScreenState* RunUntil(Done done) {
    for (int frame = 0; frame < kFrameLimit; ++frame) {
      IdleRows();
      if (RunAbilities() != 0) return nullptr;
      const auto* screen = framework::LiveBattleAbilitiesScreen();
      if (screen != nullptr && done(*screen)) return screen;
    }
    return nullptr;
  }
  // Opens the chain or defense list until its rows are published.
  const abilities::AbilityScreenState* OpenList(bool defense) {
    SelectCategory(defense ? 1 : 0);
    return RunUntil([](const abilities::AbilityScreenState& screen) {
      return screen.has_ability_text;
    });
  }
  const abilities::AbilityScreenState& RequireList(bool defense) {
    const auto* screen = OpenList(defense);
    if (screen == nullptr) {
      throw std::runtime_error("the ability list never published its rows");
    }
    return *screen;
  }
  // Runs the open list to its assignments and returns the cost panel's
  // headers on their first frame.
  std::array<std::string, 2> FirstAssignmentHeaders() {
    const auto* assignments =
        RunUntil([](const abilities::AbilityScreenState& state) {
          return state.ability_rows.menu_state == kAssignmentsState;
        });
    if (assignments == nullptr || RunAbilities() != 0) return {};
    return {HeaderText(framework::SessionState().text_headers[0]),
            HeaderText(framework::SessionState().text_headers[1])};
  }
};

// Opens the chain list from the main menu's Battle Abilities entry and runs
// it to its assignments, as the player does.
bool OpenAssignmentsFromMainMenu(LiveTerminalFixture& fixture) {
  framework::SessionState().shortcut_invoked = 0;
  framework::SessionState().submenu_states[kMainMenuAbilities] =
      kCategoriesPhase;
  framework::SessionState().control.current_menu = kMainMenuAbilities;
  const auto run = [] {
    return framework::RunLiveSubmenu(
        static_cast<int>(framework::Submenu::kBattleAbilities),
        kMainMenuAbilities);
  };
  if (run() != 0) return false;
  fixture.IdleRows();
  framework::SessionState().main_menu.selected_row = 0;
  static_cast<void>(framework::CloseLiveRowsAndRememberCursor());
  constexpr int kFramesToAssignments = 4;
  for (int frame = 0; frame < kFramesToAssignments; ++frame) {
    fixture.IdleRows();
    if (run() != 0) return false;
  }
  return framework::SessionState().submenu_states[kMainMenuAbilities] == 6;
}
}  // namespace

TEST_CASE("MENU2 unlock notice unlocks a Break Art and reload ends its timer",
          "[battle-abilities-live][reload][menu-overlay-reload]") {
  const LiveFoundationFixture fixture;
  auto load = LoadMenu2();
  const UnlockNotifications unlock(true, false);
  REQUIRE(UnlockNotifications::Advance() ==
          UnlockNotifications::kUpdateBreakArt);
  CHECK(VS::State::IsActionUnlocked(VS::Content::BreakArtActionIdentity(1, 1)));
  // The notice waits out its timer once the box is open.
  VS::Menu::textBoxes[kInformationBox].flags.done = 1;
  CHECK(UnlockNotifications::Advance() == UnlockNotifications::kUpdateBreakArt);
  // A completed MENU2 load ends the screen, so its timer starts expired.
  CHECK(load.Complete() == 1);
  CHECK(UnlockNotifications::Advance() == UnlockNotifications::kCheckBreakArt);
}

TEST_CASE("Overlay unlock synchronization includes native-only actions",
          "[battle-abilities-live][action-unlock]") {
  const LiveFoundationFixture fixture;
  const auto identity = VS::Content::BreakArtActionIdentity(1, 1);
  const auto runtime_index = VS::Battle::LiveActionRuntimeIndex(identity);
  REQUIRE(runtime_index.has_value());
  REQUIRE(*runtime_index >=
          static_cast<int>(VS::Battle::actionDefinitions.size()));
  VS::Battle::SetLiveActionUnlocked(*runtime_index, true);
  auto* definition =
      VS::Battle::ActionDefinitionAt(static_cast<std::size_t>(*runtime_index));
  REQUIRE(definition != nullptr);
  definition->unlocked = 0;

  VS::Battle::ApplyLearnedActionUnlocks();

  CHECK(VS::State::IsActionUnlocked(identity));
  CHECK(definition->unlocked == 1);
}

TEST_CASE("MENU2 unlock notice counts an ability once across a reload",
          "[battle-abilities-live][reload][menu-overlay-reload]") {
  const LiveFoundationFixture fixture;
  auto load = LoadMenu2();
  const UnlockNotifications unlock(false, true);
  REQUIRE(UnlockNotifications::Advance() == UnlockNotifications::kCheckAbility);
  REQUIRE(UnlockNotifications::Advance() ==
          UnlockNotifications::kUpdateAbility);
  CHECK(VS::State::artsStatus.kills.battle_abilities_unlocked == 1);
  CHECK(load.Complete() == 1);
  // The fresh screen shows the all-unlocked message without unlocking again.
  CHECK(UnlockNotifications::Advance() == UnlockNotifications::kUpdateAbility);
  VS::Menu::textBoxes[kInformationBox].flags.done = 1;
  CHECK(UnlockNotifications::Advance() == UnlockNotifications::kCheckAbility);
  CHECK(VS::State::artsStatus.kills.battle_abilities_unlocked == 1);
}

TEST_CASE("Owned ability rows publish their text and unsigned Risk",
          "[battle-ability-terminal-live][menu-screen]") {
  LiveTerminalFixture fixture;
  const auto& screen = fixture.RequireList(false);
  CHECK(screen.ability_rows.count == 1);
  CHECK(screen.ability_rows.type == abilities::AbilityMenuType::kChain);
  const std::array text{screen.ability_text[0], screen.ability_text[1],
                        screen.ability_text[17]};
  CHECK(text == std::array<std::uint16_t, 3>{0x10FA, 0xE701, 0xE702});
  // The highlighted ability's Risk is drawn on the first assignment frame.
  CHECK(fixture.FirstAssignmentHeaders() ==
        std::array<std::string, 2>{"#255", "RISK"});
}

TEST_CASE("Completed MENU2 loads end the ability screen before reentry",
          "[battle-ability-terminal-live][menu-overlay-reload][reload]") {
  LiveTerminalFixture fixture;
  auto load = LoadMenu2();
  const bool defense = GENERATE(false, true);
  const auto& screen = fixture.RequireList(defense);
  const auto& learned = defense ? screen.defense_actions : screen.chain_actions;
  CHECK(learned[0] == (defense ? kDefenseAction : kAction));
  VS::Input::LiveSettings().mapped_chain_abilities[0] = kAction;
  CHECK(load.Poll() == 0);
  CHECK(framework::LiveBattleAbilitiesScreen() == &screen);
  CHECK(load.Complete() == 1);
  CHECK(framework::LiveBattleAbilitiesScreen() == nullptr);
  CHECK(VS::Input::LiveSettings().mapped_chain_abilities[0] == kAction);
  REQUIRE(LiveTerminalFixture::RunAbilities() == 0);
  CHECK(framework::LiveBattleAbilitiesScreen() != nullptr);
}

TEST_CASE("A cold session ends the ability screen and keeps mapped abilities",
          "[battle-ability-terminal-live][session-ui]") {
  LiveTerminalFixture fixture;
  static_cast<void>(fixture.RequireList(false));
  VS::Input::LiveSettings().mapped_chain_abilities[0] = kAction;
  const auto entry = +[] { return 0; };
  REQUIRE(VS::Boot::RunLiveSessionLoop(entry, entry) == 0);
  CHECK(framework::LiveBattleAbilitiesScreen() == nullptr);
  CHECK(VS::Input::LiveSettings().mapped_chain_abilities[0] == kAction);
  // The rows lived on the heap the session replaced.
  framework::SessionItemRows() = {};
}

TEST_CASE("Framework submenu opens and owns the ability screen",
          "[battle-ability-terminal-live][menu-screen]") {
  const LiveTerminalFixture fixture;
  CHECK(framework::LiveBattleAbilitiesScreen() == nullptr);
  framework::SessionState().submenu_states[kAbilitiesState] = kCategoriesPhase;

  REQUIRE(LiveTerminalFixture::RunAbilities() == 0);
  CHECK(framework::SessionState().submenu_states[kAbilitiesState] == 5);
  CHECK(framework::SessionState().main_menu.sub_menu_row_count == 2);
  CHECK(framework::SessionItemRows().items != nullptr);
  CHECK(framework::LiveBattleAbilitiesScreen() != nullptr);
}

TEST_CASE("Framework submenu exits back to battle and ends the screen",
          "[battle-ability-terminal-live][menu-screen]") {
  LiveTerminalFixture fixture;
  fixture.SelectCategory(-3);
  CHECK(framework::LiveSelectedRow() == -3);
  REQUIRE(LiveTerminalFixture::RunAbilities() == 0);
  CHECK(framework::SessionState().submenu_states[kAbilitiesState] == 9);
  REQUIRE(LiveTerminalFixture::RunAbilities() == 1);
  CHECK(framework::SessionState().submenu_states[kAbilitiesState] == 0);
  CHECK(framework::SessionState().control.current_menu == 3);
  CHECK(framework::LiveBattleAbilitiesScreen() == nullptr);
}

TEST_CASE("Framework ability submenu reenters after exit",
          "[battle-ability-terminal-live][menu-screen]") {
  LiveTerminalFixture fixture;
  fixture.SelectCategory(-3);
  REQUIRE(LiveTerminalFixture::RunAbilities() == 0);
  REQUIRE(LiveTerminalFixture::RunAbilities() == 1);
  REQUIRE(framework::LiveBattleAbilitiesScreen() == nullptr);

  framework::SessionState().submenu_states[kAbilitiesState] = kCategoriesPhase;
  REQUIRE(LiveTerminalFixture::RunAbilities() == 0);
  CHECK(framework::SessionState().submenu_states[kAbilitiesState] == 5);
  CHECK(framework::SessionState().main_menu.sub_menu_row_count == 2);
  CHECK(framework::LiveBattleAbilitiesScreen() != nullptr);
}

TEST_CASE("Owned ability screen retains its nested list state",
          "[battle-ability-terminal-live][menu-screen]") {
  LiveTerminalFixture fixture;
  fixture.SelectCategory(0);
  REQUIRE(framework::LiveSelectedRow() == 0);

  REQUIRE(LiveTerminalFixture::RunAbilities() == 0);
  CHECK(framework::SessionState().submenu_states[kAbilitiesState] == 6);
}

TEST_CASE("Player observation reads the owned ability assignment state",
          "[battle-ability-terminal-live][player][diagnostics]") {
  LiveTerminalFixture fixture;
  ValueRestore<decltype(VS::Battle::actionState)> saved_action{
      VS::Battle::actionState};
  ValueRestore<decltype(VS::Battle::actors)> saved_actors{VS::Battle::actors};
  VS::Battle::actionState = nullptr;
  VS::Battle::actors = {};
  REQUIRE(OpenAssignmentsFromMainMenu(fixture));

  const VS::test_support::BattleCatalogRoot catalogs;
  VS::Game::EncounterState base;
  base.ready = true;
  base.control_mode = 5;
  base.menu_state = kMainMenuAbilities;
  const auto observed = VS::Game::InspectPlayerObservation(base);
  REQUIRE(observed.menu.available);
  CHECK(observed.menu.assignment_phase == 17);
  CHECK(observed.menu.assignment_type == 24);
  CHECK(observed.menu.assignment_selected == 0);
}
