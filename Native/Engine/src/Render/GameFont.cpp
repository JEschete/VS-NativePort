// Hand-maintained (tools/port/owned.csv).
// The variable-width and compact fonts (BATTLE.PRG 5BF94.c:1345-1704): glyph
// sprites built as words for a PacketQueue from a FontStyle and the font
// tables.
#include "Render/GameFont.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "Content/CompactFont.hpp"
#include "Render/EncodedText.hpp"
#include "Render/Sprites.hpp"
#include "Render/UiPackets.hpp"

namespace VS::Render {
namespace {
// Texture page 13 (x 832) with additive blending.
constexpr std::uint32_t kVariableGlyphDrawMode = 0xE100002DU;
constexpr std::uint32_t kGlyphCellSize = kVariableFontCellSize;
constexpr auto kVariableGlyphSize = kGlyphCellSize | (kGlyphCellSize << 16);
constexpr std::uint32_t kGlyphRowTexels = kGlyphCellSize << 8;
// getClut(832 + 16 * palette offset, 222): row 222 in bits 6-14 and x / 16 in
// the low six bits.
constexpr std::uint32_t kVariableClutBase = 0x3780;
constexpr std::uint32_t kVariableClutRowBias = 0x34;
constexpr std::uint32_t kVariableClutRowMask = 0x3F;
constexpr int kHalfShift = 16;
constexpr std::uint32_t kLowHalf = 0xFFFF;

std::uint64_t VariableGlyphIndex(const FontStyle& style,
                                 std::uint32_t glyph) noexcept {
  return std::uint64_t{style.table_select} * kVariableFontGlyphsPerTable +
         glyph;
}

// The compact font's texture page 12 (x 768) and CLUT (864, 223).
constexpr std::uint32_t kCompactDrawMode = 0xE100000CU;
constexpr std::size_t kCompactGlyphWords = 5;
constexpr std::uint32_t kCompactGlyphLength = 4;
constexpr int kCommandShift = 24;
constexpr std::uint32_t kCompactClut = 0x37F6;
constexpr std::uint8_t kCompactStarGlyph = '*' - ' ';
constexpr std::uint8_t kCompactFirstSkipped = '[' - ' ';
constexpr std::uint8_t kCompactRightAlign = '#' - ' ';
constexpr std::uint8_t kCompactFirstLetter = 'A' - ' ';
constexpr std::uint32_t kTexelRowShift = 8;
// The words of a compact glyph sprite after its link word.
constexpr std::size_t kCompactColorWord = 1;
constexpr std::size_t kCompactPositionWord = 2;
constexpr std::size_t kCompactTextureWord = 3;
constexpr std::size_t kCompactSizeWord = 4;

using CompactGlyph = std::array<std::uint32_t, kCompactGlyphWords>;

[[nodiscard]] std::uint32_t PackPosition(std::int32_t x,
                                         std::int32_t y) noexcept {
  return (static_cast<std::uint32_t>(x) & kLowHalf) |
         (static_cast<std::uint32_t>(y) << kHalfShift);
}

[[nodiscard]] int CompactAdvance(const Content::CompactFont& font,
                                 std::uint8_t glyph, char next) noexcept {
  const auto advance = font.glyphs.at(glyph).advance;
  const auto letter = static_cast<std::uint8_t>(glyph - kCompactFirstLetter);
  const auto following = static_cast<std::uint32_t>(
      static_cast<std::uint8_t>(next) - static_cast<std::uint32_t>('A'));
  if (letter >= Content::kCompactCapitals ||
      following >= Content::kCompactCapitals) {
    return advance;
  }
  return advance -
         font.trims.at(letter * Content::kCompactCapitals + following);
}

[[nodiscard]] char CharacterAt(std::string_view text,
                               std::size_t index) noexcept {
  return index < text.size() ? text[index] : '\0';
}

// The width of the text after an alignment mark, kerned as it is drawn.
[[nodiscard]] std::uint32_t CompactRestWidth(const Content::CompactFont& font,
                                             std::string_view rest) noexcept {
  std::uint32_t width = 0;
  for (std::size_t at = 0; at < rest.size() && rest[at] != '\0'; ++at) {
    const auto glyph = static_cast<std::uint8_t>(rest[at] - ' ');
    if (glyph >= kCompactFirstSkipped) {
      continue;
    }
    width += static_cast<std::uint32_t>(
        CompactAdvance(font, glyph, CharacterAt(rest, at + 1)));
  }
  return width;
}

[[nodiscard]] CompactPlacement PlaceCompactGlyph(
    const Content::GlyphMetric& cell, std::uint8_t glyph, std::int32_t x,
    std::int32_t y) noexcept {
  const int offset = glyph == kCompactStarGlyph ? 1 : 0;
  return {.sprite = {.packed_position = PackScreenWord(x - offset, y - offset),
                     .packed_size = PackScreenWord(cell.width, cell.height)},
          .uv = static_cast<std::uint16_t>(
              static_cast<std::uint32_t>(cell.x) |
              (static_cast<std::uint32_t>(cell.y) << kTexelRowShift))};
}
}  // namespace

void SetMenuFontStyle(FontStyle& style, std::uint8_t palette_offset) noexcept {
  style.table_select = 0;
  style.color = kMenuFontColor;
  style.palette_offset = palette_offset;
}

int VariableWidthGlyphAdvance(const FontStyle& style,
                              std::span<const std::uint16_t> glyph_widths,
                              std::uint32_t glyph) noexcept {
  if (glyph == kTextSpaceGlyph) return kVariableFontSpaceAdvance;
  const auto id = VariableGlyphIndex(style, glyph);
  return id < glyph_widths.size() ? glyph_widths[id] : 0;
}

std::optional<InterfaceSample> VariableGlyphSample(
    const FontStyle& style, std::uint32_t glyph) noexcept {
  const auto id = VariableGlyphIndex(style, glyph);
  constexpr std::uint8_t kColorsPerBank = 4;
  constexpr std::uint8_t kPaletteBanks = 3;
  constexpr std::uint8_t kVariableRow = 8;
  constexpr std::uint8_t kRowsPerBank = 16;
  const auto bank = style.palette_offset / kColorsPerBank;
  if (id >= kVariableFontGlyphCount || bank >= kPaletteBanks) {
    return std::nullopt;
  }
  const auto palette = bank * kRowsPerBank + kVariableRow +
                       style.palette_offset % kColorsPerBank;
  return InterfaceSample{
      .sheet = InterfaceSheet::kVariable,
      .palette = static_cast<InterfacePalette>(palette),
      .uv = static_cast<std::uint16_t>(
          ((id % kVariableFontGlyphsPerRow) * kGlyphCellSize) |
          ((id / kVariableFontGlyphsPerRow) * kGlyphRowTexels)),
      .blend = BlendMode::kAdd};
}

int DrawVariableWidthGlyph(PacketQueue& queue, const FontStyle& style,
                           std::span<const std::uint16_t> glyph_widths,
                           std::uint32_t glyph, int x, int y) {
  if (glyph == kTextSpaceGlyph) {
    return x + kVariableFontSpaceAdvance;
  }
  const auto id = VariableGlyphIndex(style, glyph);
  if (id >= glyph_widths.size()) {
    return x;
  }
  SpritePacket packet = BuildSpritePacket(
      {.draw_mode = kVariableGlyphDrawMode,
       .brightness_transparency = static_cast<int>(style.color),
       .packed_position = static_cast<int>(PackPosition(x, y)),
       .packed_size = static_cast<int>(kVariableGlyphSize)},
      queue.ChainLink());
  const std::uint32_t clut =
      ((style.palette_offset + kVariableClutRowBias) & kVariableClutRowMask) |
      kVariableClutBase;
  packet[kSpriteTextureWord] = static_cast<std::uint32_t>(
      ((id % kVariableFontGlyphsPerRow) * kGlyphCellSize) |
      ((id / kVariableFontGlyphsPerRow) * kGlyphRowTexels) |
      (clut << kHalfShift));
  queue.Emit(packet);
  return x + glyph_widths[id];
}

std::vector<CompactPlacement> LayoutCompactText(
    const Content::CompactFont& font, std::string_view text,
    std::int32_t position) {
  const std::int32_t y = position >> kHalfShift;
  auto x = static_cast<std::int32_t>(static_cast<std::int16_t>(position));
  std::vector<CompactPlacement> glyphs;
  for (std::size_t at = 0; at < text.size() && text[at] != '\0'; ++at) {
    const auto glyph = static_cast<std::uint8_t>(text[at] - ' ');
    if (glyph >= kCompactFirstSkipped) {
      x -= glyph == kCompactFirstSkipped ? 1 : 0;
      continue;
    }
    if (glyph == kCompactRightAlign || glyph == kCompactRightAlign + 1) {
      const std::uint32_t width = CompactRestWidth(font, text.substr(at + 1)) >>
                                  (glyph - kCompactRightAlign);
      x = static_cast<std::int32_t>(static_cast<std::uint32_t>(x) - width);
      continue;
    }
    const auto& cell = font.glyphs.at(glyph);
    if (cell.advance == 0) continue;
    if (cell.visible) {
      glyphs.push_back(PlaceCompactGlyph(cell, glyph, x, y));
    }
    x += CompactAdvance(font, glyph, CharacterAt(text, at + 1));
  }
  return glyphs;
}

bool DrawCompactText(PacketQueue& queue, const Content::CompactFont& font,
                     std::string_view text, std::int32_t position,
                     std::uint32_t color) {
  const auto glyphs = LayoutCompactText(font, text, position);
  // Each packet goes in front of the chain, so the last glyph is queued
  // first and the draw mode leads the chain.
  for (auto glyph = glyphs.rbegin(); glyph != glyphs.rend(); ++glyph) {
    CompactGlyph words{};
    words[0] = (queue.ChainLink() & kPacketLinkMask) |
               (kCompactGlyphLength << kCommandShift);
    words[kCompactColorWord] = (kSpriteCommand << kCommandShift) | color;
    words[kCompactPositionWord] =
        static_cast<std::uint32_t>(glyph->sprite.packed_position);
    words[kCompactTextureWord] = glyph->uv | (kCompactClut << kHalfShift);
    words[kCompactSizeWord] =
        static_cast<std::uint32_t>(glyph->sprite.packed_size);
    if (!queue.Emit(words)) {
      return false;
    }
  }
  return queue.Emit(BuildDrawModePacket(kCompactDrawMode, queue.ChainLink()));
}
}  // namespace VS::Render
