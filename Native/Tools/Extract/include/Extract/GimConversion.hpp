#pragma once

#include <expected>
#include <string>
#include <vector>

#include "Content/GimComposition.hpp"
#include "Extract/ImageConversion.hpp"

namespace VS::Extract {

[[nodiscard]] std::expected<std::vector<Content::ConversionOutput>, std::string>
GimOutputsOf(const SourceFile& source);
[[nodiscard]] std::expected<std::vector<ConvertedImage>, std::string>
ConvertGimFile(const SourceFile& source);

}  // namespace VS::Extract
