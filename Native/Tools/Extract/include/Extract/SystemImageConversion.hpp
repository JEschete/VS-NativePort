#pragma once

#include <expected>
#include <filesystem>
#include <string>
#include <vector>

#include "Extract/ImageConversion.hpp"

namespace VS::Extract {
[[nodiscard]] std::expected<ConverterBatch, std::string> PrepareSystemImages(
    const std::filesystem::path& root, const RunStart& start, bool force,
    std::vector<ConvertedImage>& converted, ImageConversionReport& report);

[[nodiscard]] std::expected<ImageConversionReport, std::string>
ConvertDiscSystemImages(const std::filesystem::path& root, bool force);
}  // namespace VS::Extract
