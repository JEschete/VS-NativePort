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
#include "Battle/Actor.hpp"
#include "Battle/Damage.hpp"
#include "Boot/SessionLive.hpp"
#include "Content/AbilityText.hpp"
#include "Content/DataStore.hpp"
#include "Content/DiscLayout.hpp"
#include "Content/LearningCatalog.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Diagnostics/PlayerObservation.hpp"
#include "Input/ControllerLive.hpp"
#include "Menu/BattleAbilities.hpp"
#include "Menu/BattleAbilitiesTerminal.hpp"
#include "Menu/CommandTextFixture.hpp"
#include "Menu/EquipmentDetailControllersLiveFixture.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/OwnedScreensLive.hpp"
#include "Menu/MenuSessionRestore.hpp"
#include "Menu/OverlayLoadFixture.hpp"
#include "Menu/TextBoxTextLive.hpp"
#include "Menu/UnlockNotificationsLiveFixture.hpp"
#include "Render/FrameDrawListProbe.hpp"
#include "Render/NativeTextLayout.hpp"
#include "State/Progress.hpp"
#include "TestSupport/BattleCatalogRoot.hpp"
#include "TestSupport/LearningRoot.hpp"

using VS::Content::disc::Locate;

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
  VS::test_support::CommandTextFixture catalog;
  std::vector<std::byte> arena = std::vector<std::byte>(0x20000);
  VS::Core::Memory::ScopedLiveGameHeap heap{arena};
  ValueRestore<decltype(VS::Battle::characterState)> saved_actor{
      VS::Battle::characterState};
  ValueRestore<decltype(VS::State::artsStatus)> saved_progress{
      VS::State::artsStatus};
  ValueRestore<decltype(VS::State::unlockedActionIds)> saved_action_unlocks{
      VS::State::unlockedActionIds};
  ValueRestore<VS::Input::Settings> saved_settings{VS::Input::LiveSettings()};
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
    const auto learning = VS::test_support::DefaultLearningCatalog();
    VS::test_support::AddBreakArtActions(learning, catalog.definitions);
    catalog.definitions.actions[kAction].name = "1";
    catalog.definitions.actions[kAction].cost = 255;
    catalog.definitions.actions[kDefenseAction].name = "2";
    auto& strings = catalog.text["strings"];
    for (const auto id : VS::Content::kAbilityTextIds) strings[id] = "Ability";
    for (const auto id : VS::Content::kAbilityUnlockIds) strings[id] = "Unlock";
    strings[VS::Content::kArtNotice] = "{value:action} for {value:weapon}";
    strings[VS::Content::kSkillNotice] = "Learned {value:action}";
    catalog.Publish(&learning);
    const auto* store = VS::Content::DataStore::Get();
    REQUIRE(store != nullptr);
    REQUIRE(store->Actions() != nullptr);
    VS::State::ClearActionUnlocks();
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
  REQUIRE(VS::Menu::LiveInformationHelp() != nullptr);
  // The notice waits out its timer once the box is open.
  VS::Menu::textBoxes[kInformationBox].flags.done = 1;
  CHECK(UnlockNotifications::Advance() == UnlockNotifications::kUpdateBreakArt);
  // A completed MENU2 load ends the screen, so its timer starts expired.
  CHECK(load.Complete() == 1);
  CHECK(VS::Menu::LiveInformationHelp() == nullptr);
  CHECK(UnlockNotifications::Advance() == UnlockNotifications::kCheckBreakArt);
}

TEST_CASE("Restoring learned actions includes native-only abilities",
          "[battle-abilities-live][action-unlock]") {
  const LiveFoundationFixture fixture;
  const auto identity = VS::Content::BreakArtActionIdentity(1, 1);
  const auto runtime_index = VS::Battle::LiveActionRuntimeIndex(identity);
  REQUIRE(runtime_index.has_value());
  REQUIRE(*runtime_index >= static_cast<int>(VS::Content::kActionCount));
  VS::Battle::ApplyLearnedActionUnlocks({std::string(identity)});

  CHECK(VS::State::IsActionUnlocked(identity));
  CHECK(VS::Battle::LiveActionUnlocked(*runtime_index));
}

TEST_CASE("An unavailable unlock message cannot stall a learned art",
          "[battle-abilities-live][ability-refusal]") {
  LiveFoundationFixture fixture;
  const auto learning = VS::test_support::DefaultLearningCatalog();
  fixture.catalog.text["strings"].erase(std::string(VS::Content::kArtNotice));
  fixture.catalog.Publish(&learning);
  const UnlockNotifications unlock(true, false);
  REQUIRE(UnlockNotifications::Advance() ==
          UnlockNotifications::kUpdateBreakArt);
  CHECK(VS::State::IsActionUnlocked(VS::Content::BreakArtActionIdentity(1, 1)));
  CHECK(VS::Menu::LiveInformationHelp() == nullptr);
  CHECK(VS::Menu::textBoxes[kInformationBox].flags.done != 0);
}

TEST_CASE("Locked ability help keeps full-width text inside the box",
          "[battle-abilities-live][ability-refusal]") {
  const LiveFoundationFixture fixture;
  const auto id = VS::Content::kChainLocked;
  const auto text = VS::Content::ParseNativeText(std::string(49, 'A'), id);
  if (!text) FAIL(text.error());
  REQUIRE(VS::Menu::BindLiveInformationText(id, *text));
  const auto* layout = VS::Menu::LiveInformationHelp();
  REQUIRE(layout != nullptr);
  REQUIRE(layout->glyphs.size() == 49);
  CHECK(layout->glyphs.front().x >= 0);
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
  const auto& row = screen.ability_text.front();
  REQUIRE(row.name.size() == 2);
  CHECK(row.name.front().kind == VS::Content::TextTokenKind::kSpacing);
  CHECK(row.name.front().advance == 16);
  CHECK(row.name.back().identity == "1");
  CHECK(row.help_id == "text.ability.heavy-shot.help");
  // The highlighted ability's Risk is drawn on the first assignment frame.
  CHECK(fixture.FirstAssignmentHeaders() ==
        std::array<std::string, 2>{"#255", "RISK"});
}

TEST_CASE(
    "Chain and Defense draw the assignment pointer beside the selected row",
    "[battle-ability-terminal-live][ability-pointer]") {
  LiveTerminalFixture fixture;
  const bool defense = GENERATE(false, true);
  static_cast<void>(fixture.RequireList(defense));
  static_cast<void>(fixture.FirstAssignmentHeaders());
  fixture.ResetFrame();
  fixture.IdleRows();
  REQUIRE(LiveTerminalFixture::RunAbilities() == 0);
  const auto draws = render_tests::ListedItems();
  const auto cursor = std::ranges::find_if(draws, [](const auto& draw) {
    const auto& origin = draw.polygon.corners.front();
    return origin.u == 32 && origin.v == 48;
  });
  REQUIRE(cursor != draws.end());
  const auto& tip = cursor->polygon.corners.front();
  CHECK(tip.x == 180);
  CHECK(tip.y == 42);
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

TEST_CASE("The unavailable chain row skips one glyph but keeps locked help",
          "[battle-ability-terminal-live][ability-refusal]") {
  LiveTerminalFixture fixture;
  fixture.catalog.text["strings"]["text.ability.chain"] =
      "\xC3\xA9"
      "lan";
  const auto learning = VS::test_support::DefaultLearningCatalog();
  fixture.catalog.Publish(&learning);
  VS::Battle::SetLiveActionUnlocked(kAction, false);
  framework::SessionState().submenu_states[kAbilitiesState] = kCategoriesPhase;
  REQUIRE(LiveTerminalFixture::RunAbilities() == 0);
  const auto& rows = framework::SessionState().main_menu.list_text;
  REQUIRE(rows.size() == 2);
  CHECK(rows.front().name_markup == "lan");
  CHECK(rows.front().help == VS::Content::kChainLocked);
  CHECK(fixture.types.front() == 0);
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

TEST_CASE("Player observation reads an action name without a text-table alias",
          "[battle-ability-terminal-live][player][diagnostics]") {
  LiveTerminalFixture fixture;
  ValueRestore<decltype(VS::Battle::actionState)> saved_action{
      VS::Battle::actionState};
  ValueRestore<decltype(VS::Battle::actors)> saved_actors{VS::Battle::actors};
  VS::Battle::actionState = nullptr;
  VS::Battle::actors = {};
  const VS::test_support::BattleCatalogRoot catalogs;
  framework::WithLiveContext([](framework::Context& ctx) {
    const std::array rows{
        framework::RowText{.name = {},
                           .description = {},
                           .name_id = "action.practice",
                           .name_markup = "Practice{spacing:6}Wave"}};
    framework::CreateMenuRows(ctx, 1, 3, rows, std::array<std::int32_t, 1>{});
  });
  VS::Game::EncounterState base;
  base.ready = true;
  base.control_mode = 5;
  base.menu_state = kMainMenuAbilities;
  const auto observed = VS::Game::InspectPlayerObservation(base);
  REQUIRE(observed.menu.rows.size() == 1);
  CHECK(observed.menu.rows.front().text == "Practice Wave");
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
