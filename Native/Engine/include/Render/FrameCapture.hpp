#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstdint>
#include <span>

#include "Render/DisplayControl.hpp"
#include "Render/UiPackets.hpp"

// Frame capture and composite post-processing. From a point in the frame's
// drawing order the scene is drawn into an off-screen capture area instead of
// the display; at the end of the scene the display's drawing area is restored
// and rectangles of the captured image are drawn back over the display. A
// caller plans the pass as values and hands it to a FrameCaptureTarget; the
// encoding of the area changes, the clear and the composites stays here, so a
// caller reaches no GPU command word, texture page bit or frame-buffer index
// (FrameCaptureLive.hpp binds the frame's ordering tables).
namespace VS::Render {
// The semi-transparency equation a composite blends with, as the GPU's modes
// 0-3 number them: back/2 + front/2, back + front, back - front and
// back + front/4.
enum class CaptureBlend : std::uint8_t {
  kAverage,
  kAdd,
  kSubtract,
  kAddQuarter,
};

inline constexpr std::uint8_t kNeutralCaptureBrightness = 0x80;

// One rectangle of the captured image drawn over the display. The source is
// its top-left inside the capture area; a composite samples 15-bit texels
// within one 64-pixel texture page column of the capture.
struct CaptureComposite {
  ScreenRect destination{};
  std::int16_t source_x = 0;
  std::int16_t source_y = 0;
  // 0x80 draws the captured texels unchanged.
  std::uint8_t brightness = kNeutralCaptureBrightness;
  bool semi_transparent = false;
  CaptureBlend blend = CaptureBlend::kAverage;

  friend bool operator==(const CaptureComposite&,
                         const CaptureComposite&) = default;
};

struct FrameCapturePass {
  // The off-screen area the scene is drawn into from the capture point. It is
  // cleared to black and drawn with the mask bit set.
  ScreenRect capture_area{};
  // Drawn over the display in this order once the scene ends.
  std::span<const CaptureComposite> composites;
};

class FrameCaptureTarget {
 public:
  FrameCaptureTarget() = default;
  FrameCaptureTarget(const FrameCaptureTarget&) = delete;
  FrameCaptureTarget& operator=(const FrameCaptureTarget&) = delete;
  FrameCaptureTarget(FrameCaptureTarget&&) = delete;
  FrameCaptureTarget& operator=(FrameCaptureTarget&&) = delete;
  virtual ~FrameCaptureTarget() = default;
  [[nodiscard]] virtual bool Submit(const FrameCapturePass& pass);

  // The chain whose following draws go to the capture area.
  [[nodiscard]] virtual PacketQueue& CaptureStart() = 0;
  // The chain drawn last in the scene: the restore and the composites. It may
  // be the same chain as CaptureStart.
  [[nodiscard]] virtual PacketQueue& SceneEnd() = 0;
  // The drawing area of the display buffer the frame is drawn into.
  [[nodiscard]] virtual ScreenRect FrameArea() const = 0;
};

// Links the composites, last first, in front of SceneEnd, then the capture in
// front of CaptureStart and the restore in front of SceneEnd, so the restore
// draws first and the composites follow in order. False when a queue dropped
// a packet; the remaining packets are still queued.
bool SubmitFrameCapture(const FrameCapturePass& pass,
                        FrameCaptureTarget& target);
}  // namespace VS::Render
