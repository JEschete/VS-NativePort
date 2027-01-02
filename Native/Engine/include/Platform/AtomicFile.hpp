#pragma once

#include <compare>
#include <expected>
#include <filesystem>
#include <string>
#include <string_view>

namespace VS::Platform {

// Normalized path ordering: Windows ordinal case-insensitive, Linux bytewise.
// A platform comparison failure throws std::system_error.
[[nodiscard]] std::strong_ordering CompareFilePaths(
    const std::filesystem::path& left, const std::filesystem::path& right);

// Writes a private sibling temporary file, closes it, then replaces the target
// with one rename. Failure leaves the existing target intact.
[[nodiscard]] std::expected<void, std::string> WriteFileAtomically(
    const std::filesystem::path& path, std::string_view contents);

}  // namespace VS::Platform
