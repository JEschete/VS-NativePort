#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Boot/SessionLive.hpp"
#include "Content/DiscLayout.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/OwnedScreensLive.hpp"
#include "Menu/OverlayLoadFixture.hpp"
#include "Menu/TimeAttackTerminalLiveFixture.hpp"
#include "Render/Frame.hpp"
#include "State/Progress.hpp"
#include "State/StateFlags.hpp"

using VS::Content::disc::Locate;

namespace {
namespace results = VS::Menu::Results;
namespace content = VS::Content;
namespace fw = VS::Menu::Framework;
namespace memory = VS::Core::Memory;
namespace render = VS::Render;
namespace tests = time_attack_terminal_live_tests;
using Asset = results::TimeAttackAsset;
constexpr std::array kAssets{Asset::kResults, Asset::kStart};

results::ResultsPresentation PresentationFor(Asset asset) {
  return asset == Asset::kResults
             ? results::ResultsPresentation::kTimeAttackResults
             : results::ResultsPresentation::kTimeAttackStart;
}

// A finished course whose run inserts into the first record row.
void SetUpRun() {
  VS::State::stateFlags.time_attack_seconds = 30;
  VS::State::stateFlags.time_attack_hundredths = 50;
  VS::State::stateFlags.clear_count = 7;
  for (auto& score : VS::State::scoreData.boss_time_trial_scores[0]) {
    score.time = 0x3B3B63;
  }
}

// Loads the asset's presentation through the framework's screen.
results::ResultsScreen& Enter(tests::OwnedResultsFixture& run, Asset asset) {
  SetUpRun();
  static_cast<void>(run.Begin());
  static_cast<void>(tests::InjectLoaded(asset));
  REQUIRE(run.Frame() == 0);
  if (asset == Asset::kResults) run.CompleteMusicLoad();
  REQUIRE(run.Frame() == 0);
  REQUIRE(run.phase == 2);
  auto& owned = tests::OwnedResultsFixture::Owned();
  CHECK(VS::Battle::submenuState == 0);
  const auto status =
      results::InspectLiveTimeAttackLoad(owned.resources, asset);
  CHECK_FALSE(status.owns_buffer);
  CHECK_FALSE(status.owns_request);
  return owned;
}

void CheckReleased(const results::ResultsLiveResources& resources,
                   Asset asset) {
  const auto status = results::InspectLiveTimeAttackLoad(resources, asset);
  CHECK_FALSE(status.owns_request);
  CHECK_FALSE(status.owns_buffer);
  CHECK_FALSE(status.owns_pages);
  CHECK(VS::Content::discRequestCounts.waiting == 0);
}

// The owners an ended screen released: its request, storage and page loan.
void CheckEndedOwners(const VS::Content::DiscQueueSlot& request,
                      const void* buffer) {
  CHECK(content::LiveDiscRequestGeneration(&request) == 0);
  CHECK(VS::Content::discRequestCounts.waiting == 0);
  CHECK_FALSE(memory::LivePayloadCapacity(buffer).has_value());
  CHECK(render::LiveTexturePages()[29].state ==
        render::TexturePageState::kRetiring);
}

struct ReloadFixture : tests::OwnedResultsFixture {
  explicit ReloadFixture(Asset asset)
      : OwnedResultsFixture(PresentationFor(asset)) {}

  // Starts the asset's read and marks the record the screen owns.
  results::ResultsScreen& Prime() {
    auto& owned = Begin();
    owned.record.screen.timer = 94;
    owned.record.new_time_slot = 2;
    owned.record.time_trial_time = 0x123456;
    owned.record.clut[159] = 0x1234;
    VS::State::scoreData.boss_time_trial_scores[7][2].time = 123456;
    stats.strength = 77;
    return owned;
  }

  static void CheckUnchanged(const results::ResultsScreen& owned, Asset asset) {
    CHECK(fw::LiveResultsScreen() == &owned);
    CHECK(owned.record.new_time_slot == 2);
    CHECK(owned.record.time_trial_time == 0x123456);
    CHECK(owned.record.clut[159] == 0x1234);
    CHECK(results::InspectLiveTimeAttackLoad(owned.resources, asset)
              .request_bound);
  }

  // Only a completed MENUF load ends the screen; another overlay and a
  // pending MENUF read leave it.
  static void Reload(const results::ResultsScreen& owned, Asset asset) {
    {
      menu_overlay_tests::Load other(
          3, {Locate("MENU/MENU2.PRG").lba, Locate("MENU/MENU2.PRG").size});
      REQUIRE(other.Complete() == 1);
      CheckUnchanged(owned, asset);
    }
    menu_overlay_tests::Load loaded(
        16, {Locate("MENU/MENUF.PRG").lba, Locate("MENU/MENUF.PRG").size});
    REQUIRE(loaded.Poll() == 0);
    CheckUnchanged(owned, asset);
    REQUIRE(loaded.Complete() == 1);
    CHECK(fw::LiveResultsScreen() == nullptr);
  }

  void CheckResident() const {
    CHECK(VS::Battle::submenuState == 1);
    CHECK(VS::Battle::characterState == &actor);
    CHECK(stats.strength == 77);
    CHECK(VS::State::scoreData.boss_time_trial_scores[7][2].time == 123456);
  }

  // A re-entry creates a fresh record and starts a new read.
  void Reenter(Asset asset, std::uint64_t ended_generation) {
    render::AdvanceLiveTexturePageRetirements();
    render::AdvanceLiveTexturePageRetirements();
    VS::Battle::submenuState = 0;
    phase = 1;
    REQUIRE(Frame() == 0);
    const auto& fresh = Owned();
    CHECK(fresh.record.screen.timer == 0);
    CHECK(fresh.record.new_time_slot == 0);
    CHECK(fresh.record.time_trial_time == 0);
    CHECK(fresh.record.clut[159] == 0);
    const auto status =
        results::InspectLiveTimeAttackLoad(fresh.resources, asset);
    CHECK(status.request_bound);
    CHECK(status.buffer_bound);
    CHECK(content::LiveDiscRequestGeneration(&tests::RequestFor(asset)) !=
          ended_generation);
  }
};

// Confirms the loaded start presentation into the countdown and its effect;
// step runs one update of the screen.
template <typename Step>
void EnterCountdown(tests::Fixture& fixture,
                    const results::ResultsScreen& screen, Step step) {
  VS::Input::buttonsPressed = 0x20;
  REQUIRE(step() == 0);
  REQUIRE(screen.record.screen.phase == 2);
  VS::Input::buttonsPressed = 0;
  fixture.BeginFrame();
  REQUIRE(step() == 0);
  REQUIRE(results::LiveTimeAttackOwnsCountdownControls(screen.resources));
  REQUIRE(render::HasLiveFramebufferEffectPackets());
  render::DrawLiveFramebufferEffect(fixture.frame.ordering.data());
  render::DrawLiveFramebufferEffect(fixture.frame.ordering.data());
}

void BeginCountdown(tests::Fixture& fixture) {
  fixture.LoadThroughTextures(Asset::kStart);
  REQUIRE(results::LiveInitializeTimeAttackStartFor(fixture.screen) == 1);
  EnterCountdown(fixture, fixture.screen, [&fixture] {
    return results::LiveUpdateTimeAttackStartFor(fixture.screen);
  });
}

void BeginOwnedCountdown(tests::OwnedResultsFixture& run) {
  static_cast<void>(run.Begin());
  static_cast<void>(tests::InjectLoaded(Asset::kStart));
  REQUIRE(run.Frame() == 0);
  REQUIRE(run.Frame() == 0);
  REQUIRE(run.phase == 2);
  EnterCountdown(run, tests::OwnedResultsFixture::Owned(),
                 [&run] { return run.Frame(); });
}

void CheckAbandonedFrame() {
  CHECK_FALSE(render::HasLiveFramebufferEffectPackets());
  CHECK(render::LiveFramebufferEffect().phase ==
        render::FramebufferEffectPhase::kOff);
  CHECK(VS::Render::legacyCurrentOrderingTable == nullptr);
  CHECK(VS::Render::FrameScratchpad().ordering_table == nullptr);
  CHECK(VS::Render::FrameScratchpad().overlay_ordering_table == nullptr);
  CHECK(VS::Render::FrameScratchpad().primitive_cursor == nullptr);
  CHECK(
      std::ranges::all_of(VS::Render::legacyOrderingTables,
                          [](const void* table) { return table == nullptr; }));
  CHECK(std::ranges::all_of(VS::Render::legacyPrimitiveBuffers,
                            [](const void* data) { return data == nullptr; }));
}

void CheckFrameBindings(const VS::Render::FrameScratch& before,
                        std::span<void* const> tables,
                        std::span<void* const> buffers) {
  CHECK(VS::Render::FrameScratchpad().ordering_table == before.ordering_table);
  CHECK(VS::Render::FrameScratchpad().overlay_ordering_table ==
        before.overlay_ordering_table);
  CHECK(VS::Render::FrameScratchpad().primitive_cursor ==
        before.primitive_cursor);
  CHECK(std::ranges::equal(VS::Render::legacyOrderingTables, tables));
  CHECK(std::ranges::equal(VS::Render::legacyPrimitiveBuffers, buffers));
}

void CheckRecordedTimeTrial(const results::ResultsScreen& owned) {
  const auto& row = VS::State::scoreData.boss_time_trial_scores[0];
  CHECK(row[0].time == 0x1E32);
  CHECK(row[0].round == 7);
  CHECK(owned.record.time_trial_time == 0x1E32);
  CHECK(owned.record.new_time_slot == 0);
  // The loader clears the palette's first two colors before copying it.
  const std::array sample{owned.record.clut[0], owned.record.clut[1],
                          owned.record.clut[159]};
  CHECK(sample == std::array<std::uint16_t, 3>{0, 0, 0x7F7F});
}

}  // namespace

TEST_CASE(
    "Production framework dispatch consumes the actual results state byte",
    "[time-attack-integration][time-attack-framework][results-owner][F03008]") {
  tests::Fixture fixture;
  const game_clear_live_tests::SavedGlobals<
      VS::Menu::Framework::menuState, VS::Menu::Framework::loadedSubMenu,
      VS::Menu::Framework::openedWithoutMainMenu,
      VS::Menu::Framework::actionRestrictions,
      VS::Menu::Framework::submenuStates>
      saved;
  const tests::ScreensTeardown teardown;
  VS::Menu::Framework::loadedSubMenu = 15;
  VS::Menu::Framework::openedWithoutMainMenu = 1;
  VS::Menu::Framework::menuState.control.current_menu = 15;
  VS::Menu::Framework::menuState.control.loading = 0;
  VS::Menu::Framework::actionRestrictions = 0x200;
  VS::Menu::Framework::submenuStates[15] = 2;
  VS::Menu::Framework::submenuStates[14] = static_cast<char>(0xAA);
  VS::State::stateFlags.menu_f_submenu = 3;
  VS::State::scoreData.misc_score = 99;
  VS::Menu::Framework::UpdateLiveMainMenu(15);
  CHECK(VS::Menu::Framework::submenuStates[15] == 0);
  CHECK(static_cast<unsigned char>(VS::Menu::Framework::submenuStates[14]) ==
        0xAA);
  CHECK(VS::State::scoreData.misc_score == 99);
  // The exited screen keeps its record while MENUF.PRG stays loaded.
  CHECK(fw::LiveResultsScreen() != nullptr);
}

TEST_CASE("The framework results screen owns both time-attack presentations",
          "[time-attack-integration][results-owner]"
          "[F03008][F03011][F03012][F03016][F03017]") {
  for (const auto asset : kAssets) {
    tests::OwnedResultsFixture run(PresentationFor(asset));
    REQUIRE(fw::LiveResultsScreen() == nullptr);
    auto& owned = Enter(run, asset);
    if (asset == Asset::kResults) CheckRecordedTimeTrial(owned);
    owned.record.screen.timer = 64;
    run.BeginFrame();
    CHECK(run.Frame() == 0);
    CHECK(owned.record.screen.timer == 65);
    CHECK_FALSE(run.frame.Empty());
    CHECK(fw::LiveResultsScreen() == &owned);
  }
}

TEST_CASE("The framework results screen lasts while MENUF.PRG stays loaded",
          "[time-attack-integration][results-owner][menu-overlay-reload]") {
  tests::OwnedResultsFixture run(
      results::ResultsPresentation::kTimeAttackResults);
  const auto& owned = Enter(run, Asset::kResults);
  {
    menu_overlay_tests::Load other(
        3, {Locate("MENU/MENU2.PRG").lba, Locate("MENU/MENU2.PRG").size});
    REQUIRE(other.Complete() == 1);
  }
  CHECK(fw::LiveResultsScreen() == &owned);
  {
    menu_overlay_tests::Load menu(
        16, {Locate("MENU/MENUF.PRG").lba, Locate("MENU/MENUF.PRG").size});
    REQUIRE(menu.Poll() == 0);
    CHECK(fw::LiveResultsScreen() == &owned);
    REQUIRE(menu.Complete() == 1);
  }
  CHECK(fw::LiveResultsScreen() == nullptr);
}

TEST_CASE("A cold session ends the framework results screen",
          "[time-attack-integration][results-owner][session-ui]") {
  tests::OwnedResultsFixture run(
      results::ResultsPresentation::kTimeAttackResults);
  static_cast<void>(Enter(run, Asset::kResults));
  const auto entry = +[] { return 0; };
  REQUIRE(VS::Boot::RunLiveSessionLoop(entry, entry) == 0);
  CHECK(fw::LiveResultsScreen() == nullptr);
}

TEST_CASE(
    "Completed MENUF reload ends the time-attack screen and releases its "
    "owners",
    "[time-attack-integration][time-attack-reload][F03011][F03012]") {
  for (const auto asset : kAssets) {
    ReloadFixture fixture(asset);
    const auto& owned = fixture.Prime();
    const auto& request = tests::RequestFor(asset);
    const auto generation = content::LiveDiscRequestGeneration(&request);
    const void* const buffer = request.destination;
    ReloadFixture::Reload(owned, asset);
    fixture.CheckResident();
    CheckEndedOwners(request, buffer);
    fixture.Reenter(asset, generation);
  }
}

TEST_CASE("Cold sessions cancel time-attack writes and permit fresh entry",
          "[time-attack-integration][time-attack-reload][F03011][F03012]") {
  for (const auto asset : kAssets) {
    ReloadFixture fixture(asset);
    static_cast<void>(fixture.Prime());
    const auto& request = tests::RequestFor(asset);
    const auto generation = content::LiveDiscRequestGeneration(&request);
    const void* const buffer = request.destination;
    void* const foreign = memory::AllocateLiveFromLowEnd(64);
    REQUIRE(foreign != nullptr);
    REQUIRE(render::ReserveLiveTexturePageRange(25, 1, 9) == 25);
    const auto entry = +[] { return 0; };
    REQUIRE(VS::Boot::RunLiveSessionLoop(entry, entry) == 0);
    CHECK(fw::LiveResultsScreen() == nullptr);
    CheckEndedOwners(request, buffer);
    fixture.CheckResident();
    CHECK(memory::LivePayloadCapacity(foreign).has_value());
    CHECK(render::LiveTexturePages()[25] ==
          render::TexturePage{render::TexturePageState::kOwned, 9});
    memory::FreeLiveFromLowEnd(foreign);
    fixture.Reenter(asset, generation);
  }
}

TEST_CASE("Heap replacement cancels time-attack destinations before reuse",
          "[time-attack-integration][time-attack-heap][F03011][F03012]") {
  for (const auto asset : kAssets) {
    tests::OwnedResultsFixture run(PresentationFor(asset));
    const auto& owned = run.Begin();
    const auto previous_heap = memory::GameHeap();
    VS::Boot::ResetLiveSessionHeap();
    CHECK(fw::LiveResultsScreen() == &owned);
    CheckReleased(owned.resources, asset);
    CHECK(memory::GameHeap().Empty());
    CHECK(VS::Battle::submenuState == 1);
    // Keep a failing producer's retained owner cleanable by the teardown.
    if (results::InspectLiveTimeAttackLoad(owned.resources, asset)
            .owns_buffer) {
      memory::GameHeap() = previous_heap;
    }
  }
}

TEST_CASE("Heap replacement abandons a real countdown frame before reuse",
          "[time-attack-integration][time-attack-heap][F03017]") {
  tests::OwnedResultsFixture run(
      results::ResultsPresentation::kTimeAttackStart);
  BeginOwnedCountdown(run);
  const auto previous_heap = memory::GameHeap();
  const auto refusals = memory::RefusedLiveHeapRequestCount();
  VS::Boot::ResetLiveSessionHeap();
  CheckAbandonedFrame();
  CHECK_FALSE(results::LiveTimeAttackOwnsCountdownControls(
      tests::OwnedResultsFixture::Owned().resources));
  CHECK(VS::State::tickSpeed == 2);
  CHECK(memory::GameHeap().Empty());
  CHECK(memory::RefusedLiveHeapRequestCount() == refusals);
  if (render::HasLiveFramebufferEffectPackets()) {
    memory::GameHeap() = previous_heap;
  }
}

TEST_CASE("Quiescent frame abandonment frees packets without drawing",
          "[time-attack-integration][time-attack-quiescence][F03017]") {
  tests::Fixture fixture;
  BeginCountdown(fixture);
  REQUIRE(results::CleanupLiveTimeAttackOwnedState(fixture.screen.resources));
  void* const foreign = memory::AllocateLiveFromLowEnd(64);
  REQUIRE(foreign != nullptr);
  REQUIRE_FALSE(memory::GameHeap().Empty());
  render::GamePages().Fill({0, 0, 640, 240}, 64, 64, 64);
  const auto pixels = render::GamePages().Pixels();
  const std::vector<std::uint16_t> before(pixels.begin(), pixels.end());
  REQUIRE(render::AbandonLiveFrameBeforeHeapReset());
  CheckAbandonedFrame();
  CHECK(memory::LivePayloadCapacity(foreign).has_value());
  memory::FreeLiveFromLowEnd(foreign);
  CHECK(memory::GameHeap().Empty());
  CHECK(std::ranges::equal(render::GamePages().Pixels(), before));
  CHECK(render::AbandonLiveFrameBeforeHeapReset());
  CHECK(memory::GameHeap().Empty());
}

TEST_CASE("Frame abandonment refuses an unavailable heap without losing owners",
          "[time-attack-integration][time-attack-quiescence][F03017]") {
  tests::Fixture fixture;
  BeginCountdown(fixture);
  const auto effect = render::LiveFramebufferEffect();
  const auto frame = VS::Render::FrameScratchpad();
  const auto tables = std::to_array(VS::Render::legacyOrderingTables);
  const auto buffers = std::to_array(VS::Render::legacyPrimitiveBuffers);
  const auto refusals = render::RefusedLiveScreenOverlayCount();
  {
    const memory::ScopedLiveGameHeap unavailable(std::span<std::byte>{});
    CHECK_FALSE(render::AbandonLiveFrameBeforeHeapReset());
    CHECK(render::HasLiveFramebufferEffectPackets());
    CHECK(render::LiveFramebufferEffect() == effect);
    CheckFrameBindings(frame, tables, buffers);
  }
  CHECK(render::RefusedLiveScreenOverlayCount() == refusals + 1);
  REQUIRE(results::CleanupLiveTimeAttackOwnedState(fixture.screen.resources));
  REQUIRE(render::AbandonLiveFrameBeforeHeapReset());
  CHECK(memory::GameHeap().Empty());
}
