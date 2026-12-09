// Hand-maintained (tools/port/owned.csv).
// Binds the typed score screen policies (ScoreRank.cpp) to the live globals
// the generated MENU9.PRG functions used.
#include "Menu/Score/ScoreRankLive.hpp"

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <span>

#include "Battle/Action.hpp"
#include "Battle/ActionTable.hpp"
#include "Battle/StatusEffects.hpp"
#include "Content/DataStore.hpp"
#include "Content/EndingResultsCatalog.hpp"
#include "Core/Log.hpp"
#include "Core/Memory/WordCopyLive.hpp"
#include "Field/LocationCatalogLive.hpp"
#include "Input/ControllerLiveState.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Score/GazetteTerminal.hpp"
#include "Menu/Score/Records.hpp"
#include "Menu/Score/ScoreRank.hpp"
#include "Menu/Score/ScoreScreen.hpp"
#include "Render/Render.hpp"
#include "State/Progress.hpp"
#include "State/StateFlags.hpp"

namespace VS::Menu::Score {
namespace {
static_assert(std::size(VS::Battle::actionDefinitions) >= kTitleActionCount);
static_assert(std::size(VS::State::roomVisitProgress.room_flags) ==
              kRoomFlagWords);
static_assert(std::size(VS::State::stateFlags.chests_opened) ==
              kChestFlagCount);
static_assert(std::size(VS::State::scoreData.enemy_kills) ==
              kScoreEnemyClassCount);
static_assert(std::size(VS::State::scoreData.weapon_attacks) ==
              kScoreWeaponClassCount);
static_assert(std::size(VS::State::scoreData.boss_time_trial_scores) ==
              kBossTrialCount);

constexpr const char* kChannel = "menu.score";
constexpr std::size_t kBestTrialRank = 0;
constexpr unsigned kTrialRoundShift = 24;
constexpr unsigned kTrialDifficultyShift = 31;

std::uint32_t BestTrialWord(std::size_t boss) {
  // The original reads each boss's rank 0 record as a word (lw, then masks the
  // 24-bit time).
  const VS::State::TrialScore& score =
      VS::State::scoreData.boss_time_trial_scores[boss][kBestTrialRank];
  return static_cast<std::uint32_t>(score.time) |
         (static_cast<std::uint32_t>(score.round) << kTrialRoundShift) |
         (static_cast<std::uint32_t>(score.difficulty)
          << kTrialDifficultyShift);
}

bool IsSet(std::uint8_t flag) { return flag != 0; }

class LiveProgressHost final : public ProgressHost {
 public:
  LiveProgressHost() = default;
  explicit LiveProgressHost(GazetteState& menu) : menu_(&menu) {}

  void ResetScreen() override {
    if (menu_ != nullptr) {
      menu_->phase = GazettePhase::kInitialize;
      menu_->hide_ui = 0;
      return;
    }
    ScoreScreen().menu_state = 0;
    ScoreScreen().hide_ui = 0;
  }
  void ClearCursorMemory() override {
    Core::Memory::ZeroLiveAlignedWords(
        &VS::Battle::menu9CursorMemory,
        static_cast<std::int32_t>(sizeof VS::Battle::menu9CursorMemory));
  }
  void BackupCamera() override {
    VS::Render::FrameScratch* scratch = &VS::Render::FrameScratchpad();
    auto& screen = ScoreScreen();
    Core::Memory::CopyLiveAlignedWords(&screen.camera_position_backup,
                                       &scratch->camera.position,
                                       sizeof screen.camera_position_backup);
    Core::Memory::CopyLiveAlignedWords(&screen.camera_angles_backup,
                                       &scratch->camera.angles.vx,
                                       sizeof screen.camera_angles_backup);
  }

 private:
  GazetteState* menu_ = nullptr;
};

ProgressWorld ReadLiveProgressWorld() {
  ProgressWorld world;
  for (std::size_t i = 0; i < kRoomFlagWords; ++i) {
    world.room_flags.at(i) =
        static_cast<std::uint32_t>(VS::State::roomVisitProgress.room_flags[i]);
  }
  world.countable_rooms = VS::Field::LiveCountableRooms();
  world.ranks = LiveRiskbreakerRanks();
  for (std::size_t i = 0; i < kChestFlagCount; ++i) {
    world.chests_opened.at(i) =
        static_cast<std::uint8_t>(VS::State::stateFlags.chests_opened[i]);
  }
  world.clear_count =
      static_cast<std::uint8_t>(VS::State::stateFlags.clear_count);
  world.cursor_memory = IsSet(VS::Input::settings.cursor_memory);
  world.conditions = ReadLiveTitleConditions();
  world.record = ReadLiveScoreRecord();
  return world;
}

void RunLiveProgress(LiveProgressHost& host) {
  ProgressWorld world = ReadLiveProgressWorld();
  const ScoreScreenProgress progress = CalculateProgress(world, host);

  VS::State::roomVisitProgress.room_flags[1] =
      static_cast<int>(world.room_flags[1]);
  auto& screen = ScoreScreen();
  screen.map_completion = progress.map_completion;
  screen.opened_chest_count = progress.opened_chest_count;
  screen.clear_count = progress.clear_count;
  VS::State::scoreData.map_completion = world.record.map_completion;
  VS::State::scoreData.opened_chest_count = world.record.opened_chest_count;
  VS::State::scoreData.titles = static_cast<int>(world.record.titles);
  screen.score = progress.score;
  if (progress.rank.has_value()) {
    screen.character_rank = *progress.rank;
  }
}
}  // namespace

const Content::EndingResultsCatalog* LiveEndingResults() {
  const auto* store = Content::DataStore::Get();
  const auto* catalog = store != nullptr ? store->EndingResults() : nullptr;
  if (catalog == nullptr) {
    static bool warned = false;
    if (!warned) {
      warned = true;
      VS::Core::LogWarn(kChannel,
                        "no ending results catalog is loaded (run VS.Extract "
                        "ending-results <datadir>); no Riskbreaker rank is "
                        "awarded or drawn");
    }
  }
  return catalog;
}

std::span<const Content::RiskbreakerRank> LiveRiskbreakerRanks() {
  const auto* catalog = LiveEndingResults();
  if (catalog == nullptr) return {};
  return catalog->ranks;
}

std::optional<std::size_t> LiveRiskbreakerRankLabel(std::size_t rank) {
  const auto ranks = LiveRiskbreakerRanks();
  if (rank >= ranks.size()) return std::nullopt;
  return RiskbreakerRankLabel(ranks[rank].id);
}

ScoreRecord ReadLiveScoreRecord() {
  const VS::State::ScoreData& data = VS::State::scoreData;
  ScoreRecord record;
  record.titles = static_cast<std::uint32_t>(data.titles);
  for (std::size_t i = 0; i < kScoreEnemyClassCount; ++i) {
    record.enemy_kills.at(i) = data.enemy_kills[i];
  }
  for (std::size_t i = 0; i < kScoreWeaponClassCount; ++i) {
    record.weapon_attacks.at(i) = data.weapon_attacks[i];
  }
  for (std::size_t i = 0; i < kBossTrialCount; ++i) {
    record.boss_trial_words.at(i) = BestTrialWord(i);
  }
  record.max_chain = data.max_chain;
  record.completion_time_minutes = data.completion_time_minutes;
  record.map_completion = data.map_completion;
  record.opened_chest_count = data.opened_chest_count;
  record.streak_score = data.streak_score;
  record.misc_score = data.misc_score;
  return record;
}

TitleConditions ReadLiveTitleConditions() {
  const VS::State::StateFlags& flags = VS::State::stateFlags;
  TitleConditions conditions;
  conditions.bosses_defeated = {IsSet(flags.damascus_golem_defeated),
                                IsSet(flags.damascus_crab_defeated),
                                IsSet(flags.ravana_defeated),
                                IsSet(flags.dragon_zombie_defeated),
                                IsSet(flags.death_and_ogre_zombie_defeated),
                                IsSet(flags.asura_defeated)};
  conditions.gold_key = IsSet(flags.gold_key_obtained);
  conditions.chest_key = IsSet(flags.chest_key_obtained);
  for (std::size_t i = 0; i < kTitleActionCount; ++i) {
    conditions.actions_unlocked.at(i) =
        VS::Battle::actionDefinitions[i].unlocked != 0;
  }
  return conditions;
}

// decomp: MENU9.PRG setTitleFlags (src/MENU/MENU9.PRG/238.c:2665; was
// _setTitleFlags).
void AwardLiveTitles() {
  const std::uint32_t titles =
      AwardTitles(ReadLiveScoreRecord(), ScoreScreen().clear_count,
                  ReadLiveTitleConditions(), VS::Field::LiveCountableRooms());
  VS::State::scoreData.titles = static_cast<int>(titles);
}

// decomp: MENU9.PRG calculateScore (src/MENU/MENU9.PRG/238.c:2845; was
// _calculateScore).
void CalculateLiveScore() {
  ScoreScreen().score =
      CalculateScore(ReadLiveScoreRecord(), ScoreScreen().clear_count);
}

// decomp: MENU9.PRG determineCharacterRank (src/MENU/MENU9.PRG/238.c:2636; was
// _determineCharacterRank).
void DetermineLiveRiskbreakerRank() {
  const auto rank = DetermineRiskbreakerRank(
      LiveRiskbreakerRanks(),
      static_cast<std::uint32_t>(VS::State::scoreData.titles),
      ScoreScreen().score);
  if (rank.has_value()) {
    ScoreScreen().character_rank = *rank;
  }
}

// decomp: MENU9.PRG calculateProgress (src/MENU/MENU9.PRG/238.c:425; was
// _calculateProgress).
int CalculateLiveProgress() {
  LiveProgressHost host;
  RunLiveProgress(host);
  return 1;
}

int CalculateLiveProgressFor(GazetteState& menu) {
  LiveProgressHost host(menu);
  RunLiveProgress(host);
  return 1;
}
}  // namespace VS::Menu::Score
