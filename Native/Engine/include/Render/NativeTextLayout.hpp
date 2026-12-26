#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <vector>

#include "Content/NativeText.hpp"

namespace VS::Render {
struct TextBox {
  double width = 0;
  double height = 0;
  double scale = 1;
};
struct PlacedTextGlyph {
  Content::GlyphMetric source;
  double x = 0;
  double y = 0;
  double width = 0;
  double height = 0;
  std::uint8_t palette = 0;
};
struct TextLayout {
  std::vector<PlacedTextGlyph> glyphs;
  double width = 0;
  double height = 0;
};
// Base-bank cell of a glyph laid out against font.ui.variable.
[[nodiscard]] std::uint32_t VariableLayoutCell(const PlacedTextGlyph& glyph);
// Instant Latin/symbol text: break at spaces/newlines, emergency-wrap long
// words at scalar boundaries. Missing glyphs, unbound roles or overflow fail;
// never truncate a caution or silently reduce its requested scale.
[[nodiscard]] std::expected<TextLayout, std::string> LayoutNativeText(
    std::span<const Content::TextToken> text, const Content::NativeFont& font,
    TextBox box);

struct TextRowWindow {
  TextLayout layout;
  // Start of the next scroll step, or zero after the tail has been shown.
  std::size_t next_token = 0;
};

// A single menu line at its authored size. Keep whole glyph cells and preserve
// palette changes before the window without treating them as scroll steps.
[[nodiscard]] std::expected<TextRowWindow, std::string> LayoutNativeTextRow(
    std::span<const Content::TextToken> text, const Content::NativeFont& font,
    int width, std::size_t first_token, std::uint8_t palette);
}  // namespace VS::Render
