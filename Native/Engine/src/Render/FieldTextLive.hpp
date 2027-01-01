#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

#include "Render/BlendMode.hpp"
#include "Render/DisplayControl.hpp"
#include "Render/FieldText.hpp"
#include "Render/Render.hpp"

namespace VS::Render {
void ResetRoomPictures();
void BindLoadingPicture(ScreenRect area, std::span<const std::uint16_t> pixels);
struct FontStyle;
struct FadingText;
struct CaptureComposite;
struct FramebufferEffectFrame;
struct RoomCamera;
struct RoomGroupState;
void TrackRoomMotion(const RoomCamera& camera,
                     std::span<const RoomGroupState> groups);

// A boundary runs after the geometry at its layer, before any lower layer.
void QueueRowGlyphs(std::size_t boundary, const TextLayout& text, int x, int y,
                    RowFade fade);
void ForEachPendingRow(
    const std::function<void(const TextLayout&, int, int)>& visit);
void QueueInformationGlyphs(std::size_t boundary, const TextLayout& text, int x,
                            int y, const FontStyle& style);
void VisitFieldLayersAbove(std::optional<std::size_t> layer);
void ReplaceFieldTextOverlay(std::vector<DrawPolygon> draws);
[[nodiscard]] bool BlendWaitingText(FadingText text);
void QueueFieldCapture(std::size_t start, std::size_t end,
                       std::span<const CaptureComposite> composites);
void QueueFieldHistory(std::size_t boundary,
                       const FramebufferEffectFrame& frame);
void ComposeFieldText(int drawing, const std::function<void()>& emit,
                      Dithering dither = Dithering::kOn);
void ComposeFieldText(int drawing, Dithering dither = Dithering::kOn);
}  // namespace VS::Render
