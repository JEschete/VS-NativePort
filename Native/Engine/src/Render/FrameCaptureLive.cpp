// Hand-maintained (tools/port/owned.csv).
#include "Render/FrameCaptureLive.hpp"

#include <span>
#include <utility>

#include "Legacy/Render/LibGpu.hpp"
#include "Render/DrawList.hpp"
#include "Render/FieldTextLive.hpp"
#include "Render/Render.hpp"
#include "Render/ScreenOverlay.hpp"

namespace VS::Render {
const void* FrameDrawList::BoundaryAt(std::size_t slot) const {
  if (!open_ || slot >= table_.size()) return nullptr;
  return Legacy::GpuPointer(table_[slot] & kLinkMask);
}

void FieldText::Row(const TextLayout& text, int x, int y, RowFade fade) {
  const auto slot = std::to_underlying(OverlayLayer::kMenuRow);
  QueueRowGlyphs(GameFrameDrawList().BoundaryAt(slot), text, x, y, fade);
}

bool SubmitFieldCapture(int depth,
                        std::span<const CaptureComposite> composites) {
  if (!LiveFieldText() || depth < 0) return false;
  const auto& list = GameFrameDrawList();
  const auto scene = list.SlotOf(
      static_cast<const std::uint32_t*>(FrameScratchpad().ordering_table));
  if (!scene) return false;
  const auto* first = list.BoundaryAt(*scene + static_cast<std::size_t>(depth));
  const auto* last = list.BoundaryAt(*scene);
  if (!first || !last) return false;
  QueueFieldCapture(first, last, composites);
  return true;
}

bool SubmitFieldHistory(const FramebufferEffectFrame& frame) {
  const auto* boundary = GameFrameDrawList().BoundaryAt(frame.depth);
  if (!boundary || !LiveFieldText()) return false;
  QueueFieldHistory(boundary, frame);
  return true;
}
}  // namespace VS::Render
