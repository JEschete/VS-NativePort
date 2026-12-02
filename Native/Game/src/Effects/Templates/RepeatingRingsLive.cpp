#include "Effects/Templates/RepeatingRingsLive.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "Core/Log.hpp"
#include "Effects/Package.hpp"
#include "Effects/PackageExtents.hpp"
#include "Effects/Particles.hpp"
#include "Effects/Runtime.hpp"
#include "Effects/Templates/RingsLive.hpp"
#include "Effects/Templates/TemplateLiveState.hpp"
#include "Effects/TransformsLiveState.hpp"
#include "Legacy/Psx.hpp"

namespace VS::Effects::Templates {
namespace {
std::uint64_t refusedRings = 0;

[[nodiscard]] bool Refuse(std::string_view reason) {
  if (std::has_single_bit(++refusedRings)) {
    VS::Core::LogWarn("effects",
                      "closed repeating ring refused: {} ({} refusals)", reason,
                      refusedRings);
  }
  return false;
}

[[nodiscard]] bool BoundCurve(std::uint8_t curve, std::size_t count) {
  return curve == 0 ||
         (curve <= count && VS::Effects::package->curve_block != nullptr &&
          VS::Effects::package->curves[curve - 1] != nullptr &&
          VS::Effects::package->curve_block->Size(curve - 1) != 0);
}

[[nodiscard]] bool BoundTick(const LiveParticleDefinition& definition) {
  if (currentInstance == nullptr ||
      definition.transform_index >=
          std::span(currentInstance->transforms).size()) {
    return Refuse("missing current instance or unavailable transform");
  }
  const std::array curves{definition.inner_extent_curve,
                          definition.position_curve,
                          definition.extent_curve,
                          definition.force_curve,
                          definition.acceleration_curve,
                          definition.direction_curve,
                          definition.speed_curve,
                          definition.r_curve,
                          definition.g_curve,
                          definition.b_curve};
  const auto count = LiveEffectCurveCount();
  if (!std::ranges::all_of(curves, [count](std::uint8_t curve) {
        return BoundCurve(curve, count);
      })) {
    return Refuse("unbound or empty current-package curve");
  }
  return true;
}

[[nodiscard]] bool Ready(const LiveRendererSlot& slot, RingCommand command,
                         std::int32_t packed) {
  if (command == RingCommand::kStop) return true;
  const LiveRingState* state = slot.state.As<LiveRingState>();
  if (command == RingCommand::kCreate) {
    if (!slot.state.Empty()) {
      return Refuse("create requires an empty renderer slot");
    }
  } else if (state == nullptr) {
    return Refuse("tick or expire without a created state");
  }
  if (command == RingCommand::kExpire) return true;
  const auto index = command == RingCommand::kCreate
                         ? PlanRing(packed).definition_index
                         : state->effect;
  if (VS::Effects::package == nullptr ||
      VS::Effects::package->particle_definitions == nullptr ||
      index >= LiveParticleDefinitionCount()) {
    return Refuse("definition outside the current bound package");
  }
  return command != RingCommand::kTick ||
         BoundTick(
             VS::Effects::package->particle_definitions->Definitions()[index]);
}

}  // namespace

bool RunRepeatingRingBehavior(LiveRendererSlot& slot, RingCommand command,
                              std::int32_t packed,
                              std::span<const RingPaletteEntry> palette,
                              RingInstance instance) {
  if (!Ready(slot, command, packed)) return false;
  const bool alive = RunRingBehavior(slot, command, packed, palette, instance);
  if (command == RingCommand::kCreate && slot.state.Empty()) {
    return Refuse("state allocation did not create a ring");
  }
  return alive;
}
}  // namespace VS::Effects::Templates
