#pragma once

#include <cstdint>
#include <functional>
#include <span>
#include <vector>

#include "Render/BlendMode.hpp"
#include "Render/DisplayControl.hpp"
#include "Render/FieldText.hpp"

namespace VS::Render {
struct FontStyle;
struct FadingText;
struct CaptureComposite;
struct FramebufferEffectFrame;

// Only this adapter knows where the remaining software layers interleave
// with a native run. No command or link is inserted into the old frame.
void QueueRowGlyphs(const void* boundary, const TextLayout& text, int x, int y,
                    RowFade fade);
void ForEachPendingRow(
    const std::function<void(const TextLayout&, int, int)>& visit);
void QueueInformationGlyphs(const void* boundary, const TextLayout& text, int x,
                            int y, const FontStyle& style);
void VisitFieldTextBoundary(const void* next);
void ReplaceFieldTextOverlay(std::vector<DrawPolygon> draws);
[[nodiscard]] bool BlendWaitingText(FadingText text);
void QueueFieldCapture(const void* start, const void* end,
                       std::span<const CaptureComposite> composites);
void QueueFieldHistory(const void* boundary,
                       const FramebufferEffectFrame& frame);
void ComposeFieldText(int drawing, ScreenRect area,
                      void (*draw)(std::uint32_t*), std::uint32_t* ordering);
}  // namespace VS::Render
