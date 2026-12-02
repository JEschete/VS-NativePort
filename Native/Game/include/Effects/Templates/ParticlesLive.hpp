#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstdint>

#include "Effects/Templates/ParticleCore.hpp"

namespace VS::Effects {
struct LiveRendererSlot;
}  // namespace VS::Effects

// Live binding for the particle-set dispatch instances (ParticleDispatch.cpp).
// RunParticleSetBehavior runs one command of an overlay's instance (the
// behavior catalog, Behaviors.hpp, binds each overlay) and binds the slot
// state and its control points, the current effect package and instance, the
// emitter scratch block, the overlay's emission cursor, the GTE, the BIOS
// generator, the high-end heap, the texture animation and the frame's ordering
// table and primitive buffer to ParticleSetHost. Definitions, transforms and
// curves are read only within the current package's recorded extents
// (PackageExtents.hpp); a set whose data the package lacks is refused with a
// diagnostic instead of indexing past it.
namespace VS::Effects::Templates {
using ParticleInstance = bool (*)(ParticleCommand, std::int32_t,
                                  ParticleSetHost&);

// Runs `command` of `instance` over the slot's particle set; false once the
// set has finished.
[[nodiscard]] bool RunParticleSetBehavior(LiveRendererSlot& slot,
                                          ParticleCommand command,
                                          std::int32_t packed,
                                          ParticleInstance instance);
}  // namespace VS::Effects::Templates
