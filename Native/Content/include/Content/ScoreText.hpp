#pragma once

#include <array>
#include <cstddef>
#include <expected>
#include <string>
#include <string_view>

#include "Content/NativeText.hpp"

namespace VS::Content {
struct RiskbreakerRank;
inline constexpr std::string_view kRankTextPrefix{
    "{font:base}{glyph-cost:0}",
};
inline constexpr auto kScoreRankIds = std::to_array<std::string_view>({
    "text.riskbreaker-rank.grand-master-breaker",
    "text.riskbreaker-rank.grand-paladin",
    "text.riskbreaker-rank.radiant-knight",
    "text.riskbreaker-rank.raging-berserker",
    "text.riskbreaker-rank.dragon-slayer",
    "text.riskbreaker-rank.courageous-adventurer",
    "text.riskbreaker-rank.master-gladiator",
    "text.riskbreaker-rank.blade-master",
    "text.riskbreaker-rank.mystic-wanderer",
    "text.riskbreaker-rank.paladin",
    "text.riskbreaker-rank.spectrebane",
    "text.riskbreaker-rank.destroyer",
    "text.riskbreaker-rank.berserker",
    "text.riskbreaker-rank.daredevil",
    "text.riskbreaker-rank.gladiator",
    "text.riskbreaker-rank.normal-agent",
});
[[nodiscard]] std::expected<NativeText, std::string> ResolveScoreRank(
    const RiskbreakerRank& rank, const NativeTextCatalog* catalog);

struct ScoreLabel {
  std::string_view name;
  std::string_view help;
};

// Bit order: Score::AwardTitles, ReadLiveTitleConditions and the ending's
// clear bonuses. Weapon classes 1..9 precede bare hands (class zero).
inline constexpr auto kScoreTitles = std::to_array<ScoreLabel>({
    {"text.score.title.clear", "text.score.title.clear.help"},
    {"text.score.title.under-ten-hours",
     "text.score.title.under-ten-hours.help"},
    {"text.score.title.chests", "text.score.title.chests.help"},
    {"text.score.title.map", "text.score.title.map.help"},
    {"text.score.title.damascus-golem", "text.score.title.damascus-golem.help"},
    {"text.score.title.damascus-crab", "text.score.title.damascus-crab.help"},
    {"text.score.title.ravana", "text.score.title.ravana.help"},
    {"text.score.title.dragon-zombie", "text.score.title.dragon-zombie.help"},
    {"text.score.title.death-and-ogre-zombie",
     "text.score.title.death-and-ogre-zombie.help"},
    {"text.score.title.asura", "text.score.title.asura.help"},
    {"text.score.title.all-trials", "text.score.title.all-trials.help"},
    {"text.score.title.chain", "text.score.title.chain.help"},
    {"text.score.title.gold-key", "text.score.title.gold-key.help"},
    {"text.score.title.chest-key", "text.score.title.chest-key.help"},
    {"text.score.title.all-break-arts", "text.score.title.all-break-arts.help"},
    {"text.score.title.all-battle-abilities",
     "text.score.title.all-battle-abilities.help"},
    {"text.score.title.no-saves", "text.score.title.no-saves.help"},
    {"text.score.title.no-magic", "text.score.title.no-magic.help"},
    {"text.score.title.no-battle-abilities",
     "text.score.title.no-battle-abilities.help"},
    {"text.score.title.no-break-arts", "text.score.title.no-break-arts.help"},
    {"text.score.title.all-enemy-classes",
     "text.score.title.all-enemy-classes.help"},
    {"text.score.title.all-weapons", "text.score.title.all-weapons.help"},
    {"text.score.title.dagger", "text.score.title.dagger.help"},
    {"text.score.title.sword", "text.score.title.sword.help"},
    {"text.score.title.great-sword", "text.score.title.great-sword.help"},
    {"text.score.title.axe-mace", "text.score.title.axe-mace.help"},
    {"text.score.title.great-axe", "text.score.title.great-axe.help"},
    {"text.score.title.staff", "text.score.title.staff.help"},
    {"text.score.title.heavy-mace", "text.score.title.heavy-mace.help"},
    {"text.score.title.polearm", "text.score.title.polearm.help"},
    {"text.score.title.crossbow", "text.score.title.crossbow.help"},
    {"text.score.title.bare-hands", "text.score.title.bare-hands.help"},
});

// FormatStatistic selects current/best values, then kills and attacks.
inline constexpr auto kScoreStatistics = std::to_array<ScoreLabel>({
    {"text.score.stat.clears", "text.score.stat.clears.help"},
    {"text.score.stat.fastest-clear", "text.score.stat.fastest-clear.help"},
    {"text.score.stat.chests", "text.score.stat.chests.help"},
    {"text.score.stat.best-chests", "text.score.stat.best-chests.help"},
    {"text.score.stat.map", "text.score.stat.map.help"},
    {"text.score.stat.best-map", "text.score.stat.best-map.help"},
    {"text.score.stat.longest-chain", "text.score.stat.longest-chain.help"},
    {"text.score.stat.human-kills", "text.score.stat.human-kills.help"},
    {"text.score.stat.beast-kills", "text.score.stat.beast-kills.help"},
    {"text.score.stat.undead-kills", "text.score.stat.undead-kills.help"},
    {"text.score.stat.phantom-kills", "text.score.stat.phantom-kills.help"},
    {"text.score.stat.dragon-kills", "text.score.stat.dragon-kills.help"},
    {"text.score.stat.evil-kills", "text.score.stat.evil-kills.help"},
    {"text.score.stat.dagger", "text.score.stat.dagger.help"},
    {"text.score.stat.sword", "text.score.stat.sword.help"},
    {"text.score.stat.great-sword", "text.score.stat.great-sword.help"},
    {"text.score.stat.axe-mace", "text.score.stat.axe-mace.help"},
    {"text.score.stat.great-axe", "text.score.stat.great-axe.help"},
    {"text.score.stat.staff", "text.score.stat.staff.help"},
    {"text.score.stat.heavy-mace", "text.score.stat.heavy-mace.help"},
    {"text.score.stat.polearm", "text.score.stat.polearm.help"},
    {"text.score.stat.crossbow", "text.score.stat.crossbow.help"},
    {"text.score.stat.bare-hands", "text.score.stat.bare-hands.help"},
});

// The records in CreateTimeTrialRows use StringTables' time_attacks order.
inline constexpr auto kScoreTrials = std::to_array<ScoreLabel>({
    {"text.score.trial.minotaur", "text.score.trial.minotaur.help"},
    {"text.score.trial.dragon", "text.score.trial.dragon.help"},
    {"text.score.trial.earth-dragon", "text.score.trial.earth-dragon.help"},
    {"text.score.trial.snow-dragon", "text.score.trial.snow-dragon.help"},
    {"text.score.trial.damascus-golem", "text.score.trial.damascus-golem.help"},
    {"text.score.trial.damascus-crab", "text.score.trial.damascus-crab.help"},
    {"text.score.trial.death-and-ogre-zombie",
     "text.score.trial.death-and-ogre-zombie.help"},
    {"text.score.trial.asura", "text.score.trial.asura.help"},
});

inline constexpr ScoreLabel kLockedTitle{
    "text.score.locked.title",
    "text.score.locked.title.help",
};
inline constexpr ScoreLabel kMissingTrial{
    "text.score.locked.trial",
    "text.score.locked.trial.help",
};
inline constexpr auto kScoreMissing = std::to_array<std::string_view>({
    kLockedTitle.name,
    kLockedTitle.help,
    "text.score.locked.enemy.help",
    "text.score.locked.enemy",
    kMissingTrial.name,
    kMissingTrial.help,
});
}  // namespace VS::Content
