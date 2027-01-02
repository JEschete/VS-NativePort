#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Boot/SessionLive.hpp"
#include "Content/DiscLayout.hpp"
#include "Input/ControllerLive.hpp"
#include "Menu/OverlayLoadFixture.hpp"
#include "Menu/StatusTerminalLiveFixture.hpp"
#include "Render/DrawList.hpp"
#include "Render/Frame.hpp"

using VS::Content::disc::Locate;

namespace {
namespace st = VS::Menu::Status;
namespace fw = VS::Menu::Framework;
namespace memory = VS::Core::Memory;
using status_terminal_live_tests::Fixture;

template <typename Entry>
Entry ModuleEntry(unsigned address, Entry expected) {
  auto* resolved = VS::Content::ResolveModuleAddress(
      VS::Content::ModuleSymbols(), "MENU/MENU4.PRG", address);
  CHECK(resolved == reinterpret_cast<void*>(expected));
  if (resolved == nullptr) {
    throw std::runtime_error("missing status terminal module entry");
  }
  return reinterpret_cast<Entry>(resolved);
}

struct ReloadFixture : Fixture {
  const VS::Content::ItemCatalog* catalog =
      VS::Content::DataStore::Get()->Items();

  void Prime() {
    REQUIRE(st::LiveUpdateEquipmentDetails(2) == 0);
    REQUIRE(st::LiveUpdateEquipmentList(0) == 0);
    st::terminal_live::TerminalState().detail = {7, 2, 4, 5, 6};
    st::terminal_live::TerminalState().list = {3, 8};
    st::terminal_live::TerminalState().screen = {.animation_wait = 9,
                                                 .screen_enabled = 1,
                                                 .cursor_animation = 10,
                                                 .saved_projection = 333,
                                                 .prompt_animation = 6};
    auto& saved = st::terminal_live::TerminalState().screen.saved_view;
    for (auto& row : saved.rotation.m) {
      row.fill(-17);
    }
    saved.rotation_padding = 23;
    saved.translation = {1, 2, 3};
    saved.camera = {{4, 5, 6}, 7, {8, 9, 10}, 11, {12, 13, 14}, 15, 16};
    st::StatusScreen().selected_stat_row = 6;
    VS::Render::projectionDistance = 777;
    VS::Render::FrameScratchpad().camera.position.vx = 1234;
    VS::Render::FrameScratchpad().camera.angles.pad = 77;
    VS::Menu::Framework::SessionState().equipment_row = 5;
    VS::Battle::stringContext.strings[0] =
        VS::Menu::Framework::SessionWorkspace().strings.data();
    *State() = 7;
  }

  static void CheckUnchanged(const st::EquipmentDetailState& detail,
                             const st::EquipmentListState& list,
                             const st::StatusTerminalState& screen) {
    CHECK(st::LiveEquipmentDetailControllerState() == detail);
    CHECK(st::LiveEquipmentListControllerState() == list);
    CHECK(st::LiveStatusTerminalControllerState() == screen);
    CHECK(st::StatusScreen().selected_stat_row == 6);
  }

  static void CheckReset() {
    CHECK(st::LiveEquipmentDetailControllerState() ==
          st::EquipmentDetailState{});
    CHECK(st::LiveEquipmentListControllerState() == st::EquipmentListState{});
    CHECK(st::LiveStatusTerminalControllerState() == st::StatusTerminalState{});
    CHECK(st::StatusScreen().selected_stat_row == 0);
  }

  void CheckBorrowedOwners(bool cold) {
    CHECK(VS::Menu::Framework::SessionWorkspace().rows.data() == workspace);
    CHECK(memory::LivePayloadCapacity(workspace).has_value());
    REQUIRE(fw::LiveItemTextReady());
    CHECK(VS::Content::DataStore::Get()->Items() == catalog);
    CHECK(VS::Battle::actors[0] == &actor);
    CHECK(actor.stats == &stats);
    CHECK(VS::Menu::Framework::SessionState().equipment_row == 5);
    CHECK(VS::Battle::stringContext.strings[0] ==
          (cold ? nullptr
                : VS::Menu::Framework::SessionWorkspace().strings.data()));
  }

  void CheckOtherAndPending() {
    const auto detail = st::LiveEquipmentDetailControllerState();
    const auto list = st::LiveEquipmentListControllerState();
    const auto screen = st::LiveStatusTerminalControllerState();
    {
      menu_overlay_tests::Load other(
          3, {Locate("MENU/MENU2.PRG").lba, Locate("MENU/MENU2.PRG").size});
      REQUIRE(other.Complete() == 1);
    }
    CheckUnchanged(detail, list, screen);
    {
      menu_overlay_tests::Load pending(
          5, {Locate("MENU/MENU4.PRG").lba, Locate("MENU/MENU4.PRG").size});
      REQUIRE(pending.Poll() == 0);
      CheckUnchanged(detail, list, screen);
    }
  }

  static void ResetThroughBoundary(bool cold) {
    if (cold) {
      const auto entry = +[] { return 0; };
      REQUIRE(VS::Boot::RunLiveSessionLoop(entry, entry) == 0);
    } else {
      menu_overlay_tests::Load load(
          5, {Locate("MENU/MENU4.PRG").lba, Locate("MENU/MENU4.PRG").size});
      REQUIRE(load.Complete() == 1);
    }
  }

  void Reenter(bool cold) {
    IdleRows();
    if (cold) {
      CHECK(VS::Actors::actorRecords[1] == nullptr);
    }
    *State() = 3;
    const auto refused = st::RefusedLiveTerminalControllerCount();
    REQUIRE(ModuleEntry(0x801064D4, &st::LiveUpdateStatusTerminal)(State()) ==
            0);
    CHECK(st::RefusedLiveTerminalControllerCount() == refused);
    CHECK(*State() == 5);
    CHECK(st::LiveStatusTerminalControllerState().saved_projection == 777);
    CHECK(st::LiveStatusTerminalControllerState().screen_enabled == 0);
  }

  void AdvanceReentry() {
    BindFrame();
    const auto refused = st::RefusedLiveTerminalControllerCount();
    REQUIRE(st::LiveUpdateStatusTerminal(State()) == 0);
    CHECK(st::RefusedLiveTerminalControllerCount() == refused);
    REQUIRE(VS::Actors::actorRecords[1] != nullptr);
    CHECK(st::LiveStatusTerminalControllerState().screen_enabled == 1);
  }
};

// The Status screen as UpdateMainMenu dispatches it through its state byte.
struct DispatchFixture : Fixture {
  static constexpr auto kStateIndex =
      static_cast<std::size_t>(fw::Submenu::kStatus) + 1;
  static constexpr int kStaleRow = 77;
  status_terminal_live_tests::ValueRestore<std::uint8_t> saved_state{
      fw::SessionState().submenu_states[kStateIndex]};

  DispatchFixture() = default;
  ~DispatchFixture() { fw::DestroyLiveMenuScreens(); }
  DispatchFixture(const DispatchFixture&) = delete;
  DispatchFixture& operator=(const DispatchFixture&) = delete;
  DispatchFixture(DispatchFixture&&) = delete;
  DispatchFixture& operator=(DispatchFixture&&) = delete;

  // One framework frame from `state`; returns the state it leaves.
  static char Run(char state) {
    fw::SessionState().submenu_states[kStateIndex] = state;
    REQUIRE(fw::RunLiveSubmenu(static_cast<int>(fw::Submenu::kStatus),
                               static_cast<int>(kStateIndex)) == 0);
    return static_cast<char>(fw::SessionState().submenu_states[kStateIndex]);
  }

  // Runs frames from `state` until it changes or `limit` frames pass.
  static char RunWhile(char state, int limit) {
    for (int frame = 0; frame < limit; ++frame) {
      const char next = Run(state);
      if (next != state) {
        return next;
      }
    }
    return state;
  }

  // RunWhile over frames that each start a fresh primitive buffer.
  char DrawWhile(char state, int limit) {
    for (int frame = 0; frame < limit; ++frame) {
      BeginFrame();
      const char next = Run(state);
      if (next != state) {
        return next;
      }
    }
    return state;
  }

  // Runs drawn frames from `state` until the screen reports its exit; true
  // when it exits within `limit` frames and clears its state byte.
  bool DrawUntilExit(char state, int limit) {
    fw::SessionState().submenu_states[kStateIndex] = state;
    for (int frame = 0; frame < limit; ++frame) {
      BeginFrame();
      if (fw::RunLiveSubmenu(static_cast<int>(fw::Submenu::kStatus),
                             static_cast<int>(kStateIndex)) != 0) {
        return fw::SessionState().submenu_states[kStateIndex] == 0;
      }
    }
    return false;
  }

  // The equipment list holds the rows it created and its cursor is fresh.
  static void CheckListHeld() {
    CHECK(fw::SessionItemRows().items != nullptr);
    CHECK(fw::SessionState().main_menu.sub_menu_row_count != 0);
    CHECK(fw::SessionState().main_menu.selected_row != kStaleRow);
    CHECK(fw::LiveSelectedRow() == -1);
  }

  // Changes the published frame and view behind the owned screen's back.
  static void Disturb(const st::TerminalFrame& frame,
                      const st::TerminalView& view) {
    auto mutated_frame = frame;
    mutated_frame.selected_actor = 0;
    auto mutated_view = view;
    ++mutated_view.camera.far_clip;
    st::terminal_live::StoreFrame(mutated_frame);
    st::terminal_live::StoreView(mutated_view);
  }
};

// A Status screen opened over another menu and left with Triangle.
struct QuitFixture : DispatchFixture {
  static constexpr std::uint8_t kOpenStatus = 0x42;
  static constexpr std::uint8_t kBattleMenu = 5;
  static constexpr std::uint32_t kTriangle = 16;
  static constexpr char kInspect = 5;
  static constexpr char kWaitQuitBattle = 13;
  static constexpr char kQuitBattle = 14;
  static constexpr int kFrameLimit = 64;
  status_terminal_live_tests::ValueRestore<std::uint32_t> saved_pressed{
      VS::Input::LiveControllerState().buttons.pressed};
  status_terminal_live_tests::ValueRestore<
      decltype(fw::SessionState().main_menu.cursor_color)>
      saved_cursor{fw::SessionState().main_menu.cursor_color};
  status_terminal_live_tests::ArrayRestore<char*,
                                           std::size(VS::Battle::limbNames)>
      saved_limb_names{VS::Battle::limbNames.data()};
  // The fixture's limbs all use name 1, which the limb panel draws.
  std::array<char, 2> limb_name{0x51, static_cast<char>(0xE7)};

  QuitFixture() {
    VS::Battle::limbNames[1] = limb_name.data();
    fw::SessionState().control.current_menu = kOpenStatus;
    fw::SessionState().main_menu.cursor_color = 1;
    VS::Input::LiveControllerState().buttons.pressed = 0;
  }

  // Holds Triangle on Inspect until its shown limb panel takes it.
  char QuitFromInspect() {
    VS::Input::LiveControllerState().buttons.pressed = kTriangle;
    return DrawWhile(kInspect, kFrameLimit);
  }

  void CheckQuitToBattle() {
    REQUIRE(QuitFromInspect() == kWaitQuitBattle);
    REQUIRE(Run(kWaitQuitBattle) == kQuitBattle);
    CHECK(fw::SessionState().control.current_menu == kOpenStatus);
    CHECK(fw::LiveItemTextReady());
    CHECK(DrawUntilExit(kQuitBattle, kFrameLimit));
    CHECK(fw::SessionState().control.current_menu == kBattleMenu);
    CHECK_FALSE(fw::LiveItemTextReady());
  }
};
}  // namespace

TEST_CASE("Framework status dispatch owns its terminal controller state",
          "[status-terminal][status-terminal-framework][F02682]") {
  DispatchFixture fixture;
  const auto legacy_state = st::LiveStatusTerminalControllerState();
  const auto refused = st::RefusedLiveTerminalControllerCount();
  CHECK(DispatchFixture::Run(3) == 5);
  CHECK(st::LiveStatusTerminalControllerState() == legacy_state);
  CHECK(st::RefusedLiveTerminalControllerCount() == refused);
}

TEST_CASE("Framework status frames keep their owned frame and view",
          "[status-terminal][status-terminal-framework][F02682]") {
  DispatchFixture fixture;
  status_terminal_live_tests::ValueRestore<st::EquipmentDetailState>
      saved_detail{st::terminal_live::TerminalState().detail};
  status_terminal_live_tests::ValueRestore<st::EquipmentListState> saved_list{
      st::terminal_live::TerminalState().list};
  const st::EquipmentDetailState legacy_detail{7, 2, 4, 5, 6};
  const st::EquipmentListState legacy_list{3, 8};
  st::terminal_live::TerminalState().detail = legacy_detail;
  st::terminal_live::TerminalState().list = legacy_list;
  const auto refused = st::RefusedLiveTerminalControllerCount();
  REQUIRE(DispatchFixture::Run(3) == 5);
  const auto owned_frame = st::terminal_live::LoadFrame();
  const auto owned_view = st::terminal_live::LoadView();
  CHECK(owned_frame.selected_actor == 1);
  DispatchFixture::Disturb(owned_frame, owned_view);
  static_cast<void>(DispatchFixture::Run(7));
  CHECK(st::terminal_live::LoadFrame().selected_actor ==
        owned_frame.selected_actor);
  CHECK(st::terminal_live::LoadView() == owned_view);
  static_cast<void>(DispatchFixture::Run(7));
  static_cast<void>(DispatchFixture::Run(7));
  CHECK(st::LiveEquipmentDetailControllerState() == legacy_detail);
  CHECK(st::LiveEquipmentListControllerState() == legacy_list);
  CHECK(st::RefusedLiveTerminalControllerCount() == refused);
}

TEST_CASE("Framework status frames borrow fields their owners keep",
          "[status-terminal][status-terminal-framework][F02682]") {
  DispatchFixture fixture;
  status_terminal_live_tests::ValueRestore<std::uint32_t> saved_pressed{
      VS::Input::LiveControllerState().buttons.pressed};
  status_terminal_live_tests::ValueRestore<VS::Input::Settings> saved_settings{
      VS::Input::LiveSettings()};
  constexpr std::uint8_t kOpenStatus = 0x42;
  constexpr std::uint32_t kTriangle = 16;
  constexpr char kWaitQuitBattle = 13;
  fw::SessionState().control.current_menu = kOpenStatus;
  VS::Input::LiveSettings().cursor_memory = 1;
  fw::SessionState().equipment_row = 3;
  VS::Input::LiveControllerState().buttons.pressed = 0;
  REQUIRE(DispatchFixture::Run(3) == 5);
  CHECK(fw::SessionState().control.current_menu == kOpenStatus);
  CHECK(VS::Input::LiveSettings().cursor_memory == 1);
  CHECK(fw::SessionState().equipment_row == 3);
  char state = 7;
  for (int frame = 0; frame < 64 && state == 7; ++frame) {
    state = DispatchFixture::Run(7);
  }
  REQUIRE(state == 8);
  // Defense reads this frame's press before its first call-out.
  VS::Input::LiveControllerState().buttons.pressed = kTriangle;
  CHECK(DispatchFixture::Run(9) == kWaitQuitBattle);
}

TEST_CASE("Framework status frames hand the State the menu fields it owns",
          "[status-terminal][status-terminal-framework][F02682]") {
  using Quit = QuitFixture;
  Quit fixture;
  const auto refused = st::RefusedLiveTerminalControllerCount();
  REQUIRE(DispatchFixture::Run(3) == Quit::kInspect);
  // An inspected limb clears the colour the screen opened with.
  REQUIRE(DispatchFixture::Run(Quit::kInspect) == Quit::kInspect);
  CHECK(fw::SessionState().main_menu.cursor_color == 0);
  fixture.CheckQuitToBattle();
  CHECK(st::RefusedLiveTerminalControllerCount() == refused);
}

TEST_CASE("A main menu Status entry runs from the step its raise sets",
          "[status-terminal][status-terminal-framework][F02682]") {
  DispatchFixture fixture;
  status_terminal_live_tests::ValueRestore<signed char> saved_loaded{
      fw::SessionState().loaded_sub_menu};
  status_terminal_live_tests::ValueRestore<std::uint8_t> saved_event{
      fw::SessionState().opened_without_main_menu};
  status_terminal_live_tests::ValueRestore<int> saved_restrictions{
      fw::SessionState().action_restrictions};
  status_terminal_live_tests::ValueRestore<VS::Battle::Actor*> saved_character{
      VS::Battle::characterState};
  constexpr int kStatusMenu = static_cast<int>(DispatchFixture::kStateIndex);
  constexpr char kRaising = 1;
  constexpr char kRunning = 3;
  constexpr char kInspect = 5;
  fw::SessionState().loaded_sub_menu = static_cast<signed char>(kStatusMenu);
  fw::SessionState().opened_without_main_menu = 0;
  fw::SessionState().action_restrictions = 0;
  fw::SessionState().control.loading = 0;
  VS::Battle::characterState = &fixture.actor;
  fw::SessionState().submenu_states[DispatchFixture::kStateIndex] = kRaising;
  constexpr std::uint8_t kRowTextEnd = 0xFF;
  fw::MenuRow& title = fw::LiveMenuRow(static_cast<int>(fw::Submenu::kStatus));
  title.state = fw::RowState::kIdle;
  title.text[0] = kRowTextEnd;
  fixture.BindFrame();
  // The overlay is already loaded, so the raise and the first Status frame
  // share one framework frame; the title still slides.
  fw::UpdateLiveMainMenu(kStatusMenu);
  REQUIRE(fw::SessionState().submenu_states[DispatchFixture::kStateIndex] ==
          kRunning);
  char state = kRunning;
  for (int frame = 0; frame < 64 && state == kRunning; ++frame) {
    fixture.BeginFrame();
    fw::UpdateLiveMainMenu(kStatusMenu);
    state = static_cast<char>(
        fw::SessionState().submenu_states[DispatchFixture::kStateIndex]);
  }
  CHECK(state == kInspect);
}

TEST_CASE("A reset framework status screen reloads the entry view",
          "[status-terminal][status-terminal-framework][F02682]") {
  DispatchFixture fixture;
  REQUIRE(DispatchFixture::Run(3) == 5);
  DispatchFixture::Disturb(st::terminal_live::LoadFrame(),
                           st::terminal_live::LoadView());
  static_cast<void>(DispatchFixture::Run(7));
  fw::DestroyLiveMenuScreens();
  REQUIRE(fw::UnloadLiveItemTextWhenReady() == 1);
  REQUIRE_FALSE(fw::LiveItemTextReady());
  auto entry_view = st::terminal_live::LoadView();
  entry_view.translation.x += 123;
  st::terminal_live::StoreView(entry_view);
  static_cast<void>(DispatchFixture::Run(3));
  CHECK(fw::LiveItemTextReady());
  CHECK(st::terminal_live::LoadView().translation.x ==
        entry_view.translation.x);
}

TEST_CASE("Status terminal module entries drive real detail and list rows",
          "[status-terminal][status-terminal-production][F02675][F02676]") {
  Fixture fixture;
  const auto refused = st::RefusedLiveTerminalControllerCount();
  REQUIRE(ModuleEntry(0x80104F80, &st::LiveUpdateEquipmentDetails)(2) == 0);
  CHECK(fw::LiveMenuRow(11).selected == 1);
  CHECK(fw::LiveMenuRow(11).target0 == 155);
  REQUIRE(ModuleEntry(0x80105970, &st::LiveUpdateEquipmentList)(0) == 0);
  CHECK(st::LiveEquipmentListControllerState().phase == 1);
  CHECK(VS::Menu::Framework::SessionItemRows().items != nullptr);
  CHECK(st::RefusedLiveTerminalControllerCount() == refused);
}

namespace {
void CheckStatusBackdrop() {
  st::StatusScreen().fade_screen = 1;
  ModuleEntry(0x80105E94, &st::LiveDrawModelSlideFade)();
  CHECK(render_tests::ListedItems().size() == 1);
  ModuleEntry(0x80105F60, &st::LiveDrawBackground)();
  CHECK(render_tests::ListedItems().size() == 5);
  int scene = 0;
  VS::Render::GameFrameDrawList().Draw(
      [&](const auto&) { ++scene; },
      [](const auto&) { FAIL("Status backdrop cannot follow the inset UI"); });
  CHECK(scene == 5);
}
}  // namespace

TEST_CASE(
    "Status terminal module renderers consume current frame owners",
    "[status-terminal][status-terminal-production][F02677][F02678][F02679]") {
  Fixture fixture;
  const auto refused = st::RefusedLiveTerminalControllerCount();
  CheckStatusBackdrop();
  fixture.BindFrame();
  st::StatusScreen().fade_screen = 0;
  st::StatusScreen().delay_screen_update = 2;
  VS::Actors::actorRecords[1]->collision_height = 32768;
  ModuleEntry(0x80106150, &st::LiveDrawFrame)();
  CHECK(VS::Render::FrameScratchpad().camera.look_at.vy == -67108864);
  CHECK(st::StatusScreen().delay_screen_update == 1);
  CHECK(VS::Render::packetScratch.primitive_cursor ==
        fixture.primitives.data());
  CHECK(render_tests::ListedItems().size() == 4);
  CHECK(st::RefusedLiveTerminalControllerCount() == refused);
}

TEST_CASE(
    "Production MENU4 and cold boundaries reset terminal owners before reentry",
    "[status-terminal][status-terminal-production][status-terminal-reload]["
    "F02682]") {
  ReloadFixture fixture;
  const bool cold = GENERATE(false, true);
  fixture.Prime();
  fixture.CheckOtherAndPending();
  const auto current = st::terminal_live::LoadView();
  const auto refused = memory::RefusedLiveHeapRequestCount();
  ReloadFixture::ResetThroughBoundary(cold);
  ReloadFixture::CheckReset();
  fixture.CheckBorrowedOwners(cold);
  CHECK(st::terminal_live::LoadView() == current);
  CHECK(VS::Render::projectionDistance == 777);
  CHECK(*fixture.State() == 7);
  CHECK(memory::RefusedLiveHeapRequestCount() == refused);
  fixture.Reenter(cold);
  fixture.AdvanceReentry();
}

TEST_CASE("Framework status equipment list keeps the rows it creates",
          "[status-terminal][status-terminal-framework][F02682]") {
  DispatchFixture fixture;
  REQUIRE(DispatchFixture::Run(3) == 5);
  REQUIRE(DispatchFixture::RunWhile(7, 64) == 8);
  fixture.IdleRows();
  // No list is held and the cursor is stale until the list replaces them.
  fw::SessionItemRows() = {};
  fw::SessionState().main_menu.sub_menu_row_count = 0;
  fw::SessionState().main_menu.selected_row = DispatchFixture::kStaleRow;
  const auto refused = st::RefusedLiveTerminalControllerCount();
  CHECK(DispatchFixture::RunWhile(8, 16) == 8);
  CHECK(st::RefusedLiveTerminalControllerCount() == refused);
  DispatchFixture::CheckListHeld();
}
