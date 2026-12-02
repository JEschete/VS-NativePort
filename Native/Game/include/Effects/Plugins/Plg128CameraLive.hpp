#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstdint>

#include "Effects/Plugins/Plg128Camera.hpp"

namespace VS::Effects {
struct LiveRendererSlot;
}  // namespace VS::Effects

// Live binding for PLG128's effect camera slot (Plg128Camera.hpp), the
// behavior catalog's PLG128.EffectCamera (Behaviors.hpp). It binds the slot
// state, the particle emitter scratch block, the current effect
// package and instance, the action request's origin, the high-end heap and the
// effect camera globals (CameraLiveState.hpp) to CameraEffectHost. Definitions
// and transforms are read only within the current package's recorded extents
// (PackageExtents.hpp) and the instance's transform table; a camera whose data
// is missing is stopped with a diagnostic instead of indexing past it.
namespace VS::Effects::Plg128 {
// decomp: PLG128.BIN vs_effect_bloodySin_5 (src/EFFECT/PLG128.BIN/F8.c:120; was
// func_800FDEC4).
[[nodiscard]] bool RunEffectCameraBehavior(LiveRendererSlot& slot,
                                           CameraCommand command,
                                           std::int32_t packed);
}  // namespace VS::Effects::Plg128
