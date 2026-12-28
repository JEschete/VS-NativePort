#pragma once

#include <expected>
#include <filesystem>
#include <string>
#include <string_view>

namespace VS::Extract {
inline constexpr std::string_view kSaveFontOrigin{
    "G02022 base bank: 128*108 bytes at 0x46B68; 16 palette words at "
    "each of 8 palette rows starting at 0x54A68.",
};
inline constexpr std::string_view kSaveFontLabel{
    "Save prompt glyphs and palettes",
};

// Two MCMAN choices plus native-owned save status messages; only the first
// English font bank from TITLE, not the full module/SYSTEM image corpus.
[[nodiscard]] std::expected<void, std::string> ConvertSaveText(
    const std::filesystem::path& root, bool force);
}  // namespace VS::Extract
