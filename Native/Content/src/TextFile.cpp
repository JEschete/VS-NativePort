#include "Content/TextFile.hpp"

#include <format>
#include <fstream>
#include <iterator>
#include <string>

#include "Platform/Paths.hpp"

namespace VS::Content {

std::expected<std::string, std::string> ReadTextFile(
    const std::filesystem::path& path) {
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    return std::unexpected(
        std::format("cannot read {}", Platform::PathText(path)));
  }
  std::string text(std::istreambuf_iterator<char>(file), {});
  if (file.bad()) {
    return std::unexpected(
        std::format("cannot read {}", Platform::PathText(path)));
  }
  return text;
}

}  // namespace VS::Content
