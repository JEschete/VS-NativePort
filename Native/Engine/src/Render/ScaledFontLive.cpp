// Hand-maintained (tools/port/owned.csv).
#include "Render/ScaledFontLive.hpp"

#include <cstdint>
#include <stdexcept>
#include <utility>

#include "Render/GameFont.hpp"

namespace VS::Render {
void LiveScaledGlyphTarget::Draw(const ScaledGlyphQuad& quad) {
  auto sample = VariableGlyphSample({.palette_offset = quad.palette_offset}, 0);
  if (!sample) throw std::invalid_argument("scaled glyph has no font palette");
  sample->blend = BlendMode::kAverage;
  const auto right =
      static_cast<std::uint16_t>(quad.u + kScaledFontGlyphCellSize);
  const auto bottom =
      static_cast<std::uint16_t>(quad.v + kScaledFontGlyphCellSize);
  DrawPolygon draw{
      .material = {.textured = true,
                   .native_texture = art_.Material(
                       sample->sheet, sample->palette, sample->blend),
                   .dither = false},
      .corner_count = kDrawQuadCorners,
      .corners = {
          {{.x = quad.left, .y = quad.top, .u = quad.u, .v = quad.v},
           {.x = quad.right, .y = quad.top, .u = right, .v = quad.v},
           {.x = quad.left, .y = quad.bottom, .u = quad.u, .v = bottom},
           {.x = quad.right, .y = quad.bottom, .u = right, .v = bottom}}}};
  TintRectangle(draw, quad.color);
  layer_.push_back(std::move(draw));
}
}  // namespace VS::Render
