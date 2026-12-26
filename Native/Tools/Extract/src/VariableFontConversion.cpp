#include "Extract/VariableFontConversion.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <limits>
#include <span>
#include <string>
#include <utility>

#include "Content/GameTextCodec.hpp"
#include "Content/JsonText.hpp"

namespace VS::Extract {
namespace {
constexpr auto kBank = Content::kVariableFontBankSize;
constexpr auto kFirstArrow = Content::kVariableFontFirstArrow;
constexpr auto kPixelExpansionOffset = 0x8318C;
static_assert(kVariableMetricsOffset + kVariableMetricsBytes ==
              kPixelExpansionOffset);

Content::JsonDocument Pair(std::span<const std::byte> source,
                           std::size_t slot) {
  return {{"base", std::to_integer<unsigned>(source[slot])},
          {"alternate", std::to_integer<unsigned>(source[slot + kBank])}};
}
}  // namespace

std::expected<VariableMetricsBytes, std::string> EncodeVariableMetrics(
    const Content::VariableFontAdvances& widths) {
  VariableMetricsBytes bytes{};
  for (std::size_t i = 0; i < widths.size(); ++i) {
    if (widths.at(i) > std::numeric_limits<std::uint8_t>::max()) {
      return std::unexpected(
          std::format("variable font: advance {} has no original byte", i));
    }
    bytes.at(i) = static_cast<std::byte>(widths.at(i));
  }
  return bytes;
}

std::expected<std::string, std::string> DecodeVariableMetrics(
    std::span<const std::byte> source) {
  if (source.size() != kVariableMetricsBytes) {
    return std::unexpected(
        "variable font: expected two advance banks and two padding bytes");
  }
  auto glyphs = Content::JsonDocument::object();
  for (std::size_t i = 0; i < kFirstArrow; ++i) {
    if (i >= Content::kVariableFontFirstBlank &&
        i <= Content::kVariableFontLastBlank) {
      continue;
    }
    const auto key = Content::GameGlyphIdentity(static_cast<unsigned>(i));
    if (!key) return std::unexpected("variable font: missing glyph identity");
    glyphs[*key] = Pair(source, i);
  }
  auto arrows = Content::JsonDocument::object();
  for (std::size_t i = Content::kContinuationKeys.size(); i > 0; --i) {
    arrows[Content::kContinuationKeys.at(i - 1)] =
        Pair(source, kFirstArrow + i - 1);
  }
  const Content::JsonDocument json{
      {"schema", Content::kVariableFontSchema},
      {"schema_version", Content::kVariableFontSchemaVersion},
      {"id", Content::kVariableFontId},
      {"display_name", "Menu and dialogue advances"},
      {"image", Content::kPrimaryFontImage},
      {"glyphs", std::move(glyphs)},
      {"continuation", std::move(arrows)}};
  const auto text = Content::FormatJsonText(json) + "\n";
  const auto widths =
      Content::ParseVariableFont(std::as_bytes(std::span(text)));
  if (!widths) return std::unexpected(widths.error());
  const auto exact = EncodeVariableMetrics(*widths);
  if (!exact || !std::ranges::equal(source, *exact)) {
    return std::unexpected(
        "variable font: unexpected blank-cell advances or padding");
  }
  return text;
}
}  // namespace VS::Extract
