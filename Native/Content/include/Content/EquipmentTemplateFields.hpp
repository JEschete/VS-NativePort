#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <string>
#include <string_view>

#include "Content/CatalogTable.hpp"
#include "Content/MaterialCatalog.hpp"

namespace VS::Content::equipment_fields {

constexpr ColumnSpec Quantity(std::string_view name,
                              std::string_view description) {
  return {.name = name,
          .minimum = 0,
          .maximum = std::numeric_limits<std::uint32_t>::max(),
          .references = {},
          .description = description,
          .optional = true};
}

constexpr ColumnSpec Rating(std::string_view name,
                            std::string_view description) {
  return {.name = name,
          .minimum = std::numeric_limits<std::int32_t>::min(),
          .maximum = std::numeric_limits<std::int32_t>::max(),
          .references = {},
          .description = description,
          .optional = true};
}

template <std::size_t kCount>
std::array<std::int32_t, kCount> Ratings(const TableRow& row,
                                         std::size_t start) {
  std::array<std::int32_t, kCount> values{};
  for (std::size_t index = 0; index < kCount; ++index) {
    values[index] = static_cast<std::int32_t>(row.values[start + index]);
  }
  return values;
}

inline std::expected<void, std::string> CheckMaterial(
    const TableRow& row, std::size_t column, const MaterialCatalog& materials) {
  const auto found =
      std::ranges::find(materials, row.cells[column], &MaterialDefinition::id);
  if (found == materials.end() || found->legacy_id >= kMaterialIds.size() ||
      kMaterialIds[found->legacy_id] != found->id) {
    return std::unexpected(CellError(row.source, row.line, "material",
                                     "missing or incompatible material"));
  }
  return {};
}

}  // namespace VS::Content::equipment_fields
