#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <span>

#include "Render/FrameCapture.hpp"

namespace VS::Render {
struct FramebufferEffectFrame;

[[nodiscard]] bool SubmitFieldHistory(const FramebufferEffectFrame& frame);

// Capture from the selected scene depth through the end of the scene.
[[nodiscard]] bool SubmitFieldCapture(
    int depth, std::span<const CaptureComposite> composites);
}  // namespace VS::Render
