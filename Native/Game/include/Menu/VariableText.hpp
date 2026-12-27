#pragma once

#include <cstdint>
#include <expected>
#include <format>
#include <span>
#include <string>
#include <string_view>

#include "Content/NativeText.hpp"
#include "Content/VariableFont.hpp"
#include "Render/EncodedText.hpp"
#include "Render/GameFont.hpp"

namespace VS::Menu {
namespace Framework {
struct Context;
struct MenuRow;
struct RowPlacement;
[[nodiscard]] MenuRow* SetMenuItemTokens(
    Context& context, const RowPlacement& placement, std::string_view id,
    std::span<const Content::TextToken> tokens, int text_width = 0);
[[nodiscard]] bool DrawFeatheredLabel(Context& context, const MenuRow& row,
                                      int pen, std::uint32_t reversed);
}  // namespace Framework

// Only resolve cells used by this run. The save prompt font is a different
// editable asset, even when its stock image matches the menu sheet.
[[nodiscard]] inline std::expected<Content::NativeFont, std::string>
VariableTextFont(std::string_view id,
                 std::span<const Content::TextToken> tokens,
                 std::span<const std::uint16_t> widths, bool multiline) {
  constexpr auto kCell = Render::kVariableFontCellSize;
  constexpr auto kColumns = Render::kVariableFontGlyphsPerRow;
  Content::NativeFont font;
  font.id = Content::kVariableFontId;
  font.image = Content::kPrimaryFontImage;
  font.line_height = kCell + (multiline ? 1 : 0);
  for (const auto& token : tokens) {
    if (token.kind == Content::TextTokenKind::kPalette ||
        token.kind == Content::TextTokenKind::kSpacing ||
        (multiline && token.kind == Content::TextTokenKind::kNewline)) {
      continue;
    }
    const auto cell = Content::VariableFontCell(token.identity);
    if (token.kind != Content::TextTokenKind::kGlyph || !cell ||
        *cell >= widths.size() || widths[*cell] == 0) {
      return std::unexpected(
          std::format("{}: invalid menu glyph '{}'", id, token.identity));
    }
    font.glyphs.emplace(
        token.identity,
        Content::GlyphMetric{.x = static_cast<int>(*cell % kColumns) * kCell,
                             .y = static_cast<int>(*cell / kColumns) * kCell,
                             .width = kCell,
                             .height = kCell,
                             .advance = widths[*cell],
                             .visible = *cell != Render::kTextSpaceGlyph});
  }
  if (font.glyphs.empty()) {
    return std::unexpected(std::format("{}: empty menu text", id));
  }
  return font;
}
}  // namespace VS::Menu
