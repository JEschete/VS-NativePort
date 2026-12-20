// Storage for the campaign progress records (Progress.hpp).
#include "State/Progress.hpp"

#include <functional>
#include <set>
#include <string>

namespace VS::State {
// decomp: vs_main_actionsLearned (vs_main_actionsLearned@SLUS_010.40)
std::uint8_t learnedActionFlags[kLearnedActionFlagBytes];
std::set<std::string, std::less<>> unlockedActionIds;

bool IsActionUnlocked(std::string_view identity) {
  return unlockedActionIds.contains(identity);
}

void SetActionUnlocked(std::string_view identity, bool unlocked) {
  if (unlocked) {
    unlockedActionIds.emplace(identity);
  } else {
    unlockedActionIds.erase(std::string(identity));
  }
}

void ClearActionUnlocks() { unlockedActionIds.clear(); }

// decomp: vs_main_mapStatus (vs_main_mapStatus@SLUS_010.40)
RoomVisitFlags roomVisitProgress;

// decomp: vs_main_scoredata (vs_main_scoredata@SLUS_010.40)
ScoreData scoreData;

// decomp: vs_main_artsStatus (vs_main_artsStatus@SLUS_010.40)
ArtsStatus artsStatus;
}  // namespace VS::State
