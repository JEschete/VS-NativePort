#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Boot/SessionLive.hpp"
#include "Content/DiscLayout.hpp"
#include "Event/ScriptVmLiveState.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/OwnedScreensLive.hpp"
#include "Menu/GameClearLifecycleLiveFixture.hpp"
#include "Menu/GazetteTerminalLiveFixture.hpp"
#include "Menu/GazetteTerminalPreviewFixture.hpp"
#include "Menu/MenuSessionRestore.hpp"
#include "Menu/OverlayLoadFixture.hpp"
#include "Menu/Score/GazetteCamera.hpp"
#include "Render/Render.hpp"
#include "State/Progress.hpp"

using VS::Content::disc::Locate;

namespace {
namespace live = gazette_terminal_live_tests;
namespace shared = gazette_times_live_tests;
namespace score = VS::Menu::Score;
namespace fw = VS::Menu::Framework;
namespace content = VS::Content;
namespace memory = VS::Core::Memory;
constexpr int kGazetteScreen = static_cast<int>(fw::Submenu::kScore) + 1;

template <typename Entry>
Entry ModuleEntry(unsigned address, Entry expected) {
  auto* resolved = content::ResolveModuleAddress(VS::Content::ModuleSymbols(),
                                                 "MENU/MENU9.PRG", address);
  CHECK(resolved == reinterpret_cast<void*>(expected));
  if (resolved != reinterpret_cast<void*>(expected)) {
    throw std::runtime_error("incorrect Gazette terminal module entry");
  }
  return reinterpret_cast<Entry>(resolved);
}

struct MonOwner {
  std::uint64_t generation;
  void* foreign_destination;

  void CheckReleased() const {
    CHECK(score::LiveBestiaryGeneration() == 0);
    CHECK(score::LiveBestiaryEnemies().empty());
    CHECK(score::LiveBestiaryDescription().empty());
    CHECK(score::ScoreScreen().menu_state == 0);
  }
};

MonOwner BeginMon(live::PreviewFixture& fixture, bool loaded) {
  fixture.LoadSourceActor();
  auto* foreign_destination = VS::Content::discDriveState.destination;
  std::ranges::fill(VS::State::scoreData.enemy_kill_flags, -1);
  fixture.SelectPage(3, false);
  fixture.AdvanceTo(static_cast<int>(score::GazettePhase::kWaitForEnemies),
                    false);
  const MonOwner owner{score::LiveBestiaryGeneration(), foreign_destination};
  REQUIRE(owner.generation != 0);
  if (loaded) {
    fixture.AdvanceTo(static_cast<int>(score::GazettePhase::kEnemies));
  }
  CHECK(VS::Content::discDriveState.destination == owner.foreign_destination);
  return owner;
}

struct ForeignOwner {
  std::vector<std::byte> cursor;
  void* actor = VS::Actors::actorRecords[0];
  void* allocation = memory::AllocateLiveFromLowEnd(64);
  VS::Content::DiscQueueSlot* request = nullptr;
  std::uint64_t generation = 0;

  ForeignOwner() {
    const auto bytes = live::BytesOf(VS::Battle::menu9CursorMemory);
    cursor.assign(bytes.begin(), bytes.end());
    const VS::Content::DiscFile file{Locate("SMALL/MON.BIN").lba, 2048};
    request = content::AllocateLiveDiscRequest(&file);
    generation = content::LiveDiscRequestGeneration(request);
    if (allocation == nullptr || request == nullptr || generation == 0) {
      throw std::runtime_error("terminal foreign-owner control unavailable");
    }
  }
  ~ForeignOwner() {
    if (content::LiveDiscRequestGeneration(request) == generation) {
      content::ReleaseLiveDiscRequest(request);
    }
    if (memory::LivePayloadCapacity(allocation)) {
      memory::FreeLiveFromLowEnd(allocation);
    }
  }
  ForeignOwner(const ForeignOwner&) = delete;
  ForeignOwner& operator=(const ForeignOwner&) = delete;

  void Check() const {
    CHECK(content::LiveDiscRequestGeneration(request) == generation);
    CHECK(memory::LivePayloadCapacity(allocation).has_value());
    CHECK(VS::Actors::actorRecords[0] == actor);
    CHECK(std::ranges::equal(live::BytesOf(VS::Battle::menu9CursorMemory),
                             cursor));
    CHECK(VS::Content::discRequestCounts.reading == 0);
    CHECK(VS::Content::discRequestCounts.waiting == 0);
  }
};

TEST_CASE("Gazette enemy module entries use real links descriptions and digits",
          "[gazette-terminal-integration][gazette-terminal-module]"
          "[F02805][F02817][F02818]") {
  live::Fixture fixture;
  fixture.BorrowMon();
  std::ranges::fill(VS::State::scoreData.enemy_kill_flags, -1);
  ModuleEntry(0x80105D8C, &score::InitializeLiveEnemyList)();
  fw::InitializeLiveInformationBox();
  score::ScoreScreen().selected_enemy = 0;
  ModuleEntry(0x80104B40, &score::ShowLiveEnemyDescription)();
  CHECK(score::LiveBestiaryDescription() == "text.bestiary.zombie.description");
  fixture.ResetFrame();
  ModuleEntry(0x80105BCC, &score::DrawLiveEnemyNumber)(32, 48, 78, 0);
  CHECK(fixture.Packets().size() == 3);
  CHECK(fixture.GuardsIntact());
}

TEST_CASE(
    "Gazette render module entries emit production list viewer and arrows",
    "[gazette-terminal-integration][gazette-terminal-module]"
    "[F02819][F02820][F02834]") {
  live::Fixture fixture;
  fixture.BorrowMon();
  live::Fixture::UnlockAll();
  fw::InitializeLiveInformationBox();
  const auto refusals = score::LiveGazetteTerminalRefusals();
  ModuleEntry(0x80105F00, &score::RenderLiveEnemyList)(8);
  CHECK(score::LiveBestiaryDescription() == "text.bestiary.zombie.description");
  fixture.ResetFrame();
  ModuleEntry(0x801061F8, &score::RenderLiveEnemyViewer)(8, 3);
  CHECK_FALSE(fixture.Packets().empty());
  fixture.ResetFrame();
  ModuleEntry(0x80107A98, &score::DrawLiveEnemyNavigation)(0);
  CHECK_FALSE(fixture.Packets().empty());
  CHECK(score::LiveGazetteTerminalRefusals() == refusals);
  CHECK(fixture.GuardsIntact());
}

TEST_CASE("Gazette terminal module entries initialize real preview and screen",
          "[gazette-terminal-integration][gazette-terminal-module]"
          "[F02803][F04156]") {
  live::PreviewFixture fixture;
  fixture.LoadSourceActor();
  CHECK(ModuleEntry(0x8010337C, &score::UpdateLiveGazette)() == 0);
  CHECK(score::ScoreScreen().menu_state == 1);
  CHECK(ModuleEntry(0x8010337C, &score::UpdateLiveGazette)() == 0);
  CHECK(score::ScoreScreen().menu_state == 2);
  CHECK(VS::Actors::actorRecords[1] != nullptr);
  std::array<std::uint8_t, 2> phase{3, 0xAA};
  CHECK(ModuleEntry(0x80102FF8,
                    &score::UpdateLiveGazetteScreen)(phase.data()) == 0);
  CHECK(phase == std::array<std::uint8_t, 2>{4, 0xAA});
  CHECK(fixture.GuardsIntact());
}

TEST_CASE(
    "Production framework dispatch consumes the actual Gazette state byte",
    "[gazette-terminal-integration][gazette-terminal-framework]"
    "[F04156]") {
  live::Fixture fixture;
  const menu_session_tests::SavedMenuState saved;
  VS::Menu::Framework::SessionState().loaded_sub_menu = kGazetteScreen;
  VS::Menu::Framework::SessionState().opened_without_main_menu = 1;
  VS::Menu::Framework::SessionState().control.current_menu = kGazetteScreen;
  VS::Menu::Framework::SessionState().control.loading = 0;
  VS::Menu::Framework::SessionState().action_restrictions = 0;
  VS::Menu::Framework::SessionState().submenu_states[kGazetteScreen] = 3;
  VS::Menu::Framework::SessionState().submenu_states[kGazetteScreen - 1] =
      static_cast<char>(0xAA);
  score::ScoreScreen().score = 12345;
  score::ScoreScreen().character_rank = 0xFF;
  fw::UpdateLiveMainMenu(kGazetteScreen);
  CHECK(VS::Menu::Framework::SessionState().submenu_states[kGazetteScreen] ==
        4);
  CHECK(static_cast<unsigned char>(VS::Menu::Framework::SessionState()
                                       .submenu_states[kGazetteScreen - 1]) ==
        0xAA);
  CHECK(VS::Menu::Framework::SessionState().main_menu.background_fade_step > 0);
  fw::UpdateLiveMainMenu(kGazetteScreen);
  CHECK(score::ScoreScreen().score == 0);
  CHECK(score::ScoreScreen().character_rank == 15);
  CHECK(fixture.GuardsIntact());
}

TEST_CASE(
    "Only completed MENU9 releases the prepared or active native bestiary",
    "[gazette-terminal-integration][gazette-terminal-reload]"
    "[F02803][F04156]") {
  const bool loaded = GENERATE(false, true);
  live::PreviewFixture fixture;
  const auto owner = BeginMon(fixture, loaded);
  const ForeignOwner foreign;
  {
    menu_overlay_tests::Load other(
        3, {Locate("MENU/MENU2.PRG").lba, Locate("MENU/MENU2.PRG").size});
    REQUIRE(other.Complete() == 1);
    CHECK(score::LiveBestiaryGeneration() == owner.generation);
  }
  {
    menu_overlay_tests::Load menu(
        kGazetteScreen,
        {Locate("MENU/MENU9.PRG").lba, Locate("MENU/MENU9.PRG").size});
    REQUIRE(menu.Poll() == 0);
    CHECK(score::LiveBestiaryGeneration() == owner.generation);
    REQUIRE(menu.Complete() == 1);
  }
  owner.CheckReleased();
  foreign.Check();
  CHECK(VS::Content::discDriveState.destination == owner.foreign_destination);
  CHECK(fixture.GuardsIntact());
}

TEST_CASE("Actual cold session releases the prepared or active native bestiary",
          "[gazette-terminal-integration][gazette-terminal-reload]"
          "[F02803][F04156]") {
  const bool loaded = GENERATE(false, true);
  const game_clear_live_tests::SavedModuleData saved_module;
  const game_clear_live_tests::SavedGlobals<
      VS::Menu::textBoxSelector, VS::Battle::stringContext,
      VS::Event::isTextBoxAwaitingClose, VS::Menu::sceneNotificationBuffer,
      VS::Menu::sceneNotificationTimer, VS::Menu::sceneNotificationTimed>
      saved_ui;
  live::PreviewFixture fixture;
  const auto owner = BeginMon(fixture, loaded);
  const ForeignOwner foreign;
  const auto entry = +[] { return 0; };
  CHECK(VS::Boot::RunLiveSessionLoop(entry, entry) == 0);
  owner.CheckReleased();
  foreign.Check();
  CHECK(VS::Content::discDriveState.destination == owner.foreign_destination);
  CHECK(fixture.GuardsIntact());
}

TEST_CASE(
    "Actual pre-heap boundary releases bestiary before replacing heap identity",
    "[gazette-terminal-integration][gazette-terminal-heap]"
    "[F02803][F04156]") {
  const bool loaded = GENERATE(false, true);
  live::PreviewFixture fixture;
  const auto owner = BeginMon(fixture, loaded);
  static_cast<void>(content::ReleaseLiveActorModel(0));
  const auto refusals = memory::RefusedLiveHeapRequestCount();
  VS::Boot::ResetLiveSessionHeap();
  owner.CheckReleased();
  CHECK(VS::Content::discDriveState.destination == owner.foreign_destination);
  CHECK(VS::Content::discRequestCounts.reading == 0);
  CHECK(VS::Content::discRequestCounts.waiting == 0);
  CHECK(memory::GameHeap().Empty());
  CHECK(memory::RefusedLiveHeapRequestCount() == refusals);
}

void ResetAtBoundary(bool cold) {
  if (cold) {
    const auto entry = +[] { return 0; };
    REQUIRE(VS::Boot::RunLiveSessionLoop(entry, entry) == 0);
  } else {
    menu_overlay_tests::Load menu(
        kGazetteScreen,
        {Locate("MENU/MENU9.PRG").lba, Locate("MENU/MENU9.PRG").size});
    REQUIRE(menu.Complete() == 1);
  }
}

TEST_CASE(
    "Actual Gazette boundaries drain pending ZUD before the native bestiary",
    "[gazette-terminal-integration][gazette-terminal-reload]"
    "[F02803][F04156]") {
  const bool cold = GENERATE(false, true);
  const game_clear_live_tests::SavedModuleData saved_module;
  const game_clear_live_tests::SavedGlobals<
      VS::Menu::textBoxSelector, VS::Battle::stringContext,
      VS::Event::isTextBoxAwaitingClose, VS::Menu::sceneNotificationBuffer,
      VS::Menu::sceneNotificationTimer, VS::Menu::sceneNotificationTimed>
      saved_ui;
  live::PreviewFixture fixture;
  const auto owner = BeginMon(fixture, true);
  REQUIRE(fixture.TickGazette() == 0);
  live::Fixture::Input(live::kCircle);
  REQUIRE(fixture.TickGazette(false) == 0);
  const auto preview = score::LiveEnemyPreviewState();
  REQUIRE(preview.file != content::AssetAddress::kNone);
  REQUIRE(preview.model_buffer != content::AssetAddress::kNone);
  const ForeignOwner foreign;
  ResetAtBoundary(cold);
  owner.CheckReleased();
  CHECK(score::LiveEnemyPreviewState() == score::EnemyPreviewState{});
  CHECK_FALSE(memory::LivePayloadCapacity(reinterpret_cast<void*>(preview.file))
                  .has_value());
  CHECK_FALSE(
      memory::LivePayloadCapacity(reinterpret_cast<void*>(preview.model_buffer))
          .has_value());
  foreign.Check();
}

shared::Sprite DrawEnemyCursor(live::PreviewFixture& fixture) {
  fixture.ResetFrame();
  score::RenderLiveEnemyList(8);
  return fixture.Cursor();
}

// The framework's score screen, run frame by frame through the production
// submenu dispatch from vs_menu9_exec's first step.
struct OwnedScore : live::PreviewFixture {
  static constexpr std::int32_t kPoisonedPhase = 9;
  static constexpr std::int32_t kPoisonedDistance = 4321;

  menu_session_tests::SavedMenuState saved;
  std::uint8_t step = 3;

  OwnedScore() {
    LoadSourceActor();
    score::ScoreScreen().menu_state = kPoisonedPhase;
    score::ScoreScreen().hide_ui = 1;
    score::ScoreScreen().camera_distance = kPoisonedDistance;
  }

  void Frame() {
    ResetFrame();
    content::UpdateLiveDiscQueue();
    fw::UpdateLiveScreen();
    fw::SessionState().submenu_states[kGazetteScreen] = static_cast<char>(step);
    REQUIRE(fw::RunLiveSubmenu(static_cast<int>(fw::Submenu::kScore),
                               kGazetteScreen) == 0);
    step = static_cast<std::uint8_t>(
        fw::SessionState().submenu_states[kGazetteScreen]);
    Input();
  }

  // Runs frames until the framework's screen reaches `phase`.
  const score::GazetteScreenInstance& AdvanceTo(score::GazettePhase phase) {
    for (std::size_t tick = 0; tick < live::kFrameBudget; ++tick) {
      Frame();
      const auto* owned = fw::LiveScoreScreen();
      if (owned != nullptr && owned->menu.phase == phase) return *owned;
    }
    throw std::runtime_error("framework score screen did not reach its phase");
  }

  // MENU9.PRG's state globals still hold what the test put there.
  static bool ModuleUntouched() {
    return score::ScoreScreen().menu_state == kPoisonedPhase &&
           score::ScoreScreen().hide_ui == 1 &&
           score::ScoreScreen().camera_distance == kPoisonedDistance;
  }
};

// The frame camera holds the viewer camera built from `settings`.
bool FrameCameraFollows(const score::ViewerCameraSettings& settings) {
  const score::ViewerCamera expected = score::BuildViewerCamera(settings);
  const VS::Render::Camera& camera = VS::Render::FrameScratchpad().camera;
  return camera.position.vx == expected.position.x &&
         camera.position.vy == expected.position.y &&
         camera.position.vz == expected.position.z &&
         camera.angles.vx == expected.angles.x &&
         camera.angles.vy == expected.angles.y &&
         camera.angles.vz == expected.angles.z;
}

TEST_CASE("The framework score screen owns the Gazette controller state",
          "[gazette-terminal-integration][score-owner][F04156][F02803]") {
  OwnedScore run;
  REQUIRE(fw::LiveScoreScreen() == nullptr);
  const score::GazetteScreenInstance& owned =
      run.AdvanceTo(score::GazettePhase::kOverview);
  run.Frame();
  CHECK(owned.menu.animation_step == 1);
  CHECK(FrameCameraFollows(owned.menu.camera));
  CHECK(OwnedScore::ModuleUntouched());
  CHECK(run.step == 6);
  CHECK(fw::LiveScoreScreen() == &owned);
  CHECK(run.GuardsIntact());
}

TEST_CASE("The framework score screen lasts while MENU9.PRG stays loaded",
          "[gazette-terminal-integration][score-owner][F04156]") {
  OwnedScore run;
  const score::GazetteScreenInstance& owned =
      run.AdvanceTo(score::GazettePhase::kOverview);
  {
    menu_overlay_tests::Load other(
        3, {Locate("MENU/MENU2.PRG").lba, Locate("MENU/MENU2.PRG").size});
    REQUIRE(other.Complete() == 1);
  }
  CHECK(fw::LiveScoreScreen() == &owned);
  {
    menu_overlay_tests::Load menu(
        kGazetteScreen,
        {Locate("MENU/MENU9.PRG").lba, Locate("MENU/MENU9.PRG").size});
    REQUIRE(menu.Complete() == 1);
  }
  CHECK(fw::LiveScoreScreen() == nullptr);
  static_cast<void>(run.AdvanceTo(score::GazettePhase::kPrepareOverview));
  fw::DestroyLiveMenuScreens();
  CHECK(fw::LiveScoreScreen() == nullptr);
}

// The framework runs the score screen on its State: the exit reveals the menu
// through the State, which the framework entry stores last.
TEST_CASE("Score framework path leaves through the framework State",
          "[gazette-terminal-integration][score-owner][menu-screen]") {
  // vs_menu9_exec's leave step and the step that waits for the fade.
  constexpr std::uint8_t kLeave = 7;
  constexpr std::uint8_t kFade = 8;
  const menu_session_tests::SavedMenuState saved;
  struct ScreenCleanup {
    ScreenCleanup() = default;
    ScreenCleanup(const ScreenCleanup&) = delete;
    ScreenCleanup& operator=(const ScreenCleanup&) = delete;
    ScreenCleanup(ScreenCleanup&&) = delete;
    ScreenCleanup& operator=(ScreenCleanup&&) = delete;
    ~ScreenCleanup() { fw::DestroyLiveMenuScreens(); }
  } cleanup;
  const auto run = [] {
    return fw::RunLiveSubmenu(static_cast<int>(fw::Submenu::kScore),
                              kGazetteScreen);
  };
  fw::SessionState().main_menu.hide_menu = 1;
  fw::SessionState().main_menu.background_fade_step = 2;
  fw::SessionState().submenu_states[kGazetteScreen] = static_cast<char>(kLeave);

  REQUIRE(run() == 0);
  REQUIRE(fw::SessionState().submenu_states[kGazetteScreen] ==
          static_cast<char>(kFade));
  REQUIRE(run() == 0);
  CHECK(fw::SessionState().main_menu.hide_menu == 1);
  fw::SessionState().main_menu.background_fade_step = 0;
  CHECK(run() == 1);
  CHECK(fw::SessionState().main_menu.hide_menu == 0);
  CHECK(fw::SessionState().submenu_states[kGazetteScreen] == 0);
}

TEST_CASE(
    "Actual Gazette reset restores the private cursor through real reentry",
    "[gazette-terminal-integration][gazette-terminal-reload]"
    "[F02819][F02803]") {
  const bool cold = GENERATE(false, true);
  const game_clear_live_tests::SavedModuleData saved_module;
  const game_clear_live_tests::SavedGlobals<
      VS::Menu::textBoxSelector, VS::Battle::stringContext,
      VS::Event::isTextBoxAwaitingClose, VS::Menu::sceneNotificationBuffer,
      VS::Menu::sceneNotificationTimer, VS::Menu::sceneNotificationTimed>
      saved_ui;
  live::PreviewFixture fixture;
  const auto owner = BeginMon(fixture, true);
  std::array<shared::Sprite, 4> cursors{};
  for (auto& cursor : cursors) cursor = DrawEnemyCursor(fixture);
  REQUIRE(cursors[0] != cursors[1]);
  ResetAtBoundary(cold);
  owner.CheckReleased();
  fixture.SelectPage(3);
  fixture.AdvanceTo(static_cast<int>(score::GazettePhase::kEnemies));
  CHECK(DrawEnemyCursor(fixture) == cursors[0]);
  CHECK(DrawEnemyCursor(fixture) == cursors[1]);
  CHECK(fixture.GuardsIntact());
}
}  // namespace
