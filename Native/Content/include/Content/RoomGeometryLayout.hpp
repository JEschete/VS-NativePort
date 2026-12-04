#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <vector>

// Where a room's geometry section (MPD room section 0, #198) keeps its groups
// and polygons, which other sections address by byte offset: texture effects
// name a polygon by the offset of its record, swings a group by the offset of
// its record. The section is a word group count N, N 64-byte group records,
// then one polygon block per group in group order: a word triangle count, a
// word quad count, the 32-byte triangles and the 40-byte quads. Each group
// record's word at +28 is its block's offset. Authored rooms derive those
// offsets, so only this canonical layout is accepted.
namespace VS::Content {

inline constexpr std::size_t kRoomGeometryGroupBytes = 64;
inline constexpr std::size_t kRoomGeometryBlockOffsetAt = 28;
inline constexpr std::size_t kRoomPolygonBlockHeaderBytes = 8;
inline constexpr std::size_t kRoomTriangleBytes = 32;
inline constexpr std::size_t kRoomQuadBytes = 40;

enum class RoomPolygonKind : std::uint8_t { kTriangle, kQuad };

// A polygon by its group, its kind and its record's index among that kind in
// the group's block (record order is draw order between equal depths).
struct RoomPolygonRef {
  std::uint32_t group = 0;
  RoomPolygonKind kind = RoomPolygonKind::kTriangle;
  std::uint32_t index = 0;
  bool operator==(const RoomPolygonRef&) const = default;
};

struct RoomGeometryGroupCounts {
  std::uint32_t triangles = 0;
  std::uint32_t quads = 0;
  bool operator==(const RoomGeometryGroupCounts&) const = default;
};

// Each group's polygon counts in group order; no groups for a room without
// geometry.
struct RoomGeometryLayout {
  std::vector<RoomGeometryGroupCounts> groups;
  bool operator==(const RoomGeometryLayout&) const = default;
};

// The layout of `geometry`; no groups for an empty section. Refuses a section
// without groups, group records or blocks past its end, a block that is not
// where the one before it (or the last group record) ends, and bytes after
// the last block. Errors name the group at fault.
[[nodiscard]] std::expected<RoomGeometryLayout, std::string>
MeasureRoomGeometry(std::span<const std::byte> geometry);
// The size of the section `layout` describes; 0 without groups.
[[nodiscard]] std::size_t RoomGeometryBytes(const RoomGeometryLayout& layout);
// The offset of group `group`'s record.
[[nodiscard]] std::size_t RoomGeometryGroupOffset(std::uint32_t group);
// The offset of group `group`'s polygon block.
[[nodiscard]] std::expected<std::size_t, std::string> RoomGeometryBlockOffset(
    const RoomGeometryLayout& layout, std::uint32_t group);
// The offset of `polygon`'s record.
[[nodiscard]] std::expected<std::size_t, std::string> RoomPolygonOffset(
    const RoomGeometryLayout& layout, RoomPolygonRef polygon);
// The polygon whose record starts at `offset`.
[[nodiscard]] std::expected<RoomPolygonRef, std::string> RoomPolygonAt(
    const RoomGeometryLayout& layout, std::size_t offset);
// The group whose record starts at `offset`.
[[nodiscard]] std::expected<std::uint32_t, std::string> RoomGeometryGroupAt(
    const RoomGeometryLayout& layout, std::size_t offset);

}  // namespace VS::Content
