#pragma once

#include <array>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

#include "Content/VariableFont.hpp"

namespace VS::Extract {
inline constexpr std::size_t kVariableMetricsOffset = 0x83010;
inline constexpr auto kVariableMetricsBytes = Content::kVariableFontSlots + 2;
using VariableMetricsBytes = std::array<std::byte, kVariableMetricsBytes>;

[[nodiscard]] std::expected<std::string, std::string> FormatVariableMetrics(
    const Content::VariableFontAdvances& widths,
    const Content::FontMetricsSpec& spec, std::string_view label);
[[nodiscard]] std::expected<std::string, std::string> DecodeVariableMetrics(
    std::span<const std::byte> source);
[[nodiscard]] std::expected<VariableMetricsBytes, std::string>
EncodeVariableMetrics(const Content::VariableFontAdvances& widths);
[[nodiscard]] std::expected<void, std::string> ConvertVariableFont(
    const std::filesystem::path& root, bool force);
}  // namespace VS::Extract
