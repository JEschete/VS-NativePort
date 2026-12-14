#pragma once
// Hand-maintained (tools/port/owned.csv).

#include "Content/EffectPackage.hpp"
#include "Effects/Transforms.hpp"

// The runtime transform definitions of a converted effect package (#216):
// each typed block-10 transform (Content::EffectTransform) packed into the
// TransformDefinition the transform cores read, with the flag, mode, limit
// and shape bits where the package's 0x38-byte record holds them.
namespace VS::Effects {
// `transform` as the runtime definition: curve references stored plus one
// (0 none), the motion curve as it is, and each value masked to its field.
[[nodiscard]] TransformDefinition TransformDefinitionOf(
    const Content::EffectTransform& transform) noexcept;
}  // namespace VS::Effects
