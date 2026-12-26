#include "Render/NativeTextLayout.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>

#include "Render/GameFont.hpp"

namespace VS::Render {
std::uint32_t VariableLayoutCell(const PlacedTextGlyph& glyph) {
  const auto column = glyph.source.x / kVariableFontCellSize;
  const auto row = glyph.source.y / kVariableFontCellSize;
  return static_cast<std::uint32_t>(row) * kVariableFontGlyphsPerRow +
         static_cast<std::uint32_t>(column);
}

namespace {
using Content::TextTokenKind;
constexpr double kMaximumLayoutExtent = 65536;
constexpr std::uint8_t kPaletteSlotCount = 4;
bool WordGap(const Content::TextToken& token) {
  return token.kind == TextTokenKind::kSpacing ||
         (token.kind == TextTokenKind::kGlyph && token.identity == " ");
}
bool StartsWord(std::span<const Content::TextToken> text, std::size_t at) {
  while (at > 0) {
    const auto& previous = text[at - 1];
    if (previous.kind == TextTokenKind::kPalette) {
      --at;
      continue;
    }
    return WordGap(previous);
  }
  return true;
}
std::expected<double, std::string> WordWidth(
    std::span<const Content::TextToken> text, const Content::NativeFont& font,
    double scale) {
  double width = 0;
  double pen = 0;
  for (const auto& token : text) {
    if (token.kind == TextTokenKind::kPalette) continue;
    if (token.kind == TextTokenKind::kNewline || WordGap(token)) break;
    auto glyph = font.glyphs.find(token.identity);
    if (token.kind != TextTokenKind::kGlyph || glyph == font.glyphs.end()) {
      return std::unexpected("text layout: missing glyph or unbound argument " +
                             token.identity);
    }
    const auto& metric = glyph->second;
    width =
        std::max(width, pen + std::max(metric.width, metric.advance) * scale);
    pen += metric.advance * scale;
  }
  return width;
}

std::expected<void, std::string> PlaceSpacing(TextLayout& result, double& x,
                                              double& y, double line,
                                              TextBox box,
                                              std::uint32_t advance) {
  const double scaled_advance = advance * box.scale;
  if (scaled_advance > box.width) {
    return std::unexpected("text layout: spacing exceeds its box");
  }
  if (x + scaled_advance > box.width) {
    x = 0;
    y += line;
  } else {
    x += scaled_advance;
    result.width = std::max(result.width, x);
  }
  if (y + line > box.height) {
    return std::unexpected("text layout: vertical overflow");
  }
  result.height = std::max(result.height, y + line);
  return {};
}

std::expected<void, std::string> PlaceNewline(double& x, double& y, double line,
                                              TextBox box) {
  x = 0;
  y += line;
  if (y + line > box.height) {
    return std::unexpected("text layout: vertical overflow");
  }
  return {};
}

std::expected<void, std::string> PlaceGlyph(
    TextLayout& result, std::span<const Content::TextToken> text,
    std::size_t at, const Content::NativeFont& font, TextBox box, double line,
    std::uint8_t palette, double& x, double& y) {
  const auto& token = text[at];
  const auto found = font.glyphs.find(token.identity);
  if (token.kind != TextTokenKind::kGlyph || found == font.glyphs.end()) {
    return std::unexpected("text layout: missing glyph or unbound argument " +
                           token.identity);
  }
  const auto& metric = found->second;
  if (metric.advance <= 0 || metric.width <= 0 || metric.height <= 0) {
    return std::unexpected("text layout: invalid glyph metrics");
  }
  const double advance = metric.advance * box.scale;
  const double width = metric.width * box.scale;
  const double height = metric.height * box.scale;
  if (x > 0 && token.identity != " " && StartsWord(text, at)) {
    auto word = WordWidth(text.subspan(at), font, box.scale);
    if (!word) return std::unexpected(word.error());
    if (*word <= box.width && x + *word > box.width) {
      x = 0;
      y += line;
    }
  }
  if (x + (metric.visible ? std::max(width, advance) : advance) > box.width) {
    x = 0;
    y += line;
    if (token.identity == " ") return {};
  }
  if (width > box.width || y + height > box.height) {
    return std::unexpected("text layout: text exceeds its box");
  }
  if (metric.visible) {
    result.glyphs.push_back({metric, x, y, width, height, palette});
  }
  result.width = std::max(
      result.width, x + (metric.visible ? std::max(width, advance) : advance));
  x += advance;
  result.height = std::max(result.height, y + height);
  return {};
}
}  // namespace

std::expected<TextLayout, std::string> LayoutNativeText(
    std::span<const Content::TextToken> text, const Content::NativeFont& font,
    TextBox box) {
  if (!std::isfinite(box.width) || !std::isfinite(box.height) ||
      !std::isfinite(box.scale) || box.width <= 0 || box.height <= 0 ||
      box.width > kMaximumLayoutExtent || box.height > kMaximumLayoutExtent ||
      box.scale < Content::kMinimumTextScale ||
      box.scale > Content::kMaximumTextScale || font.line_height <= 0) {
    return std::unexpected("text layout: invalid bounds or scale");
  }
  TextLayout result;
  double x = 0, y = 0;
  std::uint8_t palette = 0;
  const double line = font.line_height * box.scale;
  for (std::size_t at = 0; at < text.size(); ++at) {
    const auto& token = text[at];
    if (token.kind == TextTokenKind::kPalette) {
      if (token.palette >= kPaletteSlotCount) {
        return std::unexpected("text layout: invalid palette slot");
      }
      palette = token.palette;
      continue;
    }
    if (token.kind == TextTokenKind::kSpacing) {
      auto placed = PlaceSpacing(result, x, y, line, box, token.advance);
      if (!placed) return std::unexpected(placed.error());
      continue;
    }
    if (token.kind == TextTokenKind::kNewline) {
      auto placed = PlaceNewline(x, y, line, box);
      if (!placed) return std::unexpected(placed.error());
      continue;
    }
    auto placed = PlaceGlyph(result, text, at, font, box, line, palette, x, y);
    if (!placed) return std::unexpected(placed.error());
  }
  return result;
}

std::expected<TextRowWindow, std::string> LayoutNativeTextRow(
    std::span<const Content::TextToken> text, const Content::NativeFont& font,
    int width, std::size_t first_token, std::uint8_t palette) {
  if (width <= 0 || width > kMaximumLayoutExtent || font.line_height <= 0 ||
      first_token > text.size() || palette >= kPaletteSlotCount) {
    return std::unexpected("text row: invalid window or palette");
  }
  TextRowWindow row;
  double pen = 0;
  std::size_t next = 0;
  for (std::size_t i = 0; i < text.size(); ++i) {
    const auto& token = text[i];
    if (token.kind == TextTokenKind::kPalette) {
      if (token.palette >= kPaletteSlotCount) {
        return std::unexpected("text row: invalid palette slot");
      }
      palette = token.palette;
      continue;
    }
    const Content::GlyphMetric* glyph = nullptr;
    double advance = token.advance;
    if (token.kind != TextTokenKind::kSpacing) {
      const auto found = font.glyphs.find(token.identity);
      if (token.kind != TextTokenKind::kGlyph || found == font.glyphs.end()) {
        return std::unexpected("text row: expected a known glyph or spacing: " +
                               token.identity);
      }
      glyph = &found->second;
      if (glyph->advance <= 0 || glyph->width <= 0 || glyph->height <= 0 ||
          glyph->height > font.line_height) {
        return std::unexpected("text row: invalid glyph metrics");
      }
      advance = glyph->advance;
    }
    const bool visible = glyph && glyph->visible;
    const double extent =
        visible ? std::max<double>(glyph->width, advance) : advance;
    if (visible && extent > width) {
      return std::unexpected("text row: row is narrower than its glyph");
    }
    if (i < first_token || row.next_token != 0) continue;
    if (next == 0) next = i + 1;
    if (pen + extent > width) {
      row.next_token = next;
      continue;
    }
    if (visible) {
      row.layout.glyphs.push_back(
          {*glyph, pen, 0, static_cast<double>(glyph->width),
           static_cast<double>(glyph->height), palette});
    }
    row.layout.width = std::max(row.layout.width, pen + extent);
    row.layout.height = font.line_height;
    pen += advance;
  }
  return row;
}
}  // namespace VS::Render
