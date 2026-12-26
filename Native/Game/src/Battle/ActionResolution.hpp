#pragma once
// Action resolution's shared state: a hit's target word, the limb injury
// statuses and the action effect mediator table. ActionResolution.cpp defines
// the tables; the module image fills them at start-up.

#include <array>
#include <cstddef>
#include <cstdint>

#include "Battle/ResolutionContext.hpp"
#include "Content/ActionCatalog.hpp"

namespace VS::Battle {

struct HitResult;

// A position hit keeps the position's x and y in the four byte fields and its
// z and w in hp and mp. HP and MP are 32-bit (#593), so it keeps no PS1
// layout.
// decomp: func_8008631C_t2 (src/BATTLE/BATTLE.PRG/hitEntity.h:5-12)
struct HitTargetWord {
  std::uint8_t target_actor;
  std::int32_t target_limb;
  std::uint8_t hit_threshold;
  std::uint8_t impact_kind;
  std::int32_t hp;
  std::int32_t mp;
  friend bool operator==(const HitTargetWord&, const HitTargetWord&) = default;
};

// The table's entries return void, as upstream declares it, even where the
// decomp's handlers declare int; a promoted mediator must match this type.
using ActionEffectMediator = void (*)(const VS::Content::ActionRule*,
                                      HitResult*, HitResult*, int, int,
                                      ResolutionContext&);

inline constexpr std::size_t kLimbInjuryStatusBytes = 20;
inline constexpr std::size_t kActionEffectMediatorCount = 70;

// clang-format wraps these aliases inside the namespace, which cpplint
// reads as indentation.
// NOLINTBEGIN
using ActionEffectMediatorTable =
    std::array<ActionEffectMediator, kActionEffectMediatorCount>;
// NOLINTEND

// decomp: D_800E8200 (src/BATTLE/BATTLE.PRG/146C.c:297)
extern std::array<std::uint8_t, kLimbInjuryStatusBytes> limbInjuryStatusIds;
// decomp: _actionEffectMediators, upstream actionEffectMediators
// (src/BATTLE/BATTLE.PRG/146C.c:302)
extern ActionEffectMediatorTable actionEffectMediators;
}  // namespace VS::Battle
