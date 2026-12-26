#pragma once

#include <cstddef>
#include <expected>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "Content/ConversionManifest.hpp"

namespace VS::Content {
inline constexpr std::string_view kFontMetricsSource = "BATTLE/BATTLE.PRG";
inline constexpr char kPrimaryFontImage[] = "image.system.primary-font";

struct FontMetricsSpec {
  std::string_view id;
  std::string_view path;
  std::string_view image;
  ConverterVersion converter;
  std::string_view command;
  std::string_view source = kFontMetricsSource;
};

[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
ReadFontMetrics(const std::filesystem::path& root,
                const ConversionManifest& manifest,
                const FontMetricsSpec& spec);
}  // namespace VS::Content
