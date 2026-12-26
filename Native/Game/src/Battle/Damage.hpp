#pragma once
// The battle actor slots and the damage calculation's tables and results:
// the blade PP bonuses, the stat calculators, the
// critical hit flag. Damage.cpp defines them;
// the module image fills the tables at start-up.

#include <array>
#include <cstddef>
#include <cstdint>

#include "Battle/ResolutionContext.hpp"
#include "Battle/StatValues.hpp"
#include "Content/ActionCatalog.hpp"

namespace VS::Battle {

struct Actor;

struct HitResult;

using StatCalculator = StatValue (*)(const VS::Content::ActionRule*, HitResult*,
                                     HitResult*, int, int, ResolutionContext&);

inline constexpr std::size_t kBladeCategoryCount = 12;
inline constexpr std::size_t kStatCalculatorCount = 27;
inline constexpr std::size_t kBattleActorSlotCount = 42;

// decomp: D_800E82F4 (src/BATTLE/BATTLE.PRG/146C.c:299)
extern std::array<std::uint16_t, kBladeCategoryCount> bladePpDamageBonuses;
// decomp: _statCalculators, upstream statCalculators
// (src/BATTLE/BATTLE.PRG/146C.c:303)
extern std::array<StatCalculator, kStatCalculatorCount> statCalculators;
// decomp: vs_battle_actors (src/BATTLE/BATTLE.PRG/actor.h:172)
extern std::array<VS::Battle::Actor*, kBattleActorSlotCount> actors;
// decomp: D_800F1A0C (src/BATTLE/BATTLE.PRG/146C.c:341)
extern std::int32_t criticalHitOccurred;

}  // namespace VS::Battle
