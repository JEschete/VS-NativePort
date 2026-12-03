#pragma once

#include <chrono>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>

#include <catch2/catch_test_macros.hpp>

#include "Content/DataStore.hpp"
#include "Platform/Paths.hpp"

namespace VS::test_support {
// Writes `text` to `path` under `root`, creating its folders.
inline void WriteTestFile(const std::filesystem::path& root,
                          std::string_view path, std::string_view text) {
  const auto file = root / Platform::Utf8Path(path);
  std::filesystem::create_directories(file.parent_path());
  std::ofstream stream(file, std::ios::binary | std::ios::trunc);
  stream << text;
  REQUIRE(stream.good());
}

// The bytes of `file`, which must exist.
inline std::string ReadTestFile(const std::filesystem::path& file) {
  std::ifstream stream(file, std::ios::binary);
  REQUIRE(stream.good());
  return {std::istreambuf_iterator<char>(stream), {}};
}

// `text` with its first `from` replaced by `to`; `from` must occur.
inline std::string ReplacedOnce(std::string text, std::string_view from,
                                std::string_view to) {
  const auto at = text.find(from);
  REQUIRE(at != std::string::npos);
  text.replace(at, from.size(), to);
  return text;
}

// A throwaway data root under build\<family>\ that is the active DataStore
// until it is destroyed, then restores the previous store and deletes itself.
class ScratchDataRoot {
 public:
  explicit ScratchDataRoot(std::string_view family)
      : root_(std::format(
            "build\\{}\\{}-{}", family,
            std::chrono::steady_clock::now().time_since_epoch().count(),
            sequence++)) {}
  // NOLINTNEXTLINE(bugprone-exception-escape): error_code cleanup.
  ~ScratchDataRoot() {
    restore_.Restore();
    std::error_code error;
    std::filesystem::remove_all(root_, error);
  }
  ScratchDataRoot(const ScratchDataRoot&) = delete;
  ScratchDataRoot& operator=(const ScratchDataRoot&) = delete;
  ScratchDataRoot(ScratchDataRoot&&) = delete;
  ScratchDataRoot& operator=(ScratchDataRoot&&) = delete;

  [[nodiscard]] const std::filesystem::path& Root() const { return root_; }
  void Write(std::string_view path, std::string_view text) const {
    WriteTestFile(root_, path, text);
  }
  void Open() const {
    auto opened = Content::DataStore::Open(root_);
    if (!opened) FAIL(opened.error());
  }

 private:
  Content::DataStore::ScopedOverride restore_;
  std::filesystem::path root_;
  static inline unsigned sequence = 0;
};
}  // namespace VS::test_support
