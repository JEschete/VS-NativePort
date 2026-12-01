#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>

#include <catch2/catch_test_macros.hpp>

#include "Audio/MusicLive.hpp"
#include "Boot/SessionLive.hpp"
#include "Content/CdDrive.hpp"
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

  // Starts the texture read and marks the record the screen owns.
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
    REQUIRE(results::InspectLiveGameClear(owned).request_bound);
    stats.strength = 77;
    VS::State::scoreData.misc_score = 12345;
    return owned;
  }

  static void CheckUnchanged(const results::ResultsScreen& owned) {
    CHECK(fw::LiveResultsScreen() == &owned);
    CHECK(owned.record.screen.score == 400);
    CHECK(owned.record.rank == 15);
    CHECK(owned.record.clear_count == 8);
    CHECK(results::InspectLiveGameClear(owned).request_bound);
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

  // A re-entry starts a new read once the released pages retire.
  results::ResultsScreen& Reenter(std::uint64_t ended_generation) {
    render::AdvanceLiveTexturePageRetirements();
    render::AdvanceLiveTexturePageRetirements();
    VS::Battle::submenuState = 0;
    phase = 1;
    REQUIRE(Frame() == 0);
    auto& owned = Owned();
    CHECK(VS::Battle::submenuState == 1);
    const auto status = results::InspectLiveGameClear(owned);
    CHECK(status.request_bound);
    CHECK(status.buffer_bound);
    CHECK(content::LiveDiscRequestGeneration(
              &VS::Content::discRequestSlots[0]) != ended_generation);
    return owned;
  }
};

// The owners an ended or cleaned screen released: its request, storage and
// page loan.
void CheckReleasedSlots(const void* buffer) {
  CHECK(VS::Content::discRequestCounts.waiting == 0);
  CHECK(content::LiveDiscRequestGeneration(&VS::Content::discRequestSlots[0]) ==
        0);
  CHECK_FALSE(memory::LivePayloadCapacity(buffer).has_value());
  CHECK(render::LiveTexturePages()[29].state ==
        render::TexturePageState::kRetiring);
}

void CheckReleasedOwner(const results::ResultsScreen& screen,
                        const void* buffer) {
  const auto status = results::InspectLiveGameClear(screen);
  CHECK_FALSE(status.owns_buffer);
  CHECK_FALSE(status.owns_request);
  CHECK_FALSE(status.owns_pages);
  CheckReleasedSlots(buffer);
}

void CheckFallbackRequest(const results::ResultsScreen& screen,
                          std::size_t records) {
  CHECK(VS::Battle::submenuState == 1);
  CHECK(results::InspectLiveGameClear(screen).owns_request);
  CHECK(results::InspectLiveGameClear(screen).request_bound);
  CHECK(content::LiveRefusedDiscRecordsInUse() == records);
}

struct FullQueue {
  std::array<VS::Content::DiscQueueSlot*, content::kDiscRequestCapacity>
      slots{};
  std::array<std::uint64_t, content::kDiscRequestCapacity> generations{};

  FullQueue() {
    constexpr VS::Content::DiscFile kForeignFile{.lba = 1, .size = 64};
    for (std::size_t index = 0; index < slots.size(); ++index) {
      slots.at(index) = content::AllocateLiveDiscRequest(&kForeignFile);
      REQUIRE(slots.at(index) != nullptr);
      generations.at(index) =
          content::LiveDiscRequestGeneration(slots.at(index));
    }
  }
  ~FullQueue() {
    for (std::size_t index = 0; index < slots.size(); ++index) {
      if (content::LiveDiscRequestGeneration(slots.at(index)) ==
          generations.at(index)) {
        content::ReleaseLiveDiscRequest(slots.at(index));
      }
    }
  }

  void CheckUnchanged() const {
    for (std::size_t index = 0; index < slots.size(); ++index) {
      CHECK(content::LiveDiscRequestGeneration(slots.at(index)) ==
            generations.at(index));
      CHECK(slots.at(index)->state ==
            VS::Content::DiscRequestState::kAllocated);
    }
  }
};
}  // namespace

TEST_CASE("Game-clear renderers submit real current-frame packets",
          "[game-clear-integration][F03043][F03045]") {
  game_clear_live_tests::Fixture fixture;
  fixture.BeginFrame();
  const auto dropped = render::DroppedLiveUiPacketCount();
  REQUIRE(fixture.frame.Empty());
  results::LiveDrawBonusReelTexture(10, 190, 0);
  CHECK_FALSE(fixture.frame.Empty());
  CHECK((fixture.frame.storage.at(1) & 0xFF000000UL) == 0x2E000000UL);
  fixture.BeginFrame();
  results::LiveDrawBonusReelWith(130, 190, 64, 2,
                                 {.selection = 0, .speed = 0, .reel_index = 0});
  CHECK_FALSE(fixture.frame.Empty());
  CHECK(render::DroppedLiveUiPacketCount() == dropped);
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
  REQUIRE(VS::Audio::soundState.music_requests[kSlot] != nullptr);
  CHECK(content::LiveDiscRequestGeneration(
            VS::Audio::soundState.music_requests[kSlot]) != 0);
  fixture.CompleteMusicLoad();
  REQUIRE(VS::Audio::LivePollMusicLoads() == VS::Audio::kLoadIdle);
  VS::Audio::LivePlayMusicSlot(game_clear_live_tests::Fixture::kMusicSlot, 127,
                               0);
  CHECK(VS::Audio::LiveCurrentMusicId() == 131);
  CHECK(VS::Audio::LiveCurrentMusicSlot() == 2);
  fixture.ReleaseMusic();
  CHECK(memory::GameHeap().Empty());
}

TEST_CASE(
    "Production MENUF reload ends the game-clear screen and releases its "
    "owners",
    "[game-clear-integration][game-clear-reload][F03010][F03015]") {
  ReloadFixture fixture;
  const auto& owned = fixture.Prime();
  const auto generation =
      content::LiveDiscRequestGeneration(&VS::Content::discRequestSlots[0]);
  REQUIRE(generation != 0);
  const void* const buffer = VS::Content::discRequestSlots[0].destination;
  ReloadFixture::CheckOtherAndPending(owned);
  {
    menu_overlay_tests::Load loaded(
        16, {Locate("MENU/MENUF.PRG").lba, Locate("MENU/MENUF.PRG").size});
    REQUIRE(loaded.Complete() == 1);
  }
  CHECK(fw::LiveResultsScreen() == nullptr);
  fixture.CheckResidentOwners();
  CheckReleasedSlots(buffer);
  ReloadFixture::CheckFreshRecord(fixture.Reenter(generation));
}

TEST_CASE("Cold sessions cancel game-clear writes before fresh entry",
          "[game-clear-integration][game-clear-reload][F03010][F03015]") {
  ReloadFixture fixture;
  static_cast<void>(fixture.Prime());
  const auto generation =
      content::LiveDiscRequestGeneration(&VS::Content::discRequestSlots[0]);
  const void* const buffer = VS::Content::discRequestSlots[0].destination;
  void* const foreign = memory::AllocateLiveFromLowEnd(64);
  REQUIRE(foreign != nullptr);
  REQUIRE(render::ReserveLiveTexturePageRange(25, 1, 9) == 25);
  const auto entry = +[] { return 0; };
  REQUIRE(VS::Boot::RunLiveSessionLoop(entry, entry) == 0);
  CHECK(fw::LiveResultsScreen() == nullptr);
  fixture.CheckResidentOwners();
  CheckReleasedSlots(buffer);
  CHECK(memory::LivePayloadCapacity(foreign).has_value());
  CHECK(render::LiveTexturePages()[25] ==
        render::TexturePage{render::TexturePageState::kOwned, 9});
  memory::FreeLiveFromLowEnd(foreign);
  ReloadFixture::CheckFreshRecord(fixture.Reenter(generation));
}

TEST_CASE("Production heap replacement cancels results ownership first",
          "[game-clear-integration][game-clear-heap][F03010]") {
  ReloadFixture fixture;
  const auto& owned = fixture.Begin();
  REQUIRE(VS::Content::discRequestCounts.waiting == 1);
  const auto generation =
      content::LiveDiscRequestGeneration(&VS::Content::discRequestSlots[0]);
  const void* const buffer = VS::Content::discRequestSlots[0].destination;
  const auto refused = memory::RefusedLiveHeapRequestCount();
  VS::Boot::ResetLiveSessionHeap();
  CHECK(fw::LiveResultsScreen() == &owned);
  CheckReleasedOwner(owned, buffer);
  CHECK(memory::GameHeap().Empty());
  CHECK(memory::RefusedLiveHeapRequestCount() == refused);
  CHECK(VS::Battle::submenuState == 1);
  CHECK(&fixture.Reenter(generation) == &owned);
}

TEST_CASE(
    "Game-clear preserves the completed-request fallback for a full queue",
    "[game-clear-integration][game-clear-full-queue][F03010]") {
  game_clear_live_tests::Fixture fixture;
  content::ClearLiveDiscReadError();
  REQUIRE(content::LiveDiscState() == content::DiscDriveState::kIdle);
  FullQueue foreign;
  const auto fallback_count = content::LiveRefusedDiscRecordsInUse();
  const auto refusals = content::LiveDiscRequestRefusals();
  CHECK(results::LiveInitializeGameClearFor(fixture.screen) == 0);
  CheckFallbackRequest(fixture.screen, fallback_count + 1);
  CHECK(content::LiveDiscRequestRefusals() == refusals + 1);
  foreign.CheckUnchanged();
  REQUIRE(results::CleanupLiveGameClearOwnedState(fixture.screen.resources));
  CHECK(content::LiveRefusedDiscRecordsInUse() == fallback_count);
  CHECK(memory::GameHeap().Empty());
  foreign.CheckUnchanged();
}
