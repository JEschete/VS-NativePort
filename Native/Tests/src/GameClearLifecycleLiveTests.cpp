#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Audio/Seq/Channel.hpp"
#include "Audio/SequenceSlots.hpp"
#include "Battle/AbilityState.hpp"
#include "Battle/Actor.hpp"
#include "Battle/StatusEffects.hpp"
#include "Content/CdDriveLive.hpp"
#include "Content/DataStore.hpp"
#include "Content/DiscQueue.hpp"
#include "Content/NativeImage.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Input/ControllerLive.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/GameClearLifecycleLiveFixture.hpp"
#include "Menu/Results/GameClearLifecycle.hpp"
#include "Menu/Results/GameClearLifecycleLive.hpp"
#include "Menu/Results/Results.hpp"
#include "Menu/Results/ResultsScreenLive.hpp"
#include "Menu/Results/TimeAttackTerminalLive.hpp"
#include "Menu/Score/ScoreRank.hpp"
#include "Menu/Score/ScoreRankLive.hpp"
#include "State/Progress.hpp"
#include "State/StateFlags.hpp"

namespace {
namespace results = VS::Menu::Results;
namespace memory = VS::Core::Memory;
namespace content = VS::Content;
namespace render = VS::Render;
using LiveFixture = game_clear_live_tests::Fixture;
using game_clear_live_tests::LoadedImage;
constexpr std::size_t kPaletteColors = 128;
// RANK.DIS's converted images, in TIM order.
std::string_view RankImage(std::size_t index) {
  static constexpr std::array<std::string_view, results::kGameClearImageCount>
      kIds{"image.game-clear.labels", "image.game-clear.rank-titles-1",
           "image.game-clear.rank-titles-2"};
  return kIds.at(index);
}
void PrimeClosing(LiveFixture& fixture) {
  // Entry 12 of the original first reel awards Strength +3.
  REQUIRE(results::kBuffReels[0][12].stat ==
          std::to_underlying(results::BonusReelStat::kStrength));
  REQUIRE(results::kBuffReels[0][12].amount == 3);
  fixture.stats.strength = 100;
  auto& view = fixture.screen.record.screen;
  view.reel.reel_index = 0;
  view.reel.selection = 0xFFFF'FFC8;
  view.phase = 3;
  fixture.BindClosingArt();
  for (int tick = 0; tick < 8; ++tick) {
    fixture.BeginFrame();
    REQUIRE(results::LiveUpdateGameClearFor(fixture.screen) == 0);
    REQUIRE_FALSE(fixture.frame.Empty());
  }
}

// Loads and binds RANK's images and queues the music.
void QueueGameClearMusic(results::ResultsScreen& screen) {
  REQUIRE(results::LiveInitializeGameClearFor(screen) == 0);
  REQUIRE(VS::Battle::submenuState == 1);
  REQUIRE(results::LiveInitializeGameClearFor(screen) == 0);
  REQUIRE(VS::Battle::submenuState == 2);
}

void CheckCommittedScore(const results::ResultsScreen& screen) {
  CHECK(VS::Battle::submenuState == 0);
  CHECK(screen.record.screen.reel.reel_index == 0);
  CHECK(VS::State::scoreData.misc_score == 90100);
  CHECK(VS::State::scoreData.heal_count == 0);
}

// The screen record receives F03061's score and F03060's rank in the open
// ending results catalog.
void CheckRecordedRank(const results::ResultsScreen& screen) {
  const auto record = VS::Menu::Score::ReadLiveScoreRecord();
  const auto score = VS::Menu::Score::ScoreFromRecord(record, 1);
  const auto ranks = VS::Menu::Score::LiveRiskbreakerRanks();
  REQUIRE_FALSE(ranks.empty());
  const auto rank =
      VS::Menu::Score::RiskbreakerRankIndex(ranks, record.titles, score);
  CHECK(screen.record.clear_count == 1);
  CHECK(screen.record.screen.score == score);
  if (!rank.has_value()) FAIL("the resident score must select a rank");
  CHECK(screen.record.rank == static_cast<std::int32_t>(*rank));
}

void CheckMusicProgram(const LiveFixture& fixture) {
  const auto& slot =
      VS::Audio::LiveSequences().music.at(LiveFixture::kMusicIndex);
  REQUIRE(slot.owner);
  CHECK(slot.owner->id == "sequence.music.results.default");
  CHECK(fixture.music.active_channels == 0x03FFFFFF);
  CHECK(fixture.music.sequence_base == 0);
  CHECK(VS::Audio::LiveSequences().playing.front().owner == slot.owner);
}

void CheckPlayingMusic(const LiveFixture& fixture) {
  CheckMusicProgram(fixture);
  CHECK(VS::Audio::soundState.current_music_slot == LiveFixture::kMusicSlot);
  CHECK(VS::Audio::soundState.playing_music_handle == LiveFixture::kSequenceId);
  CHECK(fixture.music.music_id == LiveFixture::kSequenceId);
  // The production zero-tick request schedules a one-tick volume fade.
  CHECK(fixture.music.master_volume_slide_length == 1);
  CHECK(fixture.music.master_volume + fixture.music.master_volume_step ==
        0x7F0000);
}

void CheckRankSheets(const results::ResultsArtwork& art) {
  REQUIRE(art.sheets.size() == 3);
  for (std::size_t i = 0; i < art.sheets.size(); ++i) {
    const auto& sheet = art.sheets.at(i)->Image();
    const auto source = LoadedImage(RankImage(i));
    CHECK(sheet.height == 255);
    CHECK(std::ranges::equal(
        sheet.indices,
        std::span(source.indices).first(std::size_t{255} * 256)));
    CHECK(sheet.palettes == art.sheets.front()->Image().palettes);
  }
}

void CheckRealReelFrame(LiveFixture& fixture) {
  QueueGameClearMusic(fixture.screen);
  fixture.CompleteMusicLoad();
  REQUIRE(results::LiveInitializeGameClearFor(fixture.screen) == 1);
  const auto& art = fixture.screen.resources.game_clear.art;
  CheckRankSheets(art);
  fixture.BeginFrame();
  REQUIRE(fixture.frame.Empty());
  const VS::Render::ScopedRegionImages images(art);
  results::LiveDrawBonusReelTexture(120, 190, 0);
  REQUIRE_FALSE(fixture.frame.Empty());
  const auto draw = render_tests::ListedItemAt(0);
  if (!draw.polygon.material.native_texture) FAIL("Missing reel texture");
  CHECK(draw.polygon.material.native_texture->texture == art.sheets.front());
  CHECK(draw.slot == 11);
}

struct SavedServiceViews {
  decltype(VS::Render::FrameScratchpad()) frame = VS::Render::FrameScratchpad();
  decltype(VS::Audio::soundState) audio = VS::Audio::soundState;
  VS::Battle::Actor* actor = VS::Battle::characterState;
  unsigned random = VS::Core::BiosRand().State();

  void CheckRestored() const {
    CHECK(VS::Core::BiosRand().State() == random);
    CHECK(VS::Render::FrameScratchpad().primitive_cursor ==
          frame.primitive_cursor);
    CHECK(VS::Render::FrameScratchpad().ordering_table == frame.ordering_table);
    CHECK(VS::Render::FrameScratchpad().overlay_ordering_table ==
          frame.overlay_ordering_table);
    CHECK(VS::Battle::characterState == actor);
    CHECK(VS::Audio::soundState.current_music_data == audio.current_music_data);
    CHECK(VS::Audio::soundState.current_music_slot == audio.current_music_slot);
  }
};

void ResetHeapWithMusicStorage(results::ResultsScreen& screen) {
  REQUIRE(results::CleanupLiveGameClearOwnedState(screen.resources));
  const auto music =
      VS::Audio::LiveSequences().music.at(LiveFixture::kMusicIndex).owner;
  REQUIRE(music);
  memory::ResetLiveGameHeap();
  CHECK(VS::Audio::LiveSequences().music.at(LiveFixture::kMusicIndex).owner ==
        music);
}

TEST_CASE(
    "Result image binding refuses incomplete replacements and isolates the "
    "labels palette",
    "[results-art]") {
  LiveFixture fixture;
  auto labels = LoadedImage(RankImage(0));
  const auto original = labels.palettes;
  results::ResultsArtwork art;
  const std::array images{labels, LoadedImage(RankImage(1))};
  REQUIRE(art.Bind(images, 128));
  const auto retained = art.sheets;
  auto expected = original;
  expected.resize(8);
  expected[0][0] = expected[0][1] = 0;
  CHECK(retained.at(1)->Image().palettes == expected);
  CHECK(images.front().palettes == original);
  labels.indices.pop_back();
  CHECK_FALSE(art.Bind(std::array{images.front(), labels}, 128));
  CHECK_FALSE(art.Bind(images, 129));
  CHECK_FALSE(art.SetColors(std::array<std::uint16_t, 160>{}));
  CHECK(art.sheets == retained);
}

struct OwnerState {
  bool loading = false;
  bool images = false;
  bool bound = false;
  bool operator==(const OwnerState&) const = default;
};

OwnerState Owner(const results::ResultsScreen& screen) {
  const auto status = results::InspectLiveGameClear(screen);
  return {.loading = status.loading,
          .images = status.owns_images,
          .bound = status.owns_artwork};
}

void CheckRankPalette(const results::ResultsArtwork& art) {
  const auto first = LoadedImage(RankImage(0));
  auto colors = content::PaletteWords(first);
  REQUIRE(colors.size() >= kPaletteColors);
  CHECK(colors[1] != 0);
  colors.resize(kPaletteColors);
  colors[0] = colors[1] = 0;
  REQUIRE(art.sheets.size() == 3);
  for (const auto& sheet : art.sheets) {
    CHECK(content::PaletteWords(sheet->Image()) == colors);
  }
}

// One MENUF frame of the owned results screen; returns the submenu state.
std::int32_t StepResults(std::uint8_t& outer, results::ResultsScreen& screen) {
  REQUIRE(results::UpdateLiveOwnedResultsScreen(outer, screen) == 0);
  return VS::Battle::submenuState;
}
}  // namespace

TEST_CASE(
    "Game-clear Live cold cleanup releases only its staged and bound images",
    "[game-clear-live][F03010][ownership]") {
  LiveFixture fixture;
  void* const other = memory::AllocateLiveFromLowEnd(64);
  REQUIRE(other != nullptr);
  CHECK(results::LiveInitializeGameClearFor(fixture.screen) == 0);
  CHECK(results::InspectLiveGameClear(fixture.screen).loading);
  CHECK(results::CleanupLiveGameClearOwnedState(fixture.screen.resources));
  CHECK(Owner(fixture.screen) == OwnerState{});
  CHECK(memory::LivePayloadCapacity(other).has_value());
  memory::FreeLiveFromLowEnd(other);
}

TEST_CASE("Game-clear submitted sheets outlive cleanup until frame abandonment",
          "[game-clear-live][F03010][ownership]") {
  LiveFixture fixture;
  fixture.BindClosingArt();
  auto& art = fixture.screen.resources.game_clear.art;
  const std::weak_ptr<const render::TextureInstance> original =
      art.sheets.front();
  {
    const render::ScopedRegionImages images(art);
    results::LiveDrawBonusReelTexture(10, 190, 0);
  }
  REQUIRE_FALSE(fixture.frame.Empty());
  REQUIRE(results::CleanupLiveGameClearOwnedState(fixture.screen.resources));
  CHECK(art.sheets.empty());
  CHECK_FALSE(original.expired());
  fixture.BindClosingArt();
  CHECK(art.sheets.front() != original.lock());
  fixture.BeginFrame();
  CHECK(original.expired());
}

TEST_CASE("Game-clear Live interrupted load requires cleanup before restart",
          "[game-clear-live][F03010][ownership]") {
  LiveFixture fixture;
  REQUIRE(results::LiveInitializeGameClearFor(fixture.screen) == 0);
  VS::Battle::submenuState = 0;
  CHECK(results::LiveInitializeGameClearFor(fixture.screen) == 0);
  CHECK(VS::Battle::submenuState == 0);
  const auto status = results::InspectLiveGameClear(fixture.screen);
  CHECK(status.loading);
  CHECK(status.owns_images);
  CHECK_FALSE(status.owns_artwork);
  CHECK(results::CleanupLiveGameClearOwnedState(fixture.screen.resources));
  CHECK(results::LiveInitializeGameClearFor(fixture.screen) == 0);
  CHECK(VS::Battle::submenuState == 1);
}

TEST_CASE("Game-clear Live without converted images permits a clean retry",
          "[game-clear-live][F03010][ownership]") {
  LiveFixture fixture;
  {
    const content::DataStore::ScopedOverride no_store;
    REQUIRE(content::DataStore::Get() == nullptr);
    CHECK(results::LiveInitializeGameClearFor(fixture.screen) == 0);
  }
  CHECK(VS::Battle::submenuState == 0);
  CHECK(Owner(fixture.screen) == OwnerState{});
  CHECK(results::LiveInitializeGameClearFor(fixture.screen) == 0);
  CHECK(VS::Battle::submenuState == 1);
}

TEST_CASE("Game-clear Live load poll without a load stays pending",
          "[game-clear-live][F03010]") {
  LiveFixture fixture;
  VS::Battle::submenuState = 1;
  CHECK(results::LiveInitializeGameClearFor(fixture.screen) == 0);
  CHECK(VS::Battle::submenuState == 1);
  const auto status = results::InspectLiveGameClear(fixture.screen);
  CHECK_FALSE(status.owns_images);
  CHECK_FALSE(status.owns_artwork);
}

TEST_CASE("Game-clear Live binds RANK images with the cleared labels palette",
          "[game-clear-live][F03010]") {
  LiveFixture fixture;
  REQUIRE(results::LiveInitializeGameClearFor(fixture.screen) == 0);
  CHECK(VS::Battle::submenuState == 1);
  CHECK(results::LiveInitializeGameClearFor(fixture.screen) == 0);
  CHECK(VS::Battle::submenuState == 2);
  CheckRankSheets(fixture.screen.resources.game_clear.art);
  CheckRankPalette(fixture.screen.resources.game_clear.art);
  CHECK(Owner(fixture.screen) == OwnerState{.images = true, .bound = true});
}

TEST_CASE("Game-clear Live MENUF screen loads and binds its native images",
          "[game-clear-live][F03010][F03008]") {
  LiveFixture fixture;
  std::uint8_t outer = 0;
  CHECK(StepResults(outer, fixture.screen) == 1);
  CHECK(outer == 1);
  CHECK(results::InspectLiveGameClear(fixture.screen).loading);
  CHECK(StepResults(outer, fixture.screen) == 2);
  CHECK(Owner(fixture.screen) == OwnerState{.images = true, .bound = true});
  CheckRankSheets(fixture.screen.resources.game_clear.art);
  CHECK(VS::Audio::LivePollMusicLoads() == VS::Audio::kLoadInFlight);
  CHECK(StepResults(outer, fixture.screen) == 2);
  CHECK(outer == 1);
}

TEST_CASE("Results image loads refuse requests outside the converted images",
          "[game-clear-live][F03010]") {
  const LiveFixture fixture;
  results::ResultsLoadOwner owner;
  CHECK_FALSE(results::LoadOwnedImages(owner, {}));
  constexpr std::array<std::string_view, 1> kUnknown{
      "image.game-clear.unknown"};
  CHECK_FALSE(results::LoadOwnedImages(owner, kUnknown));
  CHECK(owner.images.empty());
  CHECK_FALSE(owner.loading);
}

TEST_CASE("Results image binding and release refuse incomplete loads",
          "[game-clear-live][F03010]") {
  const LiveFixture fixture;
  results::ResultsLoadOwner owner;
  const std::array<std::string_view, 1> first{RankImage(0)};
  REQUIRE(results::LoadOwnedImages(owner, first));
  CHECK(results::OwnedImagesLoaded(owner));
  CHECK_FALSE(results::ReleaseOwnedImages(owner));
  CHECK_FALSE(results::BindOwnedArtwork(owner, 3, 128));
  CHECK_FALSE(results::BindOwnedArtwork(owner, 1, 192));
  CHECK(owner.art.sheets.empty());
  REQUIRE(results::BindOwnedArtwork(owner, 1, 128));
  results::EndOwnedLoad(owner);
  CHECK(results::ReleaseOwnedImages(owner));
  CHECK_FALSE(results::ReleaseOwnedImages(owner));
}

TEST_CASE("Game-clear Live checks world ownership before freeing loaded images",
          "[game-clear-live][F03010]") {
  LiveFixture fixture;
  QueueGameClearMusic(fixture.screen);
  fixture.CompleteMusicLoad();
  VS::Battle::characterState = nullptr;
  CHECK(results::LiveInitializeGameClearFor(fixture.screen) == 0);
  CHECK(results::InspectLiveGameClear(fixture.screen).owns_images);
  CHECK(VS::Battle::submenuState == 2);
}
TEST_CASE("Game-clear Live initialization commits the real resident score",
          "[game-clear-live][F03010]") {
  LiveFixture fixture;
  VS::State::scoreData.misc_score = 100;
  VS::State::scoreData.heal_count = 100;
  fixture.stats.total_strength = 13;
  fixture.stats.total_intelligence = 19;
  fixture.stats.total_agility = 27;
  VS::State::stateFlags.clear_count = 1;
  fixture.screen.record.rank = -1;
  QueueGameClearMusic(fixture.screen);
  CHECK(VS::Audio::LivePollMusicLoads() == VS::Audio::kLoadInFlight);
  CHECK(results::LiveInitializeGameClearFor(fixture.screen) == 0);
  fixture.CompleteMusicLoad();
  const auto random_before = VS::Core::BiosRand().State();
  const auto refused_before = VS::Audio::Seq::LiveRefusalCount();
  CHECK(results::LiveInitializeGameClearFor(fixture.screen) == 1);
  CheckCommittedScore(fixture.screen);
  CheckRecordedRank(fixture.screen);
  CheckPlayingMusic(fixture);
  CHECK(VS::Core::BiosRand().State() != random_before);
  CHECK(VS::Audio::Seq::LiveRefusalCount() == refused_before);
  fixture.ReleaseMusic();
  CHECK(memory::GameHeap().Empty());
}

TEST_CASE("Game-clear Live missing actor cannot complete a reward",
          "[game-clear-live][F03015]") {
  LiveFixture fixture;
  PrimeClosing(fixture);
  VS::Battle::characterState = nullptr;
  CHECK(results::LiveUpdateGameClearFor(fixture.screen) == 0);
  CHECK(fixture.stats.strength == 100);
  CHECK(results::InspectLiveGameClear(fixture.screen).state_timer == 8);
  CHECK(results::InspectLiveGameClear(fixture.screen).owns_artwork);
  VS::Battle::characterState = &fixture.actor;
  CHECK(results::LiveUpdateGameClearFor(fixture.screen) == 1);
  CHECK(fixture.stats.strength == 103);
}

TEST_CASE(
    "Game-clear Live direct completion calls retain the original reward "
    "semantics",
    "[game-clear-live][F03015]") {
  LiveFixture fixture;
  PrimeClosing(fixture);
  CHECK(results::LiveUpdateGameClearFor(fixture.screen) == 1);
  CHECK(fixture.stats.strength == 103);
  CHECK(results::LiveUpdateGameClearFor(fixture.screen) == 1);
  CHECK(fixture.stats.strength == 106);
  CHECK(results::InspectLiveGameClear(fixture.screen).state_timer == 8);
  CHECK(fixture.screen.record.screen.timer == 8);
}

TEST_CASE("Game-clear Live no-frame and invalid glyph calls preserve owners",
          "[game-clear-live][F03043][F03045]") {
  LiveFixture fixture;
  VS::Render::FrameScratchpad() = {};
  results::LiveDrawBonusReelTexture(0, 0, -1);
  results::LiveDrawBonusReelWith(130, 190, 64, 2, {.reel_index = -1});
  CHECK(memory::GameHeap().Empty());
  CHECK_FALSE(results::InspectLiveGameClear(fixture.screen).owns_artwork);
}

TEST_CASE("Game-clear Live healing touches only its score and heal count",
          "[game-clear-live][F03064]") {
  LiveFixture fixture;
  VS::State::scoreData.misc_score = 123;
  VS::State::scoreData.heal_count = 2;
  VS::State::scoreData.streak_score = 99;
  results::LiveApplyHealingScoreBonus();
  CHECK(VS::State::scoreData.misc_score == 99923);
  CHECK(VS::State::scoreData.heal_count == 0);
  CHECK(VS::State::scoreData.streak_score == 99);
}

TEST_CASE("Game-clear fixture releases a pending production music request",
          "[game-clear-live][fixture]") {
  LiveFixture fixture;
  results::LiveQueueResultsMusic();
  auto* const request =
      VS::Audio::soundState.music_requests[LiveFixture::kMusicIndex];
  CHECK(request == nullptr);
  const std::weak_ptr<const content::AudioSequence> pending =
      VS::Audio::LiveSequences().music.at(LiveFixture::kMusicIndex).owner;
  REQUIRE_FALSE(pending.expired());
  CHECK(VS::Audio::LivePollMusicLoads() == VS::Audio::kLoadInFlight);
  fixture.ReleaseMusic();
  CHECK(pending.expired());
  CHECK(VS::Content::discRequestCounts.waiting == 0);
  CHECK(VS::Audio::soundState.music_data[LiveFixture::kMusicIndex] == nullptr);
  CHECK(memory::GameHeap().Empty());
}

TEST_CASE("Game-clear fixture restores production services and real frames",
          "[game-clear-live][fixture]") {
  const game_clear_live_tests::SavedModuleData modules;
  const game_clear_live_tests::SavedRuntime runtime;
  std::array<std::byte, 256> outer_arena{};
  memory::ScopedLiveGameHeap outer_heap(outer_arena);
  void* const other = memory::AllocateLiveFromLowEnd(64);
  REQUIRE(other != nullptr);
  const SavedServiceViews views;
  const auto independent = VS::test_support::time_attack::Artwork();
  const auto original = independent.sheets.front()->Image().indices;
  {
    LiveFixture fixture;
    CheckRealReelFrame(fixture);
  }
  CHECK(modules.Unchanged());
  views.CheckRestored();
  CHECK(independent.sheets.front()->Image().indices == original);
  CHECK(memory::LivePayloadCapacity(other).has_value());
  memory::FreeLiveFromLowEnd(other);
}

TEST_CASE("Game-clear fixture teardown accepts an already reset game heap",
          "[game-clear-live][fixture]") {
  const auto refused = memory::RefusedLiveHeapRequestCount();
  {
    LiveFixture fixture;
    QueueGameClearMusic(fixture.screen);
    SECTION("pending music") {
      CHECK(VS::Audio::LivePollMusicLoads() == VS::Audio::kLoadInFlight);
    }
    SECTION("playing music") {
      fixture.CompleteMusicLoad();
      REQUIRE(results::LiveInitializeGameClearFor(fixture.screen) == 1);
    }
    ResetHeapWithMusicStorage(fixture.screen);
    const auto status = results::InspectLiveGameClear(fixture.screen);
    CHECK_FALSE(status.loading);
    CHECK_FALSE(status.owns_images);
    CHECK_FALSE(status.owns_artwork);
  }
  CHECK(memory::RefusedLiveHeapRequestCount() == refused);
}
