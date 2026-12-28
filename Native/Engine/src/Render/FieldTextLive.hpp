#pragma once

#include <cstdint>

#include "Render/BlendMode.hpp"
#include "Render/DisplayControl.hpp"
#include "Render/FieldText.hpp"

namespace VS::Render {
struct FontStyle;
struct FramebufferEffectFrame;

// Only this adapter knows where the remaining software layers interleave
// with a native run. No command or link is inserted into the old frame.
void QueueRowGlyphs(const void* boundary, const TextLayout& text, int x, int y,
                    RowFade fade);
void QueueInformationGlyphs(const void* boundary, const TextLayout& text, int x,
                            int y, const FontStyle& style);
void VisitFieldTextBoundary(const void* next);
void QueueFieldHistory(const void* boundary,
                       const FramebufferEffectFrame& frame, BlendMode blend);
void ComposeFieldText(int drawing, ScreenRect area,
                      void (*draw)(std::uint32_t*), std::uint32_t* ordering);
}  // namespace VS::Render
