#pragma once

#include <span>

#include "Render/FrameCapture.hpp"
#include "Render/UiPackets.hpp"

namespace VS::Render {
struct FrameCapturePass {
  ScreenRect capture_area{};
  std::span<const CaptureComposite> composites;
};

class FrameCaptureTarget {
 public:
  virtual ~FrameCaptureTarget() = default;
  [[nodiscard]] virtual PacketQueue& CaptureStart() = 0;
  [[nodiscard]] virtual PacketQueue& SceneEnd() = 0;
  [[nodiscard]] virtual ScreenRect FrameArea() const = 0;
};

bool SubmitFrameCapture(const FrameCapturePass& pass,
                        FrameCaptureTarget& target);
}  // namespace VS::Render
