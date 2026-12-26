#include "Extract/CompactFontConversion.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <utility>

#include "Content/ConversionManifest.hpp"
#include "Content/SystemImages.hpp"
#include "Extract/ConverterBatch.hpp"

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

std::expected<std::string, std::string> ImportedFont(
    const SourceFile& battle, const Content::NativeImage& hud) {
  if (battle.bytes.size() < kCompactMetricsOffset + kCompactMetricsBytes) {
    return std::unexpected("BATTLE.PRG: truncated compact font");
  }
  const auto bytes = std::span(battle.bytes)
                         .subspan(kCompactMetricsOffset, kCompactMetricsBytes);
  const auto json = DecodeCompactMetrics(bytes);
  if (!json) return std::unexpected(json.error());
  const auto text = Content::FormatJsonText(*json) + "\n";
  const auto parsed =
      Content::ParseCompactFont(std::as_bytes(std::span(text)), hud);
  if (!parsed) return std::unexpected(parsed.error());
  const auto round_trip = EncodeCompactMetrics(*parsed);
  if (!round_trip) return std::unexpected(round_trip.error());
  if (!std::ranges::equal(*round_trip, bytes)) {
    return std::unexpected(
        "BATTLE.PRG: compact metrics do not reproduce the source");
  }
  return text;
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

std::expected<void, std::string> ConvertCompactFont(
    const std::filesystem::path& root, bool force) {
  auto start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  const auto* hud = start->previous.Find("image.system.hud");
  if (!hud) {
    return std::unexpected(
        "compact font requires VS.Extract system-images first");
  }
  const auto system = ReadSource(root, Content::kSystemArtSource);
  if (!system) return std::unexpected(system.error());
  if (HashOf(*system) != hud->source_sha256) {
    return std::unexpected(
        "compact font: stale HUD; run VS.Extract system-images <dir>");
  }
  const auto source = ReadSource(root, Content::kCompactFontSource);
  if (!source) return std::unexpected(source.error());
  const auto converter = Content::kCompactFontConverter;
  auto batch =
      StartBatch(start->previous, converter.name, converter.version, force);
  Content::ConversionOutput output;
  output.id = Content::kCompactFontId;
  output.converter = converter.name;
  output.source = source->path;
  output.source_sha256 = HashOf(*source);
  output.dependencies.push_back({hud->source, hud->source_sha256});
  output.files.emplace_back(Content::kCompactFontPath);
  if (const auto* previous = start->previous.Find(output.id);
      previous && !force) {
    if (!batch.reuse || *previous != output) {
      return std::unexpected(
          "compact font inputs changed; preserve edits before --force");
    }
    auto kept = Content::LoadCompactFont(root, start->previous);
    if (!kept) return std::unexpected(kept.error());
    return {};
  }
  auto owned = CheckAuthoringOwnership(start->previous, root, output, force);
  if (!owned) return std::unexpected(owned.error());
  const auto image = Content::LoadCompactFontAtlas(root, start->previous);
  if (!image) return std::unexpected(image.error());
  const auto text = ImportedFont(*source, *image);
  if (!text) return std::unexpected(text.error());
  batch.outputs.push_back(std::move(output));
  const std::array files{
      OutputBytes{Content::kCompactFontPath, std::as_bytes(std::span(*text))}};
  auto saved = PublishPreparedBatches(root, start->previous,
                                      std::span(&batch, 1), files);
  if (!saved) return std::unexpected(saved.error());
  return {};
}
}  // namespace VS::Extract
