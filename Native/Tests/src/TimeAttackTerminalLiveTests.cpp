#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Audio/MusicLive.hpp"
#include "Audio/Seq/Channel.hpp"
#include "Audio/SequenceSlots.hpp"
#include "Battle/AbilityState.hpp"
#include "Battle/Actor.hpp"
#include "Battle/StatusEffects.hpp"
#include "Content/DataStore.hpp"
#include "Content/NativeImage.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Input/ControllerLive.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/GameClearLifecycleLiveFixture.hpp"
#include "Menu/Results/GameClearLifecycleLive.hpp"
#include "Menu/Results/Results.hpp"
#include "Menu/Results/ResultsScreenLive.hpp"
#include "Menu/Results/TimeAttackTerminalLive.hpp"
#include "Menu/TimeAttackTerminalLiveFixture.hpp"
#include "Render/ScreenOverlayLive.hpp"
#include "Render/TexturePagesLive.hpp"
#include "State/Progress.hpp"
#include "State/SceneTimerLive.hpp"
#include "State/StateFlags.hpp"
#include "State/Timers.hpp"

namespace {
namespace r = VS::Menu::Results;
namespace content = VS::Content;
namespace memory = VS::Core::Memory;
namespace render = VS::Render;
using Asset = r::TimeAttackAsset;
using LiveFixture = time_attack_terminal_live_tests::Fixture;
using game_clear_live_tests::LoadedImage;
using game_clear_live_tests::PagesHoldPalette;
using game_clear_live_tests::PagesHoldRows;
using time_attack_terminal_live_tests::Initialize;
constexpr std::array kAssets{Asset::kResults, Asset::kStart};
// TIME.DIS's image, or ATTACK.DIS's two in 64-halfword columns, upload their
// first 255 rows from (832, 256); the first image's 160 colours fill row 511
// from x 768.
constexpr int kImageX = 832;
constexpr int kImageStride = 64;
constexpr int kImageY = 256;
constexpr int kImageRows = 255;
constexpr int kPaletteX = 768;
constexpr int kPaletteY = 511;
constexpr std::size_t kPaletteColors = 160;

// Retired pages become free after two frames.
void SettleRetirements() {
  render::AdvanceLiveTexturePageRetirements();
  render::AdvanceLiveTexturePageRetirements();
}

void TransferPageOwner(std::uint32_t count, int before, int after) {
  REQUIRE(render::RetireLiveTexturePageRange(29, count, before) == 1);
  SettleRetirements();
  REQUIRE(render::ReserveLiveTexturePageRange(29, count, after) == 29);
}

void* AllocateForeignResources() {
  auto* const foreign = memory::AllocateLiveFromLowEnd(64);
  REQUIRE(foreign != nullptr);
  REQUIRE(render::ReserveLiveTexturePageRange(25, 1, 9) == 25);
  return foreign;
}

void CheckImagesReleased(const r::ResultsLiveResources& resources,
                         Asset asset) {
  const auto status = r::InspectLiveTimeAttackLoad(resources, asset);
  CHECK_FALSE(status.loading);
  CHECK_FALSE(status.owns_images);
  CHECK(status.owns_pages);
}
void CheckEffectSettings(render::FramebufferEffectPair scale,
                         render::FramebufferEffectTint tint, int blend) {
  const auto& settings = render::LiveFramebufferEffect().settings;
  CHECK(settings.scale == scale);
  CHECK(settings.tint == tint);
  CHECK(settings.blend_mode == blend);
}

void CheckStoppedCountdown(const r::ResultsLiveResources& resources) {
  CHECK(VS::State::tickSpeed == 2);
  CHECK_FALSE(r::LiveTimeAttackOwnsCountdownControls(resources));
  CHECK_FALSE(render::IsLiveFramebufferEffectShowing());
  CHECK(render::LiveFramebufferEffect().settings.scale ==
        render::FramebufferEffectPair{0, 0});
}

void CheckRestoredTerminalState(
    const render::FramebufferEffectSettings& settings,
    const r::ResultsScreen& screen) {
  CHECK(render::LiveFramebufferEffect().settings == settings);
  CHECK_FALSE(render::HasLiveFramebufferEffectWorkspace());
  CHECK_FALSE(r::LiveTimeAttackOwnsCountdownControls(screen.resources));
  CHECK(VS::State::tickSpeed == 4);
  CHECK(screen.record.new_time_slot == 3);
  CHECK(screen.record.time_trial_time == 0x10203);
  CHECK(screen.record.clut[159] == 0x5A5A);
}

void AdvanceCountdownToExit(LiveFixture& fixture) {
  fixture.LoadThroughTextures(Asset::kStart);
  REQUIRE(r::LiveInitializeTimeAttackStartFor(fixture.screen) == 1);
  fixture.screen.record.screen.phase = 2;
  REQUIRE(r::LiveUpdateTimeAttackStartFor(fixture.screen) == 0);
  VS::Input::LiveControllerState().buttons.pressed = 0x20;
  for (int tick = 0; tick < 62; ++tick) {
    fixture.BeginFrame();
    CHECK(r::LiveUpdateTimeAttackStartFor(fixture.screen) == 0);
    CHECK(VS::State::tickSpeed == 4);
  }
  CHECK(fixture.screen.record.screen.phase == 4);
}
}  // namespace

TEST_CASE("Time-attack Live cleanup releases only its images and page loan",
          "[time-attack-terminal-live][F03011][F03012][ownership]") {
  for (const auto asset : kAssets) {
    LiveFixture fixture;
    auto* const foreign = AllocateForeignResources();
    CHECK(Initialize(fixture.screen, asset) == 0);
    CHECK(
        r::InspectLiveTimeAttackLoad(fixture.screen.resources, asset).loading);
    CHECK(r::CleanupLiveTimeAttackOwnedState(fixture.screen.resources));
    const auto status =
        r::InspectLiveTimeAttackLoad(fixture.screen.resources, asset);
    CHECK_FALSE(status.loading);
    CHECK_FALSE(status.owns_images);
    CHECK_FALSE(status.owns_pages);
    CHECK(memory::LivePayloadCapacity(foreign).has_value());
    CHECK(render::LiveTexturePages()[25] ==
          render::TexturePage{render::TexturePageState::kOwned, 9});
    CHECK(render::LiveTexturePages()[29].state ==
          render::TexturePageState::kRetiring);
    memory::FreeLiveFromLowEnd(foreign);
  }
}

TEST_CASE(
    "Time-attack Live retirement refusal retains the outstanding page loan",
    "[time-attack-terminal-live][F03011][F03012][ownership]") {
  for (const auto asset : kAssets) {
    LiveFixture fixture;
    REQUIRE(Initialize(fixture.screen, asset) == 0);
    const std::uint32_t count = asset == Asset::kResults ? 1 : 2;
    TransferPageOwner(count, 5, 9);
    CHECK_FALSE(r::CleanupLiveTimeAttackOwnedState(fixture.screen.resources));
    CHECK(r::InspectLiveTimeAttackLoad(fixture.screen.resources, asset)
              .owns_pages);
    CHECK_FALSE(r::InspectLiveTimeAttackLoad(fixture.screen.resources, asset)
                    .owns_images);
    CHECK(render::LiveTexturePages()[29].owner == 9);
    TransferPageOwner(count, 9, 5);
    CHECK(r::CleanupLiveTimeAttackOwnedState(fixture.screen.resources));
  }
}

TEST_CASE("Time-attack Live load poll without a load stays pending",
          "[time-attack-terminal-live][F03011][F03012]") {
  for (const auto asset : kAssets) {
    LiveFixture fixture;
    VS::Battle::submenuState = 1;
    CHECK(Initialize(fixture.screen, asset) == 0);
    CHECK(VS::Battle::submenuState == 1);
    const auto status =
        r::InspectLiveTimeAttackLoad(fixture.screen.resources, asset);
    CHECK_FALSE(status.owns_images);
    CHECK_FALSE(status.owns_pages);
  }
}

TEST_CASE("Time-attack Live without converted images holds only its pages",
          "[time-attack-terminal-live][F03011][F03012][ownership]") {
  for (const auto asset : kAssets) {
    LiveFixture fixture;
    {
      const content::DataStore::ScopedOverride no_store;
      REQUIRE(content::DataStore::Get() == nullptr);
      CHECK(Initialize(fixture.screen, asset) == 0);
    }
    CHECK(VS::Battle::submenuState == 0);
    const auto status =
        r::InspectLiveTimeAttackLoad(fixture.screen.resources, asset);
    CHECK_FALSE(status.loading);
    CHECK_FALSE(status.owns_images);
    CHECK(status.owns_pages);
    CHECK(r::CleanupLiveTimeAttackOwnedState(fixture.screen.resources));
    SettleRetirements();
    CHECK(Initialize(fixture.screen, asset) == 0);
    CHECK(VS::Battle::submenuState == 1);
  }
}

TEST_CASE("Time-attack Live interrupted load requires cleanup before restart",
          "[time-attack-terminal-live][F03011][F03012][ownership]") {
  for (const auto asset : kAssets) {
    LiveFixture fixture;
    REQUIRE(Initialize(fixture.screen, asset) == 0);
    VS::Battle::submenuState = 0;
    CHECK(Initialize(fixture.screen, asset) == 0);
    CHECK(VS::Battle::submenuState == 0);
    const auto status =
        r::InspectLiveTimeAttackLoad(fixture.screen.resources, asset);
    CHECK(status.loading);
    CHECK(status.owns_images);
    CHECK(status.owns_pages);
    CHECK(r::CleanupLiveTimeAttackOwnedState(fixture.screen.resources));
    SettleRetirements();
    CHECK(Initialize(fixture.screen, asset) == 0);
    CHECK(VS::Battle::submenuState == 1);
  }
}

namespace {
void CheckTimeArtwork(const LiveFixture& fixture) {
  const auto time = LoadedImage("image.time-attack.result-labels");
  CHECK(PagesHoldRows(time, kImageX, kImageY, kImageRows));
  CHECK(PagesHoldPalette(time, kPaletteX, kPaletteY, kPaletteColors));
  std::vector<std::uint16_t> colors = content::PaletteWords(time);
  REQUIRE(colors.size() >= kPaletteColors);
  colors[0] = 0;
  colors[1] = 0;
  colors.resize(kPaletteColors);
  CHECK(std::ranges::equal(fixture.screen.record.clut, colors));
  const auto& bound = fixture.screen.resources.time_attack.front().art;
  if (bound.sheets.size() != 1) FAIL("Missing TIME image");
  CHECK(content::PaletteWords(bound.sheets.front()->Image()) == colors);
}
}  // namespace

TEST_CASE("F03011 Live uploads TIME's image and copies its cleared palette",
          "[time-attack-terminal-live][F03011]") {
  LiveFixture fixture;
  fixture.LoadThroughTextures(Asset::kResults);
  CheckTimeArtwork(fixture);
  const auto status =
      r::InspectLiveTimeAttackLoad(fixture.screen.resources, Asset::kResults);
  CHECK_FALSE(status.loading);
  CHECK(status.owns_images);
  CHECK(VS::Audio::LivePollMusicLoads() == VS::Audio::kLoadInFlight);
}

TEST_CASE(
    "F03012 Live uploads ATTACK's images without overwriting the results "
    "palette",
    "[time-attack-terminal-live][F03012]") {
  LiveFixture fixture;
  std::ranges::fill(fixture.screen.record.clut, 0x1234);
  fixture.LoadThroughTextures(Asset::kStart);
  constexpr std::array<std::string_view, 2> kAttack{
      "image.time-attack.start-labels", "image.time-attack.countdown"};
  const auto& art = fixture.screen.resources.time_attack
                        .at(static_cast<std::size_t>(Asset::kStart))
                        .art;
  REQUIRE(art.sheets.size() == kAttack.size());
  for (std::size_t index = 0; index < kAttack.size(); ++index) {
    const auto source = LoadedImage(kAttack.at(index));
    CHECK(std::ranges::equal(
        art.sheets.at(index)->Image().indices,
        std::span(source.indices).first(std::size_t{255} * 256)));
    CHECK(PagesHoldRows(LoadedImage(kAttack.at(index)),
                        kImageX + (static_cast<int>(index) * kImageStride),
                        kImageY, kImageRows));
  }
  CHECK(PagesHoldPalette(LoadedImage(kAttack[0]), kPaletteX, kPaletteY,
                         kPaletteColors));
  CHECK(std::ranges::all_of(fixture.screen.record.clut,
                            [](std::uint16_t word) { return word == 0x1234; }));
  CHECK(VS::Audio::LivePollMusicLoads() == VS::Audio::kLoadIdle);
}
TEST_CASE("F03011 Live validates the course before freeing or writing records",
          "[time-attack-terminal-live][F03011]") {
  LiveFixture fixture;
  fixture.LoadThroughTextures(Asset::kResults);
  VS::State::stateFlags.time_attack_boss = 8;
  VS::State::scoreData.boss_time_trial_scores[0][0].time = 99;
  fixture.screen.record.time_trial_time = 1234;
  CHECK(r::LiveInitializeTimeAttackResultsFor(fixture.screen) == 0);
  CHECK(VS::Battle::submenuState == 2);
  CHECK(fixture.screen.record.time_trial_time == 1234);
  CHECK(VS::State::scoreData.boss_time_trial_scores[0][0].time == 99);
  CHECK(r::InspectLiveTimeAttackLoad(fixture.screen.resources, Asset::kResults)
            .owns_images);
}

TEST_CASE(
    "F03011 Live inserts the real record fields then frees its texture storage",
    "[time-attack-terminal-live][F03011]") {
  LiveFixture fixture;
  fixture.LoadThroughTextures(Asset::kResults);
  fixture.CompleteMusicLoad();
  auto& flags = VS::State::stateFlags;
  flags.time_attack_boss = 7;
  flags.time_attack_seconds = 30;
  flags.clear_count = static_cast<char>(254);
  flags.difficulty = 3;
  auto& row = VS::State::scoreData.boss_time_trial_scores[7];
  row[0] = {.time = 0x1000, .round = 2, .difficulty = 0};
  row[1] = {.time = 0x1E00, .round = 7, .difficulty = 1};
  row[2] = {.time = 0x2000, .round = 9, .difficulty = 0};
  CHECK(r::LiveInitializeTimeAttackResultsFor(fixture.screen) == 1);
  CHECK(fixture.screen.record.new_time_slot == 1);
  CHECK(row[1].round == 126);
  CHECK(row[1].difficulty == 1);
  CHECK(row[2].time == 0x1E00);
  CHECK(row[2].round == 7);
  CHECK(row[2].difficulty == 1);
  CheckImagesReleased(fixture.screen.resources, Asset::kResults);
}

TEST_CASE("F03012 Live explicit initialization preserves unrelated counters",
          "[time-attack-terminal-live][F03012]") {
  LiveFixture fixture;
  fixture.LoadThroughTextures(Asset::kStart);
  auto& record = fixture.screen.record;
  record.screen.readouts.map.shown = 44;
  record.screen.readouts.score.shown = 55;
  record.screen.reel.selection = 66;
  record.screen.readouts.score.counting = 77;
  record.time_trial_time = 88;
  CHECK(r::LiveInitializeTimeAttackStartFor(fixture.screen) == 1);
  CHECK(record.screen.readouts.map.shown == 0);
  CHECK(record.screen.readouts.score.shown == 0);
  CHECK(record.screen.reel.selection == 0);
  CHECK(record.screen.readouts.score.counting == 77);
  CHECK(record.time_trial_time == 88);
  CHECK(VS::Battle::submenuState == 0);
  CheckImagesReleased(fixture.screen.resources, Asset::kStart);
}

TEST_CASE(
    "F03016 Live completion retires its page but remains directly repeatable",
    "[time-attack-terminal-live][F03016]") {
  LiveFixture fixture;
  fixture.LoadThroughTextures(Asset::kResults);
  fixture.CompleteMusicLoad();
  REQUIRE(r::LiveInitializeTimeAttackResultsFor(fixture.screen) == 1);
  fixture.screen.record.screen.phase = 3;
  fixture.screen.record.screen.timer = 0;
  CHECK(r::LiveUpdateTimeAttackResultsFor(fixture.screen) == 1);
  CHECK_FALSE(
      r::InspectLiveTimeAttackLoad(fixture.screen.resources, Asset::kResults)
          .owns_pages);
  CHECK(render::LiveTexturePages()[29].state ==
        render::TexturePageState::kRetiring);
  CHECK(r::LiveUpdateTimeAttackResultsFor(fixture.screen) == 1);
  CHECK(fixture.screen.record.screen.phase == 3);
  CHECK(fixture.screen.record.screen.reel.speed == 128);
}

TEST_CASE(
    "F03016 Live invalid drawing course cannot advance presentation state",
    "[time-attack-terminal-live][F03016]") {
  LiveFixture fixture;
  VS::State::stateFlags.time_attack_boss = 255;
  fixture.screen.record.screen.timer = 191;
  fixture.screen.record.screen.reel.speed = 4095;
  CHECK(r::LiveUpdateTimeAttackResultsFor(fixture.screen) == 0);
  CHECK(fixture.screen.record.screen.timer == 191);
  CHECK(fixture.screen.record.screen.reel.speed == 4095);
  CHECK(fixture.screen.record.screen.phase == 0);
}

TEST_CASE("F03017 Live countdown starts the real framebuffer effect",
          "[time-attack-terminal-live][F03017]") {
  LiveFixture fixture;
  fixture.screen.record.screen.phase = 2;
  CHECK(r::LiveUpdateTimeAttackStartFor(fixture.screen) == 0);
  CHECK(VS::State::tickSpeed == 4);
  CHECK(render::HasLiveFramebufferEffectWorkspace());
  CheckEffectSettings({0x1029, 0x1029}, {64, 128, 220}, 0);
  CHECK(r::LiveTimeAttackOwnsCountdownControls(fixture.screen.resources));
  CHECK(render::IsLiveFramebufferEffectShowing());
  CHECK(fixture.screen.record.screen.phase == 3);
}

TEST_CASE(
    "F03017 Live GO changes real effect settings and defers workspace release",
    "[time-attack-terminal-live][F03017][ownership]") {
  LiveFixture fixture;
  fixture.screen.record.screen.phase = 2;
  REQUIRE(r::LiveUpdateTimeAttackStartFor(fixture.screen) == 0);
  fixture.screen.record.screen.timer = 45;
  CHECK(r::LiveUpdateTimeAttackStartFor(fixture.screen) == 0);
  CheckEffectSettings({0x107A, 0x107A}, {220, 80, 64}, 1);
  CHECK(r::CleanupLiveTimeAttackOwnedState(fixture.screen.resources));
  CheckStoppedCountdown(fixture.screen.resources);
  CHECK(render::HasLiveFramebufferEffectWorkspace());
  fixture.DrainEffect();
  CHECK_FALSE(render::HasLiveFramebufferEffectWorkspace());
}

TEST_CASE(
    "F03017 Live effect allocation refusal retains phase and cleanup "
    "responsibility",
    "[time-attack-terminal-live][F03017]") {
  LiveFixture fixture;
  std::array<std::byte, 256> tiny{};
  memory::ScopedLiveGameHeap exhausted(tiny);
  fixture.screen.record.screen.phase = 2;
  CHECK(r::LiveUpdateTimeAttackStartFor(fixture.screen) == 0);
  CHECK(fixture.screen.record.screen.phase == 2);
  CHECK_FALSE(render::HasLiveFramebufferEffectWorkspace());
  CHECK(r::LiveTimeAttackOwnsCountdownControls(fixture.screen.resources));
  CHECK(r::CleanupLiveTimeAttackOwnedState(fixture.screen.resources));
  CHECK(VS::State::tickSpeed == 2);
}

TEST_CASE("F03017 Live cleanup does not stop another framebuffer user",
          "[time-attack-terminal-live][F03017][ownership]") {
  LiveFixture fixture;
  render::SetLiveFramebufferEffectEnabled(1);
  REQUIRE(render::HasLiveFramebufferEffectWorkspace());
  VS::State::SetLiveTickSpeed(4);
  CHECK_FALSE(r::LiveTimeAttackOwnsCountdownControls(fixture.screen.resources));
  CHECK(r::CleanupLiveTimeAttackOwnedState(fixture.screen.resources));
  CHECK(render::IsLiveFramebufferEffectShowing());
  CHECK(VS::State::tickSpeed == 4);
}

TEST_CASE("F03008 Live drives all three real start initializer stages",
          "[time-attack-terminal-live][F03008][F03009][F03012]") {
  LiveFixture fixture;
  std::uint8_t outer = 0;
  VS::State::stateFlags.menu_f_submenu = 1;
  CHECK(r::UpdateLiveOwnedResultsScreen(outer, fixture.screen) == 0);
  CHECK(outer == 1);
  CHECK(VS::Battle::submenuState == 1);
  CHECK(r::UpdateLiveOwnedResultsScreen(outer, fixture.screen) == 0);
  CHECK(VS::Battle::submenuState == 2);
  CHECK(r::UpdateLiveOwnedResultsScreen(outer, fixture.screen) == 0);
  CHECK(outer == 2);
  CHECK_FALSE(
      r::InspectLiveTimeAttackLoad(fixture.screen.resources, Asset::kStart)
          .owns_images);
}

namespace {
// Stops the roulette on entry 12 of the original first reel: Strength +3.
void SelectStrengthAward(LiveFixture& fixture) {
  auto& screen = fixture.screen;
  REQUIRE(r::kBuffReels[0][12].stat ==
          std::to_underlying(r::BonusReelStat::kStrength));
  REQUIRE(r::kBuffReels[0][12].amount == 3);
  screen.record.screen.reel.reel_index = 0;
  screen.record.screen.reel.selection = 0xC8;
  fixture.screen.record.screen.phase = 3;
  fixture.BindClosingArt();
  REQUIRE(render::ReserveLiveTexturePageRange(29, 3, 5) == 29);
  for (int tick = 0; tick < 8; ++tick) {
    fixture.BeginFrame();
    REQUIRE(r::LiveUpdateGameClearFor(fixture.screen) == 0);
    REQUIRE_FALSE(fixture.frame.Empty());
  }
}
}  // namespace

TEST_CASE(
    "F03008 Live completion uses actual game-clear reward and clears outer "
    "state",
    "[time-attack-terminal-live][F03008][F03014]") {
  LiveFixture fixture;
  fixture.stats.strength = 100;
  SelectStrengthAward(fixture);
  std::uint8_t outer = 2;
  CHECK(r::UpdateLiveOwnedResultsScreen(outer, fixture.screen) == 1);
  CHECK(fixture.stats.strength == 103);
  CHECK(outer == 0);
  CHECK(r::UpdateLiveOwnedResultsScreen(outer, fixture.screen) == 0);
  CHECK(fixture.stats.strength == 103);
  CHECK(outer == 1);
}

TEST_CASE(
    "F03009 and F03014 Live score-only mode calls the delivered healing API",
    "[time-attack-terminal-live][F03009][F03014]") {
  LiveFixture fixture;
  VS::State::stateFlags.menu_f_submenu = 3;
  VS::State::scoreData.misc_score = 50;
  VS::State::scoreData.heal_count = 2;
  CHECK(r::LiveInitializeResultsScreenFor(fixture.screen) == 1);
  CHECK(VS::State::scoreData.misc_score == 99850);
  CHECK(VS::State::scoreData.heal_count == 0);
  CHECK(r::LiveUpdateResultsPresentationFor(fixture.screen) == 1);
  CHECK(VS::State::scoreData.misc_score == 99850);
}

TEST_CASE("Results Live dispatch refuses unknown unsigned selectors",
          "[time-attack-terminal-live][F03008][F03009][F03014]") {
  LiveFixture fixture;
  VS::State::stateFlags.menu_f_submenu = static_cast<char>(255);
  VS::State::scoreData.misc_score = 123;
  std::uint8_t outer = 2;
  CHECK(r::LiveInitializeResultsScreenFor(fixture.screen) == 0);
  CHECK(r::LiveUpdateResultsPresentationFor(fixture.screen) == 0);
  CHECK(r::UpdateLiveOwnedResultsScreen(outer, fixture.screen) == 0);
  CHECK(outer == 2);
  CHECK(VS::State::scoreData.misc_score == 123);
}

TEST_CASE(
    "F03017 Live complete countdown retires both pages and stops its effect",
    "[time-attack-terminal-live][F03017]") {
  LiveFixture fixture;
  AdvanceCountdownToExit(fixture);
  CHECK(r::LiveUpdateTimeAttackStartFor(fixture.screen) == 1);
  CheckStoppedCountdown(fixture.screen.resources);
  CHECK_FALSE(
      r::InspectLiveTimeAttackLoad(fixture.screen.resources, Asset::kStart)
          .owns_pages);
  CHECK(render::LiveTexturePages()[29].state ==
        render::TexturePageState::kRetiring);
  CHECK(render::LiveTexturePages()[30].state ==
        render::TexturePageState::kRetiring);
  CHECK(r::LiveUpdateTimeAttackStartFor(fixture.screen) == 1);
  CHECK(render::HasLiveFramebufferEffectWorkspace());
  fixture.DrainEffect();
  CHECK_FALSE(render::HasLiveFramebufferEffectWorkspace());
}

TEST_CASE("Time-attack production fixture uses real music and render storage",
          "[time-attack-terminal-live][production-fixture]") {
  LiveFixture fixture;
  fixture.LoadThroughTextures(Asset::kResults);
  fixture.CompleteMusicLoad();
  REQUIRE(r::LiveInitializeTimeAttackResultsFor(fixture.screen) == 1);
  CHECK(VS::Audio::soundState.playing_music_handle !=
        VS::Audio::kNoMusicHandle);
  CHECK(VS::Audio::soundState.playing_music_handle ==
        VS::Audio::soundState.music_handles[LiveFixture::kMusicIndex]);
  const auto& sequences = VS::Audio::LiveSequences();
  const auto& cue = sequences.music.at(LiveFixture::kMusicIndex).owner;
  REQUIRE(cue);
  CHECK(cue->id == "sequence.music.results.default");
  CHECK(sequences.playing.front().owner == cue);
  CHECK(fixture.music.music_id == LiveFixture::kSequenceId);
  fixture.BeginFrame();
  fixture.screen.record.screen.phase = 1;
  fixture.screen.record.screen.timer = 64;
  CHECK(r::LiveUpdateTimeAttackResultsFor(fixture.screen) == 0);
  CHECK_FALSE(fixture.frame.Empty());
}

TEST_CASE("Time-attack production fixture restores its caller resources",
          "[time-attack-terminal-live][production-fixture]") {
  LiveFixture outer;
  const render::FramebufferEffectSettings settings{.roll = 1234,
                                                   .scale = {2048, 3072},
                                                   .offset = {5, -9},
                                                   .tint = {17, 34, 51},
                                                   .blend_mode = 2,
                                                   .depth = 19,
                                                   .uses_previous_frame = 1};
  time_attack_terminal_live_tests::RestoreEffectSettings(settings);
  VS::State::tickSpeed = 4;
  outer.screen.record.new_time_slot = 3;
  outer.screen.record.time_trial_time = 0x10203;
  outer.screen.record.clut[159] = 0x5A5A;
  auto* const allocation = AllocateForeignResources();
  const auto refusals = memory::RefusedLiveHeapRequestCount();
  {
    LiveFixture inner;
    inner.screen.record.screen.phase = 2;
    REQUIRE(r::LiveUpdateTimeAttackStartFor(inner.screen) == 0);
    REQUIRE(render::HasLiveFramebufferEffectWorkspace());
  }
  CheckRestoredTerminalState(settings, outer.screen);
  CHECK(VS::Battle::characterState == &outer.actor);
  CHECK(VS::Render::FrameScratchpad().primitive_cursor ==
        outer.frame.storage.data());
  CHECK(memory::LivePayloadCapacity(allocation).has_value());
  CHECK(render::LiveTexturePages()[25] ==
        render::TexturePage{render::TexturePageState::kOwned, 9});
  CHECK(memory::RefusedLiveHeapRequestCount() == refusals);
  memory::FreeLiveFromLowEnd(allocation);
}

namespace {
std::weak_ptr<const content::AudioSequence> ResetHeapDuringResultsMusic() {
  LiveFixture fixture;
  fixture.LoadThroughTextures(Asset::kResults);
  fixture.CompleteMusicLoad();
  REQUIRE(r::LiveInitializeTimeAttackResultsFor(fixture.screen) == 1);
  const std::weak_ptr<const content::AudioSequence> music =
      VS::Audio::LiveSequences().music.at(LiveFixture::kMusicIndex).owner;
  REQUIRE_FALSE(music.expired());
  fixture.screen.record.screen.phase = 2;
  REQUIRE(r::LiveUpdateTimeAttackStartFor(fixture.screen) == 0);
  REQUIRE(r::CleanupLiveTimeAttackOwnedState(fixture.screen.resources));
  fixture.DrainEffect();
  REQUIRE_FALSE(render::HasLiveFramebufferEffectWorkspace());
  memory::ResetLiveGameHeap();
  CHECK_FALSE(music.expired());
  CHECK(VS::Audio::LiveSequences().playing.front().owner == music.lock());
  return music;
}
}  // namespace

TEST_CASE(
    "Time-attack fixture tears down after explicit quiescence and heap reset",
    "[time-attack-terminal-live][production-fixture]") {
  const auto refusals = memory::RefusedLiveHeapRequestCount();
  const auto music = ResetHeapDuringResultsMusic();
  CHECK(music.expired());
  CHECK(memory::RefusedLiveHeapRequestCount() == refusals);
}
