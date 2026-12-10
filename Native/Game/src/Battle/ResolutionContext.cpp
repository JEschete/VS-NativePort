#include "Battle/ResolutionContext.hpp"

#include <algorithm>
#include <cstddef>
#include <memory>

#include "Battle/Ai/FrameUpdateLive.hpp"
#include "Battle/Damage.hpp"

namespace VS::Battle {
const Actor* ResolutionContext::ActorAt(int slot) const {
  if (frame != nullptr) return Ai::ResolveLiveFramePlanningActor(*frame, slot);
  return slot >= 0 && static_cast<std::size_t>(slot) < actors.size()
             ? actors[static_cast<std::size_t>(slot)]
             : nullptr;
}

ActorStats* ResolutionContext::StatsAt(int slot) {
  const auto* actor = ActorAt(slot);
  return actor != nullptr ? BindStats(actor->stats) : nullptr;
}

ActorStats* ResolutionContext::BindStats(ActorStats* source) {
  if (source == nullptr || !preview) return source;
  // Slots can alias a stats owner, and callbacks can replace a slot's owner.
  const auto found = std::ranges::find_if(
      owned_stats,
      [source](const auto& owner) { return owner->source == source; });
  if (found != owned_stats.end()) return &(*found)->stats;
  return &owned_stats
              .emplace_back(
                  std::make_unique<ResolutionStatsOwner>(source, *source))
              ->stats;
}
}  // namespace VS::Battle
