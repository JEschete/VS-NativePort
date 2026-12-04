// Group and polygon offsets in room geometry sections (RoomGeometryLayout.hpp).
#include "Content/RoomGeometryLayout.hpp"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <utility>

#include "Content/MpdFields.hpp"

namespace VS::Content {
namespace {

using mpd::kWordBytes;
using mpd::U32;

[[nodiscard]] std::size_t BlockBytes(const RoomGeometryGroupCounts& counts) {
  return kRoomPolygonBlockHeaderBytes +
         (std::size_t{counts.triangles} * kRoomTriangleBytes) +
         (std::size_t{counts.quads} * kRoomQuadBytes);
}

[[nodiscard]] std::size_t FirstBlockOffset(std::size_t groups) {
  return kWordBytes + (groups * kRoomGeometryGroupBytes);
}

// The index of the `kind` polygon `from` bytes into its kind's records;
// nothing when `from` falls inside one.
[[nodiscard]] std::optional<std::uint32_t> PolygonIndex(RoomPolygonKind kind,
                                                        std::size_t from) {
  if (kind == RoomPolygonKind::kQuad) {
    if (from % kRoomQuadBytes != 0) {
      return std::nullopt;
    }
    return static_cast<std::uint32_t>(from / kRoomQuadBytes);
  }
  if (from % kRoomTriangleBytes != 0) {
    return std::nullopt;
  }
  return static_cast<std::uint32_t>(from / kRoomTriangleBytes);
}

// Reads group `group`'s block at `expected`, the only offset the canonical
// layout allows.
[[nodiscard]] std::expected<RoomGeometryGroupCounts, std::string> MeasureBlock(
    std::span<const std::byte> geometry, std::uint32_t group,
    std::size_t expected) {
  const std::size_t record = RoomGeometryGroupOffset(group);
  const std::size_t block = U32(geometry, record + kRoomGeometryBlockOffsetAt);
  if (block != expected) {
    return std::unexpected(
        std::format("geometry group {} polygon block is at {:#x}, not {:#x} "
                    "where the one before it ends",
                    group, block, expected));
  }
  if (block + kRoomPolygonBlockHeaderBytes > geometry.size()) {
    return std::unexpected(std::format(
        "geometry group {} polygon block passes the section end", group));
  }
  const RoomGeometryGroupCounts counts{
      .triangles = U32(geometry, block),
      .quads = U32(geometry, block + kWordBytes),
  };
  if (BlockBytes(counts) > geometry.size() - block) {
    return std::unexpected(std::format(
        "geometry group {}'s {} triangles and {} quads pass the section end",
        group, counts.triangles, counts.quads));
  }
  return counts;
}

[[nodiscard]] std::expected<void, std::string> CheckGroup(
    const RoomGeometryLayout& layout, std::uint32_t group) {
  if (group >= layout.groups.size()) {
    return std::unexpected(
        std::format("geometry group {} is past the {} groups", group,
                    layout.groups.size()));
  }
  return {};
}

}  // namespace

std::expected<RoomGeometryLayout, std::string> MeasureRoomGeometry(
    std::span<const std::byte> geometry) {
  RoomGeometryLayout layout;
  if (geometry.empty()) {
    return layout;
  }
  if (geometry.size() < kWordBytes) {
    return std::unexpected("geometry section is shorter than its group count");
  }
  const std::size_t groups = U32(geometry, 0);
  if (groups == 0) {
    return std::unexpected("geometry section has no groups");
  }
  if (groups > (geometry.size() - kWordBytes) / kRoomGeometryGroupBytes) {
    return std::unexpected(std::format(
        "geometry section's {} group records pass its end", groups));
  }
  std::size_t next = FirstBlockOffset(groups);
  for (std::uint32_t group = 0; group < groups; ++group) {
    auto counts = MeasureBlock(geometry, group, next);
    if (!counts) {
      return std::unexpected(std::move(counts).error());
    }
    next += BlockBytes(*counts);
    layout.groups.push_back(*counts);
  }
  if (next != geometry.size()) {
    return std::unexpected(std::format(
        "geometry section has {} bytes after its last polygon block",
        geometry.size() - next));
  }
  return layout;
}

std::size_t RoomGeometryBytes(const RoomGeometryLayout& layout) {
  if (layout.groups.empty()) {
    return 0;
  }
  std::size_t bytes = FirstBlockOffset(layout.groups.size());
  for (const RoomGeometryGroupCounts& counts : layout.groups) {
    bytes += BlockBytes(counts);
  }
  return bytes;
}

std::size_t RoomGeometryGroupOffset(std::uint32_t group) {
  return kWordBytes + (std::size_t{group} * kRoomGeometryGroupBytes);
}

std::expected<std::size_t, std::string> RoomGeometryBlockOffset(
    const RoomGeometryLayout& layout, std::uint32_t group) {
  if (auto checked = CheckGroup(layout, group); !checked) {
    return std::unexpected(std::move(checked).error());
  }
  std::size_t offset = FirstBlockOffset(layout.groups.size());
  for (std::uint32_t before = 0; before < group; ++before) {
    offset += BlockBytes(layout.groups[before]);
  }
  return offset;
}

std::expected<std::size_t, std::string> RoomPolygonOffset(
    const RoomGeometryLayout& layout, RoomPolygonRef polygon) {
  auto block = RoomGeometryBlockOffset(layout, polygon.group);
  if (!block) {
    return block;
  }
  const RoomGeometryGroupCounts& counts = layout.groups[polygon.group];
  const std::size_t triangles = *block + kRoomPolygonBlockHeaderBytes;
  if (polygon.kind == RoomPolygonKind::kTriangle) {
    if (polygon.index >= counts.triangles) {
      return std::unexpected(
          std::format("geometry group {} has no triangle {} (it has {})",
                      polygon.group, polygon.index, counts.triangles));
    }
    return triangles + (std::size_t{polygon.index} * kRoomTriangleBytes);
  }
  if (polygon.index >= counts.quads) {
    return std::unexpected(
        std::format("geometry group {} has no quad {} (it has {})",
                    polygon.group, polygon.index, counts.quads));
  }
  return triangles + (std::size_t{counts.triangles} * kRoomTriangleBytes) +
         (std::size_t{polygon.index} * kRoomQuadBytes);
}

std::expected<RoomPolygonRef, std::string> RoomPolygonAt(
    const RoomGeometryLayout& layout, std::size_t offset) {
  std::size_t block = FirstBlockOffset(layout.groups.size());
  for (std::uint32_t group = 0; group < layout.groups.size(); ++group) {
    const RoomGeometryGroupCounts& counts = layout.groups[group];
    const std::size_t triangles = block + kRoomPolygonBlockHeaderBytes;
    const std::size_t quads =
        triangles + (std::size_t{counts.triangles} * kRoomTriangleBytes);
    block += BlockBytes(counts);
    if (offset < triangles || offset >= block) {
      continue;
    }
    const RoomPolygonKind kind =
        offset >= quads ? RoomPolygonKind::kQuad : RoomPolygonKind::kTriangle;
    const auto index = PolygonIndex(
        kind, offset - (kind == RoomPolygonKind::kQuad ? quads : triangles));
    if (!index) {
      break;
    }
    return RoomPolygonRef{.group = group, .kind = kind, .index = *index};
  }
  return std::unexpected(std::format(
      "geometry offset {:#x} is not the start of a polygon", offset));
}

std::expected<std::uint32_t, std::string> RoomGeometryGroupAt(
    const RoomGeometryLayout& layout, std::size_t offset) {
  if (offset >= kWordBytes &&
      (offset - kWordBytes) % kRoomGeometryGroupBytes == 0) {
    const std::size_t group = (offset - kWordBytes) / kRoomGeometryGroupBytes;
    if (group < layout.groups.size()) {
      return static_cast<std::uint32_t>(group);
    }
  }
  return std::unexpected(std::format(
      "geometry offset {:#x} is not the start of a group record", offset));
}

}  // namespace VS::Content
