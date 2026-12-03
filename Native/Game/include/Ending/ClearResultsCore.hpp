// Hand-maintained (tools/port/owned.csv).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/EndingResultsCatalog.hpp"
#include "Content/FieldLocationCatalog.hpp"
#include "Content/NativeImage.hpp"
#include "Ending/DisplayHost.hpp"
#include "Render/TextureRegionDraw.hpp"

// ENDING.PRG's clear results: the progress a cleared game commits (titles,
// best time, the reset playthrough flags), the score and Riskbreaker rank, and
// the congratulations screen that counts them up. ResolveClear decides the
// whole clear from a typed progress record before anything is written; the
// results screen only presents the ClearResults it returns. The ranks, regions
// and colors are the results catalog's (Content/EndingResultsCatalog.hpp);
// EndingLive.cpp captures the game's records, applies the outcome and binds
// the catalog and the field's countable rooms.
namespace VS::Ending {
inline constexpr std::size_t kRoomFlagWords = 16;
inline constexpr std::size_t kChestCount = 64;
inline constexpr std::size_t kBossTrialCount = 8;
inline constexpr std::size_t kBossTitleCount = 6;
inline constexpr std::size_t kEnemyClassCount = 6;
inline constexpr std::size_t kWeaponCategoryCount = 10;
inline constexpr std::size_t kActionCount = 256;
// A boss time trial's first record holds this time until it is set.
inline constexpr std::uint32_t kUnsetTrialTime = 0x800000;
inline constexpr std::uint32_t kMaximumScore = 999999999;
inline constexpr std::uint8_t kClearCountLimit = 99;

struct PlayTimeRecord {
  std::int8_t hours = 0;
  std::int8_t minutes = 0;
};

// The VS::State::ScoreData fields the ending reads or writes.
struct ScoreRecord {
  std::uint32_t titles = 0;
  std::array<std::uint16_t, kEnemyClassCount> enemy_kills{};
  std::array<std::uint16_t, kWeaponCategoryCount> weapon_attacks{};
  // Each boss's first time-trial record.
  std::array<std::uint32_t, kBossTrialCount> boss_trial_times{};
  std::uint16_t max_chain = 0;
  std::uint32_t clear_count = 0;
  std::uint32_t completion_time_minutes = 0;
  std::uint32_t map_completion = 0;
  std::uint32_t opened_chest_count = 0;
  std::uint32_t streak_score = 0;
  std::uint32_t misc_score = 0;
};

// The VS::State::StateFlags fields the ending reads or writes.
struct PlaythroughFlags {
  std::uint8_t clear_count = 0;
  std::uint8_t difficulty = 0;
  std::uint8_t normal_mode_cleared = 0;
  bool magic_used = false;
  bool battle_abilities_used = false;
  bool break_arts_used = false;
  // Damascus Golem, Damascus Crab, Ravana, Dragon Zombie, Death and Ogre
  // Zombie, Asura.
  std::array<bool, kBossTitleCount> bosses_defeated{};
  bool gold_key_obtained = false;
  bool chest_key_obtained = false;
  std::array<std::uint8_t, kChestCount> chests_opened{};
};

struct ClearProgress {
  PlayTimeRecord play_time{};
  ScoreRecord score{};
  PlaythroughFlags flags{};
  std::array<std::uint32_t, kRoomFlagWords> visited_rooms{};
  std::array<bool, kActionCount> unlocked_actions{};
  std::uint16_t save_count = 0;
  std::uint8_t entry_zone = 0;
  std::uint8_t entry_room = 0;
};

// What the results screen shows for a committed clear: the clear count after
// the clear, the score, the map completion percentage and the Riskbreaker
// rank.
struct ClearResults {
  int clear_count = 0;
  std::uint32_t final_score = 0;
  int map_completion = 0;
  std::uint32_t rank = 0;

  bool operator==(const ClearResults&) const = default;
};

// A resolved clear: the progress the game keeps afterwards and its results.
struct ClearOutcome {
  ClearProgress progress{};
  ClearResults results{};
};

// The results screen's load phase, score, rank and count-up animation.
struct ResultsState {
  int load_phase = 0;
  std::uint32_t rank = 0;
  int clear_count = 0;
  std::uint32_t final_score = 0;
  int map_completion = 0;
  std::uint32_t displayed_map_completion = 0;
  std::int32_t displayed_score = 0;
  int animation_frame = 0;
  bool is_leaving = false;
  bool is_score_incrementing = false;
  bool is_map_completion_incrementing = false;
};

using RegionColorPair = std::array<Render::RegionColor, 2>;

// Each draw's colors; the draws set the left color's step to their fade. The
// mission-complete heading blends left to middle, then middle to right.
inline constexpr std::size_t kMissionCompleteColors = 3;
struct ResultsTints {
  std::array<Render::RegionColor, kMissionCompleteColors> congratulations{};
  RegionColorPair score{};
  RegionColorPair counting_score{};
  RegionColorPair map_completion{};
  RegionColorPair counting_map_completion{};
  RegionColorPair rank_heading{};
  RegionColorPair rank_label{};
};

// The regions the screen draws in fixed roles, placed on the atlas pages the
// screen uploads.
struct ResultsGlyphs {
  std::array<Render::TextureRegion, Content::kResultsDigitCount> digits{};
  Render::TextureRegion thousands_separator{};
  Render::TextureRegion colon{};
  Render::TextureRegion score_label{};
  Render::TextureRegion score_unit{};
  Render::TextureRegion map_label{};
  Render::TextureRegion percent_sign{};
  Render::TextureRegion rank_heading{};
  std::array<Render::TextureRegion, 2> mission_complete{};
};

// A Riskbreaker rank: the minimums that award it, its title's words in
// reading order and the results image drawn behind it.
struct ResultsRank {
  int minimum_titles = 0;
  std::uint32_t minimum_score = 0;
  std::vector<Render::TextureRegion> words;
  std::string background;
};

struct ResultsTables {
  // The field locations map completion counts (Content::FieldLocationCatalog).
  Content::CountableRooms countable_rooms{};
  ResultsGlyphs glyphs{};
  // In check order; ClearResults::rank indexes them.
  std::vector<ResultsRank> ranks;
  ResultsTints tints{};
};

// The screen's tables from the results catalog, with each region placed on
// the atlas page the screen uploads it to and the tints' steps 0.
[[nodiscard]] ResultsTables ResultsTablesFrom(
    const Content::EndingResultsCatalog& catalog,
    const Content::CountableRooms& countable_rooms);

// The results screen's display, its atlas quads (RegionQuadTarget::Draw), its
// sounds and its images (Content/ResultImages.hpp).
class ResultsHost : public DisplayHost, public Render::RegionQuadTarget {
 public:
  virtual void PlaySound(int sound) = 0;
  virtual void StopSound(int sound) = 0;
  // Loads the native image `id` and keeps it until ReleaseResultsImages. A
  // host that cannot load it logs why; ResultsImage is then null.
  virtual void LoadResultsImage(std::string_view id) = 0;
  // The loaded image `id`; null when it is not loaded.
  [[nodiscard]] virtual const Content::NativeImage* ResultsImage(
      std::string_view id) const = 0;
  virtual void ReleaseResultsImages() = 0;
};

// Checks the progress and tables a clear needs, then commits the clear to a
// copy of the progress (UpdateClearProgress) and scores it. The error names
// the refused record; nothing is committed then.
[[nodiscard]] std::expected<ClearOutcome, std::string> ResolveClear(
    const ClearProgress& progress, const ResultsTables& tables);
// Records the clear's time, titles and exploration, then resets the
// playthrough: the room visits and every flag but the clear count, difficulty
// and normal-mode clear. The caller resets the records the progress does not
// hold the same way.
void CommitClearProgress(ClearProgress& progress,
                         const Content::CountableRooms& countable_rooms);
void UpdateClearProgress(ClearProgress& progress,
                         const Content::CountableRooms& countable_rooms);
void AwardClearTitles(ClearProgress& progress,
                      const Content::CountableRooms& countable_rooms);
void ShowClearResults(ResultsState& state, const ClearResults& results,
                      const ResultsTables& tables, ResultsHost& host);
// One step of the atlas and rank-screen loads; true once both are uploaded.
// Each load completes in its step, so the five steps take five frames.
bool LoadClearResultsStep(ResultsState& state, const ClearResults& results,
                          const ResultsTables& tables, ResultsHost& host);
// One frame of the screen; true once it has faded out after a button press.
bool DrawClearResults(ResultsState& state, const ResultsTables& tables,
                      ResultsHost& host);
void DrawRankBackground(int fade_frame, DisplayHost& host);
void DrawCongratulations(ScreenPoint origin, int fade_frame,
                         const ResultsTables& tables, ResultsHost& host);
void DrawScore(ScreenPoint origin, int fade_frame, const ResultsState& state,
               const ResultsTables& tables, ResultsHost& host);
void DrawCountingScore(ScreenPoint origin, int animation_frame,
                       ResultsState& state, const ResultsTables& tables,
                       ResultsHost& host);
void DrawMapCompletion(ScreenPoint origin, int fade_frame,
                       const ResultsState& state, const ResultsTables& tables,
                       ResultsHost& host);
void DrawCountingMapCompletion(ScreenPoint origin, int fade_frame,
                               ResultsState& state, const ResultsTables& tables,
                               ResultsHost& host);
void DrawRiskbreakerRankHeading(ScreenPoint origin, int timer,
                                const ResultsTables& tables, ResultsHost& host);
void DrawRiskbreakerRank(ScreenPoint origin, int timer,
                         const ResultsState& state, const ResultsTables& tables,
                         ResultsHost& host);
// The first rank, in check order, whose minimums the clear meets; the rank
// stays as it was when it meets none.
void DetermineRiskbreakerRank(ResultsState& state, const ScoreRecord& score,
                              const ResultsTables& tables);
void CalculateClearScore(ResultsState& state, const ScoreRecord& score);
}  // namespace VS::Ending
