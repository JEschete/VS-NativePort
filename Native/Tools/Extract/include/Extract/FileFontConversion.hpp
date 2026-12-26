#pragma once

#include <cstddef>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

#include "Content/FileFonts.hpp"

namespace VS::Extract {
inline constexpr std::size_t kDataFileMetricsOffset = 0x7B38;
inline constexpr std::size_t kTitleFileMetricsOffset = 0xA114;

[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
EncodeFileMetrics(const Content::VariableFontAdvances& widths);
[[nodiscard]] std::expected<std::string, std::string> DecodeFileMetrics(
    std::span<const std::byte> original, const Content::FontMetricsSpec& spec);
[[nodiscard]] std::expected<void, std::string> ConvertFileFonts(
    const std::filesystem::path& root, bool force);
}  // namespace VS::Extract
