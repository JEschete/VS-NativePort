#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Boot/SessionLive.hpp"
#include "Content/DiscLayout.hpp"
#include "Content/NativeImage.hpp"
#include "Input/ControllerLive.hpp"
#include "Legacy/Render/LibGpu.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/OwnedScreensLive.hpp"
#include "Menu/GameClearLifecycleLiveFixture.hpp"
#include "Menu/MenuSessionRestore.hpp"
#include "Menu/OverlayLoadFixture.hpp"
#include "Menu/TimeAttackTerminalLiveFixture.hpp"
#include "Render/DrawList.hpp"
#include "Render/FieldText.hpp"
#include "Render/Frame.hpp"
#include "Render/TextureInstance.hpp"
#include "State/Progress.hpp"
#include "State/StateFlags.hpp"
#include "TestSupport/NativeGpu.hpp"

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
  REQUIRE(run.Frame() == 0);
  REQUIRE(VS::Battle::submenuState == 2);
  if (asset == Asset::kResults) run.CompleteMusicLoad();
  REQUIRE(run.Frame() == 0);
  REQUIRE(run.phase == 2);
  auto& owned = tests::OwnedResultsFixture::Owned();
  CHECK(VS::Battle::submenuState == 0);
  const auto status =
      results::InspectLiveTimeAttackLoad(owned.resources, asset);
  CHECK_FALSE(status.loading);
  CHECK_FALSE(status.owns_images);
  return owned;
}

void CheckReleased(const results::ResultsLiveResources& resources,
                   Asset asset) {
  const auto status = results::InspectLiveTimeAttackLoad(resources, asset);
  CHECK_FALSE(status.loading);
  CHECK_FALSE(status.owns_images);
  CHECK_FALSE(status.owns_pages);
}

// An ended screen released its page loan.
void CheckEndedOwners() {
  CHECK(render::LiveTexturePages()[29].state ==
        render::TexturePageState::kRetiring);
}

struct ReloadFixture : tests::OwnedResultsFixture {
  explicit ReloadFixture(Asset asset)
      : OwnedResultsFixture(PresentationFor(asset)) {}

  // Loads the asset's images and marks the record the screen owns.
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
    CHECK(results::InspectLiveTimeAttackLoad(owned.resources, asset).loading);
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

  // A re-entry creates a fresh record and loads again.
  void Reenter(Asset asset) {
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
    CHECK(status.loading);
    CHECK(status.owns_images);
    CHECK(status.owns_pages);
  }
};

struct CountdownScene {
  VS::test_support::GpuFixture gpu;
  render::FieldText field{gpu.renderer};
  VS::Legacy::DR_STP mask{};

  ~CountdownScene() {
    static_cast<void>(render::GameFrameDrawList().Abandon());
    static_cast<void>(render::GameFrameTextureCopies().Abandon());
  }

  static std::shared_ptr<render::TextureInstance> OverlayTexture() {
    auto source = std::make_shared<content::NativeImage>();
    source->width = source->height = 1;
    source->depth = content::ImageDepth::kDirect16;
    source->texels = {0x801F};
    auto target = render::TextureInstance::Create(std::move(source));
    if (!target) FAIL(target.error());
    return std::make_shared<render::TextureInstance>(std::move(*target));
  }

  void Queue(tests::Fixture& fixture) {
    auto& list = render::GameFrameDrawList();
    REQUIRE(list.OpenField(fixture.frame.ordering));
    auto& copies = render::GameFrameTextureCopies();
    auto& entry = fixture.frame.ordering.back();
    REQUIRE(copies.Open(&entry, entry));
    const auto texture = OverlayTexture();
    REQUIRE(copies.Submit({.target = texture,
                           .patch = {.width = 1, .height = 1},
                           .source_instance = texture}));
    VS::Legacy::SetDrawStp(&mask, 0);
    VS::Legacy::AddPrim(fixture.frame.ordering.data(), &mask);
    const auto refused = render::RefusedLiveScreenOverlayCount();
    render::DrawLiveFramebufferEffect();
    render::DrawLiveFramebufferEffect();
    REQUIRE(render::LiveFramebufferEffect().phase ==
            render::FramebufferEffectPhase::kDrawing);
    REQUIRE(render::RefusedLiveScreenOverlayCount() == refused);
  }
};

// Confirms the loaded start presentation into the countdown and its effect;
// step runs one update of the screen.
template <typename Step>
void EnterCountdown(tests::Fixture& fixture,
                    const results::ResultsScreen& screen, Step step) {
  VS::Input::LiveControllerState().buttons.pressed = 0x20;
  REQUIRE(step() == 0);
  REQUIRE(screen.record.screen.phase == 2);
  VS::Input::LiveControllerState().buttons.pressed = 0;
  fixture.BeginFrame();
  REQUIRE(step() == 0);
  REQUIRE(results::LiveTimeAttackOwnsCountdownControls(screen.resources));
  REQUIRE(render::HasLiveFramebufferEffectWorkspace());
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
  REQUIRE(run.Frame() == 0);
  REQUIRE(run.Frame() == 0);
  REQUIRE(run.phase == 2);
  EnterCountdown(run, tests::OwnedResultsFixture::Owned(),
                 [&run] { return run.Frame(); });
}

void CheckReleasedBindings() {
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

void CheckAbandonedFrame() {
  CHECK_FALSE(render::GameFrameDrawList().IsOpen());
  CHECK(render::GameFrameTextureCopies().Count() == 0);
  CHECK_FALSE(render::HasLiveFramebufferEffectWorkspace());
  CHECK(render::LiveFramebufferEffect().phase ==
        render::FramebufferEffectPhase::kOff);
  CheckReleasedBindings();
}

void CheckForeignAllocation(void* foreign) {
  CHECK(memory::LivePayloadCapacity(foreign).has_value());
  memory::FreeLiveFromLowEnd(foreign);
  CHECK(memory::GameHeap().Empty());
}

void CheckFrameBindings(const VS::Render::FrameScratch& before,
                        std::span<void* const> tables,
                        std::span<void* const> buffers) {
  CHECK(render::GameFrameTextureCopies().Count() == 1);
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
  const auto colors = content::PaletteWords(
      game_clear_live_tests::LoadedImage("image.time-attack.result-labels"));
  REQUIRE(colors.size() > owned.record.clut.size());
  const std::array sample{owned.record.clut[0], owned.record.clut[1],
                          owned.record.clut[159]};
  CHECK(sample == std::array<std::uint16_t, 3>{0, 0, colors[159]});
}

}  // namespace

TEST_CASE(
    "Production framework dispatch consumes the actual results state byte",
    "[time-attack-integration][time-attack-framework][results-owner][F03008]") {
  tests::Fixture fixture;
  const menu_session_tests::SavedMenuState saved;
  const tests::ScreensTeardown teardown;
  VS::Menu::Framework::SessionState().loaded_sub_menu = 15;
  VS::Menu::Framework::SessionState().opened_without_main_menu = 1;
  VS::Menu::Framework::SessionState().control.current_menu = 15;
  VS::Menu::Framework::SessionState().control.loading = 0;
  VS::Menu::Framework::SessionState().action_restrictions = 0x200;
  VS::Menu::Framework::SessionState().submenu_states[15] = 2;
  VS::Menu::Framework::SessionState().submenu_states[14] =
      static_cast<char>(0xAA);
  VS::State::stateFlags.menu_f_submenu = 3;
  VS::State::scoreData.misc_score = 99;
  VS::Menu::Framework::UpdateLiveMainMenu(15);
  CHECK(VS::Menu::Framework::SessionState().submenu_states[15] == 0);
  CHECK(static_cast<unsigned char>(
            VS::Menu::Framework::SessionState().submenu_states[14]) == 0xAA);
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
    ReloadFixture::Reload(owned, asset);
    fixture.CheckResident();
    CheckEndedOwners();
    fixture.Reenter(asset);
  }
}

TEST_CASE("Cold sessions release time-attack images and permit fresh entry",
          "[time-attack-integration][time-attack-reload][F03011][F03012]") {
  for (const auto asset : kAssets) {
    ReloadFixture fixture(asset);
    static_cast<void>(fixture.Prime());
    void* const foreign = memory::AllocateLiveFromLowEnd(64);
    REQUIRE(foreign != nullptr);
    REQUIRE(render::ReserveLiveTexturePageRange(25, 1, 9) == 25);
    const auto entry = +[] { return 0; };
    REQUIRE(VS::Boot::RunLiveSessionLoop(entry, entry) == 0);
    CHECK(fw::LiveResultsScreen() == nullptr);
    CheckEndedOwners();
    fixture.CheckResident();
    CHECK(memory::LivePayloadCapacity(foreign).has_value());
    CHECK(render::LiveTexturePages()[25] ==
          render::TexturePage{render::TexturePageState::kOwned, 9});
    memory::FreeLiveFromLowEnd(foreign);
    fixture.Reenter(asset);
  }
}

TEST_CASE("Heap replacement releases time-attack images before reuse",
          "[time-attack-integration][time-attack-heap][F03011][F03012]") {
  for (const auto asset : kAssets) {
    tests::OwnedResultsFixture run(PresentationFor(asset));
    const auto& owned = run.Begin();
    REQUIRE(
        results::InspectLiveTimeAttackLoad(owned.resources, asset).owns_images);
    VS::Boot::ResetLiveSessionHeap();
    CHECK(fw::LiveResultsScreen() == &owned);
    CheckReleased(owned.resources, asset);
    CHECK(memory::GameHeap().Empty());
    CHECK(VS::Battle::submenuState == 1);
  }
}

TEST_CASE("Heap replacement abandons a real countdown frame before reuse",
          "[time-attack-integration][time-attack-heap][F03017]") {
  tests::OwnedResultsFixture run(
      results::ResultsPresentation::kTimeAttackStart);
  BeginOwnedCountdown(run);
  CountdownScene scene;
  scene.Queue(run);
  const auto previous_heap = memory::GameHeap();
  const auto refusals = memory::RefusedLiveHeapRequestCount();
  VS::Boot::ResetLiveSessionHeap();
  CheckAbandonedFrame();
  CHECK_FALSE(results::LiveTimeAttackOwnsCountdownControls(
      tests::OwnedResultsFixture::Owned().resources));
  CHECK(VS::State::tickSpeed == 2);
  CHECK(memory::GameHeap().Empty());
  CHECK(memory::RefusedLiveHeapRequestCount() == refusals);
  if (render::HasLiveFramebufferEffectWorkspace()) {
    memory::GameHeap() = previous_heap;
  }
}

TEST_CASE(
    "Quiescent frame abandonment frees the effect workspace without drawing",
    "[time-attack-integration][time-attack-quiescence][F03017]") {
  tests::Fixture fixture;
  BeginCountdown(fixture);
  CountdownScene scene;
  scene.Queue(fixture);
  REQUIRE(results::CleanupLiveTimeAttackOwnedState(fixture.screen.resources));
  void* const foreign = memory::AllocateLiveFromLowEnd(64);
  REQUIRE(foreign != nullptr);
  REQUIRE_FALSE(memory::GameHeap().Empty());
  render::GamePages().Fill({0, 0, 640, 240}, 64, 64, 64);
  const auto pixels = render::GamePages().Pixels();
  const std::vector<std::uint16_t> before(pixels.begin(), pixels.end());
  REQUIRE(render::AbandonLiveFrameBeforeHeapReset());
  CheckAbandonedFrame();
  CheckForeignAllocation(foreign);
  CHECK(std::ranges::equal(render::GamePages().Pixels(), before));
  CHECK(render::AbandonLiveFrameBeforeHeapReset());
  CHECK(memory::GameHeap().Empty());
}

TEST_CASE("Frame abandonment refuses an unavailable heap without losing owners",
          "[time-attack-integration][time-attack-quiescence][F03017]") {
  tests::Fixture fixture;
  BeginCountdown(fixture);
  CountdownScene scene;
  scene.Queue(fixture);
  const auto effect = render::LiveFramebufferEffect();
  const auto frame = VS::Render::FrameScratchpad();
  const auto tables = std::to_array(VS::Render::legacyOrderingTables);
  const auto buffers = std::to_array(VS::Render::legacyPrimitiveBuffers);
  const auto refusals = render::RefusedLiveScreenOverlayCount();
  {
    const memory::ScopedLiveGameHeap unavailable(std::span<std::byte>{});
    CHECK_FALSE(render::AbandonLiveFrameBeforeHeapReset());
    CHECK(render::GameFrameDrawList().IsOpen());
    CHECK(render::HasLiveFramebufferEffectWorkspace());
    CHECK(render::LiveFramebufferEffect() == effect);
    CheckFrameBindings(frame, tables, buffers);
  }
  CHECK(render::RefusedLiveScreenOverlayCount() == refusals + 1);
  REQUIRE(results::CleanupLiveTimeAttackOwnedState(fixture.screen.resources));
  REQUIRE(render::AbandonLiveFrameBeforeHeapReset());
  CHECK(memory::GameHeap().Empty());
}
