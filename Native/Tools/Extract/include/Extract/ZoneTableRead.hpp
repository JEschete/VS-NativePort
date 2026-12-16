#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <utility>

#include "Content/ZoneTables.hpp"

namespace VS::Extract::zone_table_read {

using RoomIds =
    // NOLINTNEXTLINE(whitespace/indent_namespace): wrapped type alias.
    std::map<std::pair<std::string, std::int64_t>, std::string, std::less<>>;

inline std::size_t ColumnOf(const Content::TableSpec& spec,
                            std::string_view name) {
  const auto found =
      std::ranges::find(spec.columns, name, &Content::ColumnSpec::name);
  return static_cast<std::size_t>(found - spec.columns.begin());
}

inline std::expected<RoomIds, std::string> RoomIdsOf(std::string_view rooms) {
  const auto& spec = Content::ZoneTableSpec(Content::ZoneTable::kRooms);
  auto rows = Content::ReadTable(
      spec, rooms, Content::ZoneTablePath(Content::ZoneTable::kRooms));
  if (!rows) return std::unexpected(rows.error());
  const std::size_t zone = ColumnOf(spec, "zone");
  const std::size_t slot = ColumnOf(spec, "slot");
  const std::size_t room = ColumnOf(spec, "room");
  RoomIds ids;
  for (const auto& row : *rows) {
    ids.emplace(std::pair{row.cells[zone], row.values[slot]}, row.cells[room]);
  }
  return ids;
}

}  // namespace VS::Extract::zone_table_read
