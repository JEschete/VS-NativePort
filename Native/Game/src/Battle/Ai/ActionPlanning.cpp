#include "Battle/Ai/ActionPlanning.hpp"

#include <algorithm>

#include "Battle/StatusLifecycle.hpp"

namespace VS::Battle::Ai {
// decomp: D_80069BBC (D_80069BBC@BATTLE/BATTLE.PRG); contents: module image
// (ModuleData.cpp)
using TimerMasks = std::array<std::uint32_t, kTimedStatusFlagWords>;
constexpr TimerMasks kTimedStatusFlags = [] {
  static_assert(kTimedStatusFlagWords + 1 == kTimerStatuses.size());
  TimerMasks masks{};
  std::copy_n(kTimerStatuses.begin(), masks.size(), masks.begin());
  return masks;
}();
}  // namespace VS::Battle::Ai
