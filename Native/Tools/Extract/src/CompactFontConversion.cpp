#include "Extract/CompactFontConversion.hpp"

#include <cstddef>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <utility>

#include "Content/SystemImages.hpp"

namespace VS::Extract {
namespace {
constexpr std::size_t kWidths = 0x82FB4 - kCompactMetricsOffset;
constexpr std::size_t kCells = 0x82FD4 - kCompactMetricsOffset;
constexpr unsigned kWidthBits = 4;
constexpr unsigned kWidthMask = 15;
constexpr unsigned kTrimBits = 2;
constexpr unsigned kPairsPerByte = 4;
constexpr unsigned kTrimMask = 3;
constexpr unsigned kColumnMask = 0xFE;
constexpr int kTop = 76;
constexpr int kHeight = 10;
constexpr int kStarX = 232;
constexpr std::size_t kStar = '*' - ' ';
constexpr std::size_t kLetters = Content::kCompactCapitals;
constexpr std::size_t kPairs = kLetters * kLetters;
static_assert(kCells + Content::kCompactGlyphCount + 1 == kCompactMetricsBytes);

std::string PairName(std::size_t index) {
  return {static_cast<char>('A' + index / kLetters),
          static_cast<char>('A' + index % kLetters)};
}

}  // namespace

std::expected<Content::JsonDocument, std::string> DecodeCompactMetrics(
    std::span<const std::byte> bytes) {
  if (bytes.size() != kCompactMetricsBytes) {
    return std::unexpected(
        "compact font: expected 264 bytes of original metrics");
  }
  auto glyphs = Content::JsonDocument::object();
  auto kerning = Content::JsonDocument::object();
  for (std::size_t index = 0; index < Content::kCompactGlyphCount; ++index) {
    const auto pair = std::to_integer<unsigned>(bytes[kWidths + index / 2]);
    const auto width = (pair >> ((index % 2) * kWidthBits)) & kWidthMask;
    if (width == 0) continue;
    const auto cell = std::to_integer<unsigned>(bytes[kCells + index]);
    const bool star = index == kStar;
    const auto x = star ? kStarX : static_cast<int>(cell & kColumnMask);
    const auto y =
        star ? kTop - 1 : kTop + static_cast<int>(cell & 1U) * kHeight;
    glyphs[std::string(1, static_cast<char>(' ' + index))] = {
        {"x", x},           {"y", y},
        {"width", width},   {"height", star ? kHeight + 1 : kHeight},
        {"advance", width}, {"visible", true}};
  }
  for (std::size_t index = 0; index < kPairs; ++index) {
    const auto packed = std::to_integer<unsigned>(bytes[index / kPairsPerByte]);
    const auto trim =
        (packed >> ((index % kPairsPerByte) * kTrimBits)) & kTrimMask;
    if (trim != 0) kerning[PairName(index)] = trim;
  }
  return Content::JsonDocument{
      {"schema", Content::kCompactFontSchema},
      {"schema_version", Content::kCompactFontSchemaVersion},
      {"display_name", "Compact battle font"},
      {"font",
       {{"schema", "vs.font"},
        {"schema_version", 1},
        {"id", Content::kCompactFontId},
        {"image", "image.system.hud"},
        {"line_height", kHeight},
        {"glyphs", std::move(glyphs)}}},
      {"palette_image", "image.system.primary-font"},
      {"palette_row", Content::kCompactFontPaletteRow},
      {"kerning", std::move(kerning)}};
}

std::expected<CompactMetricsBytes, std::string> EncodeCompactMetrics(
    const Content::CompactFont& font) {
  CompactMetricsBytes bytes{};
  for (std::size_t i = 0; i < font.glyphs.size(); ++i) {
    const auto& cell = font.glyphs.at(i);
    if (cell.advance == 0) continue;
    const bool star = i == kStar;
    if (!cell.visible || cell.width != cell.advance || cell.advance < 1 ||
        cell.advance > static_cast<int>(kWidthMask) || cell.x < 0 ||
        cell.x > static_cast<int>(kColumnMask) || cell.x % 2 != 0 ||
        (star ? (cell.x != kStarX || cell.y != kTop - 1 ||
                 cell.height != kHeight + 1)
              : ((cell.y != kTop && cell.y != kTop + kHeight) ||
                 cell.height != kHeight))) {
      return std::unexpected(
          std::format("compact font: '{}' has no original cell",
                      static_cast<char>(' ' + i)));
    }
    bytes.at(kWidths + i / 2) |=
        static_cast<std::byte>(cell.advance << ((i % 2) * kWidthBits));
    bytes.at(kCells + i) =
        static_cast<std::byte>(cell.x + (cell.y == kTop + kHeight ? 1 : 0));
  }
  for (std::size_t i = 0; i < kPairs; ++i) {
    const auto trim = font.trims.at(i);
    if (trim < 0 || trim > static_cast<int>(kTrimMask)) {
      return std::unexpected(
          std::format("compact font: '{}' trim exceeds two bits", PairName(i)));
    }
    bytes.at(i / kPairsPerByte) |=
        static_cast<std::byte>(trim << ((i % kPairsPerByte) * kTrimBits));
  }
  return bytes;
}

}  // namespace VS::Extract
