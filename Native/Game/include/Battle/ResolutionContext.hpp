#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "Battle/Actor.hpp"
#include "Battle/StatFactors.hpp"

namespace VS::Battle {
namespace Ai {
struct FrameContext;
}

struct SelectedActionDefinitionInputs {
  std::uint8_t type{};
  std::uint32_t cost{};
};
struct ActionSelectionInputs {
  StatFactorHit previous{};
  StatFactorHit primary{};
  std::uint8_t primary_hp_effect{};
  std::uint8_t affinity{};
  std::optional<SelectedActionDefinitionInputs> definition{};
};

// Capture the selected definition only when valid: calculators that do not
// read its type or cost still accept an unused, out-of-range selected id.
struct ActionQueueInputs {
  std::uint32_t queue_index = 0;
  std::uint32_t chain_step = 0;
  std::optional<ActionSelectionInputs> selection{};
};

struct ResolutionStatsOwner {
  const ActorStats* source{};
  ActorStats stats{};
};

struct ResolutionContext {
  // decomp: D_800F1A00 (D_800F1A00@BATTLE/BATTLE.PRG)
  // decomp: D_800F1A00 (src/BATTLE/BATTLE.PRG/146C.c:338)
  std::uint32_t prerequisite{};
  // decomp: D_800F1A04 (D_800F1A04@BATTLE/BATTLE.PRG)
  // decomp: D_800F1A04 (src/BATTLE/BATTLE.PRG/146C.c:339)
  std::uint32_t previous{};
  // decomp: _lastValue (_lastValue@BATTLE/BATTLE.PRG)
  // decomp: _lastValue, upstream lastValue (src/BATTLE/BATTLE.PRG/146C.c:340)
  std::uint32_t last_value{};
  // decomp: _armorDpAdjustmentAmounts, upstream armorDpAdjustmentAmounts
  // (src/BATTLE/BATTLE.PRG/146C.c:342)
  // decomp: _armorDpAdjustmentAmounts
  // (_armorDpAdjustmentAmounts@BATTLE/BATTLE.PRG)
  std::vector<std::int32_t> limb_armor_dp_loss =
      std::vector<std::int32_t>(Items::kLimbCount);
  std::optional<ActionQueueInputs> action_queue{};
  const Ai::FrameContext* frame{};
  bool preview{};
  std::vector<std::unique_ptr<ResolutionStatsOwner>> owned_stats{};

  const ActionSelectionInputs* Selection() const {
    return action_queue && action_queue->selection ? &*action_queue->selection
                                                   : nullptr;
  }
  const Actor* ActorAt(int slot) const;
  ActorStats* StatsAt(int slot);
  ActorStats* BindStats(ActorStats* source);
};
}  // namespace VS::Battle
