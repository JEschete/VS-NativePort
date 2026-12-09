#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Battle/Action.hpp"
#include "Battle/ActionTable.hpp"
#include "Battle/StatusEffects.hpp"
#include "Content/EndingResultsCatalog.hpp"
#include "Core/String/GameText.hpp"
#include "Input/ControllerLiveState.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Score/GazetteTerminal.hpp"
#include "Menu/Score/GazetteTerminalLive.hpp"
#include "Menu/Score/Records.hpp"
#include "Menu/Score/ScoreRank.hpp"
#include "Menu/Score/ScoreRankLive.hpp"
#include "Menu/Score/ScoreScreen.hpp"
#include "Render/Render.hpp"
#include "State/Progress.hpp"
#include "State/StateFlags.hpp"
#include "TestSupport/EndingResultsRoot.hpp"
#include "TestSupport/FieldLocationsRoot.hpp"

using VS::Battle::ActionDefinition;

namespace {
namespace s = VS::Menu::Score;

s::ScoreRecord Uncleared() {
  s::ScoreRecord record;
  record.boss_trial_words.fill(s::kUnclearedTrialTime);
  record.completion_time_minutes = 1000;
  return record;
}

std::uint32_t ChainScore(std::uint16_t chain) {
  s::ScoreRecord record = Uncleared();
  record.max_chain = chain;
  return s::CalculateScore(record, 0);
}

std::uint32_t ClearScore(std::uint16_t clear_count, std::uint32_t minutes) {
  s::ScoreRecord record = Uncleared();
  record.completion_time_minutes = minutes;
  return s::CalculateScore(record, clear_count);
}

// The original game's 361 counted locations unless a test authors others.
std::uint32_t Titles(const s::ScoreRecord& record,
                     const s::TitleConditions& conditions = {},
                     std::uint16_t clear_count = 0,
                     const VS::Content::CountableRooms& countable =
                         VS::test_support::FirstCountableRooms(361)) {
  return s::AwardTitles(record, clear_count, conditions, countable);
}

constexpr std::uint32_t Bit(unsigned index) {
  return std::uint32_t{1} << index;
}

s::TitleConditions WithActions(std::size_t first, std::size_t end) {
  s::TitleConditions conditions;
  for (std::size_t i = first; i < end; ++i) {
    conditions.actions_unlocked.at(i) = true;
  }
  return conditions;
}

// The original sixteen ranks as the ending results catalog imports them.
const std::vector<VS::Content::RiskbreakerRank>& OriginalRanks() {
  static const auto catalog = VS::test_support::OriginalRankResults();
  return catalog.ranks;
}

VS::Content::RiskbreakerRank AuthoredRank(std::string_view name,
                                          std::uint8_t titles,
                                          std::uint32_t score) {
  return {.id = std::format("riskbreaker-rank.{}", name),
          .check_order = 0,
          .minimum_titles = titles,
          .minimum_score = score,
          .background = 0,
          .words = {0}};
}

// The original ranks with a harder rank checked first, an easier one checked
// before the fallback and gladiator's minimum score raised.
std::vector<VS::Content::RiskbreakerRank> AuthoredRanks() {
  auto ranks = OriginalRanks();
  ranks.insert(ranks.begin(), AuthoredRank("test-legend", 16, 999'999'999));
  ranks.insert(ranks.end() - 1, AuthoredRank("test-rookie", 0, 100));
  ranks.at(15).minimum_score = 600'000;
  std::uint32_t order = 0;
  for (auto& rank : ranks) {
    order += 10;
    rank.check_order = order;
  }
  return ranks;
}

std::uint32_t RankOrMax(std::uint32_t titles, std::uint32_t score) {
  return s::DetermineRiskbreakerRank(OriginalRanks(), titles, score)
      .value_or(0xFFFF);
}

std::int32_t ResultsRankOrMax(std::uint32_t titles, std::uint32_t score) {
  const auto rank = s::RiskbreakerRankIndex(OriginalRanks(), titles, score);
  return rank.has_value() ? static_cast<std::int32_t>(*rank) : -1;
}

class RecordingHost final : public s::ProgressHost {
 public:
  std::vector<std::string> calls;
  void ResetScreen() override { calls.emplace_back("reset"); }
  void ClearCursorMemory() override { calls.emplace_back("cursor"); }
  void BackupCamera() override { calls.emplace_back("camera"); }
};

s::ProgressWorld SampleWorld() {
  s::ProgressWorld world;
  world.room_flags[0] = 0xFF;
  world.room_flags[1] = 0x800000;
  world.countable_rooms =
      VS::test_support::CountableFromBits({0x0F, 0xFFFFFFFF});
  world.chests_opened[0] = 1;
  world.chests_opened[5] = 0x80;
  world.chests_opened[63] = 2;
  world.clear_count = 2;
  world.ranks = OriginalRanks();
  world.record = Uncleared();
  world.record.map_completion = 5;
  world.record.opened_chest_count = 10;
  return world;
}

// Saves and restores every global the live entries read or write.
class LiveGlobals {
 public:
  LiveGlobals()
      : scoredata_(VS::State::scoreData),
        flags_(VS::State::stateFlags),
        rooms_(VS::State::roomVisitProgress),
        settings_(VS::Input::settings),
        cursor_(VS::Battle::menu9CursorMemory),
        screen_(s::ScoreScreen()),
        frame_(VS::Render::FrameScratchpad()) {
    std::memcpy(actions_.data(), VS::Battle::actionDefinitions.data(),
                sizeof VS::Battle::actionDefinitions);
    VS::State::scoreData = {};
    VS::State::stateFlags = {};
    VS::State::roomVisitProgress = {};
    results_.catalog = VS::test_support::OriginalRankResults();
    results_.locations = VS::test_support::FieldLocationTablesFor({});
    results_.Publish();
    for (ActionDefinition& action : VS::Battle::actionDefinitions) {
      action.unlocked = 0;
    }
    for (VS::State::TrialScore(&boss)[3] :
         VS::State::scoreData.boss_time_trial_scores) {
      boss[0].time = s::kUnclearedTrialTime;
    }
  }
  LiveGlobals(const LiveGlobals&) = delete;
  LiveGlobals& operator=(const LiveGlobals&) = delete;
  LiveGlobals(LiveGlobals&&) = delete;
  LiveGlobals& operator=(LiveGlobals&&) = delete;
  ~LiveGlobals() {
    VS::State::scoreData = scoredata_;
    VS::State::stateFlags = flags_;
    VS::State::roomVisitProgress = rooms_;
    VS::Input::settings = settings_;
    VS::Battle::menu9CursorMemory = cursor_;
    s::ScoreScreen() = screen_;
    std::memcpy(VS::Battle::actionDefinitions.data(), actions_.data(),
                sizeof VS::Battle::actionDefinitions);
    VS::Render::FrameScratchpad() = frame_;
  }

 private:
  VS::State::ScoreData scoredata_;
  VS::State::StateFlags flags_;
  VS::State::RoomVisitFlags rooms_;
  VS::Input::Settings settings_;
  s::CursorMemory cursor_;
  s::ScoreScreenState screen_;
  std::array<std::byte, sizeof VS::Battle::actionDefinitions> actions_{};
  VS::Render::FrameScratch frame_;
  // The open results catalog holds the original ranks; no field location
  // counts until a test counts some.
  VS::test_support::EndingResultsRoot results_;

 public:
  void CountLocations(
      std::span<const VS::test_support::SampleFieldLocation> counted) {
    results_.locations = VS::test_support::FieldLocationTablesFor(counted);
    results_.Publish();
  }
  // Publishes `ranks` as the open catalog's ranks.
  void AuthorRanks(std::vector<VS::Content::RiskbreakerRank> ranks) {
    results_.catalog.ranks = std::move(ranks);
    results_.Publish();
  }
};

void CheckChainTiers() {
  CHECK(ChainScore(5) == 50);
  CHECK(ChainScore(6) == 120);
  CHECK(ChainScore(30) == 9600);
  CHECK(ChainScore(31) == 19840);
  CHECK(ChainScore(50) == 32000);
  CHECK(ChainScore(51) == 65280);
  CHECK(ChainScore(0xFFFF) == 0xFFFFU * 1280U);
}

void CheckTimeMultiplier() {
  CHECK(ClearScore(0, 0) == 0);
  CHECK(ClearScore(1, 600) == 100000);
  CHECK(ClearScore(1, 599) == 125000);
  CHECK(ClearScore(1, 540) == 125000);
  CHECK(ClearScore(1, 539) == 150000);
  CHECK(ClearScore(1, 300) == 150000);
  CHECK(ClearScore(1, 299) == 200000);
}

void CheckThresholdTitles() {
  s::ScoreRecord record = Uncleared();
  record.opened_chest_count = 51;
  record.map_completion = 360;
  record.max_chain = 29;
  CHECK(Titles(record) == 0);
  record.opened_chest_count = 52;
  record.map_completion = 361;
  record.max_chain = 30;
  CHECK(Titles(record) == (Bit(2) | Bit(3) | Bit(11)));
  CHECK(Titles(Uncleared(), {}, 1) == Bit(0));
  // The map title needs the authored catalog's whole countable total, and
  // nothing counted never awards it.
  record.opened_chest_count = 0;
  record.max_chain = 0;
  record.map_completion = 63;
  const auto authored = VS::test_support::FirstCountableRooms(64);
  CHECK(Titles(record, {}, 0, authored) == 0);
  record.map_completion = 64;
  CHECK(Titles(record, {}, 0, authored) == Bit(3));
  CHECK(Titles(record, {}, 0, {}) == 0);
}

void CheckConditionTitles() {
  for (std::size_t boss = 0; boss < s::kTitleBossCount; ++boss) {
    s::TitleConditions conditions;
    conditions.bosses_defeated.at(boss) = true;
    CHECK(Titles(Uncleared(), conditions) ==
          Bit(4 + static_cast<unsigned>(boss)));
  }
  s::TitleConditions keys;
  keys.gold_key = true;
  keys.chest_key = true;
  CHECK(Titles(Uncleared(), keys) == (Bit(12) | Bit(13)));
}

void CheckActionTitles() {
  CHECK(Titles(Uncleared(), WithActions(184, 224)) == Bit(14));
  CHECK(Titles(Uncleared(), WithActions(184, 223)) == 0);
  s::TitleConditions early = WithActions(22, 54);
  for (const std::size_t skipped : std::array<std::size_t, 4>{33, 36, 38, 39}) {
    early.actions_unlocked.at(skipped) = false;
  }
  CHECK(Titles(Uncleared(), early) == Bit(15));
  early.actions_unlocked.at(53) = false;
  CHECK(Titles(Uncleared(), early) == 0);
}

void CheckCountTitles() {
  s::ScoreRecord record = Uncleared();
  record.enemy_kills.fill(5000);
  record.weapon_attacks.fill(5000);
  CHECK(Titles(record) == (Bit(20) | Bit(21) | 0xFFC00000U));
  record.enemy_kills[5] = 4999;
  record.weapon_attacks.fill(499);
  record.weapon_attacks[0] = 500;
  CHECK(Titles(record) == Bit(31));
  record.weapon_attacks[0] = 0;
  record.weapon_attacks[9] = 500;
  CHECK(Titles(record) == Bit(30));
}

void CheckRankRows(std::uint32_t (*rank)(std::uint32_t, std::uint32_t)) {
  CHECK(rank(0xFFFF, 100'000'000) == 0);
  CHECK(rank(0xFFFF, 99'999'999) == 1);
  CHECK(rank(0x0FFF, 75'000'000) == 1);
  CHECK(rank(0x07FF, 75'000'000) == 2);
  CHECK(rank(0xFFFF0000U, 100'000'000) == 3);
  CHECK(rank(0, 999'999) == 14);
  CHECK(rank(0, 499'999) == 15);
}

std::uint32_t ResultsRankRow(std::uint32_t titles, std::uint32_t score) {
  return static_cast<std::uint32_t>(ResultsRankOrMax(titles, score));
}

void SetLiveScoreInputs() {
  VS::State::scoreData.titles = 0x00070000;
  for (std::uint16_t& kills : VS::State::scoreData.enemy_kills) {
    kills = 5000;
  }
  VS::State::scoreData.boss_time_trial_scores[3][0].time = 0x123;
  VS::State::scoreData.boss_time_trial_scores[4][0].round = 5;
  VS::State::scoreData.max_chain = 30;
  VS::State::scoreData.completion_time_minutes = 299;
  VS::State::scoreData.streak_score = 7;
  VS::State::scoreData.misc_score = 11;
  VS::State::stateFlags.asura_defeated = 1;
  VS::State::stateFlags.gold_key_obtained = static_cast<char>(0x80);
}

// 5000 kills of each class (1600000), one cleared trial (20000), a 30 chain
// (9600) and one clear (100000), doubled for 299 minutes, then streak 7 and
// misc 11.
constexpr std::uint32_t kLiveScore = 3'459'218;
// The kept 0x70000 plus the clear, Asura, chain, gold key and kills titles.
constexpr std::uint32_t kLiveTitles = 0x00171A01;

void CheckProgressStatics() {
  CHECK(s::ScoreScreen().map_completion == 6);
  CHECK(s::ScoreScreen().opened_chest_count == 3);
  CHECK(s::ScoreScreen().clear_count == 2);
  CHECK(s::ScoreScreen().menu_state == 0);
  CHECK(s::ScoreScreen().hide_ui == 0);
  CHECK(VS::State::roomVisitProgress.room_flags[1] == 0xC00000);
  CHECK(VS::State::scoreData.map_completion == 6);
  CHECK(VS::State::scoreData.opened_chest_count == 10);
}

// The open catalog counts locations 0-3 and 54-55, which SampleWorld's
// visits reach as six rooms, as its countable words do.
void SetLiveProgressInputs(LiveGlobals& globals) {
  const s::ProgressWorld world = SampleWorld();
  const std::array<VS::test_support::SampleFieldLocation, 6> counted{{
      {.location = 0, .zone = 9, .slot = 0, .counted = true},
      {.location = 1, .zone = 9, .slot = 1, .counted = true},
      {.location = 2, .zone = 9, .slot = 2, .counted = true},
      {.location = 3, .zone = 9, .slot = 3, .counted = true},
      {.location = 54, .zone = 9, .slot = 4, .counted = true},
      {.location = 55, .zone = 9, .slot = 5, .counted = true},
  }};
  globals.CountLocations(counted);
  VS::State::roomVisitProgress.room_flags[0] =
      static_cast<int>(world.room_flags[0]);
  VS::State::roomVisitProgress.room_flags[1] =
      static_cast<int>(world.room_flags[1]);
  VS::State::stateFlags.chests_opened[0] = 1;
  VS::State::stateFlags.chests_opened[5] = static_cast<char>(0x80);
  VS::State::stateFlags.chests_opened[63] = 2;
  VS::State::stateFlags.clear_count = 2;
  VS::State::scoreData.completion_time_minutes = 1000;
  VS::State::scoreData.map_completion = 5;
  VS::State::scoreData.opened_chest_count = 10;
  s::ScoreScreen().menu_state = 7;
  s::ScoreScreen().hide_ui = 1;
}
}  // namespace

TEST_CASE("F02835 score sums kills attacks and cleared trials",
          "[score-rank][F02835]") {
  s::ScoreRecord record = Uncleared();
  record.enemy_kills.fill(1);
  record.weapon_attacks.fill(1);
  record.boss_trial_words[2] = 0x0F800000;
  record.boss_trial_words[6] = 0x123;
  CHECK(s::CalculateScore(record, 0) == 320 + 640 + 20000);
  CHECK(s::CalculateScore(s::ScoreRecord{}, 0) == 8 * 20000);
}

TEST_CASE("F02835 chain bonus tiers switch below 6 11 16 21 26 31 and 51",
          "[score-rank][F02835]") {
  CheckChainTiers();
}

TEST_CASE("F02835 clear bonus applies the completion time multiplier",
          "[score-rank][F02835]") {
  CheckTimeMultiplier();
}

TEST_CASE("F02835 score wraps at 32 bits and clamps to 999999999",
          "[score-rank][F02835]") {
  CHECK(ClearScore(42950, 1000) == 32704);
  CHECK(ClearScore(65535, 1000) == s::kMaxScore);
  s::ScoreRecord record = Uncleared();
  record.streak_score = 0xFFFFFFFF;
  record.misc_score = 2;
  CHECK(s::CalculateScore(record, 0) == 1);
  record.streak_score = s::kMaxScore;
  record.misc_score = 1;
  CHECK(s::CalculateScore(record, 0) == s::kMaxScore);
}

TEST_CASE("F03061 results score is the shared policy on the int clear count",
          "[score-rank][F03061]") {
  s::ScoreRecord record = Uncleared();
  record.max_chain = 51;
  record.completion_time_minutes = 299;
  CHECK(s::ScoreFromRecord(record, 1) == (51U * 1280U + 100000U) * 2U);
  record.completion_time_minutes = 1000;
  CHECK(s::ScoreFromRecord(record, 42950) == 51U * 1280U + 32704U);
  CHECK(s::ScoreFromRecord(record, 0xFFFFFFFFU) == s::kMaxScore);
}

TEST_CASE("F02833 count thresholds and the clear earn titles",
          "[score-rank][F02833]") {
  CheckThresholdTitles();
}

TEST_CASE("F02833 bosses and keys earn titles", "[score-rank][F02833]") {
  CheckConditionTitles();
}

TEST_CASE("F02833 action sets earn titles with the skipped early actions",
          "[score-rank][F02833]") {
  CheckActionTitles();
}

TEST_CASE("F02833 kill and weapon counts earn titles", "[score-rank][F02833]") {
  CheckCountTitles();
}

TEST_CASE("F02833 earned titles keep the existing bits and uncleared trials",
          "[score-rank][F02833]") {
  s::ScoreRecord record = Uncleared();
  record.titles = 0x00030000;
  CHECK(Titles(record) == 0x00030000);
  record.boss_trial_words.fill(0x7FFFFF);
  CHECK(Titles(record) == (0x00030000U | Bit(10)));
  record.boss_trial_words[7] = 0xFF800000;
  CHECK(Titles(record) == 0x00030000);
}

TEST_CASE("F02832 rank rows need both the title count and the score",
          "[score-rank][F02832]") {
  CheckRankRows(RankOrMax);
}

TEST_CASE("F03060 results rank rows need both the title count and the score",
          "[score-rank][F03060]") {
  CheckRankRows(ResultsRankRow);
}

TEST_CASE("F02832 F03060 authored ranks are checked in catalog order",
          "[score-rank][F02832][F03060]") {
  const auto ranks = AuthoredRanks();
  REQUIRE(ranks.size() == 18);
  CHECK(s::RiskbreakerRankIndex(ranks, 0xFFFF, 999'999'999) == 0U);
  CHECK(s::RiskbreakerRankIndex(ranks, 0xFFFF, 100'000'000) == 1U);
  CHECK(s::RiskbreakerRankIndex(ranks, 0, 600'000) == 15U);
  CHECK(s::RiskbreakerRankIndex(ranks, 0, 599'999) == 16U);
  CHECK(s::RiskbreakerRankIndex(ranks, 0, 99) == 17U);
  CHECK(s::DetermineRiskbreakerRank(ranks, 0, 100) ==
        std::optional<std::uint16_t>{16});
  CHECK_FALSE(s::RiskbreakerRankIndex({}, 0xFFFF, s::kMaxScore).has_value());
  CHECK_FALSE(s::DetermineRiskbreakerRank({}, 0, 0).has_value());
}

TEST_CASE("F02832 a rank past the screen's 16-bit field awards none",
          "[score-rank][F02832]") {
  std::vector<VS::Content::RiskbreakerRank> ranks(
      std::size_t{0x10000} + 1, AuthoredRank("test-unreachable", 16, 1));
  ranks.back() = AuthoredRank("test-fallback", 0, 0);
  CHECK(s::RiskbreakerRankIndex(ranks, 0, 0) == std::size_t{0x10000});
  CHECK_FALSE(s::DetermineRiskbreakerRank(ranks, 0, 0).has_value());
  ranks.at(0xFFFF) = AuthoredRank("test-last-fit", 0, 0);
  CHECK(s::DetermineRiskbreakerRank(ranks, 0, 0) ==
        std::optional<std::uint16_t>{0xFFFF});
}

TEST_CASE("F02803 original rank ids keep their score screen labels",
          "[score-rank][F02803]") {
  const auto& ranks = OriginalRanks();
  for (std::size_t rank = 0; rank < ranks.size(); ++rank) {
    CAPTURE(ranks.at(rank).id);
    CHECK(s::RiskbreakerRankLabel(ranks.at(rank).id) == rank);
  }
  CHECK_FALSE(
      s::RiskbreakerRankLabel("riskbreaker-rank.test-legend").has_value());
  CHECK_FALSE(s::RiskbreakerRankLabel("grand-master-breaker").has_value());
}

TEST_CASE("F04157 progress counts rooms and chests and raises the record",
          "[score-rank][F04157]") {
  s::ProgressWorld world = SampleWorld();
  RecordingHost host;
  const s::ScoreScreenProgress progress = s::CalculateProgress(world, host);
  CHECK(progress.map_completion == 6);
  CHECK(progress.opened_chest_count == 3);
  CHECK(progress.clear_count == 2);
  CHECK(world.room_flags[1] == 0xC00000);
  CHECK(world.record.map_completion == 6);
  CHECK(world.record.opened_chest_count == 10);
  CHECK(host.calls == std::vector<std::string>{"reset", "cursor", "camera"});
}

TEST_CASE("F04157 progress awards titles before the score and rank",
          "[score-rank][F04157]") {
  s::ProgressWorld world = SampleWorld();
  world.cursor_memory = true;
  world.chests_opened.fill(1);
  world.record.opened_chest_count = 0;
  RecordingHost host;
  const s::ScoreScreenProgress progress = s::CalculateProgress(world, host);
  CHECK(world.record.opened_chest_count == 64);
  CHECK(world.record.titles == (Bit(0) | Bit(2)));
  CHECK(progress.score == 200000);
  CHECK(progress.rank == std::optional<std::uint16_t>{15});
  CHECK(host.calls == std::vector<std::string>{"reset", "camera"});
}

TEST_CASE("F04157 progress keeps unaliased room flags and a larger record",
          "[score-rank][F04157]") {
  s::ProgressWorld world = SampleWorld();
  world.room_flags[1] = 0x400000;
  world.record.map_completion = 0xFFFFFFFF;
  RecordingHost host;
  const s::ScoreScreenProgress progress = s::CalculateProgress(world, host);
  CHECK(world.room_flags[1] == 0x400000);
  CHECK(progress.map_completion == 5);
  CHECK(world.record.map_completion == 0xFFFFFFFF);
}

TEST_CASE("F02833 F02835 F02832 live entries bind the score screen globals",
          "[score-rank-live][F02833][F02835][F02832]") {
  const LiveGlobals globals;
  SetLiveScoreInputs();
  s::ScoreScreen().clear_count = 1;
  s::ScoreScreen().character_rank = 0xFF;
  VS::Menu::Score::AwardLiveTitles();
  CHECK(static_cast<std::uint32_t>(VS::State::scoreData.titles) == kLiveTitles);
  VS::Menu::Score::CalculateLiveScore();
  CHECK(s::ScoreScreen().score == kLiveScore);
  VS::Menu::Score::DetermineLiveRiskbreakerRank();
  CHECK(s::ScoreScreen().character_rank == 11);
}

TEST_CASE("F02832 F02803 live rank and label read the open results catalog",
          "[score-rank-live][F02832][F02803]") {
  LiveGlobals globals;
  globals.AuthorRanks(AuthoredRanks());
  SetLiveScoreInputs();
  s::ScoreScreen().clear_count = 1;
  VS::Menu::Score::AwardLiveTitles();
  VS::Menu::Score::CalculateLiveScore();
  REQUIRE(s::ScoreScreen().score == kLiveScore);
  VS::Menu::Score::DetermineLiveRiskbreakerRank();
  CHECK(s::ScoreScreen().character_rank == 12);
  CHECK(VS::Menu::Score::LiveRiskbreakerRanks().size() == 18);
  CHECK(VS::Menu::Score::LiveRiskbreakerRankLabel(12) == 11U);
  CHECK(VS::Menu::Score::LiveRiskbreakerRankLabel(1) == 0U);
  CHECK_FALSE(VS::Menu::Score::LiveRiskbreakerRankLabel(0).has_value());
  CHECK_FALSE(VS::Menu::Score::LiveRiskbreakerRankLabel(16).has_value());
  CHECK_FALSE(VS::Menu::Score::LiveRiskbreakerRankLabel(18).has_value());
}

TEST_CASE(
    "F02803 an authored rank without a MENU9 label gets an empty rank text",
    "[score-rank-live][F02803]") {
  LiveGlobals globals;
  globals.AuthorRanks(AuthoredRanks());
  const auto table = std::as_bytes(std::span(s::rankText));
  for (const int rank : {0, 16, 18}) {
    CAPTURE(rank);
    s::ScoreScreen().character_rank = static_cast<std::uint16_t>(rank);
    const auto text = s::LiveRiskbreakerRankText();
    REQUIRE(text.size() == 1);
    CHECK(text.front() == VS::Core::String::kGameTextTerminator);
  }
  s::ScoreScreen().character_rank = 12;
  const auto labelled = std::as_bytes(s::LiveRiskbreakerRankText());
  REQUIRE_FALSE(labelled.empty());
  CHECK(labelled.data() >= table.data());
  CHECK(labelled.data() < table.data() + table.size());
}

TEST_CASE("F04157 live progress binds the room chest and score globals",
          "[score-rank-live][F04157]") {
  LiveGlobals globals;
  SetLiveProgressInputs(globals);
  VS::Input::settings.cursor_memory = 0;
  constexpr std::uint8_t kStaleCursor = 0xA5;
  VS::Battle::menu9CursorMemory = {kStaleCursor, kStaleCursor, kStaleCursor,
                                   kStaleCursor, kStaleCursor, kStaleCursor,
                                   kStaleCursor, kStaleCursor};
  auto* scratch = &VS::Render::FrameScratchpad();
  scratch->camera.position.vy = 1234;
  scratch->camera.angles.vz = -56;
  CHECK(VS::Menu::Score::CalculateLiveProgress() == 1);
  CheckProgressStatics();
  CHECK(VS::Battle::menu9CursorMemory.title_page == 0);
  CHECK(VS::Battle::menu9CursorMemory.gazette_row == 0);
  CHECK(s::ScoreScreen().camera_position_backup.vy == 1234);
  CHECK(s::ScoreScreen().camera_angles_backup.vz == -56);
  CHECK(s::ScoreScreen().score == 200000);
}

TEST_CASE("The owned score screen's progress resets only its own state",
          "[score-rank-live][score-owner][F04157]") {
  LiveGlobals globals;
  SetLiveProgressInputs(globals);
  s::GazetteState menu;
  menu.phase = s::GazettePhase::kViewer;
  menu.hide_ui = 1;
  CHECK(s::CalculateLiveProgressFor(menu) == 1);
  CHECK(menu.phase == s::GazettePhase::kInitialize);
  CHECK(menu.hide_ui == 0);
  CHECK(s::ScoreScreen().menu_state == 7);
  CHECK(s::ScoreScreen().hide_ui == 1);
  CHECK(s::ScoreScreen().map_completion == 6);
  CHECK(s::ScoreScreen().score == 200000);
}
