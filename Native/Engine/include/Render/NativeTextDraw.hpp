#pragma once

#include <expected>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "Content/NativeImage.hpp"
#include "Render/DrawPolygon.hpp"
#include "Render/NativeTextLayout.hpp"
#include "Render/UiPackets.hpp"

namespace VS::Render {
struct NativeTextDraw {
  const TextLayout* layout = nullptr;
  int x = 0;
  int y = 0;
  bool clip_to_viewport = false;
};
// Compatibility backend only: source rectangles become textured quads.
// It does not parse string bytecode or consult mutable Game font state.
[[nodiscard]] std::expected<void, std::string> DrawNativeText(
    ImmediatePacketTarget& target, std::span<const NativeTextDraw> draws,
    const Content::NativeImage& atlas);
// Temporarily binds the owned PNG atlas to the save-font page and restores
// both pixels and palette before returning. No renderer state survives reset.
[[nodiscard]] std::expected<void, std::string> DrawLiveNativeText(
    std::span<const NativeTextDraw> draws, const Content::NativeImage& atlas);
[[nodiscard]] std::expected<std::vector<DrawPolygon>, std::string>
NativeTextGeometry(std::span<const NativeTextDraw> draws,
                   const std::shared_ptr<const TextureInstance>& atlas);
// The last encyclopedia submission replaces the foreground for this frame.
// No layout or session pointer survives the call.
void QueueLiveNativeText(std::span<const NativeTextDraw> draws,
                         const std::shared_ptr<const TextureInstance>& atlas);
void ResetQueuedNativeText();
}  // namespace VS::Render
