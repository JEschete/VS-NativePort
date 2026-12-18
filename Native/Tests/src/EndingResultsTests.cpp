#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Battle/Action.hpp"
#include "Battle/ActionTable.hpp"
#include "Content/ConvertedImages.hpp"
#include "Content/DataStore.hpp"
#include "Content/EndingResultsCatalog.hpp"
#include "Content/FieldLocationCatalog.hpp"
#include "Content/ModuleData.hpp"
#include "Content/NativeImage.hpp"
#include "Content/ResultImages.hpp"
#include "Core/Log.hpp"
#include "Ending/ClearResultsCore.hpp"
#include "Ending/EndingLive.hpp"
#include "Input/ControllerLive.hpp"
#include "Render/TextureRegionDraw.hpp"
#include "State/Location.hpp"
#include "State/PlayTime.hpp"
#include "State/Progress.hpp"
#include "State/StateFlags.hpp"
#include "TestSupport/ChannelWarnings.hpp"
#include "TestSupport/EndingDisplayRecorder.hpp"
#include "TestSupport/EndingResultsRoot.hpp"
#include "TestSupport/FieldLocationsRoot.hpp"
#include "TestSupport/ScratchDataRoot.hpp"

using VS::Battle::ActionDefinition;

namespace {
namespace Ending = VS::Ending;
namespace Render = VS::Render;
using VS::Content::ImageDepth;
using VS::Content::NativeImage;
using VS::test_support::ChannelWarnings;
using VS::test_support::EndingDisplayRecorder;

constexpr std::size_t kAtlasRegions = 30;
constexpr int kRegionTexelStride = 8;
constexpr std::uint8_t kHeadingWidth = 40;
constexpr std::uint32_t kAllRooms = 0xFFFFFFFFU;
constexpr std::uint32_t kPointsPerRung = 1000;
constexpr std::uint32_t kAtlasPageSide = 256;
constexpr std::size_t kAtlasPaletteRows = 16;
constexpr std::size_t kPaletteColors = 16;
constexpr std::uint16_t kFirstPaletteWord = 0x100;
constexpr std::size_t kAtlasUploadBytes = std::size_t{64} * 255 * 2;
constexpr Ending::ScreenPoint kScoreOrigin{0xA0, 0x50};
constexpr Ending::ScreenPoint kMapOrigin{0xA0, 0x66};

constexpr Render::RegionColor kRed{200, 10, 10, 0};
constexpr Render::RegionColor kGreen{10, 200, 10, 0};
constexpr Render::RegionColor kBlue{10, 10, 200, 0};

std::string RankScreenId(std::size_t rank) {
  const auto* screen = VS::Content::ResultsRankScreen(rank);
  return screen != nullptr ? screen->id : std::string{};
}

// Results tables over a test atlas whose region n starts at texel u = 8n and
// is 6 + n % 5 texels wide; the glyphs are its regions 0-9 (digits), 10
// (separator), 12 (rank heading, 40 wide), 18 (score), 19 (percent), 20
// (points), 21 (map completed), 22-23 (mission complete) and 26 (colon). Rank
// n needs 15 - n titles and (15 - n) * 1000 points, its title shows regions n
// and n + 1 and its background is rank screen n.
struct ResultsFixture {
  // The original game's arithmetic: 361 counted locations.
  VS::Content::CountableRooms rooms =
      VS::test_support::FirstCountableRooms(361);
  std::array<Render::TextureRegion, kAtlasRegions> atlas{};
  Ending::ResultsTables tables;

  ResultsFixture() {
    for (std::size_t id = 0; id < atlas.size(); ++id) {
      atlas[id] = {.u = static_cast<std::uint8_t>(id * kRegionTexelStride),
                   .v = static_cast<std::uint8_t>(id),
                   .width = static_cast<std::uint8_t>(6 + (id % 5)),
                   .height = 8,
                   .texture_page = static_cast<std::uint16_t>(0x100 + id),
                   .clut = static_cast<std::uint16_t>(0x200 + id)};
    }
    tables.countable_rooms = rooms;
    Ending::ResultsGlyphs& glyphs = tables.glyphs;
    std::copy_n(atlas.begin(), glyphs.digits.size(), glyphs.digits.begin());
    glyphs.thousands_separator = atlas[0xA];
    glyphs.rank_heading = atlas[12];
    glyphs.rank_heading.width = kHeadingWidth;
    glyphs.score_label = atlas[0x12];
    glyphs.percent_sign = atlas[0x13];
    glyphs.score_unit = atlas[0x14];
    glyphs.map_label = atlas[0x15];
    glyphs.mission_complete = {atlas[22], atlas[23]};
    glyphs.colon = atlas[0x1A];
    for (std::size_t rank = 0; rank < VS::Content::kResultsRankScreenCount;
         ++rank) {
      const std::size_t rung = VS::Content::kResultsRankScreenCount - 1 - rank;
      tables.ranks.push_back(
          {.minimum_titles = static_cast<int>(rung),
           .minimum_score = static_cast<std::uint32_t>(rung) * kPointsPerRung,
           .words = {atlas[rank], atlas[rank + 1]},
           .background = RankScreenId(rank)});
    }
    tables.tints = {.congratulations = {kRed, kGreen, kBlue},
                    .score = {kRed, kGreen},
                    .counting_score = {kGreen, kBlue},
                    .map_completion = {kBlue, kRed},
                    .counting_map_completion = {kRed, kBlue},
                    .rank_heading = {kGreen, kRed},
                    .rank_label = {kBlue, kGreen}};
  }
  ResultsFixture(const ResultsFixture&) = delete;
  ResultsFixture& operator=(const ResultsFixture&) = delete;
  ResultsFixture(ResultsFixture&&) = delete;
  ResultsFixture& operator=(ResultsFixture&&) = delete;
  ~ResultsFixture() = default;
};

class FakeResultsHost final
    : public EndingDisplayRecorder<Ending::ResultsHost> {
 public:
  std::vector<Render::RegionQuad> quads;
  std::vector<int> played;
  std::vector<int> stopped;
  // The converted images on hand: LoadResultsImage loads a copy of one, and
  // loads nothing for an ID missing here.
  std::map<std::string, NativeImage, std::less<>> store;
  std::vector<std::string> loads;
  int releases = 0;

  void Draw(const Render::RegionQuad& quad) override { quads.push_back(quad); }
  void PlaySound(int sound) override { played.push_back(sound); }
  void StopSound(int sound) override { stopped.push_back(sound); }
  void LoadResultsImage(std::string_view id) override {
    loads.emplace_back(id);
    if (const auto found = store.find(id); found != store.end()) {
      loaded_.insert_or_assign(found->first, found->second);
    }
  }
  [[nodiscard]] const NativeImage* ResultsImage(
      std::string_view id) const override {
    const auto found = loaded_.find(id);
    return found != loaded_.end() ? &found->second : nullptr;
  }
  void ReleaseResultsImages() override {
    ++releases;
    loaded_.clear();
  }
  [[nodiscard]] bool HoldsImages() const { return !loaded_.empty(); }

 private:
  std::map<std::string, NativeImage, std::less<>> loaded_;
};

// The atlas region each queued quad starts in.
std::vector<int> RegionsDrawn(const FakeResultsHost& host) {
  std::vector<int> regions;
  std::ranges::transform(host.quads, std::back_inserter(regions),
                         [](const Render::RegionQuad& quad) {
                           return quad.u_left / kRegionTexelStride;
                         });
  return regions;
}

std::vector<int> QuadLefts(const FakeResultsHost& host) {
  std::vector<int> lefts;
  std::ranges::transform(host.quads, std::back_inserter(lefts),
                         &Render::RegionQuad::left);
  return lefts;
}

std::vector<int> QuadTops(const FakeResultsHost& host) {
  std::vector<int> tops;
  std::ranges::transform(host.quads, std::back_inserter(tops),
                         &Render::RegionQuad::top);
  return tops;
}

// Five and a half hours, two earlier clears, eight rooms of the first word
// visited and one chest opened.
Ending::ClearProgress ClearedProgress() {
  Ending::ClearProgress progress;
  progress.play_time = {.hours = 5, .minutes = 30};
  progress.flags.clear_count = 2;
  progress.flags.chests_opened[3] = 1;
  progress.visited_rooms[0] = 0xF0F0U;
  progress.save_count = 3;
  progress.entry_zone = 9;
  progress.entry_room = 4;
  return progress;
}

struct RetainedFlags {
  int clear_count = 0;
  int difficulty = 0;
  int normal_mode_cleared = 0;
};

// A cleared playthrough keeps only the clear count, difficulty and normal-mode
// clear.
void CheckRetainedFlags(const Ending::PlaythroughFlags& flags,
                        RetainedFlags expected) {
  CHECK(flags.clear_count == expected.clear_count);
  CHECK(flags.difficulty == expected.difficulty);
  CHECK(flags.normal_mode_cleared == expected.normal_mode_cleared);
  CHECK_FALSE(flags.magic_used);
  CHECK(std::ranges::none_of(flags.chests_opened,
                             [](std::uint8_t opened) { return opened != 0; }));
}

// A score whose boss time trials are all unset.
Ending::ScoreRecord UntimedScore() {
  Ending::ScoreRecord score;
  score.boss_trial_times.fill(Ending::kUnsetTrialTime);
  return score;
}

std::uint32_t ScoreOf(const Ending::ScoreRecord& score, int clear_count) {
  Ending::ResultsState state{.clear_count = clear_count};
  Ending::CalculateClearScore(state, score);
  return state.final_score;
}

// An atlas page: a 4-bit 256x256 image of one palette index, with `rows`
// 16-color palette rows whose colors count up from 0x100.
NativeImage AtlasPage(std::uint8_t index,
                      std::size_t rows = kAtlasPaletteRows) {
  NativeImage image{.depth = ImageDepth::kIndexed4,
                    .width = kAtlasPageSide,
                    .height = kAtlasPageSide,
                    .indices = {},
                    .texels = {},
                    .palettes = {}};
  image.indices.assign(std::size_t{kAtlasPageSide} * kAtlasPageSide, index);
  for (std::size_t row = 0; row < rows; ++row) {
    auto& colors = image.palettes.emplace_back(kPaletteColors);
    for (std::size_t color = 0; color < kPaletteColors; ++color) {
      colors.at(color) = static_cast<std::uint16_t>(
          kFirstPaletteWord + (row * kPaletteColors) + color);
    }
  }
  return image;
}

NativeImage RankScreen(std::uint32_t width, std::uint32_t height,
                       std::uint16_t word) {
  return {
      .depth = ImageDepth::kDirect16,
      .width = width,
      .height = height,
      .indices = {},
      .texels = std::vector<std::uint16_t>(std::size_t{width} * height, word),
      .palettes = {}};
}

std::vector<std::string> AtlasPageIds() {
  std::vector<std::string> ids;
  for (const auto& page : VS::Content::ResultsAtlasPages()) {
    ids.push_back(page.id);
  }
  return ids;
}

// Pages 0-2 hold palette indices 1-3.
void StoreAtlas(FakeResultsHost& host) {
  const auto ids = AtlasPageIds();
  for (std::size_t page = 0; page < ids.size(); ++page) {
    host.store.insert_or_assign(ids.at(page),
                                AtlasPage(static_cast<std::uint8_t>(page + 1)));
  }
}

// Where the atlas uploads go: pages 0-2 at x 832, 896 and 960, and the
// palette after page 0.
std::vector<Render::ScreenRect> AtlasAreas() {
  return {{832, 256, 64, 255},
          {0x300, 0x1FF, 0x80, 1},
          {896, 256, 64, 255},
          {960, 256, 64, 255}};
}

// The atlas palette as uploaded: the first 128 colors, the first two cleared.
std::vector<std::byte> UploadedPalette() {
  std::vector<std::uint16_t> words(0x80);
  for (std::size_t color = 2; color < words.size(); ++color) {
    words.at(color) = static_cast<std::uint16_t>(kFirstPaletteWord + color);
  }
  const auto bytes = std::as_bytes(std::span(words));
  return {bytes.begin(), bytes.end()};
}

bool LoadStep(Ending::ResultsState& state, const Ending::ResultsTables& tables,
              FakeResultsHost& host) {
  return Ending::LoadClearResultsStep(state, {}, tables, host);
}
}  // namespace

TEST_CASE(
    "Committing a first clear records its time and resets the playthrough",
    "[ending][ending-results-credits]") {
  const ResultsFixture fixture;
  Ending::ClearProgress progress = ClearedProgress();
  progress.flags.magic_used = true;
  Ending::CommitClearProgress(progress, fixture.rooms);
  CHECK(progress.score.completion_time_minutes == 330);
  CHECK(progress.score.clear_count == 2);
  CHECK(progress.score.map_completion == 8);
  CHECK(progress.score.opened_chest_count == 1);
  CHECK(progress.visited_rooms == decltype(progress.visited_rooms){});
  CheckRetainedFlags(progress.flags, {.clear_count = 3, .difficulty = 1});
  CHECK((progress.entry_zone == 1 && progress.entry_room == 0));
}

TEST_CASE("Committing a slower clear keeps the record and marks normal mode",
          "[ending][ending-results-credits]") {
  const ResultsFixture fixture;
  Ending::ClearProgress slower = ClearedProgress();
  slower.score.completion_time_minutes = 330;
  slower.score.clear_count = 1;
  slower.flags.difficulty = 1;
  Ending::CommitClearProgress(slower, fixture.rooms);
  CHECK(slower.score.completion_time_minutes == 330);
  CHECK(slower.score.clear_count == 1);
  CheckRetainedFlags(
      slower.flags,
      {.clear_count = 3, .difficulty = 1, .normal_mode_cleared = 1});
  Ending::ClearProgress faster = ClearedProgress();
  faster.score.completion_time_minutes = 331;
  Ending::CommitClearProgress(faster, fixture.rooms);
  CHECK(faster.score.completion_time_minutes == 330);
  CHECK(faster.score.clear_count == 2);
}

TEST_CASE("UpdateClearProgress commits a clear and stops counting at 99",
          "[ending][ending-results-credits]") {
  const ResultsFixture fixture;
  Ending::ClearProgress committed = ClearedProgress();
  committed.flags.clear_count = 99;
  Ending::ClearProgress updated = committed;
  Ending::CommitClearProgress(committed, fixture.rooms);
  Ending::UpdateClearProgress(updated, fixture.rooms);
  CHECK(updated.visited_rooms == decltype(updated.visited_rooms){});
  CHECK(updated.flags.clear_count == 99);
  CHECK(updated.score.clear_count == 99);
  CHECK(updated.score.titles == committed.score.titles);
  CHECK(updated.score.completion_time_minutes == 330);
  CHECK(updated.score.map_completion == committed.score.map_completion);
  CHECK(updated.flags.difficulty == committed.flags.difficulty);
}

TEST_CASE("ResolveClear commits a copy of the progress and scores it",
          "[ending][ending-results-credits]") {
  const ResultsFixture fixture;
  const Ending::ClearProgress before = ClearedProgress();
  const auto outcome = Ending::ResolveClear(before, fixture.tables);
  REQUIRE(outcome.has_value());
  if (!outcome) return;
  Ending::ClearProgress committed = before;
  Ending::CommitClearProgress(committed, fixture.rooms);
  CHECK(outcome->progress.score.titles == committed.score.titles);
  CHECK(outcome->progress.flags.clear_count == 3);
  CHECK(outcome->progress.visited_rooms == committed.visited_rooms);
  CHECK((before.flags.clear_count == 2 && before.visited_rooms[0] == 0xF0F0U));
  Ending::ResultsState ranked{.final_score = ScoreOf(committed.score, 3)};
  Ending::DetermineRiskbreakerRank(ranked, committed.score, fixture.tables);
  const Ending::ClearResults expected{.clear_count = 3,
                                      .final_score = ranked.final_score,
                                      .map_completion = 8 * 100 / 361,
                                      .rank = ranked.rank};
  CHECK(outcome->results == expected);
}

TEST_CASE("ResolveClear starts a repeated clear from the committed progress",
          "[ending][ending-results-credits]") {
  const ResultsFixture fixture;
  const auto first = Ending::ResolveClear(ClearedProgress(), fixture.tables);
  REQUIRE(first.has_value());
  if (!first) return;
  const auto again = Ending::ResolveClear(first->progress, fixture.tables);
  REQUIRE(again.has_value());
  if (!again) return;
  CHECK(again->progress.flags.clear_count == 4);
  CHECK(again->progress.flags.normal_mode_cleared == 1);
  CHECK(again->progress.score.map_completion == 8);
  CHECK(again->results.clear_count == 4);
}

TEST_CASE("ResolveClear refuses progress and tables a clear cannot keep",
          "[ending][ending-results-credits]") {
  const ResultsFixture fixture;
  const auto refusal = [&](const Ending::ClearProgress& progress,
                           const Ending::ResultsTables& tables) {
    const auto outcome = Ending::ResolveClear(progress, tables);
    REQUIRE_FALSE(outcome.has_value());
    return outcome ? std::string{} : outcome.error();
  };
  Ending::ClearProgress progress = ClearedProgress();
  progress.play_time.minutes = 60;
  CHECK(refusal(progress, fixture.tables) ==
        "the play time 5:60 is not a clock time");
  progress = ClearedProgress();
  progress.play_time.hours = 101;
  CHECK(refusal(progress, fixture.tables) ==
        "the play time 101:30 is not a clock time");
  progress = ClearedProgress();
  progress.flags.clear_count = 100;
  CHECK(refusal(progress, fixture.tables) == "the clear count 100 is over 99");
  progress = ClearedProgress();
  progress.flags.difficulty = 2;
  CHECK(refusal(progress, fixture.tables) ==
        "the difficulty 2 and normal-mode clear 0 are not flags");

  Ending::ResultsTables tables = fixture.tables;
  tables.ranks.clear();
  CHECK(refusal(ClearedProgress(), tables) ==
        "the results tables have no rank");
}

TEST_CASE("AwardClearTitles awards the restraint, boss, key and action titles",
          "[ending][ending-results-credits]") {
  const ResultsFixture fixture;
  Ending::ClearProgress progress;
  progress.score.completion_time_minutes = 599;
  progress.unlocked_actions.fill(true);
  progress.flags.bosses_defeated = {true, false, true, false, false, true};
  progress.flags.gold_key_obtained = true;
  progress.flags.chest_key_obtained = true;
  Ending::AwardClearTitles(progress, fixture.rooms);
  // Under ten hours (1), bosses 0, 2 and 5 (4, 6, 9), both keys (12, 13), both
  // action sets (14, 15), never saved (16) and no magic, abilities or break
  // arts (17-19).
  CHECK(progress.score.titles == 0xFF252U);
}

TEST_CASE("AwardClearTitles withholds titles whose conditions fail",
          "[ending][ending-results-credits]") {
  const ResultsFixture fixture;
  Ending::ClearProgress progress;
  progress.score.titles = 1U << 20U;
  progress.score.completion_time_minutes = 600;
  progress.unlocked_actions.fill(true);
  progress.unlocked_actions[223] = false;
  progress.unlocked_actions[22] = false;
  progress.save_count = 1;
  progress.flags.magic_used = true;
  progress.flags.battle_abilities_used = true;
  progress.flags.break_arts_used = true;
  Ending::AwardClearTitles(progress, fixture.rooms);
  CHECK(progress.score.titles == 1U << 20U);
}

TEST_CASE("AwardClearTitles skips the four actions the lower title excludes",
          "[ending][ending-results-credits]") {
  const ResultsFixture fixture;
  constexpr std::uint32_t kUpperActions = 1U << 14U;
  constexpr std::uint32_t kLowerActions = 1U << 15U;
  Ending::ClearProgress progress;
  std::fill_n(progress.unlocked_actions.begin() + 22, 32, true);
  for (const std::size_t excluded : {33U, 36U, 38U, 39U}) {
    progress.unlocked_actions[excluded] = false;
  }
  Ending::AwardClearTitles(progress, fixture.rooms);
  CHECK((progress.score.titles & kLowerActions) != 0);
  CHECK((progress.score.titles & kUpperActions) == 0);
  progress.score.titles = 0;
  progress.unlocked_actions[53] = false;
  std::fill_n(progress.unlocked_actions.begin() + 184, 40, true);
  Ending::AwardClearTitles(progress, fixture.rooms);
  CHECK((progress.score.titles & kLowerActions) == 0);
  CHECK((progress.score.titles & kUpperActions) != 0);
}

TEST_CASE(
    "AwardClearTitles raises the exploration records without lowering "
    "them",
    "[ending][ending-results-credits]") {
  VS::Content::FieldLocationBits bits{};
  bits[0] = 0x0FU;
  bits[15] = 0x80000000U;
  const auto countable = VS::test_support::CountableFromBits(bits);
  Ending::ClearProgress progress;
  progress.visited_rooms[0] = 0xFFU;
  progress.visited_rooms[15] = kAllRooms;
  progress.flags.chests_opened[0] = 1;
  progress.flags.chests_opened[63] = 2;
  progress.score.map_completion = 3;
  progress.score.opened_chest_count = 10;
  Ending::AwardClearTitles(progress, countable);
  CHECK(progress.score.map_completion == 5);
  CHECK(progress.score.opened_chest_count == 10);
  progress.score.map_completion = 9;
  progress.score.opened_chest_count = 0;
  Ending::AwardClearTitles(progress, countable);
  CHECK(progress.score.map_completion == 9);
  CHECK(progress.score.opened_chest_count == 2);
}

TEST_CASE("ResolveClear shares map completion by the catalog's total",
          "[ending][ending-results-credits]") {
  const ResultsFixture fixture;
  Ending::ResultsTables tables = fixture.tables;
  // An authored catalog counting the eight rooms ClearedProgress visits.
  tables.countable_rooms = VS::test_support::CountableFromBits({0xF0F0U});
  const auto authored = Ending::ResolveClear(ClearedProgress(), tables);
  REQUIRE(authored.has_value());
  if (!authored) return;
  CHECK(authored->progress.score.map_completion == 8);
  CHECK(authored->results.map_completion == 100);
  // Nothing counted is 0%, not a refusal or a division by zero.
  tables.countable_rooms = {};
  const auto none = Ending::ResolveClear(ClearedProgress(), tables);
  REQUIRE(none.has_value());
  if (!none) return;
  CHECK(none->results.map_completion == 0);
}

TEST_CASE("CalculateClearScore adds kill, attack, boss trial and chain points",
          "[ending][ending-results-credits]") {
  constexpr std::array<std::uint32_t, 6> kKillPoints{20, 20, 40, 80, 100, 60};
  constexpr std::array<std::uint32_t, 10> kAttackPoints{20,  40, 20,  100, 60,
                                                        100, 60, 100, 80,  60};
  for (std::size_t index = 0; index < kKillPoints.size(); ++index) {
    Ending::ScoreRecord score = UntimedScore();
    score.enemy_kills[index] = 3;
    CHECK(ScoreOf(score, 0) == 3 * kKillPoints[index]);
  }
  for (std::size_t index = 0; index < kAttackPoints.size(); ++index) {
    Ending::ScoreRecord score = UntimedScore();
    score.weapon_attacks[index] = 2;
    CHECK(ScoreOf(score, 0) == 2 * kAttackPoints[index]);
  }
  Ending::ScoreRecord score = UntimedScore();
  score.boss_trial_times[0] = 0;
  score.boss_trial_times[7] = 1234;
  score.max_chain = 5;
  score.streak_score = 7;
  score.misc_score = 3;
  CHECK(ScoreOf(score, 0) == 40000 + 50 + 10);
}

TEST_CASE("CalculateClearScore multiplies the longest chain by its tier",
          "[ending][ending-results-credits]") {
  constexpr std::array<std::array<std::uint32_t, 2>, 15> kTiers{{{5, 10},
                                                                 {6, 20},
                                                                 {10, 20},
                                                                 {11, 40},
                                                                 {15, 40},
                                                                 {16, 80},
                                                                 {20, 80},
                                                                 {21, 160},
                                                                 {25, 160},
                                                                 {26, 320},
                                                                 {30, 320},
                                                                 {31, 640},
                                                                 {50, 640},
                                                                 {51, 1280},
                                                                 {999, 1280}}};
  for (const auto& [chain, points] : kTiers) {
    Ending::ScoreRecord score = UntimedScore();
    score.max_chain = static_cast<std::uint16_t>(chain);
    CHECK(ScoreOf(score, 0) == chain * points);
  }
}

TEST_CASE("CalculateClearScore adds clear points and the fast clear bonus",
          "[ending][ending-results-credits]") {
  constexpr std::array<std::array<std::uint32_t, 2>, 6> kBonuses{{{600, 200000},
                                                                  {540, 250000},
                                                                  {539, 300000},
                                                                  {300, 300000},
                                                                  {299, 400000},
                                                                  {0, 400000}}};
  for (const auto& [minutes, expected] : kBonuses) {
    Ending::ScoreRecord score = UntimedScore();
    score.completion_time_minutes = minutes;
    CHECK(ScoreOf(score, 2) == expected);
  }
  Ending::ScoreRecord first = UntimedScore();
  first.completion_time_minutes = 100;
  first.max_chain = 1;
  CHECK(ScoreOf(first, 0) == 10);
}

TEST_CASE("CalculateClearScore caps the score at 999999999",
          "[ending][ending-results-credits]") {
  Ending::ScoreRecord score = UntimedScore();
  score.completion_time_minutes = 600;
  score.misc_score = 99;
  CHECK(ScoreOf(score, 9999) == 999900099);
  score.completion_time_minutes = 100;
  CHECK(ScoreOf(score, 9999) == Ending::kMaximumScore);
}

TEST_CASE("DetermineRiskbreakerRank picks the first rank both thresholds allow",
          "[ending][ending-results-credits]") {
  const ResultsFixture fixture;
  Ending::ScoreRecord score;
  Ending::ResultsState state{.final_score = 50000};
  score.titles = 0xFFFF0007U;
  Ending::DetermineRiskbreakerRank(state, score, fixture.tables);
  CHECK(state.rank == 12);
  score.titles = 0xFFFFU;
  state.final_score = 15000;
  Ending::DetermineRiskbreakerRank(state, score, fixture.tables);
  CHECK(state.rank == 0);
  state.final_score = 14999;
  Ending::DetermineRiskbreakerRank(state, score, fixture.tables);
  CHECK(state.rank == 1);
  score.titles = 0;
  state.final_score = 0;
  Ending::DetermineRiskbreakerRank(state, score, fixture.tables);
  CHECK(state.rank == 15);
}

TEST_CASE("DetermineRiskbreakerRank keeps the rank when none qualifies",
          "[ending][ending-results-credits]") {
  ResultsFixture fixture;
  fixture.tables.ranks[15].minimum_titles = 1;
  Ending::ResultsState state{.rank = 7};
  Ending::DetermineRiskbreakerRank(state, {}, fixture.tables);
  CHECK(state.rank == 7);
  Ending::ResultsTables tables = fixture.tables;
  tables.ranks.resize(4);
  Ending::ScoreRecord score;
  score.titles = 0xFFFFU;
  state.final_score = 0;
  Ending::DetermineRiskbreakerRank(state, score, tables);
  CHECK(state.rank == 7);
}

TEST_CASE("DetermineRiskbreakerRank checks every rank a longer table holds",
          "[ending][ending-results-credits]") {
  ResultsFixture fixture;
  fixture.tables.ranks[15].minimum_titles = 1;
  fixture.tables.ranks.push_back(
      {.minimum_titles = 0, .minimum_score = 0, .words = {}, .background = {}});
  Ending::ResultsState state{.rank = 7};
  Ending::DetermineRiskbreakerRank(state, {}, fixture.tables);
  CHECK(state.rank == 16);
}

TEST_CASE("LoadClearResultsStep loads the atlas pages first",
          "[ending][ending-results-credits]") {
  const ResultsFixture fixture;
  FakeResultsHost host;
  StoreAtlas(host);
  Ending::ResultsState state;
  CHECK_FALSE(LoadStep(state, fixture.tables, host));
  CHECK(host.loads == AtlasPageIds());
  CHECK(host.loaded_areas.empty());
  CHECK(state.load_phase == 1);
}

TEST_CASE("LoadClearResultsStep uploads the loaded atlas pages and palette",
          "[ending][ending-results-credits]") {
  const ResultsFixture fixture;
  FakeResultsHost host;
  StoreAtlas(host);
  for (const auto& id : AtlasPageIds()) host.LoadResultsImage(id);
  Ending::ResultsState state{.load_phase = 1};
  CHECK_FALSE(LoadStep(state, fixture.tables, host));
  CHECK(host.loaded_areas == AtlasAreas());
  const auto page = [](std::uint8_t byte) {
    return std::vector<std::byte>(kAtlasUploadBytes, std::byte{byte});
  };
  CHECK(host.loaded_pixels ==
        std::vector<std::vector<std::byte>>{page(0x11), UploadedPalette(),
                                            page(0x22), page(0x33)});
  CHECK(state.load_phase == 2);
}

TEST_CASE(
    "LoadClearResultsStep shows the clear's results and loads its rank "
    "screen",
    "[ending][ending-results-credits]") {
  const ResultsFixture fixture;
  FakeResultsHost host;
  StoreAtlas(host);
  for (const auto& id : AtlasPageIds()) host.LoadResultsImage(id);
  host.loads.clear();
  const Ending::ClearResults results{.clear_count = 1,
                                     .final_score = 100000,
                                     .map_completion = 49,
                                     .rank = 12};
  Ending::ResultsState state{.load_phase = 2,
                             .displayed_map_completion = 9,
                             .displayed_score = 9,
                             .animation_frame = 9,
                             .is_leaving = true};
  CHECK_FALSE(
      Ending::LoadClearResultsStep(state, results, fixture.tables, host));
  CHECK((state.final_score == 100000 && state.rank == 12));
  CHECK((state.map_completion == 49 && state.clear_count == 1));
  CHECK((state.displayed_score == 0 && state.displayed_map_completion == 0));
  CHECK((state.animation_frame == 0 && !state.is_leaving));
  CHECK(host.loads == std::vector<std::string>{"image.results.rank-screen-12"});
  // The uploaded atlas pages are released before the rank screen loads.
  CHECK((host.releases == 1 && !host.HoldsImages()));
  CHECK(state.load_phase == 3);
}

TEST_CASE("LoadClearResultsStep uploads the rank screen and then finishes",
          "[ending][ending-results-credits]") {
  const ResultsFixture fixture;
  FakeResultsHost host;
  host.store.insert_or_assign(RankScreenId(4), RankScreen(4, 2, 0x3333));
  host.LoadResultsImage(RankScreenId(4));
  Ending::ResultsState state{.load_phase = 3, .rank = 4};
  CHECK_FALSE(LoadStep(state, fixture.tables, host));
  CHECK(host.loaded_areas == std::vector<Render::ScreenRect>{{0, 0x100, 4, 2}});
  CHECK(host.loaded_pixels.at(0) ==
        std::vector<std::byte>(16, std::byte{0x33}));
  CHECK(state.load_phase == 4);
  CHECK(LoadStep(state, fixture.tables, host));
  CHECK(state.load_phase == 0);
  CHECK((host.releases == 1 && !host.HoldsImages()));
}

TEST_CASE("LoadClearResultsStep loads the background the rank names",
          "[ending][ending-results-credits]") {
  ResultsFixture fixture;
  fixture.tables.ranks[2].background = RankScreenId(9);
  fixture.tables.ranks[3].background = RankScreenId(9);
  FakeResultsHost host;
  for (const std::uint32_t rank : {2U, 3U}) {
    Ending::ResultsState state{.load_phase = 2};
    CHECK_FALSE(Ending::LoadClearResultsStep(state, {.rank = rank},
                                             fixture.tables, host));
  }
  CHECK(host.loads ==
        std::vector<std::string>{RankScreenId(9), RankScreenId(9)});
}

TEST_CASE("LoadClearResultsStep refuses a rank past the ranks",
          "[ending][ending-results-credits]") {
  const ResultsFixture fixture;
  const ChannelWarnings warnings("ending");
  FakeResultsHost host;
  Ending::ResultsState state{.load_phase = 2};
  CHECK_FALSE(
      Ending::LoadClearResultsStep(state, {.rank = 16}, fixture.tables, host));
  CHECK(state.load_phase == 4);
  CHECK(host.loads.empty());
  Ending::ResultsState upload{.load_phase = 3, .rank = 16};
  CHECK_FALSE(LoadStep(upload, fixture.tables, host));
  CHECK((upload.load_phase == 4 && host.loaded_areas.empty()));
  CHECK(warnings.messages ==
        std::vector<std::string>{"Rank screen 16 refused: there are 16 ranks"});
}

TEST_CASE(
    "LoadClearResultsStep refuses images of the wrong shape and skips "
    "missing ones",
    "[ending][ending-results-credits]") {
  const ResultsFixture fixture;
  const ChannelWarnings warnings("ending");
  FakeResultsHost host;
  const auto ids = AtlasPageIds();
  host.store.insert_or_assign(ids.at(0), AtlasPage(1, 4));
  NativeImage indexed8 = AtlasPage(1);
  indexed8.depth = ImageDepth::kIndexed8;
  host.store.insert_or_assign(ids.at(2), indexed8);
  host.store.insert_or_assign(RankScreenId(4), AtlasPage(1));
  Ending::ResultsState state;
  CHECK_FALSE(LoadStep(state, fixture.tables, host));
  CHECK_FALSE(LoadStep(state, fixture.tables, host));
  CHECK_FALSE(
      Ending::LoadClearResultsStep(state, {.rank = 4}, fixture.tables, host));
  CHECK_FALSE(LoadStep(state, fixture.tables, host));
  CHECK(host.loaded_areas ==
        std::vector<Render::ScreenRect>{{832, 256, 64, 255}});
  CHECK(warnings.messages ==
        std::vector<std::string>{
            "Results atlas palette refused: the page has 64 colors; the atlas "
            "palette has 128",
            "Results atlas page 2 refused: it is 8-bit and 256x256; a page is "
            "4-bit, 256 pixels wide and at least 255 high",
            "Rank screen image.results.rank-screen-04 refused: it is 4-bit "
            "and 256x256; a rank screen is 16-bit and at most 1024x256"});
  CHECK(LoadStep(state, fixture.tables, host));
}

TEST_CASE(
    "ShowClearResults loads the screens and draws until a button fades "
    "it out",
    "[ending][ending-results-credits]") {
  const ResultsFixture fixture;
  FakeResultsHost host;
  StoreAtlas(host);
  host.store.insert_or_assign(RankScreenId(15), RankScreen(1, 1, 0x8000));
  host.buttons = 1;
  Ending::ResultsState state;
  Ending::ShowClearResults(state, {.rank = 15}, fixture.tables, host);
  CHECK(host.calls.front() == "display on");
  std::vector<std::string> loads = AtlasPageIds();
  loads.emplace_back("image.results.rank-screen-15");
  CHECK((host.loads == loads && host.loaded_areas.size() == 5));
  CHECK((host.releases == 2 && !host.HoldsImages()));
  CHECK((host.presented_frames == 14 && host.controller_updates == 14 &&
         host.tick_waits == 9));
  CHECK(std::ranges::all_of(host.drawn_slots,
                            [](int slot) { return slot == 0x7FF; }));
  CHECK((state.is_leaving && state.animation_frame == 8));
}

namespace {
constexpr std::size_t kTimDataOffset = 20;
constexpr std::size_t kTimBlockHeaderBytes = 12;
constexpr std::size_t kAtlasTimStride = 0x8220;
constexpr std::size_t kAtlasClutBytes = 512;
constexpr std::size_t kAtlasPaletteBytes = std::size_t{0x80} * 2;
constexpr std::size_t kRankScreenBytes = std::size_t{320} * 224 * 2;

std::vector<std::byte> DiscBytes(const std::filesystem::path& path,
                                 std::size_t offset, std::size_t size) {
  std::ifstream file(path, std::ios::binary);
  file.seekg(static_cast<std::streamoff>(offset));
  std::vector<char> chars(size);
  file.read(chars.data(), static_cast<std::streamsize>(size));
  CHECK(static_cast<std::size_t>(file.gcount()) == size);
  const auto bytes = std::as_bytes(std::span(chars));
  return {bytes.begin(), bytes.end()};
}

// The uploads the disc build made from END.DIS and ENDSCR<rank>.DIS: each
// atlas page's first 255 rows, the first 128 colors of page 0's CLUT with the
// first two cleared, and the whole rank screen.
std::vector<std::vector<std::byte>> DiscUploads(
    const std::filesystem::path& root, std::uint32_t rank) {
  const std::filesystem::path end = root / "disc" / "SMALL" / "END.DIS";
  std::vector<std::byte> palette =
      DiscBytes(end, kTimDataOffset, kAtlasPaletteBytes);
  std::fill_n(palette.begin(), 4, std::byte{0});
  std::vector<std::vector<std::byte>> uploads;
  for (std::size_t page = 0; page < 3; ++page) {
    uploads.push_back(DiscBytes(end,
                                (page * kAtlasTimStride) + kTimDataOffset +
                                    kAtlasClutBytes + kTimBlockHeaderBytes,
                                kAtlasUploadBytes));
    if (page == 0) uploads.push_back(palette);
  }
  const auto screen = std::format("ENDSCR{:02}.DIS", rank);
  uploads.push_back(DiscBytes(root / "disc" / "SMALL" / screen, kTimDataOffset,
                              kRankScreenBytes));
  return uploads;
}

void StoreExtractedResultsImages(FakeResultsHost& host,
                                 const VS::Content::DataStore& store) {
  const auto* manifest = store.Conversions();
  REQUIRE(manifest != nullptr);
  for (const auto& identity : VS::Content::ResultsImages()) {
    INFO(identity.id);
    auto document = VS::Content::LoadConvertedImageById(store.Root(), *manifest,
                                                        identity.id);
    if (!document) FAIL(document.error());
    host.store.insert_or_assign(identity.id, std::move(document->image));
  }
}

// Steps a fresh results load of `rank` until it finishes, at most 8 steps.
int LoadRank(FakeResultsHost& host, const Ending::ResultsTables& tables,
             std::uint32_t rank) {
  host.loaded_areas.clear();
  host.loaded_pixels.clear();
  Ending::ResultsState state;
  int steps = 1;
  while (!Ending::LoadClearResultsStep(state, {.rank = rank}, tables, host) &&
         steps < 8) {
    ++steps;
  }
  return steps;
}

// The screen tables of the store's results catalog and field locations.
Ending::ResultsTables StoreResultsTables(const VS::Content::DataStore& store) {
  const auto* catalog = store.EndingResults();
  REQUIRE(catalog != nullptr);
  const auto* locations = store.FieldLocations();
  REQUIRE(locations != nullptr);
  return Ending::ResultsTablesFrom(*catalog, locations->Countable());
}

// Loading `rank` uploads the disc build's atlas and rank screen words.
void CheckExtractedRankUpload(FakeResultsHost& host,
                              const Ending::ResultsTables& tables,
                              const std::filesystem::path& root,
                              std::uint32_t rank) {
  INFO(rank);
  std::vector<Render::ScreenRect> areas = AtlasAreas();
  areas.push_back({0, 0x100, 320, 224});
  CHECK(LoadRank(host, tables, rank) == 5);
  CHECK(host.loaded_areas == areas);
  CHECK(host.loaded_pixels == DiscUploads(root, rank));
  CHECK_FALSE(host.HoldsImages());
}
}  // namespace

TEST_CASE("LoadClearResultsStep uploads the extracted results images",
          "[ending][ending-results-credits][extract]") {
  VS::Content::DataStore::ScopedOverride restore;
  if (!VS::Content::DataStore::OpenShared("Native\\data")) {
    SKIP("Extracted Native/data is unavailable");
  }
  const auto* store = VS::Content::DataStore::Get();
  REQUIRE(store != nullptr);
  const auto tables = StoreResultsTables(*store);
  REQUIRE(tables.ranks.size() == VS::Content::kResultsRankScreenCount);
  const ChannelWarnings warnings("ending");
  FakeResultsHost host;
  StoreExtractedResultsImages(host, *store);
  for (std::uint32_t rank = 0; rank < VS::Content::kResultsRankScreenCount;
       ++rank) {
    CheckExtractedRankUpload(host, tables, store->Root(), rank);
  }
  CHECK(warnings.messages.empty());
}

TEST_CASE("DrawClearResults plays the rank reveal sounds at frame 0xD0",
          "[ending][ending-results-credits]") {
  const ResultsFixture fixture;
  FakeResultsHost host;
  Ending::ResultsState state{.rank = 3, .animation_frame = 0xD0};
  CHECK_FALSE(Ending::DrawClearResults(state, fixture.tables, host));
  CHECK(host.played == std::vector<int>{0x77, 0x78});
  CHECK(host.textured_quads.size() == 5);
  // Congratulations, the counted score and map completion, and the heading;
  // the rank label starts on the next frame.
  CHECK(RegionsDrawn(host) == std::vector<int>{22, 23,  0x12, 0x1A, 0,    0,
                                               0,  0xA, 0,    0,    0,    0xA,
                                               0,  0,   0,    0x14, 0x15, 0x1A,
                                               0,  0,   0,    0x13, 12});
  CHECK(state.animation_frame == 0xD1);
}

TEST_CASE("DrawClearResults holds its frame and starts leaving on a button",
          "[ending][ending-results-credits]") {
  const ResultsFixture fixture;
  FakeResultsHost host;
  Ending::ResultsState state{.animation_frame = 0x1005};
  CHECK_FALSE(Ending::DrawClearResults(state, fixture.tables, host));
  CHECK(state.animation_frame == 0x1001);
  CHECK_FALSE(state.is_leaving);
  host.buttons = 1;
  CHECK_FALSE(Ending::DrawClearResults(state, fixture.tables, host));
  CHECK(state.is_leaving);
  CHECK(state.animation_frame == 1);
  CHECK(host.played.empty());
}

TEST_CASE("DrawClearResults fades every part out after the button press",
          "[ending][ending-results-credits]") {
  const ResultsFixture fixture;
  FakeResultsHost host;
  Ending::ResultsState state{.rank = 2,
                             .final_score = 123,
                             .map_completion = 45,
                             .animation_frame = 4,
                             .is_leaving = true};
  CHECK_FALSE(Ending::DrawClearResults(state, fixture.tables, host));
  CHECK(host.textured_quads.size() == 5);
  CHECK(host.textured_quads[0].brightness == 8);
  // Congratulations (2), score (14), map completion (6), heading (1) and the
  // rank label (2).
  CHECK(host.quads.size() == 25);
  CHECK(state.animation_frame == 5);
  host.quads.clear();
  state.animation_frame = 8;
  CHECK(Ending::DrawClearResults(state, fixture.tables, host));
  CHECK(host.quads.empty());
  CHECK(state.animation_frame == 8);
}

TEST_CASE("DrawRankBackground draws five panels lit by the clamped fade",
          "[ending][ending-results-credits]") {
  EndingDisplayRecorder<Ending::DisplayHost> host;
  Ending::DrawRankBackground(10, host);
  REQUIRE(host.textured_quads.size() == 5);
  CHECK(host.textured_quads[0].texture_page == (16 | 0x180));
  CHECK(host.textured_quads[4] ==
        Ending::TexturedQuadDraw{
            .ordering_slot = 0x7FE,
            .corners = {{{256, 8}, {320, 8}, {256, 232}, {320, 232}}},
            .texels = {{{0, 0}, {64, 0}, {0, 224}, {64, 224}}},
            .texture_page = 20 | 0x180,
            .brightness = 20});
  host.textured_quads.clear();
  Ending::DrawRankBackground(100, host);
  CHECK(host.textured_quads.at(0).brightness == 128);
  host.textured_quads.clear();
  Ending::DrawRankBackground(0, host);
  Ending::DrawRankBackground(-3, host);
  CHECK(host.textured_quads.empty());
}

TEST_CASE("DrawCongratulations centres its two regions on the origin",
          "[ending][ending-results-credits]") {
  const ResultsFixture fixture;
  FakeResultsHost host;
  Ending::DrawCongratulations({0xA0, 0x28}, 64, fixture.tables, host);
  CHECK(RegionsDrawn(host) == std::vector<int>{22, 23});
  CHECK(QuadLefts(host) == std::vector<int>{152, 160});
  CHECK(QuadTops(host) == std::vector<int>{0x28, 0x28});
  CHECK(host.quads.at(0).left_color == Render::QuadColor{200, 10, 10});
  // Both regions meet in the middle color (issue #259).
  CHECK(host.quads.at(0).right_color == Render::QuadColor{10, 200, 10});
  CHECK(host.quads.at(1).left_color == Render::QuadColor{10, 200, 10});
  CHECK(host.quads.at(1).right_color == Render::QuadColor{10, 10, 200});
  host.quads.clear();
  Ending::DrawCongratulations({0xA0, 0x28}, 8, fixture.tables, host);
  CHECK(host.quads.at(0).left_color == Render::QuadColor{192, 192, 192});
  host.quads.clear();
  Ending::DrawCongratulations({0xA0, 0x28}, 0, fixture.tables, host);
  CHECK(host.quads.empty());
}

TEST_CASE("DrawScore lays out the label, digits, separators and unit",
          "[ending][ending-results-credits]") {
  const ResultsFixture fixture;
  FakeResultsHost host;
  const Ending::ResultsState state{.final_score = 123456789};
  Ending::DrawScore(kScoreOrigin, 64, state, fixture.tables, host);
  CHECK(RegionsDrawn(host) == std::vector<int>{0x12, 0x1A, 1, 2, 3, 0xA, 4, 5,
                                               6, 0xA, 7, 8, 9, 0x14});
  CHECK(QuadLefts(host) == std::vector<int>{85, 94, 103, 115, 127, 139, 148,
                                            160, 172, 184, 193, 205, 217, 229});
  CHECK(QuadTops(host) == std::vector<int>{80, 87, 83, 83, 83, 94, 83, 83, 83,
                                           94, 83, 83, 83, 88});
  CHECK(host.quads.at(0).left_color == Render::QuadColor{200, 10, 10});
  host.quads.clear();
  Ending::DrawScore(kScoreOrigin, 4, state, fixture.tables, host);
  CHECK(host.quads.at(0).left_color == Render::QuadColor{100, 5, 5});
  CHECK(host.quads.at(0).clut == 0x213);
  host.quads.clear();
  Ending::DrawScore(kScoreOrigin, 0, state, fixture.tables, host);
  CHECK(host.quads.empty());
}

TEST_CASE("DrawMapCompletion lays out three digits and the percent sign",
          "[ending][ending-results-credits]") {
  const ResultsFixture fixture;
  FakeResultsHost host;
  Ending::ResultsState state{.map_completion = 42};
  Ending::DrawMapCompletion(kMapOrigin, 64, state, fixture.tables, host);
  CHECK(RegionsDrawn(host) == std::vector<int>{0x15, 0x1A, 0, 4, 2, 0x13});
  CHECK(QuadLefts(host) == std::vector<int>{129, 136, 145, 157, 169, 181});
  CHECK(QuadTops(host) == std::vector<int>{102, 109, 105, 105, 105, 110});
  CHECK(host.quads.at(0).left_color == Render::QuadColor{10, 10, 200});
  host.quads.clear();
  state.map_completion = 100;
  Ending::DrawMapCompletion(kMapOrigin, 64, state, fixture.tables, host);
  CHECK(RegionsDrawn(host) == std::vector<int>{0x15, 0x1A, 1, 0, 0, 0x13});
  host.quads.clear();
  Ending::DrawMapCompletion(kMapOrigin, -1, state, fixture.tables, host);
  CHECK(host.quads.empty());
}

TEST_CASE("DrawCountingScore counts toward the final score with its sounds",
          "[ending][ending-results-credits]") {
  const ResultsFixture fixture;
  FakeResultsHost host;
  Ending::ResultsState state{.final_score = 3200};
  const auto draw = [&](int frame) {
    Ending::DrawCountingScore(kScoreOrigin, frame, state, fixture.tables, host);
  };
  draw(31);
  CHECK((host.played.empty() && state.displayed_score == 0));
  draw(32);
  draw(33);
  CHECK(state.displayed_score == 100);
  draw(63);
  CHECK(state.displayed_score == 3100);
  draw(64);
  draw(90);
  draw(91);
  CHECK(state.displayed_score == 3200);
  CHECK(host.played == std::vector<int>{0x72, 0x72, 0x73});
  CHECK(host.stopped == std::vector<int>{0x72});
  CHECK_FALSE(state.is_score_incrementing);
}

TEST_CASE("DrawCountingScore wipes the number in from the left",
          "[ending][ending-results-credits]") {
  const ResultsFixture fixture;
  FakeResultsHost host;
  Ending::ResultsState state;
  Ending::DrawCountingScore(kScoreOrigin, 1, state, fixture.tables, host);
  // The wipe edge is 8 pixels right of the origin: the label and colon are
  // whole, digits short of the edge are feathered strips.
  CHECK(QuadLefts(host) ==
        std::vector<int>{85, 94, 103, 115, 127, 139, 148, 160});
  CHECK(host.quads.back().left_color == Render::QuadColor{1, 25, 1});
  CHECK(host.quads.back().clut == 0x201);
  CHECK(host.played.empty());
  host.quads.clear();
  Ending::DrawCountingScore(kScoreOrigin, 0, state, fixture.tables, host);
  CHECK(host.quads.empty());
}

TEST_CASE("DrawCountingMapCompletion steps a small completion each frame",
          "[ending][ending-results-credits]") {
  const ResultsFixture fixture;
  FakeResultsHost host;
  Ending::ResultsState state{.map_completion = 3};
  for (int frame = 32; frame < 40; ++frame) {
    Ending::DrawCountingMapCompletion(kMapOrigin, frame, state, fixture.tables,
                                      host);
  }
  CHECK(state.displayed_map_completion == 3);
  CHECK(host.played == std::vector<int>{0x72, 0x73});
  CHECK(host.stopped == std::vector<int>{0x72});
  CHECK(RegionsDrawn(host).back() == 0x13);
}

TEST_CASE("DrawCountingMapCompletion scales a large completion by the fade",
          "[ending][ending-results-credits]") {
  const ResultsFixture fixture;
  FakeResultsHost host;
  Ending::ResultsState state{.map_completion = 64};
  const auto draw = [&](int frame) {
    Ending::DrawCountingMapCompletion(kMapOrigin, frame, state, fixture.tables,
                                      host);
  };
  draw(48);
  CHECK(state.displayed_map_completion == 32);
  draw(64);
  CHECK(state.displayed_map_completion == 64);
  draw(70);
  CHECK(host.played == std::vector<int>{0x72, 0x73});
  Ending::ResultsState empty;
  draw(0);
  Ending::DrawCountingMapCompletion(kMapOrigin, 64, empty, fixture.tables,
                                    host);
  CHECK(empty.displayed_map_completion == 0);
  CHECK(host.played.size() == 2);
}

TEST_CASE("DrawRiskbreakerRankHeading centres the heading by its width",
          "[ending][ending-results-credits]") {
  const ResultsFixture fixture;
  FakeResultsHost host;
  Ending::DrawRiskbreakerRankHeading({0xA0, 0x8A}, 64, fixture.tables, host);
  CHECK(RegionsDrawn(host) == std::vector<int>{12});
  CHECK(QuadLefts(host) == std::vector<int>{140});
  CHECK(QuadTops(host) == std::vector<int>{0x8A});
  CHECK(host.quads.at(0).left_color == Render::QuadColor{10, 200, 10});
  host.quads.clear();
  Ending::DrawRiskbreakerRankHeading({0xA0, 0x8A}, 0, fixture.tables, host);
  CHECK(host.quads.empty());
}

TEST_CASE("DrawRiskbreakerRank centres the rank's label regions",
          "[ending][ending-results-credits]") {
  const ResultsFixture fixture;
  FakeResultsHost host;
  const Ending::ResultsState state{.rank = 5};
  Ending::DrawRiskbreakerRank({0xA0, 0x9A}, 64, state, fixture.tables, host);
  CHECK(RegionsDrawn(host) == std::vector<int>{5, 6});
  CHECK(QuadLefts(host) == std::vector<int>{154, 160});
  CHECK(QuadTops(host) == std::vector<int>{0x9A, 0x9A});
  CHECK(host.quads.at(0).left_color == Render::QuadColor{10, 10, 200});
  host.quads.clear();
  Ending::DrawRiskbreakerRank({0xA0, 0x9A}, 0, state, fixture.tables, host);
  CHECK(host.quads.empty());
}

TEST_CASE(
    "DrawRiskbreakerRank refuses a rank past the table and draws every "
    "word",
    "[ending][ending-results-credits]") {
  const ChannelWarnings warnings("ending");
  ResultsFixture fixture;
  fixture.tables.ranks[1].words = {fixture.atlas[1], fixture.atlas[2],
                                   fixture.atlas[3], fixture.atlas[4]};
  FakeResultsHost host;
  Ending::ResultsState state{.rank = 16};
  Ending::DrawRiskbreakerRank({0xA0, 0x9A}, 64, state, fixture.tables, host);
  CHECK(host.quads.empty());
  state.rank = 1;
  Ending::DrawRiskbreakerRank({0xA0, 0x9A}, 64, state, fixture.tables, host);
  // Widths 7, 8, 9 and 10 make 34, so the title starts 17 left of 0xA0.
  CHECK(RegionsDrawn(host) == std::vector<int>{1, 2, 3, 4});
  CHECK(QuadLefts(host) == std::vector<int>{143, 150, 158, 167});
  CHECK(warnings.messages ==
        std::vector<std::string>{"Rank 16 title refused: there are 16 ranks"});
}

namespace {
// Sixteen ranks that need every ranked title, a four-word rank that needs one
// and shows the fallback's rank screen, then the fallback.
VS::Content::EndingResultsCatalog AuthoredResults() {
  auto authored = VS::test_support::SampleEndingResults();
  auto fallback = authored.ranks.back();
  fallback.check_order = 200;
  const std::size_t grand = authored.regions.size() - 3;
  authored.ranks.clear();
  for (std::uint8_t rung = 0; rung < VS::Content::kRankedTitleCount; ++rung) {
    authored.ranks.push_back(
        {.id = std::format("riskbreaker-rank.rung-{}", rung),
         .check_order = 10U + rung,
         .minimum_titles = VS::Content::kRankedTitleCount,
         .minimum_score = 0,
         .background = rung,
         .label = std::format("Rung {}", rung),
         .words = {grand}});
  }
  authored.ranks.push_back({.id = "riskbreaker-rank.test-four",
                            .check_order = 100,
                            .minimum_titles = 1,
                            .minimum_score = 0,
                            .background = fallback.background,
                            .label = "Test Four",
                            .words = {grand, grand + 1, grand + 2, grand}});
  authored.ranks.push_back(fallback);
  return authored;
}

// AuthoredResults() formatted as its four tables and parsed back.
VS::Content::EndingResultsCatalog ParsedAuthoredResults() {
  const auto authored = AuthoredResults();
  const std::string regions = VS::Content::FormatResultsRegions(authored);
  const std::string ranks = VS::Content::FormatRiskbreakerRanks(authored);
  const std::string words = VS::Content::FormatRiskbreakerRankWords(authored);
  const std::string colors = VS::Content::FormatResultsColors(authored);
  auto parsed = VS::Content::ParseEndingResultsCatalog(
      {.regions = regions, .ranks = ranks, .words = words, .colors = colors});
  REQUIRE(parsed);
  if (!parsed) return {};
  return std::move(*parsed);
}

// The screen tables of the parsed authored catalog: eighteen ranks.
Ending::ResultsTables AuthoredTables() {
  auto tables = Ending::ResultsTablesFrom(ParsedAuthoredResults(), {});
  REQUIRE(tables.ranks.size() == 18);
  return tables;
}
}  // namespace

TEST_CASE(
    "Authored results tables rank past sixteen ranks with longer titles and "
    "shared screens",
    "[ending][ending-results-credits][ending-results-catalog]") {
  CHECK(ParsedAuthoredResults() == AuthoredResults());
  const auto tables = AuthoredTables();
  FakeResultsHost host;
  for (const std::uint32_t rank : {16U, 17U}) {
    Ending::ResultsState load{.load_phase = 2};
    CHECK_FALSE(
        Ending::LoadClearResultsStep(load, {.rank = rank}, tables, host));
  }
  CHECK(host.loads ==
        std::vector<std::string>{RankScreenId(15), RankScreenId(15)});
}

TEST_CASE("Authored results tables rank a clear by its ranked titles only",
          "[ending][ending-results-credits][ending-results-catalog]") {
  const auto tables = AuthoredTables();
  Ending::ScoreRecord score;
  Ending::ResultsState state;
  score.titles = 0x8000U;
  Ending::DetermineRiskbreakerRank(state, score, tables);
  CHECK(state.rank == 16);
  score.titles = 0xFFFFU;
  Ending::DetermineRiskbreakerRank(state, score, tables);
  CHECK(state.rank == 0);
  // Only bits 0-15 are ranked titles.
  score.titles = 0x10000U;
  Ending::DetermineRiskbreakerRank(state, score, tables);
  CHECK(state.rank == 17);
}

TEST_CASE("Authored results tables centre a four-word rank title",
          "[ending][ending-results-credits][ending-results-catalog]") {
  const auto tables = AuthoredTables();
  FakeResultsHost host;
  const Ending::ResultsState shown{.rank = 16};
  Ending::DrawRiskbreakerRank({0xA0, 0x9A}, 64, shown, tables, host);
  // Widths 40, 48, 36 and 40 make 164, so the title starts 82 left of 0xA0.
  CHECK(QuadLefts(host) == std::vector<int>{78, 118, 166, 202});
  std::vector<std::pair<int, int>> texels;
  std::ranges::transform(host.quads, std::back_inserter(texels),
                         [](const Render::RegionQuad& quad) {
                           return std::pair<int, int>{quad.u_left, quad.v_top};
                         });
  CHECK(texels ==
        std::vector<std::pair<int, int>>{{0, 0}, {40, 0}, {0, 16}, {0, 0}});
}

namespace {
// Saves the records LiveCommitClearProgress reads and writes, clears them and
// restores them afterwards, with the sample results catalog as the store.
class LiveClearRecords {
 public:
  LiveClearRecords() {
    VS::State::scoreData = {};
    VS::State::stateFlags = {};
    VS::State::playTime = {};
    VS::State::roomVisitProgress = {};
    VS::State::savedEntryDoor = {};
    VS::Input::LiveSettings() = {};
    std::ranges::fill(VS::Battle::actionDefinitions, ActionDefinition{});
  }
  LiveClearRecords(const LiveClearRecords&) = delete;
  LiveClearRecords& operator=(const LiveClearRecords&) = delete;
  LiveClearRecords(LiveClearRecords&&) = delete;
  LiveClearRecords& operator=(LiveClearRecords&&) = delete;
  ~LiveClearRecords() {
    VS::State::scoreData = score_;
    VS::State::stateFlags = flags_;
    VS::State::playTime = play_time_;
    VS::State::roomVisitProgress = rooms_;
    VS::State::savedEntryDoor = door_;
    VS::Input::LiveSettings() = settings_;
    std::ranges::copy(actions_, std::begin(VS::Battle::actionDefinitions));
  }

 private:
  VS::test_support::EndingResultsRoot store_;
  VS::State::ScoreData score_ = VS::State::scoreData;
  VS::State::StateFlags flags_ = VS::State::stateFlags;
  VS::State::PlayTime play_time_ = VS::State::playTime;
  VS::State::RoomVisitFlags rooms_ = VS::State::roomVisitProgress;
  VS::Field::MpdDoorRecord door_ = VS::State::savedEntryDoor;
  VS::Input::Settings settings_ = VS::Input::LiveSettings();
  decltype(VS::Battle::actionDefinitions) actions_ =
      VS::Battle::actionDefinitions;
};

// A 2:05 clear on the second difficulty with magic used, Asura defeated, one
// chest opened and two of four visited rooms countable: the sample field
// locations count locations 0 and 1 only.
void SetUpLiveClear() {
  VS::State::playTime.hours = 2;
  VS::State::playTime.minutes = 5;
  VS::State::StateFlags& flags = VS::State::stateFlags;
  flags.clear_count = 4;
  flags.difficulty = 1;
  flags.magic_used = 1;
  flags.asura_defeated = 1;
  flags.chests_opened[0] = 1;
  VS::State::roomVisitProgress.room_flags[0] = 0xF;
  VS::State::savedEntryDoor.destination_zone_id = 9;
}

std::optional<Ending::ClearResults> CommitLiveClear() {
  SetUpLiveClear();
  return VS::Ending::LiveCommitClearProgress();
}

// Collects the errors logged on the ending channel while it lives.
struct EndingErrors {
  std::vector<std::string> messages;
  VS::Core::LogObserver saved;

  EndingErrors()
      : saved(
            VS::Core::SetLogObserver([this](const VS::Core::LogRecord& record) {
              if (record.channel == "ending" &&
                  record.level == VS::Core::LogLevel::Error) {
                messages.emplace_back(record.message);
              }
            })) {}
  EndingErrors(const EndingErrors&) = delete;
  EndingErrors& operator=(const EndingErrors&) = delete;
  EndingErrors(EndingErrors&&) = delete;
  EndingErrors& operator=(EndingErrors&&) = delete;
  ~EndingErrors() { VS::Core::SetLogObserver(std::move(saved)); }
};
}  // namespace

TEST_CASE("LiveCommitClearProgress records the clear in the game's score",
          "[ending][ending-results-credits]") {
  const LiveClearRecords records;
  const auto results = CommitLiveClear();
  REQUIRE(results.has_value());
  const VS::State::ScoreData& score = VS::State::scoreData;
  CHECK(score.completion_time_minutes == 125);
  CHECK(score.clear_count == 4);
  // Under ten hours (1), Asura (9), never saved (16) and no battle abilities or
  // break arts (18, 19); magic was used.
  CHECK(static_cast<std::uint32_t>(score.titles) == 0xD0202U);
  CHECK(score.map_completion == 2);
  CHECK(score.opened_chest_count == 1);
  if (!results) return;
  CHECK(results->clear_count == 5);
  // Both of the sample catalog's two countable rooms: 2 * 100 / 2.
  CHECK(results->map_completion == 100);
}

TEST_CASE("LiveCommitClearProgress resets the game's playthrough records",
          "[ending][ending-results-credits]") {
  const LiveClearRecords records;
  REQUIRE(CommitLiveClear().has_value());
  const VS::State::StateFlags& flags = VS::State::stateFlags;
  CHECK(flags.clear_count == 5);
  CHECK((flags.difficulty == 1 && flags.normal_mode_cleared == 1));
  CHECK((flags.magic_used == 0 && flags.asura_defeated == 0));
  CHECK(flags.chests_opened[0] == 0);
  CHECK(VS::State::roomVisitProgress.room_flags[0] == 0);
  CHECK(VS::State::savedEntryDoor.destination_zone_id == 1);
  CHECK(VS::State::savedEntryDoor.destination_room_id == 0);
}

TEST_CASE("LiveCommitClearProgress commits a repeated clear from the last one",
          "[ending][ending-results-credits]") {
  const LiveClearRecords records;
  REQUIRE(CommitLiveClear().has_value());
  const auto again = VS::Ending::LiveCommitClearProgress();
  REQUIRE(again.has_value());
  CHECK(VS::State::stateFlags.clear_count == 6);
  const VS::State::ScoreData& score = VS::State::scoreData;
  // The same 2:05 is not a faster clear, so the record keeps the first one.
  CHECK((score.completion_time_minutes == 125 && score.clear_count == 4));
  // The reset playthrough used no magic: the no-magic title (17) joins.
  CHECK(static_cast<std::uint32_t>(score.titles) == 0xF0202U);
  if (!again) return;
  CHECK(again->clear_count == 6);
}

TEST_CASE("LiveCommitClearProgress refuses records a clear cannot keep",
          "[ending][ending-results-credits]") {
  const LiveClearRecords records;
  const EndingErrors errors;
  SetUpLiveClear();
  VS::State::stateFlags.difficulty = 2;
  CHECK_FALSE(VS::Ending::LiveCommitClearProgress().has_value());
  CHECK(errors.messages ==
        std::vector<std::string>{"Clear refused: the difficulty 2 and "
                                 "normal-mode clear 0 are not flags"});
  const VS::State::StateFlags& flags = VS::State::stateFlags;
  CHECK((flags.clear_count == 4 && flags.difficulty == 2));
  CHECK((flags.magic_used == 1 && flags.asura_defeated == 1));
  CHECK(flags.chests_opened[0] == 1);
  const VS::State::ScoreData& score = VS::State::scoreData;
  CHECK((score.titles == 0 && score.clear_count == 0));
  CHECK(score.completion_time_minutes == 0);
  CHECK(VS::State::roomVisitProgress.room_flags[0] == 0xF);
  CHECK(VS::State::savedEntryDoor.destination_zone_id == 9);
}

TEST_CASE("LiveCommitClearProgress refuses a clear without a results catalog",
          "[ending][ending-results-credits]") {
  const LiveClearRecords records;
  const EndingErrors errors;
  SetUpLiveClear();
  {
    const VS::Content::DataStore::ScopedOverride no_store;
    CHECK_FALSE(VS::Ending::LiveCommitClearProgress().has_value());
  }
  {
    const VS::test_support::ScratchDataRoot bare("test-ending-results");
    bare.Write(VS::Content::DataStore::ManifestName, "lba\tsize\tform\tpath\n");
    bare.Open();
    CHECK_FALSE(VS::Ending::LiveCommitClearProgress().has_value());
  }
  const std::string refusal =
      "Clear refused: no ending results catalog is loaded (run VS.Extract "
      "ending-results <datadir>)";
  CHECK(errors.messages == std::vector<std::string>{refusal, refusal});
  CHECK(VS::State::stateFlags.clear_count == 4);
  CHECK(VS::State::scoreData.clear_count == 0);
  CHECK(VS::State::roomVisitProgress.room_flags[0] == 0xF);
}

TEST_CASE("LiveCommitClearProgress ranks the clear by the open catalog",
          "[ending][ending-results-credits]") {
  const LiveClearRecords records;
  {
    // Two ranked titles (1 and 9) fall short of the sample's first rank.
    const auto results = CommitLiveClear();
    REQUIRE(results.has_value());
    if (results) CHECK(results->rank == 1);
  }
  VS::test_support::EndingResultsRoot edited;
  edited.catalog.ranks[0].minimum_titles = 2;
  edited.catalog.ranks[0].minimum_score = 0;
  edited.Publish();
  VS::State::scoreData = {};
  VS::State::stateFlags = {};
  VS::State::roomVisitProgress = {};
  const auto results = CommitLiveClear();
  REQUIRE(results.has_value());
  if (results) CHECK(results->rank == 0);
}

TEST_CASE("Promoted clear results functions leave no module address bindings",
          "[ending][ending-results-credits]") {
  // No module image stores these ENDING.PRG addresses, so their entries are
  // retired with the generated code.
  constexpr auto kAddresses = std::to_array<unsigned>(
      {0x8006B760, 0x8006B910, 0x8006B9FC, 0x8006BD78, 0x8006BE04, 0x8006C214,
       0x8006C3CC, 0x8006C514, 0x8006C5C8, 0x8006C744, 0x8006C9A8, 0x8006CAF4,
       0x8006CD38, 0x8006CD94, 0x8006DFD0, 0x8006E074});
  const auto symbols = VS::Content::ModuleSymbols();
  for (const unsigned address : kAddresses) {
    CHECK(VS::Content::ResolveModuleAddress(symbols, "ENDING/ENDING.PRG",
                                            address) == nullptr);
  }
}
