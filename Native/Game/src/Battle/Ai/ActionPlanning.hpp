#pragma once
// The action planner's module data: the timed status flag table and the
// planner's capacities. Each plan's candidate passes, fallback candidates,
// exclusions, stats snapshot and result record live in its call-local
// PlanningWorkspace (PlanningWorkspaceLive.hpp). ActionPlanning.cpp defines
// the table.

#include <array>
#include <cstddef>
#include <cstdint>

namespace VS::Battle::Ai {

inline constexpr std::size_t kTimedStatusFlagWords = 344;
inline constexpr std::size_t kPassCandidates = 16;
inline constexpr std::size_t kCandidateExclusionBytes = 256;

// decomp: D_80069BBC (src/BATTLE/BATTLE.PRG/74088.c:103)
extern std::array<std::uint32_t, kTimedStatusFlagWords> kTimedStatusFlags;

}  // namespace VS::Battle::Ai
