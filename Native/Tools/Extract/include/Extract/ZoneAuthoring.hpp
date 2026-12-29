#pragma once

#include <cstddef>
#include <expected>
#include <filesystem>
#include <string>

namespace VS::Extract {

struct ZoneAuthoringReport {
  std::size_t renamed_columns = 0;
  std::size_t split_columns = 0;
  std::size_t retired_columns = 0;
  std::size_t named_values = 0;
  std::size_t resigned_values = 0;
  std::size_t decoded_texts = 0;
  std::size_t written = 0;
  std::size_t removed = 0;  // retired enemy template tables and schemas
};

// Upgrades existing native zone tables without reconverting source assets or
// replacing authored values, and deletes the enemy template tables older
// versions published (#199). The converter version is published before the
// retired files are deleted.
[[nodiscard]] std::expected<ZoneAuthoringReport, std::string>
UpgradeZoneAuthoring(const std::filesystem::path& root);

[[nodiscard]] std::expected<std::size_t, std::string> UpgradeWorldRoles(
    const std::filesystem::path& root);

[[nodiscard]] std::expected<std::size_t, std::string> UpgradeZoneImages(
    const std::filesystem::path& root);

}  // namespace VS::Extract
