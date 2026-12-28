#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>

#include "Render/DrawPolygon.hpp"

namespace VS::Render {
// Geometry is mutable until the frame is presented: tint and projection
// passes operate on the draws emitted by one producer, not on source data.
[[nodiscard]] bool FieldDrawsReady();
[[nodiscard]] std::size_t FieldDrawCount();
[[nodiscard]] bool SubmitFieldDraw(const DrawPolygon& polygon,
                                   std::uint32_t depth);
[[nodiscard]] bool ModifyFieldDraws(
    std::size_t first, std::size_t end,
    const std::function<void(DrawPolygon&)>& modify);
}  // namespace VS::Render
