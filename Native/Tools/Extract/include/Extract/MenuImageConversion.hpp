#pragma once

#include <expected>
#include <filesystem>
#include <string>
#include <vector>

#include "Content/MenuImages.hpp"
#include "Extract/ImageConversion.hpp"

namespace VS::Extract {

[[nodiscard]] std::expected<ConvertedImage, std::string> ConvertMapBackground(
    const SourceFile& source);
[[nodiscard]] std::expected<ConvertedImage, std::string> ConvertGameOverImage(
    const SourceFile& source, const SourceFile& menu);

[[nodiscard]] std::expected<ConverterBatch, std::string> PrepareMenuImages(
    const std::filesystem::path& root, const RunStart& start,
    Content::ConverterVersion converter, bool force,
    std::vector<ConvertedImage>& converted, ImageConversionReport& report);

}  // namespace VS::Extract
