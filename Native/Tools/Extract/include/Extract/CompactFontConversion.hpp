#pragma once

#include <array>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <span>
#include <string>

#include "Content/CompactFont.hpp"
#include "Content/JsonText.hpp"

namespace VS::Extract {
inline constexpr std::size_t kCompactMetricsOffset = 0x82F08;
inline constexpr std::size_t kCompactMetricsBytes = 264;
using CompactMetricsBytes = std::array<std::byte, kCompactMetricsBytes>;

[[nodiscard]] std::expected<Content::JsonDocument, std::string>
DecodeCompactMetrics(std::span<const std::byte> bytes);
[[nodiscard]] std::expected<CompactMetricsBytes, std::string>
EncodeCompactMetrics(const Content::CompactFont& font);
[[nodiscard]] std::expected<void, std::string> ConvertCompactFont(
    const std::filesystem::path& root, bool force);
}  // namespace VS::Extract
