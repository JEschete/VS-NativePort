// Hand-maintained (tools/port/owned.csv).
#include "Render/FrameCaptureLive.hpp"

#include <span>
#include <utility>

#include "Render/DrawList.hpp"
#include "Render/FieldTextLive.hpp"
#include "Render/ScreenOverlay.hpp"

namespace VS::Render {
void FieldText::Row(const TextLayout& text, int x, int y, RowFade fade) {
  const auto slot = std::to_underlying(OverlayLayer::kMenuRow);
  QueueRowGlyphs(slot, text, x, y, fade);
}

bool SubmitFieldCapture(int depth,
                        std::span<const CaptureComposite> composites) {
  if (!LiveFieldText() || depth < 0) return false;
  const auto& list = GameFrameDrawList();
  const auto first = list.Origin() + static_cast<std::size_t>(depth);
  if (!list.Contains(first)) return false;
  QueueFieldCapture(first, list.Origin(), composites);
  return true;
}

bool SubmitFieldHistory(const FramebufferEffectFrame& frame) {
  if (!LiveFieldText() || !GameFrameDrawList().Contains(frame.depth)) {
    return false;
  }
  QueueFieldHistory(frame.depth, frame);
  return true;
}
}  // namespace VS::Render
