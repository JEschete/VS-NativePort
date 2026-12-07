#pragma once

#include <algorithm>
#include <cstdint>
#include <expected>
#include <format>
#include <limits>
#include <numeric>
#include <string>
#include <string_view>
#include <vector>

namespace VS::Content {

template <typename Definition>
[[nodiscard]] std::expected<std::vector<std::uint32_t>, std::string>
BuildCatalogIndex(const std::vector<Definition>& definitions,
                  std::string_view kind) {
  if (definitions.size() > std::numeric_limits<std::uint32_t>::max()) {
    return std::unexpected(
        std::format("{} catalog exceeds the native handle range", kind));
  }
  std::vector<std::uint32_t> indices(definitions.size());
  std::iota(indices.begin(), indices.end(), 0U);
  const auto id_at = [&](std::uint32_t index) {
    return std::string_view(definitions[index].id);
  };
  std::ranges::sort(indices, {}, id_at);
  const auto duplicate = std::ranges::adjacent_find(indices, {}, id_at);
  if (duplicate != indices.end()) {
    return std::unexpected(
        std::format("{} {}: duplicate id", kind, definitions[*duplicate].id));
  }
  return indices;
}

}  // namespace VS::Content
