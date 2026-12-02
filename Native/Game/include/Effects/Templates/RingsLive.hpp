#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstdint>
#include <span>

#include "Effects/Templates/RingCore.hpp"

namespace VS::Effects {
struct LiveRendererSlot;
}  // namespace VS::Effects

// Live binding for the ring, closed-ring and tiled-ring template instances
// (Ring.cpp, ClosedRing.cpp, TiledRing.cpp). RunRingBehavior runs one command
// of an instance with its overlay's colour palette (the behavior catalog,
// Behaviors.hpp, binds each overlay) and binds the slot state, the current
// effect package and instance, the emitter scratch block, the GTE, the BIOS
// generator, the high-end heap and the frame's ordering table and primitive
// buffer to RingHost. Definitions, transforms and particle events are read
// only within the current package's recorded extents (PackageExtents.hpp); a
// ring whose data the package lacks is refused with a diagnostic instead of
// indexing past it.
namespace VS::Effects::Templates {
// A ring instance: an overlay's Ring, ClosedRing, TiledRing or repeating ring.
using RingInstance = bool (*)(RingCommand, std::int32_t,
                              std::span<const RingPaletteEntry>, RingHost&);

// Runs `command` of `instance` over the slot's ring state; false once the ring
// has finished.
[[nodiscard]] bool RunRingBehavior(LiveRendererSlot& slot, RingCommand command,
                                   std::int32_t packed,
                                   std::span<const RingPaletteEntry> palette,
                                   RingInstance instance);
}  // namespace VS::Effects::Templates
