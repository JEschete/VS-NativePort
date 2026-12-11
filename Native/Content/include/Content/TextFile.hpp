#pragma once

#include <expected>
#include <filesystem>
#include <string>

namespace VS::Content {

[[nodiscard]] std::expected<std::string, std::string> ReadTextFile(
    const std::filesystem::path& path);

}  // namespace VS::Content
