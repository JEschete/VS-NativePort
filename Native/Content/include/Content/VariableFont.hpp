#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "Content/FontMetrics.hpp"

namespace VS::Content {
inline constexpr std::string_view kVariableFontId = "font.ui.variable";
inline constexpr char kVariableFontPath[] = "text/fonts/variable.font.json";
inline constexpr std::string_view kVariableFontSchema = "vs.variable-font";
inline constexpr std::uint32_t kVariableFontSchemaVersion = 1;
inline constexpr FontMetricsSpec kVariableFontSpec{
    kVariableFontId,   kVariableFontPath,
    kPrimaryFontImage, {.name = "variable-font-json", .version = 1},
    "variable-font",
};
inline constexpr std::size_t kVariableFontBankSize = 189;
inline constexpr std::size_t kVariableFontSlots = 2 * kVariableFontBankSize;
inline constexpr std::size_t kVariableFontFirstBlank = 107;
inline constexpr std::size_t kVariableFontLastBlank = 133;
inline constexpr std::size_t kVariableFontFirstArrow = 186;
inline constexpr std::array kContinuationKeys{"late", "middle", "early"};

// The fixed-cell renderer indexes the two grids consecutively. The three
// continuation cells animate in reverse atlas order.
using VariableFontAdvances = std::array<std::uint16_t, kVariableFontSlots>;
[[nodiscard]] std::optional<std::uint32_t> VariableFontCell(
    std::string_view identity);
[[nodiscard]] std::expected<VariableFontAdvances, std::string>
ParseVariableFont(std::span<const std::byte> bytes,
                  const FontMetricsSpec& spec = kVariableFontSpec);
[[nodiscard]] std::expected<VariableFontAdvances, std::string> LoadVariableFont(
    const std::filesystem::path& root, const ConversionManifest& manifest,
    const FontMetricsSpec& spec = kVariableFontSpec);
[[nodiscard]] std::expected<VariableFontAdvances, std::string>
LoadLiveVariableFont();
}  // namespace VS::Content
