#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <span>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Battle/AbilityState.hpp"
#include "Battle/ActionCatalogLive.hpp"
#include "Battle/Actor.hpp"
#include "Boot/SessionLive.hpp"
#include "Content/DiscLayout.hpp"
#include "Content/MagicText.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Field/RoomStateLive.hpp"
#include "Input/ControllerLive.hpp"
#include "Menu/CommandTextFixture.hpp"
#include "Menu/EquipmentDetailControllersLiveFixture.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/Menus.hpp"
#include "Menu/Magic.hpp"
#include "Menu/MagicCostsLive.hpp"
#include "Menu/MagicMenusLive.hpp"
#include "Menu/MagicTerminalLive.hpp"
#include "Menu/MenuSessionRestore.hpp"
#include "Menu/OverlayLoadFixture.hpp"
#include "Menu/TextBoxTextLive.hpp"
#include "Render/UiPacketsLive.hpp"
#include "State/Progress.hpp"
#include "State/StateFlags.hpp"

using VS::Content::disc::Locate;

using VS::Legacy::isendprim;
using VS::Legacy::nextPrim;
using VS::Legacy::P_TAG;

namespace {
namespace magic = VS::Menu::Magic;
namespace framework = VS::Menu::Framework;
using equipment_detail_tests::ArrayRestore;
using equipment_detail_tests::ValueRestore;
constexpr std::array kActions{106, 13, 30, 48};
constexpr std::size_t kRetainedCursor = 31;
constexpr std::size_t kSavePoint = 3;
constexpr std::size_t kRankSelected = 12;
constexpr std::size_t kRankCount = 13;
constexpr std::size_t kPacketLimit = 128;
constexpr std::size_t kGlyphWords = 4;
constexpr std::size_t kArrowWords = 9;
constexpr std::uint32_t kRankGlyphCommand = 0x66;
constexpr std::uint32_t kRankClut = 0x37F5;
constexpr std::size_t kExpectedGlyphs = 10;

int RunFrameworkMagicFrame();

struct MagicLiveFixture : equipment_detail_tests::LiveFixture {
  VS::test_support::CommandTextFixture action_catalog;
  std::vector<std::byte> arena = std::vector<std::byte>(0x20000);
  VS::Core::Memory::ScopedLiveGameHeap heap{arena};
  ValueRestore<decltype(VS::State::unlockedActionIds)> saved_action_unlocks{
      VS::State::unlockedActionIds};
  ArrayRestore<std::uint8_t, std::size(VS::State::learnedActionFlags)>
      saved_legacy_unlocks{VS::State::learnedActionFlags};
  ValueRestore<decltype(VS::Battle::characterState)> saved_actor{
      VS::Battle::characterState};
  ValueRestore<VS::Battle::Actor*> saved_ashley{VS::Battle::actors[0]};
  ValueRestore<decltype(VS::State::stateFlags)> saved_flags{
      VS::State::stateFlags};
  ValueRestore<VS::Input::Settings> saved_settings{VS::Input::LiveSettings()};
  menu_session_tests::SavedMenuControl saved_control;
  ValueRestore<decltype(VS::Menu::Framework::SessionState().action_selection)>
      saved_action{VS::Menu::Framework::SessionState().action_selection};
  ValueRestore<decltype(VS::Menu::Framework::SessionState().shortcut_invoked)>
      saved_shortcut{VS::Menu::Framework::SessionState().shortcut_invoked};
  ValueRestore<VS::Menu::Framework::TrackedItems> saved_items{
      VS::Menu::Framework::SessionItemRows()};
  ValueRestore<decltype(VS::Menu::Framework::SessionState()
                            .main_menu.display_action_cost)>
      saved_cost{
          VS::Menu::Framework::SessionState().main_menu.display_action_cost};
  ValueRestore<
      decltype(VS::Menu::Framework::SessionState().action_restrictions)>
      saved_restrictions{
          VS::Menu::Framework::SessionState().action_restrictions};
  ArrayRestore<std::uint8_t, std::size(magic::warlockSpellIds)> saved_warlock{
      magic::warlockSpellIds};
  ArrayRestore<std::uint8_t, std::size(magic::shamanSpellIds)> saved_shaman{
      magic::shamanSpellIds};
  ArrayRestore<std::uint8_t, std::size(magic::sorcererSpellIds)> saved_sorcerer{
      magic::sorcererSpellIds};
  ArrayRestore<std::uint8_t, std::size(magic::enchanterSpellIds)>
      saved_enchanter{magic::enchanterSpellIds};
  ArrayRestore<std::uint8_t,
               std::size(VS::Menu::Framework::cursorBrightnessAnimation)>
      saved_brightness{VS::Menu::Framework::cursorBrightnessAnimation};
  VS::Battle::Actor actor{};
  VS::Battle::ActorStats stats{};

  MagicLiveFixture() {
    framework::ResetLiveMainMenuStatics();
    VS::Battle::characterState = &actor;
    VS::Battle::actors[0] = &actor;
    actor.stats = &stats;
    stats.current_mp = 500;
    VS::State::stateFlags = {};
    VS::Input::LiveSettings().cursor_memory = 0;
    menu_session_tests::ClearMenuControl();
    VS::Menu::Framework::SessionState().action_selection = {};
    VS::Menu::Framework::SessionState().shortcut_invoked = 0;
    VS::Menu::Framework::SessionMenuMemory() = {};
    VS::Menu::Framework::SessionState().action_restrictions = 0;
    for (auto& rule : action_catalog.definitions.actions) {
      rule.kind = 0;
      rule.cost = 0;
      rule.recovery_delay = 0;
    }
    InitializeStrings();
    InitializeSpells();
  }
  ~MagicLiveFixture() {
    CloseList();
    framework::DestroyLiveMenuScreens();
    framework::ResetLiveMainMenuStatics();
  }
  void InitializeStrings() {
    auto& strings = action_catalog.text["strings"];
    for (const auto id : VS::Content::kMagicTextIds) strings[id] = "School";
    for (const auto id : VS::Content::kTeleportTextIds) strings[id] = "Travel";
  }
  void InitializeSpells() {
    const std::array<std::span<std::uint8_t>, 4> schools{
        magic::warlockSpellIds, magic::shamanSpellIds, magic::sorcererSpellIds,
        magic::enchanterSpellIds};
    for (std::size_t school = 0; school < schools.size(); ++school) {
      std::ranges::fill(schools[school], std::uint8_t{0});
      schools[school][0] = static_cast<std::uint8_t>(kActions[school]);
      VS::Battle::SetLiveActionUnlocked(kActions[school], true);
      action_catalog.definitions.actions.at(kActions[school]).name =
          "Healing Winds Across the City";
    }
    action_catalog.Publish();
  }
  void CloseList() {
    if (VS::Menu::Framework::SessionItemRows().items != nullptr) {
      static_cast<void>(framework::CloseLiveRowsAndRememberCursor());
    }
    framework::ClearLiveMenuExcept(framework::kNoRow);
  }
  void OpenSchool(std::size_t school) {
    VS::Menu::Framework::SessionState().submenu_states[0] =
        static_cast<char>(6 + school * 2);
    REQUIRE(RunFrameworkMagicFrame() == 0);
    IdleRows();
    REQUIRE(RunFrameworkMagicFrame() == 0);
    REQUIRE(VS::Menu::Framework::SessionState().main_menu.sub_menu_row_count ==
            1);
    IdleRows();
  }
  void CheckSchoolRow(std::size_t school, int flags) const {
    const auto item = FirstItem();
    CHECK(VS::Menu::Framework::SessionState().main_menu.sub_menu_row_count ==
          1);
    CHECK(item.flags == flags);
    const auto& labels = framework::SessionState().main_menu.list_text;
    REQUIRE(labels.size() == 1);
    if (school == 0) {
      CHECK(labels.front().name == "text.magic.warlock.solid-shock");
      CHECK(labels.front().name_markup.empty());
    } else {
      const auto& rule =
          action_catalog.definitions.actions.at(kActions.at(school));
      CHECK(labels.front().name == rule.id);
      CHECK(labels.front().name_markup == "Healing Winds Across the City");
    }
  }
  void EnterRanks() {
    VS::Battle::SetLiveActionUnlocked(kActions[0] + 1, true);
    VS::Menu::Framework::SessionState().submenu_states[0] = 7;
    REQUIRE(RunFrameworkMagicFrame() == 0);
    IdleRows();
    VS::Menu::Framework::SessionState().main_menu.selected_row = 0;
    static_cast<void>(framework::CloseLiveRowsAndRememberCursor());
    REQUIRE(RunFrameworkMagicFrame() == 0);
    IdleRows();
    REQUIRE(RunFrameworkMagicFrame() == 0);
    REQUIRE(framework::LiveMenuCursorMemory()[kRankCount] == 2);
    framework::LiveMenuCursorMemory()[kRankSelected] = 0;
  }
  static void ResetThroughBoundary(bool cold) {
    if (cold) {
      const auto entry = +[] { return 0; };
      REQUIRE(VS::Boot::RunLiveSessionLoop(entry, entry) == 0);
    } else {
      menu_overlay_tests::Load load(
          1, {Locate("MENU/MENU0.PRG").lba, Locate("MENU/MENU0.PRG").size});
      REQUIRE(load.Complete() == 1);
    }
  }
};

struct RankPacketCounts {
  std::size_t glyphs = 0;
  std::size_t arrows = 0;
};

RankPacketCounts CountRankPackets(const MagicLiveFixture& fixture,
                                  const void* first_packet) {
  const void* packet = first_packet;
  RankPacketCounts counts;
  for (std::size_t visits = 0; packet != nullptr && visits < kPacketLimit;
       ++visits) {
    if (!fixture.Owns(packet)) {
      FAIL("rank drawing linked outside the active frame");
      return counts;
    }
    const auto* words = static_cast<const std::uint32_t*>(packet);
    const auto length = static_cast<const P_TAG*>(packet)->len;
    if (length == kGlyphWords &&
        (words[1] >> VS::Render::kPacketLengthShift) == kRankGlyphCommand) {
      ++counts.glyphs;
      CHECK((words[3] >> framework::kHalfwordShift) == kRankClut);
    }
    if (length == kArrowWords) {
      ++counts.arrows;
    }
    packet = isendprim(packet) ? nullptr : nextPrim(packet);
  }
  CHECK(packet == nullptr);
  return counts;
}

void CheckRankPackets(const MagicLiveFixture& fixture) {
  const auto counts = CountRankPackets(fixture, &fixture.ordering.back());
  CHECK(counts.glyphs == kExpectedGlyphs);
  CHECK(counts.arrows == 1);
}

int RunFrameworkMagicFrame() {
  return framework::RunLiveSubmenu(static_cast<int>(framework::Submenu::kMagic),
                                   0);
}

int ConfirmFirstMagicRow(MagicLiveFixture& fixture) {
  VS::Menu::Framework::SessionState().main_menu.selected_row = 0;
  static_cast<void>(framework::CloseLiveRowsAndRememberCursor());
  int result = 0;
  for (int frame = 0; frame < 8 && result == 0; ++frame) {
    result = RunFrameworkMagicFrame();
    fixture.IdleRows();
  }
  return result;
}

void ResumeMagicAfterAction() {
  VS::Menu::Framework::SessionState().submenu_states[0] = std::bit_cast<char>(
      VS::Menu::Framework::SessionState().control.execute_ability_type);
  VS::Menu::Framework::SessionState().control.current_menu =
      VS::Menu::Framework::SessionState().control.return_state;
}

void CheckMagicActionSelection() {
  CHECK(VS::Menu::Framework::SessionState().action_selection.execute_ability ==
        kActions[0]);
  CHECK(VS::Menu::Framework::SessionState().action_selection.selection_kind ==
        7);
  CHECK(VS::Menu::Framework::SessionState().control.current_menu == 1);
  CHECK(VS::Menu::Framework::SessionState().control.return_state == 0);
  CHECK(VS::Menu::Framework::SessionState().control.execute_ability_type == 6);
  CHECK(VS::Menu::Framework::SessionState().submenu_states[0] == 0);
}

// Framework frames open the Warlock ranks until both learned ranks count.
void EnterFrameworkRanks(MagicLiveFixture& fixture) {
  VS::Battle::SetLiveActionUnlocked(kActions[0] + 1, true);
  VS::Menu::Framework::SessionState().submenu_states[0] = 7;
  REQUIRE(RunFrameworkMagicFrame() == 0);
  fixture.IdleRows();
  REQUIRE(VS::Menu::Framework::SessionState().main_menu.sub_menu_row_count ==
          1);
  VS::Menu::Framework::SessionState().main_menu.selected_row = 0;
  static_cast<void>(framework::CloseLiveRowsAndRememberCursor());
  REQUIRE(RunFrameworkMagicFrame() == 0);
  fixture.IdleRows();
  REQUIRE(RunFrameworkMagicFrame() == 0);
  fixture.IdleRows();
  INFO("Magic rank count after framework initialization: "
       << static_cast<int>(framework::LiveMenuCursorMemory()[kRankCount]));
  REQUIRE(framework::LiveMenuCursorMemory()[kRankCount] == 2);
}

// The rank glyphs go to the overlay text and scene icon layers; only the
// icon layer carries the arrow.
void CheckRankLayers(const MagicLiveFixture& fixture) {
  const auto* text_layer = VS::Render::LiveFrameOrderingEntry(
      VS::Render::LiveOrderingBase::kOverlay, 0);
  const auto* icon_layer = VS::Render::LiveFrameOrderingEntry(
      VS::Render::LiveOrderingBase::kScene, -1);
  REQUIRE(text_layer != nullptr);
  REQUIRE(icon_layer != nullptr);
  const auto text_counts = CountRankPackets(fixture, text_layer);
  const auto icon_counts = CountRankPackets(fixture, icon_layer);
  CHECK(text_counts.glyphs == kExpectedGlyphs);
  CHECK(text_counts.arrows == 0);
  CHECK(icon_counts.glyphs == kExpectedGlyphs);
  CHECK(icon_counts.arrows == 1);
}
}  // namespace

TEST_CASE(
    "A resumed Magic school uses the catalog command rather than a menu offset",
    "[magic-terminal-live][command-titles]") {
  MagicLiveFixture fixture;
  VS::Menu::Framework::SessionState().submenu_states[0] = 6;
  REQUIRE(RunFrameworkMagicFrame() == 0);
  CHECK(fixture.rows[0].native_text_slot != 0);
  CHECK(fixture.rows[0].selected == 1);
  CHECK(fixture.rows[0].target0 == 180);
}

TEST_CASE("Magic framework opens populated restricted school rows",
          "[magic-terminal-live]") {
  MagicLiveFixture fixture;
  const std::size_t school = GENERATE(0U, 1U, 2U, 3U);
  const auto refusals = magic::RefusedMagicMenuCount();
  VS::Menu::Framework::SessionState().action_restrictions = 7;
  fixture.OpenSchool(school);
  fixture.CheckSchoolRow(school, 1);
  CHECK(VS::Input::LiveSettings().cursor_memory == 0);
  CHECK(magic::RefusedMagicMenuCount() == refusals);
}

TEST_CASE("Magic help expires with its program",
          "[magic-terminal-live][menu-overlay-reload]") {
  MagicLiveFixture fixture;
  fixture.OpenSchool(1);
  const auto& labels = framework::SessionState().main_menu.list_text;
  REQUIRE(labels.size() == 1);
  REQUIRE(labels.front().help == "text.magic.shaman.heal.help");
  REQUIRE(VS::Menu::ShowLiveInformationHelp(labels.front().help.value_or("")));
  REQUIRE(VS::Menu::LiveInformationHelp() != nullptr);
  MagicLiveFixture::ResetThroughBoundary(false);
  CHECK(VS::Menu::LiveInformationHelp() == nullptr);
}

TEST_CASE("Magic framework path owns its step outside the submenu byte",
          "[magic-terminal-live][menu-screen]") {
  MagicLiveFixture fixture;
  constexpr int kStateIndex = 0;
  VS::Menu::Framework::SessionState().submenu_states[kStateIndex] = 3;

  CHECK(framework::RunLiveSubmenu(static_cast<int>(framework::Submenu::kMagic),
                                  kStateIndex) == 0);
  CHECK(VS::Menu::Framework::SessionState().submenu_states[kStateIndex] == 3);
  CHECK(VS::Menu::Framework::SessionState().main_menu.sub_menu_row_count == 4);

  VS::Menu::Framework::SessionState().submenu_states[kStateIndex] = 15;
  CHECK(framework::RunLiveSubmenu(static_cast<int>(framework::Submenu::kMagic),
                                  kStateIndex) == 0);
  CHECK(VS::Menu::Framework::SessionState().submenu_states[kStateIndex] == 15);
  CHECK(VS::Menu::Framework::SessionState().main_menu.sub_menu_row_count == 4);
}

TEST_CASE("Magic action exit applies the framework resume contract",
          "[magic-terminal-live][menu-screen]") {
  MagicLiveFixture fixture;
  VS::Menu::Framework::SessionState().submenu_states[0] = 7;

  REQUIRE(RunFrameworkMagicFrame() == 0);
  REQUIRE(VS::Menu::Framework::SessionState().main_menu.sub_menu_row_count ==
          1);
  CHECK(ConfirmFirstMagicRow(fixture) == 1);
  CheckMagicActionSelection();

  ResumeMagicAfterAction();
  CHECK(RunFrameworkMagicFrame() == 0);
  CHECK(VS::Menu::Framework::SessionState().main_menu.sub_menu_row_count == 1);
  fixture.IdleRows();
  CHECK(RunFrameworkMagicFrame() == 0);
  fixture.CheckSchoolRow(0, 0);
}

TEST_CASE("MENU0 completion and cold sessions restart every school owner",
          "[magic-terminal-live][menu-overlay-reload]") {
  MagicLiveFixture fixture;
  const std::size_t school = GENERATE(0U, 1U, 2U, 3U);
  const bool cold = GENERATE(false, true);
  fixture.OpenSchool(school);
  {
    menu_overlay_tests::Load other(
        3, {Locate("MENU/MENU2.PRG").lba, Locate("MENU/MENU2.PRG").size});
    REQUIRE(other.Complete() == 1);
  }
  CHECK(VS::Menu::Framework::SessionState().main_menu.sub_menu_row_count == 1);
  framework::LiveMenuCursorMemory()[kRetainedCursor] = 3;
  fixture.ResetThroughBoundary(cold);
  fixture.OpenSchool(school);
  fixture.CheckSchoolRow(school, 0);
  CHECK(framework::LiveMenuCursorMemory()[kRetainedCursor] == 3);
  CHECK(VS::Battle::LiveActionUnlocked(kActions[school]));
}

TEST_CASE("MENU0 completion and cold sessions also restore teleport ownership",
          "[magic-terminal-live][menu-overlay-reload]") {
  MagicLiveFixture fixture;
  const bool cold = GENERATE(false, true);
  VS::State::stateFlags.teleportation_state = 1;
  VS::State::stateFlags.save_point_states[kSavePoint] = 1;
  VS::Menu::Framework::SessionState().submenu_states[0] = 14;
  REQUIRE(RunFrameworkMagicFrame() == 0);
  fixture.IdleRows();
  fixture.ResetThroughBoundary(cold);
  VS::Menu::Framework::SessionState().submenu_states[0] = 14;
  REQUIRE(RunFrameworkMagicFrame() == 0);
  CHECK(VS::Menu::Framework::SessionState().main_menu.sub_menu_row_count == 1);
  CHECK(VS::Core::Memory::LivePayloadCapacity(
            VS::Menu::Framework::SessionItemRows().items)
            .has_value());
  CHECK(VS::State::stateFlags.save_point_states[kSavePoint] == 1);
}

TEST_CASE("owned teleport update uses its screen state",
          "[magic-terminal-live][menu-screen]") {
  MagicLiveFixture fixture;
  magic::TeleportMenuState first;
  magic::TeleportMenuState second;
  VS::State::stateFlags.teleportation_state = 1;
  VS::State::stateFlags.save_point_states[kSavePoint] = 1;

  REQUIRE(magic::UpdateOwnedTeleportMenuLive(1, first) == 0);
  fixture.IdleRows();
  REQUIRE(magic::UpdateOwnedTeleportMenuLive(0, first) == 0);
  CHECK(first.step == magic::TeleportStep::kHandleInput);
  const auto& labels = framework::SessionState().main_menu.list_text;
  REQUIRE(labels.size() == 1);
  CHECK(labels.front().name == "text.teleport.hall-of-sworn-revenge");
  CHECK(labels.front().help == "text.teleport.hall-of-sworn-revenge.help");
  CHECK(second.step == magic::TeleportStep::kInit);
  CHECK(VS::Menu::Framework::SessionState().main_menu.sub_menu_row_count == 1);
}

TEST_CASE("Magic framework teleport uses the typed menu context",
          "[magic-terminal-live][menu-screen]") {
  MagicLiveFixture fixture;
  const auto refusals = magic::RefusedMagicMenuCount();
  VS::State::stateFlags.teleportation_state = 1;
  VS::State::stateFlags.save_point_states[kSavePoint] = 1;
  VS::Menu::Framework::SessionState().submenu_states[0] = 14;

  REQUIRE(framework::RunLiveSubmenu(
              static_cast<int>(framework::Submenu::kMagic), 0) == 0);
  CHECK(VS::Menu::Framework::SessionState().main_menu.sub_menu_row_count == 1);
  fixture.IdleRows();
  const int result = ConfirmFirstMagicRow(fixture);
  const auto& save_point = magic::OriginalSavePoints()[kSavePoint];
  const auto cost = magic::TeleportMpCost(
      kSavePoint, VS::Field::LiveCurrentRoomId(), magic::OriginalSavePoints());
  REQUIRE(cost.has_value());
  CHECK(result == 1);
  CHECK(VS::Menu::Framework::SessionState().action_selection.execute_ability ==
        magic::PackTeleportDestination(
            {.save_point = 0,
             .location = save_point.location,
             .tile_x = save_point.tile_x,
             .tile_z = save_point.tile_z,
             .mp_cost = static_cast<std::uint16_t>(*cost)}));
  CHECK(VS::Menu::Framework::SessionState().action_selection.selection_kind ==
        10);
  CHECK(VS::Menu::Framework::SessionState().submenu_states[0] == 0);
  CHECK(magic::RefusedMagicMenuCount() == refusals);
}

TEST_CASE("Magic framework rank drawing uses the owned screen context",
          "[magic-terminal-live][menu-screen]") {
  MagicLiveFixture fixture;
  EnterFrameworkRanks(fixture);
  fixture.ResetFrame();
  REQUIRE(RunFrameworkMagicFrame() == 0);
  CheckRankPackets(fixture);
  CheckRankLayers(fixture);
}

TEST_CASE("Warlock rank drawing preserves native packet chains and glyph style",
          "[magic-terminal-live][F02604]") {
  MagicLiveFixture fixture;
  const auto refusals = magic::RefusedMagicMenuCount();
  fixture.EnterRanks();
  fixture.ResetFrame();
  REQUIRE(RunFrameworkMagicFrame() == 0);
  CheckRankPackets(fixture);
  CHECK(magic::RefusedMagicMenuCount() == refusals);
}

TEST_CASE("MENU0 reload and cold entry restart visible rank blinking",
          "[magic-terminal-live][magic-reload-blink]") {
  MagicLiveFixture fixture;
  const bool cold = GENERATE(false, true);
  for (std::size_t step = 0;
       step < std::size(VS::Menu::Framework::cursorBrightnessAnimation);
       ++step) {
    VS::Menu::Framework::cursorBrightnessAnimation[step] =
        static_cast<char>(step + 1);
  }
  fixture.EnterRanks();
  fixture.ResetFrame();
  REQUIRE(RunFrameworkMagicFrame() == 0);
  const auto initial = fixture.Sprites();
  REQUIRE_FALSE(initial.empty());
  fixture.ResetFrame();
  REQUIRE(RunFrameworkMagicFrame() == 0);
  CHECK(fixture.Sprites() != initial);
  fixture.ResetThroughBoundary(cold);
  fixture.EnterRanks();
  fixture.ResetFrame();
  REQUIRE(RunFrameworkMagicFrame() == 0);
  CHECK(fixture.Sprites() == initial);
}
