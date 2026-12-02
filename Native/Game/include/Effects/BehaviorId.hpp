#pragma once

namespace VS::Effects {
struct EffectBehavior;

// decomp: effectExec (src/BATTLE/BATTLE.PRG/battleEffect.h:37): a renderer,
// given its slot, a command and the command's parameters.
//
// The renderer a slot runs: an entry of the effect behavior catalog
// (Effects/Behaviors.hpp), which binds a template to its overlay's data. The
// default id names no behavior; RunBehavior refuses it.
class BehaviorId {
 public:
  constexpr BehaviorId() = default;

  [[nodiscard]] static constexpr BehaviorId Of(
      const EffectBehavior& behavior) noexcept {
    return BehaviorId{&behavior};
  }

  [[nodiscard]] constexpr bool Valid() const noexcept {
    return behavior_ != nullptr;
  }
  [[nodiscard]] constexpr const EffectBehavior* Behavior() const noexcept {
    return behavior_;
  }

  friend constexpr bool operator==(BehaviorId, BehaviorId) = default;

 private:
  constexpr explicit BehaviorId(const EffectBehavior* behavior) noexcept
      : behavior_(behavior) {}

  const EffectBehavior* behavior_ = nullptr;
};
}  // namespace VS::Effects
