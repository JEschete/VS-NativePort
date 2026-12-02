#pragma once

#include <cstdint>
#include <span>

#include "Effects/Templates/RingCore.hpp"
#include "Effects/Templates/RingsLive.hpp"

namespace VS::Effects {
struct LiveRendererSlot;
}  // namespace VS::Effects

// Checked binding for the independent closed repeating-ring overlays
// (RepeatingRings.cpp). Missing current definition/curve/transform state
// refuses the tick, never supplies a zero curve. A create requires an empty
// slot; stop/expiry leave freeing to the renderer-chain owner. Texture refusal
// retains the existing no-quad tick contract, including child emission and
// lifetime advancement. The ring itself runs through RunRingBehavior, which
// preserves the current package, transform, animation, primitive-buffer and
// slot-runtime ownership bindings.
namespace VS::Effects::Templates {
// Runs `command` of `instance` with the overlay's palette once the package
// binds what it reads; false once the ring has finished or was refused.
[[nodiscard]] bool RunRepeatingRingBehavior(
    LiveRendererSlot& slot, RingCommand command, std::int32_t packed,
    std::span<const RingPaletteEntry> palette, RingInstance instance);
}  // namespace VS::Effects::Templates
