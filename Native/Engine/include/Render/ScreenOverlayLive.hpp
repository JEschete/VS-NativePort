#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstdint>

#include "Core/Math/Records.hpp"
#include "Render/ScreenOverlay.hpp"

namespace VS::Render {
struct FramebufferEffectTranslation;
}  // namespace VS::Render

// Live overlay state, paired strip plans and the Field transition globals.
namespace VS::Render {
void DrawLiveScreenTransition();
void ResetLiveFramebufferEffect();
// Start-up, over a fresh heap: forgets the old workspace.
void InitializeLiveFramebufferEffect();
// Only after the old frame producer has stopped, before its heap is replaced.
// Submitted commands are synchronous; abandon unsubmitted frame bindings and
// free the effect workspace. Refusal preserves both owner and bindings.
[[nodiscard]] bool AbandonLiveFrameBeforeHeapReset();
void DrawLiveFramebufferEffect();
void SetLiveFramebufferEffectEnabled(int enabled);
void SetLiveFramebufferEffectRotation(int roll_angle);
void SetLiveFramebufferEffectScale(
    const VS::Render::FramebufferEffectTranslation* scale);
void SetLiveFramebufferEffectTint(const VS::Core::Math::CVECTOR* tint);
void SetLiveFramebufferEffectOffset(
    const VS::Render::FramebufferEffectTranslation* offset);
void SetLiveFramebufferEffectBlendMode(int blend_mode);
void SetLiveFramebufferEffectDepth(std::uint32_t ordering_depth);
void SetLiveFramebufferPreviousFrame(int use_previous_frame);
// Writes x, the x scale again as y (the original quirk) and 0.
void ReadLiveFramebufferEffectScale(
    VS::Render::FramebufferEffectTranslation* output);
// Writes r, g and b; cd is left as it was.
void ReadLiveFramebufferEffectTint(VS::Core::Math::CVECTOR* output);
// Writes x and y; the two reserved words are left as they were.
void ReadLiveFramebufferEffectOffset(
    VS::Render::FramebufferEffectTranslation* output);

// True while the effect is starting or drawing (GameLoop.cpp's frame wait).
[[nodiscard]] bool IsLiveFramebufferEffectShowing() noexcept;
[[nodiscard]] const FramebufferEffect& LiveFramebufferEffect() noexcept;
[[nodiscard]] bool HasLiveFramebufferEffectWorkspace() noexcept;
// Null records, invalid frame boundaries and unavailable storage since
// start-up.
[[nodiscard]] std::uint64_t RefusedLiveScreenOverlayCount() noexcept;
}  // namespace VS::Render
