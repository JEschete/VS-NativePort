// Hand-maintained (tools/port/owned.csv).
#include "Render/FrameCaptureLive.hpp"

#include <cstdint>

#include "Render/Display.hpp"
#include "Render/FieldTextLive.hpp"

namespace VS::Render {
namespace {
std::uint32_t* SceneEntry(int slot) {
  return LiveFrameOrderingEntry(LiveOrderingBase::kScene, slot);
}
}  // namespace

LiveFrameCaptureTarget::LiveFrameCaptureTarget(int capture_slot)
    : capture_start_(SceneEntry(capture_slot)), scene_end_(SceneEntry(0)) {}

bool LiveFrameCaptureTarget::Submit(const FrameCapturePass& pass) {
  if (!LiveFieldText()) return FrameCaptureTarget::Submit(pass);
  QueueFieldCapture(Legacy::GpuPointer(capture_start_.ChainLink()),
                    Legacy::GpuPointer(scene_end_.ChainLink()),
                    pass.composites);
  return true;
}

PacketQueue& LiveFrameCaptureTarget::CaptureStart() { return capture_start_; }

PacketQueue& LiveFrameCaptureTarget::SceneEnd() { return scene_end_; }

ScreenRect LiveFrameCaptureTarget::FrameArea() const {
  const auto& clip = legacyDrawEnvironments[(frameBuf + 1) & 1].clip;
  return {.x = clip.x, .y = clip.y, .width = clip.w, .height = clip.h};
}
}  // namespace VS::Render
