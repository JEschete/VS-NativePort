#include <catch2/catch_test_macros.hpp>

#include "Audio/MusicLive.hpp"
#include "Audio/SequenceSlots.hpp"
#include "Boot/SessionLive.hpp"
#include "Content/CdDriveLive.hpp"
#include "Content/DiscLayout.hpp"
#include "Menu/Framework/OwnedScreensLive.hpp"
#include "Menu/GameClearLifecycleLiveFixture.hpp"
#include "Menu/OverlayLoadFixture.hpp"
#include "Menu/TimeAttackTerminalLiveFixture.hpp"
#include "Render/UiPacketsLive.hpp"
#include "State/Progress.hpp"

using VS::Content::disc::Locate;

namespace {
namespace results = VS::Menu::Results;
namespace content = VS::Content;
namespace fw = VS::Menu::Framework;
namespace memory = VS::Core::Memory;
namespace render = VS::Render;
namespace tests = time_attack_terminal_live_tests;

// The game-clear presentation run through the framework's results screen.
struct ReloadFixture : tests::OwnedResultsFixture {
  ReloadFixture()
      : OwnedResultsFixture(results::ResultsPresentation::kGameClear) {}

  // Loads the images and marks the record the screen owns.
  results::ResultsScreen& Prime() {
    auto& owned = Begin();
    auto& record = owned.record;
    record.screen.phase = 2;
    record.screen.timer = -1000;
    record.screen.reel.selection = 248;
    record.screen.score = 400;
    record.screen.readouts.score.counting = 7;
    record.screen.readouts.map.counting = 9;
    record.screen.map_completion = 89;
    record.rank = 15;
    record.clear_count = 8;
    REQUIRE(results::InspectLiveGameClear(owned).loading);
    stats.strength = 77;
    VS::State::scoreData.misc_score = 12345;
    return owned;
  }

  static void CheckUnchanged(const results::ResultsScreen& owned) {
    CHECK(fw::LiveResultsScreen() == &owned);
    CHECK(owned.record.screen.score == 400);
    CHECK(owned.record.rank == 15);
    CHECK(owned.record.clear_count == 8);
    CHECK(results::InspectLiveGameClear(owned).loading);
  }

  // Another overlay and a pending MENUF read leave the screen.
  static void CheckOtherAndPending(const results::ResultsScreen& owned) {
    {
      menu_overlay_tests::Load other(
          3, {Locate("MENU/MENU2.PRG").lba, Locate("MENU/MENU2.PRG").size});
      REQUIRE(other.Complete() == 1);
    }
    CheckUnchanged(owned);
    menu_overlay_tests::Load pending(
        16, {Locate("MENU/MENUF.PRG").lba, Locate("MENU/MENUF.PRG").size});
    REQUIRE(pending.Poll() == 0);
    CheckUnchanged(owned);
  }

  void CheckResidentOwners() const {
    CHECK(VS::Battle::submenuState == 1);
    CHECK(VS::Battle::characterState == &actor);
    CHECK(stats.strength == 77);
    CHECK(VS::State::scoreData.misc_score == 12345);
  }

  static void CheckFreshRecord(const results::ResultsScreen& fresh) {
    CHECK(results::InspectLiveGameClear(fresh).state_timer == 0);
    CHECK(fresh.record.screen.phase == 0);
    CHECK(fresh.record.screen.timer == 0);
    CHECK(fresh.record.screen.reel.selection == 0);
    CHECK(fresh.record.screen.score == 0);
    CHECK(fresh.record.screen.readouts.score.counting == 0);
    CHECK(fresh.record.screen.readouts.map.counting == 0);
    CHECK(fresh.record.screen.map_completion == 0);
    CHECK(fresh.record.rank == 0);
    CHECK(fresh.record.clear_count == 0);
  }

  // A re-entry loads again once the released pages retire.
  results::ResultsScreen& Reenter() {
    render::AdvanceLiveTexturePageRetirements();
    render::AdvanceLiveTexturePageRetirements();
    VS::Battle::submenuState = 0;
    phase = 1;
    REQUIRE(Frame() == 0);
    auto& owned = Owned();
    CHECK(VS::Battle::submenuState == 1);
    const auto status = results::InspectLiveGameClear(owned);
    CHECK(status.loading);
    CHECK(status.owns_images);
    CHECK(status.owns_pages);
    return owned;
  }
};

// An ended or cleaned screen released its images and page loan.
void CheckReleasedOwner(const results::ResultsScreen& screen) {
  const auto status = results::InspectLiveGameClear(screen);
  CHECK_FALSE(status.loading);
  CHECK_FALSE(status.owns_images);
  CHECK_FALSE(status.owns_pages);
  CHECK(render::LiveTexturePages()[29].state ==
        render::TexturePageState::kRetiring);
}
}  // namespace

namespace {
void CheckReelRow(game_clear_live_tests::Fixture& fixture) {
  fixture.BeginFrame();
  REQUIRE(fixture.frame.Empty());
  results::LiveDrawBonusReelTexture(10, 190, 0);
  REQUIRE_FALSE(fixture.frame.Empty());
  const auto first = render_tests::ListedItemAt(0);
  CHECK(first.polygon.material.textured);
  CHECK(first.polygon.material.semi_transparent);
  CHECK_FALSE(first.polygon.material.raw_texture);
  if (!first.polygon.material.native_texture) FAIL("Missing reel row");
  CHECK(first.polygon.material.native_texture->palette_row == 2);
}
}  // namespace

TEST_CASE("Game-clear renderers submit native rows and clip only the reel",
          "[game-clear-integration][F03043][F03045]") {
  game_clear_live_tests::Fixture fixture;
  CheckReelRow(fixture);
  fixture.BeginFrame();
  results::LiveDrawBonusReelWith(130, 190, 64, 2,
                                 {.selection = 0, .speed = 0, .reel_index = 0});
  const auto draws = fixture.frame.Frame();
  REQUIRE(draws.size() > 2);
  CHECK_FALSE(draws[0].polygon.clip);
  CHECK_FALSE(draws[1].polygon.clip);
  for (const auto& item : std::span(draws).subspan(2)) {
    CHECK(item.polygon.clip == render::ScreenRect{0, 190, 320, 16});
  }
}

TEST_CASE("Game-clear music entry loads and plays the selected track",
          "[game-clear-integration][F03013]") {
  game_clear_live_tests::Fixture fixture;
  VS::Audio::soundState.current_music_id = 31;
  results::LiveQueueResultsMusic();
  constexpr auto kSlot = game_clear_live_tests::Fixture::kMusicIndex;
  CHECK(static_cast<unsigned char>(VS::Audio::soundState.music_ids[kSlot]) ==
        131);
  REQUIRE(VS::Audio::soundState.music_data[kSlot] != nullptr);
  CHECK(VS::Audio::soundState.music_requests[kSlot] == nullptr);
  const auto& pending = VS::Audio::LiveSequences().music.at(kSlot);
  REQUIRE(pending.owner);
  CHECK(pending.owner->id.starts_with("sequence.music.boss-results."));
  fixture.CompleteMusicLoad();
  REQUIRE(VS::Audio::LivePollMusicLoads() == VS::Audio::kLoadIdle);
  VS::Audio::LivePlayMusicSlot(game_clear_live_tests::Fixture::kMusicSlot, 127,
                               0);
  CHECK(VS::Audio::LiveCurrentMusicId() == 131);
  CHECK(VS::Audio::LiveCurrentMusicSlot() == 2);
  CHECK(VS::Audio::LiveSequences().playing.front().owner == pending.owner);
  fixture.ReleaseMusic();
  CHECK(memory::GameHeap().Empty());
}

TEST_CASE(
    "Production MENUF reload ends the game-clear screen and releases its "
    "owners",
    "[game-clear-integration][game-clear-reload][F03010][F03015]") {
  ReloadFixture fixture;
  const auto& owned = fixture.Prime();
  ReloadFixture::CheckOtherAndPending(owned);
  {
    menu_overlay_tests::Load loaded(
        16, {Locate("MENU/MENUF.PRG").lba, Locate("MENU/MENUF.PRG").size});
    REQUIRE(loaded.Complete() == 1);
  }
  CHECK(fw::LiveResultsScreen() == nullptr);
  fixture.CheckResidentOwners();
  CHECK(render::LiveTexturePages()[29].state ==
        render::TexturePageState::kRetiring);
  ReloadFixture::CheckFreshRecord(fixture.Reenter());
}

TEST_CASE("Cold sessions release game-clear images before fresh entry",
          "[game-clear-integration][game-clear-reload][F03010][F03015]") {
  ReloadFixture fixture;
  static_cast<void>(fixture.Prime());
  void* const foreign = memory::AllocateLiveFromLowEnd(64);
  REQUIRE(foreign != nullptr);
  REQUIRE(render::ReserveLiveTexturePageRange(25, 1, 9) == 25);
  const auto entry = +[] { return 0; };
  REQUIRE(VS::Boot::RunLiveSessionLoop(entry, entry) == 0);
  CHECK(fw::LiveResultsScreen() == nullptr);
  fixture.CheckResidentOwners();
  CHECK(render::LiveTexturePages()[29].state ==
        render::TexturePageState::kRetiring);
  CHECK(memory::LivePayloadCapacity(foreign).has_value());
  CHECK(render::LiveTexturePages()[25] ==
        render::TexturePage{render::TexturePageState::kOwned, 9});
  memory::FreeLiveFromLowEnd(foreign);
  ReloadFixture::CheckFreshRecord(fixture.Reenter());
}

TEST_CASE("Production heap replacement cancels results ownership first",
          "[game-clear-integration][game-clear-heap][F03010]") {
  ReloadFixture fixture;
  const auto& owned = fixture.Begin();
  REQUIRE(results::InspectLiveGameClear(owned).owns_images);
  const auto refused = memory::RefusedLiveHeapRequestCount();
  VS::Boot::ResetLiveSessionHeap();
  CHECK(fw::LiveResultsScreen() == &owned);
  CheckReleasedOwner(owned);
  CHECK(memory::GameHeap().Empty());
  CHECK(memory::RefusedLiveHeapRequestCount() == refused);
  CHECK(VS::Battle::submenuState == 1);
  CHECK(&fixture.Reenter() == &owned);
}
