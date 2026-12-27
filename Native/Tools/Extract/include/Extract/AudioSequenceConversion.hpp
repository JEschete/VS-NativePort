#pragma once

#include <expected>
#include <filesystem>
#include <string>

#include "Extract/WorkshopRecipeConversion.hpp"

namespace VS::Extract {
[[nodiscard]] std::expected<TableConversionReport, std::string>
ConvertAudioSequences(const std::filesystem::path& root, bool force);
}  // namespace VS::Extract
