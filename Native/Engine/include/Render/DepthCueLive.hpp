#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstdint>

#include "Core/Math/Records.hpp"
#include "Render/DepthCue.hpp"

// Live binding for depth cueing (DepthCue.cpp): the frame projection's cue and
// the frame far colour.
namespace VS::Render {
// The far colour DpqColor blends toward, as libgte SetFarColor left it in the
// GTE (each channel times 16). Black until a scene sets it.
[[nodiscard]] FarColor& LiveFarColor() noexcept;
// SetFarColor's call shape: each channel times 16, wrapping.
void SetLiveFarColor(std::int32_t red, std::int32_t green,
                     std::int32_t blue) noexcept;
// DpqColor's call shape; `output` may alias `color`.
void ApplyLiveDepthCueColor(const VS::Core::Math::CVECTOR* color,
                            VS::Core::Math::Word cue,
                            VS::Core::Math::CVECTOR* output);
void SetLiveFogNearDistance(VS::Core::Math::Word near_distance,
                            VS::Core::Math::Word projection_distance);
}  // namespace VS::Render
