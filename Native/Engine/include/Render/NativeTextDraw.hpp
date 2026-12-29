#pragma once

#include <expected>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "Render/DrawPolygon.hpp"
#include "Render/NativeTextLayout.hpp"

namespace VS::Render {
struct NativeTextDraw {
  const TextLayout* layout = nullptr;
  int x = 0;
  int y = 0;
  bool clip_to_viewport = false;
};
// The complete run is validated before publishing any geometry.
[[nodiscard]] std::expected<std::vector<DrawPolygon>, std::string>
NativeTextGeometry(std::span<const NativeTextDraw> draws,
                   const std::shared_ptr<const TextureInstance>& atlas);
// The last encyclopedia submission replaces the foreground for this frame.
// No layout or session pointer survives the call.
void QueueLiveNativeText(std::span<const NativeTextDraw> draws,
                         const std::shared_ptr<const TextureInstance>& atlas);
void ResetQueuedNativeText();
}  // namespace VS::Render
