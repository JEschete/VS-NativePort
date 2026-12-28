#pragma once
// Hand-maintained (tools/port/owned.csv).

#include "Render/DisplayControl.hpp"
#include "Render/FrameCapture.hpp"
#include "Render/UiPackets.hpp"
#include "Render/UiPacketsLive.hpp"

// Binds a frame capture pass to the frame being built: its scene ordering
// table and the drawing area of the display buffer it is drawn into
// (FrameCaptureLive.cpp).
namespace VS::Render {
// The capture is linked in front of scene ordering-table entry
// `capture_slot`, the restore and the composites in front of entry 0. A
// packet whose entry lies outside the frame's table, or that does not fit, is
// dropped and counted (DroppedLiveUiPacketCount).
class LiveFrameCaptureTarget final : public FrameCaptureTarget {
 public:
  explicit LiveFrameCaptureTarget(int capture_slot);
  [[nodiscard]] bool Submit(const FrameCapturePass& pass) override;

  [[nodiscard]] PacketQueue& CaptureStart() override;
  [[nodiscard]] PacketQueue& SceneEnd() override;
  // The frame being built is drawn after the next present selects the other
  // buffer (PresentFieldFrame).
  [[nodiscard]] ScreenRect FrameArea() const override;

 private:
  LivePacketQueue capture_start_;
  LivePacketQueue scene_end_;
};
}  // namespace VS::Render
