#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>

#include "Render/DrawPolygon.hpp"
#include "Render/TextureInstance.hpp"

namespace VS::Render {
inline constexpr std::size_t kFieldLineEndpoints = 2;

[[nodiscard]] constexpr bool IsFieldLine(const DrawPolygon& draw) noexcept {
  return draw.corner_count == kFieldLineEndpoints && !draw.material.textured &&
         draw.material.solid_blend.has_value();
}

struct TextureCopy {
  std::shared_ptr<TextureInstance> target;
  TexturePatch patch;
  // Exactly one of patch.source and source_instance supplies pixels. A live
  // instance is read at execution, after earlier copies, including self-copy.
  std::shared_ptr<const TextureInstance> source_instance{};
};

[[nodiscard]] bool SubmitFieldTextureCopy(const TextureCopy& copy);

// Geometry is mutable until the frame is presented: tint and projection
// passes operate on the draws emitted by one producer, not on source data.
[[nodiscard]] bool FieldDrawsReady();
[[nodiscard]] std::size_t FieldDrawCount();
// Depth is relative to the scene origin. Foreground layers are negative.
[[nodiscard]] bool SubmitFieldDraw(const DrawPolygon& polygon,
                                   std::int64_t depth);
[[nodiscard]] bool ModifyFieldDraws(
    std::size_t first, std::size_t end,
    const std::function<void(DrawPolygon&)>& modify);
}  // namespace VS::Render
