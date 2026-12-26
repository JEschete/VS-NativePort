#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <list>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/DataStore.hpp"
#include "Core/Sha256.hpp"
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

  [[nodiscard]] const std::filesystem::path& Root() const {
    namespace fs = std::filesystem;
    if (!shared_.empty()) {
      for (const auto& entry : fs::recursive_directory_iterator(shared_)) {
        const auto relative = entry.path().lexically_relative(shared_);
        if (!entry.is_regular_file() || *relative.begin() == ".cache") continue;
        fs::create_directories((root_ / relative).parent_path());
        fs::copy_file(entry.path(), root_ / relative);
      }
      shared_.clear();
    }
    exposed_ = true;
    return root_;
  }
  void Write(std::string_view path, std::string_view text) const {
    WriteTestFile(Root(), path, text);
  }
  void Open() const {
    auto opened = Content::DataStore::Open(Root());
    if (!opened) FAIL(opened.error());
  }

 protected:
  // Share immutable publications until a caller asks for the writable root.
  // From then on it can contain extra files (e.g. layers) outside the key.
  template <typename... Fields, typename WriteFiles>
  void PublishCached(std::tuple<const Fields&...> key, WriteFiles write) const {
    if (exposed_) {
      write(root_);
      Open();
      return;
    }
    using Publication = std::pair<std::tuple<Fields...>, std::filesystem::path>;
    static std::list<Publication> publications;
    const auto found = std::ranges::find_if(
        publications,
        [&](const auto& publication) { return publication.first == key; });
    if (found == publications.end()) {
      const ScratchDataRoot staging("test-catalog-cache");
      write(staging.Root());
      publications.emplace_front(key, staging.PublishFiles());
      constexpr std::size_t kMaxPublications = 16;
      if (publications.size() > kMaxPublications) publications.pop_back();
    } else {
      publications.splice(publications.begin(), publications, found);
    }
    shared_ = publications.front().second;
    auto opened = Content::DataStore::OpenShared(shared_);
    if (!opened) FAIL(opened.error());
  }

 private:
  // The same inputs in a later process reuse the compiled catalog on disk.
  [[nodiscard]] std::filesystem::path PublishFiles() const {
    namespace fs = std::filesystem;
    std::vector<fs::path> files;
    for (const auto& entry : fs::recursive_directory_iterator(root_)) {
      if (entry.is_regular_file()) {
        files.push_back(entry.path().lexically_relative(root_));
      }
    }
    std::ranges::sort(files);
    Core::Sha256 hash;
    for (const auto& file : files) {
      const auto name = file.generic_u8string();
      const auto bytes = ReadTestFile(root_ / file);
      const auto length = static_cast<std::uint64_t>(name.size());
      const auto size = static_cast<std::uint64_t>(bytes.size());
      hash.Update(std::as_bytes(std::span{&length, 1}));
      hash.Update(std::as_bytes(std::span{name}));
      hash.Update(std::as_bytes(std::span{&size, 1}));
      hash.Update(std::as_bytes(std::span{bytes}));
    }
    const auto copy = root_.parent_path() / Core::HexOf(hash.Finish());
    const auto manifest = copy / Content::DataStore::ManifestName;
    if (!fs::exists(manifest)) {
      std::error_code error;
      fs::rename(root_, copy, error);
      // A concurrent publication of the same inputs may have won the rename.
      if (error && !fs::exists(manifest)) FAIL(error.message());
    }
    return copy;
  }

  Content::DataStore::ScopedOverride restore_;
  std::filesystem::path root_;
  mutable std::filesystem::path shared_;
  mutable bool exposed_ = false;
  static inline unsigned sequence = 0;
};
}  // namespace VS::test_support
