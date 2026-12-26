#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

#include "Content/ConversionManifest.hpp"
#include "Content/NativeText.hpp"

namespace VS::Content {
inline constexpr std::string_view kCompactFontId = "font.ui.compact";
inline constexpr char kCompactFontPath[] = "text/fonts/compact.font.json";
inline constexpr ConverterVersion kCompactFontConverter{
    .name = "compact-font-json",
    .version = 1,
};
inline constexpr std::string_view kCompactFontSource = "BATTLE/BATTLE.PRG";
inline constexpr std::string_view kCompactFontSchema = "vs.compact-font";
inline constexpr std::uint32_t kCompactFontSchemaVersion = 1;
inline constexpr std::size_t kCompactGlyphCount = 'Z' - ' ' + 1;
inline constexpr std::size_t kCompactCapitals = 26;

struct CompactFont {
  // ASCII space through Z. An absent cell has no advance.
  std::array<GlyphMetric, kCompactGlyphCount> glyphs{};
  std::array<int, kCompactCapitals * kCompactCapitals> trims{};
};

struct CompactFontAsset {
  NativeImage atlas;
  CompactFont metrics;
};

[[nodiscard]] std::expected<CompactFont, std::string> ParseCompactFont(
    std::span<const std::byte> bytes, const NativeImage& hud);
[[nodiscard]] std::expected<NativeImage, std::string> LoadCompactFontAtlas(
    const std::filesystem::path& root, const ConversionManifest& manifest);
[[nodiscard]] std::expected<CompactFontAsset, std::string> LoadCompactFont(
    const std::filesystem::path& root, const ConversionManifest& manifest);
[[nodiscard]] std::expected<CompactFontAsset, std::string>
LoadLiveCompactFont();
}  // namespace VS::Content
