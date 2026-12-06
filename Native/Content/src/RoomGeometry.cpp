// Room geometry records and their zone texture bindings (RoomGeometry.hpp).
#include "Content/RoomGeometry.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/MpdFields.hpp"

namespace VS::Content {
namespace {
using Bytes = std::span<const std::byte>;
using Out = std::span<std::byte>;
using Check = std::expected<void, std::string>;
template <typename T>
using Result = std::expected<T, std::string>;
using mpd::PutU16;
using mpd::PutU32;
using mpd::PutU8;
using mpd::S16;
using mpd::S32;
using mpd::S8;
using mpd::U16;
using mpd::U8;

// Group record fields, kRoomGeometryGroupBytes long.
constexpr std::size_t kFacingMaskAt = 0;
constexpr std::size_t kFlagsAt = 1;
constexpr std::size_t kDepthBiasAt = 2;
constexpr std::size_t kOriginAt = 4;
constexpr std::size_t kAnglesAt = 16;
constexpr std::size_t kViewAt = 32;
constexpr std::size_t kViewRotationCount = 9;
constexpr std::size_t kViewDiagonalStride = 4;  // elements 0, 4 and 8
constexpr std::int16_t kViewOne = 0x1000;       // 1.0 in Q12
// The flags byte holds bits 8-15 of the group's flags halfword.
constexpr std::uint8_t kHiddenBit = 0x01;
constexpr std::uint8_t kUnreadBit = 0x02;
constexpr std::uint8_t kCameraFacingBit = 0x04;
constexpr std::uint8_t kFullPrecisionBit = 0x08;
constexpr std::uint8_t kDisabledBit = 0x10;
constexpr unsigned kSubdivisionShift = 5;
constexpr std::uint8_t kSubdivisionMask = 0x03;
constexpr std::uint8_t kThirdPersonBit = 0x80;
// Corner offsets from corner 0 are eighths unless the group is
// full_precision.
constexpr unsigned kEighthShift = 3;
constexpr std::int32_t kEighth = std::int32_t{1} << kEighthShift;

// Polygon record fields: kRoomTriangleBytes or kRoomQuadBytes long.
constexpr std::size_t kBaseAt = 0;
constexpr std::array<std::size_t, kRoomQuadCornerCount> kCornerAt{0, 6, 9, 32};
constexpr std::array<std::size_t, kRoomQuadCornerCount> kColorAt{
    12,
    16,
    20,
    36,
};
constexpr std::array<std::size_t, kRoomQuadCornerCount> kUAt{24, 28, 19, 35};
constexpr std::array<std::size_t, kRoomQuadCornerCount> kVAt{25, 29, 23, 39};
constexpr std::size_t kCommandAt = 15;
constexpr std::size_t kClutAt = 26;
constexpr std::size_t kPageAt = 30;
constexpr std::uint8_t kCommandMask = 0xF4;
constexpr std::uint8_t kCommandBase = 0x34;  // a textured, shaded polygon
constexpr std::uint8_t kCommandQuad = 0x08;
constexpr std::uint8_t kCommandDoubleSided = 0x01;
constexpr std::uint8_t kCommandSemi = 0x02;
// Page word bits a room polygon may set: the column and the blend.
constexpr std::uint16_t kPageBits = 0x6F;
constexpr std::uint16_t kPageBlendBits = 0x60;
constexpr std::uint16_t kClutUnusedBit = 0x8000;

// Texture binding: a page is 64 VRAM columns wide and a VRAM column holds
// four 4-bit texels.
constexpr std::uint32_t kPageColumns = 64;
constexpr std::uint32_t kTexelsPerColumn = 4;

constexpr std::array<char, 3> kAxisNames{'x', 'y', 'z'};

std::string_view KindName(RoomPolygonKind kind) {
  return kind == RoomPolygonKind::kQuad ? "quad" : "triangle";
}

std::size_t CornerCount(RoomPolygonKind kind) {
  return kind == RoomPolygonKind::kQuad ? kRoomQuadCornerCount
                                        : kRoomTriangleCornerCount;
}

std::string PolygonWhere(RoomPolygonRef polygon) {
  return std::format("geometry group {} {} {}", polygon.group,
                     KindName(polygon.kind), polygon.index);
}

bool FitsHalfword(std::int64_t value) {
  return value >= std::numeric_limits<std::int16_t>::min() &&
         value <= std::numeric_limits<std::int16_t>::max();
}

// --- Validation.

Check ValidateWords(const RoomPolygon& polygon, const std::string& where) {
  if ((polygon.texture_page & ~kPageBits) != 0) {
    return std::unexpected(
        std::format("{}: texture page word {:#06x} is not a 4-bit page at y 0",
                    where, polygon.texture_page));
  }
  if (!polygon.semi_transparent &&
      (polygon.texture_page & kPageBlendBits) != 0) {
    return std::unexpected(std::format(
        "{}: texture page word {:#06x} has a blend but the polygon is opaque",
        where, polygon.texture_page));
  }
  if ((polygon.clut & kClutUnusedBit) != 0) {
    return std::unexpected(std::format("{}: palette word {:#06x} sets bit 15",
                                       where, polygon.clut));
  }
  const std::uint32_t row = RoomClutRow(polygon.clut);
  if (row < kRoomPaletteFirstRow ||
      row >= kRoomPaletteFirstRow + kRoomPaletteRows) {
    return std::unexpected(std::format(
        "{}: palette word {:#06x} is on VRAM row {}; room palettes are rows "
        "{} to {}",
        where, polygon.clut, row, kRoomPaletteFirstRow,
        kRoomPaletteFirstRow + kRoomPaletteRows - 1));
  }
  if (RoomClutColumn(polygon.clut) < kRoomPaletteFirstColumn) {
    return std::unexpected(std::format(
        "{}: palette word {:#06x} is at VRAM column {}; room palettes start "
        "at column {}",
        where, polygon.clut, RoomClutColumn(polygon.clut),
        kRoomPaletteFirstColumn));
  }
  return {};
}

Check ValidatePolygon(const RoomPolygon& polygon, RoomPolygonRef ref) {
  const std::string where = PolygonWhere(ref);
  if (ref.kind == RoomPolygonKind::kTriangle) {
    const std::size_t last = kRoomTriangleCornerCount;
    if (polygon.corners.at(last) != RoomVector() ||
        polygon.uvs.at(last) != RoomUv() ||
        polygon.colors.at(last) != RoomColor()) {
      return std::unexpected(std::format(
          "{}: a triangle's fourth corner, UV and colour must be zero", where));
    }
  }
  // The game draws corners as halfwords (Render/RoomDraw.cpp PolygonCorner).
  for (std::size_t corner = 0; corner < CornerCount(ref.kind); ++corner) {
    for (std::size_t axis = 0; axis < kAxisNames.size(); ++axis) {
      const std::int32_t value = polygon.corners.at(corner).at(axis);
      if (!FitsHalfword(value)) {
        return std::unexpected(
            std::format("{}: corner {} {} {} is past a halfword", where, corner,
                        kAxisNames.at(axis), value));
      }
    }
  }
  return ValidateWords(polygon, where);
}

// The game keeps a group's origin, angles and depth bias as halfwords
// (Render/RoomDraw.cpp InitialRoomGroupState, RoomGroupView).
Check ValidateHalfwords(const RoomVector& vector, std::string_view field,
                        std::uint32_t group) {
  for (std::size_t axis = 0; axis < vector.size(); ++axis) {
    if (!FitsHalfword(vector.at(axis))) {
      return std::unexpected(std::format(
          "geometry group {}: {} {} {} is past a halfword ({} to {})", group,
          field, kAxisNames.at(axis), vector.at(axis),
          std::numeric_limits<std::int16_t>::min(),
          std::numeric_limits<std::int16_t>::max()));
    }
  }
  return {};
}

Check ValidateGroupFields(const RoomGeometryGroup& group, std::uint32_t index) {
  if (group.flags.subdivision > kSubdivisionMask) {
    return std::unexpected(
        std::format("geometry group {}: subdivision {} is past {}", index,
                    group.flags.subdivision, kSubdivisionMask));
  }
  if (!FitsHalfword(group.depth_bias)) {
    return std::unexpected(
        std::format("geometry group {}: depth bias {} is past a halfword",
                    index, group.depth_bias));
  }
  if (auto origin = ValidateHalfwords(group.origin, "origin", index); !origin) {
    return origin;
  }
  return ValidateHalfwords(group.angles, "angle", index);
}

Check ValidatePolygons(std::span<const RoomPolygon> polygons,
                       std::uint32_t group, RoomPolygonKind kind) {
  for (std::size_t index = 0; index < polygons.size(); ++index) {
    const RoomPolygonRef ref{.group = group,
                             .kind = kind,
                             .index = static_cast<std::uint32_t>(index)};
    if (auto valid = ValidatePolygon(polygons[index], ref); !valid) {
      return valid;
    }
  }
  return {};
}

// --- Decoding.

Result<std::int32_t> HalfwordWord(Bytes record, std::size_t at,
                                  std::string_view field, std::size_t axis,
                                  std::uint32_t group) {
  const std::int32_t value = S32(record, at);
  if (!FitsHalfword(value)) {
    return std::unexpected(std::format(
        "geometry group {}: {} {} {:#010x} is not a sign-extended halfword",
        group, field, kAxisNames.at(axis), static_cast<std::uint32_t>(value)));
  }
  return value;
}

Result<RoomVector> HalfwordVector(Bytes record, std::size_t at,
                                  std::string_view field, std::uint32_t group) {
  RoomVector vector{};
  for (std::size_t axis = 0; axis < vector.size(); ++axis) {
    auto value =
        HalfwordWord(record, at + axis * mpd::kWordBytes, field, axis, group);
    if (!value) return std::unexpected(value.error());
    vector.at(axis) = *value;
  }
  return vector;
}

std::optional<RoomGroupViewInit> ViewInitOf(Bytes record) {
  const Bytes view = record.subspan(kViewAt);
  if (std::ranges::count(view, std::byte{}) == std::ranges::ssize(view)) {
    return RoomGroupViewInit::kZero;
  }
  for (std::size_t element = 0; element < kViewRotationCount; ++element) {
    const std::int16_t expected =
        element % kViewDiagonalStride == 0 ? kViewOne : std::int16_t{0};
    if (S16(view, element * mpd::kHalfBytes) != expected) return std::nullopt;
  }
  const Bytes rest = view.subspan(kViewRotationCount * mpd::kHalfBytes);
  if (!std::ranges::all_of(rest,
                           [](std::byte b) { return b == std::byte{}; })) {
    return std::nullopt;
  }
  return RoomGroupViewInit::kIdentity;
}

RoomGroupFlags FlagsOf(std::uint8_t bits) {
  return RoomGroupFlags{
      .hidden = (bits & kHiddenBit) != 0,
      .camera_facing = (bits & kCameraFacingBit) != 0,
      .full_precision = (bits & kFullPrecisionBit) != 0,
      .disabled = (bits & kDisabledBit) != 0,
      .subdivision = static_cast<std::uint8_t>((bits >> kSubdivisionShift) &
                                               kSubdivisionMask),
      .third_person_only = (bits & kThirdPersonBit) != 0,
  };
}

Result<RoomVector> CornerOf(Bytes record, std::size_t corner, unsigned shift,
                            const std::string& where) {
  RoomVector position{};
  for (std::size_t axis = 0; axis < position.size(); ++axis) {
    const std::int32_t base = S16(record, kBaseAt + axis * mpd::kHalfBytes);
    if (corner == 0) {
      position.at(axis) = base;
      continue;
    }
    // The corner's offset from the base is a signed byte.
    // NOLINTNEXTLINE(bugprone-signed-char-misuse)
    const std::int32_t delta = S8(record, kCornerAt.at(corner) + axis);
    const std::int32_t value = base + delta * (std::int32_t{1} << shift);
    if (!FitsHalfword(value)) {
      return std::unexpected(
          std::format("{}: corner {} {} is {}, which wraps past a halfword",
                      where, corner, kAxisNames.at(axis), value));
    }
    position.at(axis) = value;
  }
  return position;
}

Check DecodeCommand(std::uint8_t command, RoomPolygonKind kind,
                    const std::string& where, RoomPolygon& polygon) {
  if ((command & kCommandMask) != kCommandBase) {
    return std::unexpected(
        std::format("{}: command {:#04x} is not a textured, shaded polygon",
                    where, command));
  }
  const bool quad = (command & kCommandQuad) != 0;
  if (quad != (kind == RoomPolygonKind::kQuad)) {
    return std::unexpected(std::format("{}: command {:#04x} draws a {}", where,
                                       command, quad ? "quad" : "triangle"));
  }
  polygon.double_sided = (command & kCommandDoubleSided) != 0;
  polygon.semi_transparent = (command & kCommandSemi) != 0;
  return {};
}

Result<RoomPolygon> DecodePolygon(Bytes record, RoomPolygonRef ref,
                                  unsigned shift) {
  const std::string where = PolygonWhere(ref);
  RoomPolygon polygon;
  if (auto command =
          DecodeCommand(U8(record, kCommandAt), ref.kind, where, polygon);
      !command) {
    return std::unexpected(command.error());
  }
  for (std::size_t corner = 0; corner < CornerCount(ref.kind); ++corner) {
    auto position = CornerOf(record, corner, shift, where);
    if (!position) return std::unexpected(position.error());
    polygon.corners.at(corner) = *position;
    const std::size_t color = kColorAt.at(corner);
    polygon.colors.at(corner) = RoomColor{.r = U8(record, color),
                                          .g = U8(record, color + 1),
                                          .b = U8(record, color + 2)};
    polygon.uvs.at(corner) = RoomUv{.u = U8(record, kUAt.at(corner)),
                                    .v = U8(record, kVAt.at(corner))};
  }
  polygon.clut = U16(record, kClutAt);
  polygon.texture_page = U16(record, kPageAt);
  return polygon;
}

Result<std::vector<RoomPolygon>> DecodePolygons(Bytes records,
                                                std::uint32_t count,
                                                RoomPolygonRef first,
                                                unsigned shift) {
  const std::size_t size = first.kind == RoomPolygonKind::kQuad
                               ? kRoomQuadBytes
                               : kRoomTriangleBytes;
  std::vector<RoomPolygon> polygons;
  polygons.reserve(count);
  for (std::uint32_t index = 0; index < count; ++index) {
    RoomPolygonRef ref = first;
    ref.index = index;
    auto polygon =
        DecodePolygon(records.subspan(index * size, size), ref, shift);
    if (!polygon) return std::unexpected(polygon.error());
    polygons.push_back(*polygon);
  }
  return polygons;
}

Check DecodeGroupPolygons(Bytes section, const RoomGeometryLayout& layout,
                          std::uint32_t group, RoomGeometryGroup& out) {
  auto block = RoomGeometryBlockOffset(layout, group);
  if (!block) return std::unexpected(block.error());
  const RoomGeometryGroupCounts counts = layout.groups.at(group);
  const unsigned shift = out.flags.full_precision ? 0 : kEighthShift;
  const Bytes triangles =
      section.subspan(*block + kRoomPolygonBlockHeaderBytes);
  auto read = DecodePolygons(
      triangles, counts.triangles,
      RoomPolygonRef{.group = group, .kind = RoomPolygonKind::kTriangle},
      shift);
  if (!read) return std::unexpected(read.error());
  out.triangles = std::move(*read);
  read = DecodePolygons(
      triangles.subspan(counts.triangles * kRoomTriangleBytes), counts.quads,
      RoomPolygonRef{.group = group, .kind = RoomPolygonKind::kQuad}, shift);
  if (!read) return std::unexpected(read.error());
  out.quads = std::move(*read);
  return {};
}

Result<RoomGeometryGroup> DecodeGroup(Bytes section,
                                      const RoomGeometryLayout& layout,
                                      std::uint32_t group,
                                      RoomGeometryGroupImport& import) {
  const Bytes record =
      section.subspan(RoomGeometryGroupOffset(group), kRoomGeometryGroupBytes);
  RoomGeometryGroup out;
  out.facing_mask = U8(record, kFacingMaskAt);
  const std::uint8_t bits = U8(record, kFlagsAt);
  out.flags = FlagsOf(bits);
  import.flag_0200 = (bits & kUnreadBit) != 0;
  out.depth_bias = S16(record, kDepthBiasAt);
  auto origin = HalfwordVector(record, kOriginAt, "origin", group);
  if (!origin) return std::unexpected(origin.error());
  out.origin = *origin;
  auto angles = HalfwordVector(record, kAnglesAt, "angle", group);
  if (!angles) return std::unexpected(angles.error());
  out.angles = *angles;
  const std::optional<RoomGroupViewInit> view = ViewInitOf(record);
  if (!view) {
    return std::unexpected(std::format(
        "geometry group {}: the view bytes +32 to +63 are neither the identity "
        "nor zero",
        group));
  }
  import.view = *view;
  if (auto polygons = DecodeGroupPolygons(section, layout, group, out);
      !polygons) {
    return std::unexpected(polygons.error());
  }
  return out;
}

// --- Encoding.

void PutHalfwordWords(Out record, std::size_t at, const RoomVector& vector) {
  for (std::size_t axis = 0; axis < vector.size(); ++axis) {
    PutU32(record, at + axis * mpd::kWordBytes,
           static_cast<std::uint32_t>(vector.at(axis)));
  }
}

std::uint8_t FlagBits(const RoomGroupFlags& flags, bool unread) {
  std::uint32_t bits = 0;
  bits |= flags.hidden ? kHiddenBit : 0U;
  bits |= unread ? kUnreadBit : 0U;
  bits |= flags.camera_facing ? kCameraFacingBit : 0U;
  bits |= flags.full_precision ? kFullPrecisionBit : 0U;
  bits |= flags.disabled ? kDisabledBit : 0U;
  bits |= static_cast<std::uint32_t>(flags.subdivision) << kSubdivisionShift;
  bits |= flags.third_person_only ? kThirdPersonBit : 0U;
  return static_cast<std::uint8_t>(bits);
}

void PutGroupRecord(Out record, const RoomGeometryGroup& group,
                    std::size_t block, const RoomGeometryGroupImport& import) {
  PutU8(record, kFacingMaskAt, group.facing_mask);
  PutU8(record, kFlagsAt, FlagBits(group.flags, import.flag_0200));
  PutU16(record, kDepthBiasAt, static_cast<std::uint16_t>(group.depth_bias));
  PutHalfwordWords(record, kOriginAt, group.origin);
  PutHalfwordWords(record, kAnglesAt, group.angles);
  PutU32(record, kRoomGeometryBlockOffsetAt, static_cast<std::uint32_t>(block));
  if (import.view == RoomGroupViewInit::kIdentity) {
    for (std::size_t element = 0; element < kViewRotationCount;
         element += kViewDiagonalStride) {
      PutU16(record, kViewAt + element * mpd::kHalfBytes,
             static_cast<std::uint16_t>(kViewOne));
    }
  }
}

// Validation has kept every corner to a halfword; the room file adds the
// signed-byte offsets from corner 0.
Check PutCorners(Out record, const RoomPolygon& polygon, RoomPolygonKind kind,
                 unsigned shift, const std::string& where) {
  const RoomVector& base = polygon.corners.front();
  for (std::size_t axis = 0; axis < base.size(); ++axis) {
    PutU16(record, kBaseAt + axis * mpd::kHalfBytes,
           static_cast<std::uint16_t>(base.at(axis)));
    for (std::size_t corner = 1; corner < CornerCount(kind); ++corner) {
      const std::int32_t delta =
          polygon.corners.at(corner).at(axis) - base.at(axis);
      if (shift != 0 && delta % kEighth != 0) {
        return std::unexpected(std::format(
            "{}: corner {} is {} from corner 0 on {}; outside full_precision "
            "groups that must be a multiple of {}",
            where, corner, delta, kAxisNames.at(axis), kEighth));
      }
      const std::int32_t units = shift != 0 ? delta / kEighth : delta;
      if (units < std::numeric_limits<std::int8_t>::min() ||
          units > std::numeric_limits<std::int8_t>::max()) {
        return std::unexpected(std::format(
            "{}: corner {} is {} from corner 0 on {}; the room file holds {} "
            "to {}",
            where, corner, delta, kAxisNames.at(axis),
            std::numeric_limits<std::int8_t>::min() * (1 << shift),
            std::numeric_limits<std::int8_t>::max() * (1 << shift)));
      }
      PutU8(record, kCornerAt.at(corner) + axis,
            static_cast<std::uint8_t>(units));
    }
  }
  return {};
}

Check PutPolygon(Out record, const RoomPolygon& polygon, RoomPolygonRef ref,
                 unsigned shift) {
  const std::string where = PolygonWhere(ref);
  if (auto corners = PutCorners(record, polygon, ref.kind, shift, where);
      !corners) {
    return corners;
  }
  for (std::size_t corner = 0; corner < CornerCount(ref.kind); ++corner) {
    const std::size_t color = kColorAt.at(corner);
    PutU8(record, color, polygon.colors.at(corner).r);
    PutU8(record, color + 1, polygon.colors.at(corner).g);
    PutU8(record, color + 2, polygon.colors.at(corner).b);
    PutU8(record, kUAt.at(corner), polygon.uvs.at(corner).u);
    PutU8(record, kVAt.at(corner), polygon.uvs.at(corner).v);
  }
  std::uint32_t command = kCommandBase;
  command |= ref.kind == RoomPolygonKind::kQuad ? kCommandQuad : 0U;
  command |= polygon.double_sided ? kCommandDoubleSided : 0U;
  command |= polygon.semi_transparent ? kCommandSemi : 0U;
  PutU8(record, kCommandAt, static_cast<std::uint8_t>(command));
  PutU16(record, kClutAt, polygon.clut);
  PutU16(record, kPageAt, polygon.texture_page);
  return {};
}

Check PutPolygons(Out block, std::span<const RoomPolygon> polygons,
                  RoomPolygonRef first, unsigned shift) {
  const std::size_t size = first.kind == RoomPolygonKind::kQuad
                               ? kRoomQuadBytes
                               : kRoomTriangleBytes;
  for (std::size_t index = 0; index < polygons.size(); ++index) {
    RoomPolygonRef ref = first;
    ref.index = static_cast<std::uint32_t>(index);
    if (auto put = PutPolygon(block.subspan(index * size, size),
                              polygons[index], ref, shift);
        !put) {
      return put;
    }
  }
  return {};
}

Check PutGroup(Out section, const RoomGeometryLayout& layout,
               const RoomGeometryGroup& group, std::uint32_t index,
               const RoomGeometryGroupImport& import) {
  auto block = RoomGeometryBlockOffset(layout, index);
  if (!block) return std::unexpected(block.error());
  PutGroupRecord(
      section.subspan(RoomGeometryGroupOffset(index), kRoomGeometryGroupBytes),
      group, *block, import);
  const Out polygons = section.subspan(*block);
  PutU32(polygons, 0, static_cast<std::uint32_t>(group.triangles.size()));
  PutU32(polygons, mpd::kWordBytes,
         static_cast<std::uint32_t>(group.quads.size()));
  const unsigned shift = group.flags.full_precision ? 0 : kEighthShift;
  const Out triangles = polygons.subspan(kRoomPolygonBlockHeaderBytes);
  if (auto put = PutPolygons(
          triangles, group.triangles,
          RoomPolygonRef{.group = index, .kind = RoomPolygonKind::kTriangle},
          shift);
      !put) {
    return put;
  }
  return PutPolygons(
      triangles.subspan(group.triangles.size() * kRoomTriangleBytes),
      group.quads,
      RoomPolygonRef{.group = index, .kind = RoomPolygonKind::kQuad}, shift);
}

// --- Binding.

struct TexelBounds {
  std::int32_t left = 0;  // VRAM columns
  std::int32_t right = 0;
  std::int32_t top = 0;  // VRAM rows
  std::int32_t bottom = 0;
};

bool Holds(const TimRect& rect, const TexelBounds& bounds) {
  return rect.x <= bounds.left && bounds.right < rect.x + rect.width &&
         rect.y <= bounds.top && bounds.bottom < rect.y + rect.height;
}

bool IsPaletteTexture(const RoomZoneTexture& texture) {
  return texture.rect.x >= static_cast<std::int32_t>(kRoomPaletteFirstColumn);
}

TexelBounds BoundsOf(const RoomPolygon& polygon, RoomPolygonKind kind) {
  RoomUv low = polygon.uvs.front();
  RoomUv high = low;
  for (const RoomUv& uv : std::span(polygon.uvs).first(CornerCount(kind))) {
    low = {.u = std::min(low.u, uv.u), .v = std::min(low.v, uv.v)};
    high = {.u = std::max(high.u, uv.u), .v = std::max(high.v, uv.v)};
  }
  const auto x = static_cast<std::int32_t>(
      RoomTexturePageColumn(polygon.texture_page) * kPageColumns);
  return TexelBounds{
      .left = x + static_cast<std::int32_t>(low.u / kTexelsPerColumn),
      .right = x + static_cast<std::int32_t>(high.u / kTexelsPerColumn),
      .top = low.v,
      .bottom = high.v,
  };
}

Result<std::optional<std::uint32_t>> PageImageOf(
    const RoomPolygon& polygon, RoomPolygonKind kind,
    std::span<const RoomZoneTexture> textures) {
  const TexelBounds bounds = BoundsOf(polygon, kind);
  std::optional<std::uint32_t> found;
  const std::uint32_t page = RoomTexturePageColumn(polygon.texture_page);
  for (const RoomZoneTexture& texture : textures) {
    if (IsPaletteTexture(texture) || !Holds(texture.rect, bounds)) continue;
    if (found) {
      return std::unexpected(
          std::format("zone textures {} and {} both hold its texels", *found,
                      texture.index));
    }
    if (static_cast<std::uint32_t>(texture.rect.x) / kPageColumns != page) {
      return std::unexpected(std::format(
          "zone texture {} at VRAM column {} holds its texels but is not in "
          "texture page {}",
          texture.index, texture.rect.x, page));
    }
    found = texture.index;
  }
  return found;
}

Result<RoomPaletteBinding> PaletteOf(
    std::uint16_t clut, std::span<const RoomZoneTexture> textures) {
  const auto x = static_cast<std::int32_t>(RoomClutColumn(clut));
  const auto y = static_cast<std::int32_t>(RoomClutRow(clut));
  const TexelBounds bounds{
      .left = x,
      .right = x + static_cast<std::int32_t>(kRoomPaletteColors) - 1,
      .top = y,
      .bottom = y};
  for (const RoomZoneTexture& texture : textures) {
    if (!IsPaletteTexture(texture) || !Holds(texture.rect, bounds)) continue;
    return RoomPaletteBinding{
        .image = texture.index,
        .row = static_cast<std::uint32_t>(y - texture.rect.y),
        .first = static_cast<std::uint32_t>(x - texture.rect.x),
    };
  }
  return std::unexpected(std::format(
      "palette word {:#06x} names VRAM ({}, {}), which no zone texture holds",
      clut, x, y));
}

}  // namespace
std::expected<RoomGeometryDecoded, std::string> DecodeRoomGeometry(
    const MpdFile& file) {
  auto decoded =
      DecodeRoomGeometrySection(MpdSection(file, MpdRoomSection::kGeometry));
  if (!decoded) return decoded;
  if (auto valid = ValidateRoomGeometry(decoded->records); !valid) {
    return std::unexpected(valid.error());
  }
  return decoded;
}

std::expected<RoomGeometryDecoded, std::string> DecodeRoomGeometrySection(
    std::span<const std::byte> section) {
  RoomGeometryDecoded decoded;
  if (section.empty()) return decoded;
  auto layout = MeasureRoomGeometry(section);
  if (!layout) return std::unexpected(layout.error());
  const auto count = static_cast<std::uint32_t>(layout->groups.size());
  decoded.records.groups.reserve(count);
  decoded.import.groups.resize(count);
  for (std::uint32_t group = 0; group < count; ++group) {
    auto read =
        DecodeGroup(section, *layout, group, decoded.import.groups.at(group));
    if (!read) return std::unexpected(read.error());
    decoded.records.groups.push_back(std::move(*read));
  }
  return decoded;
}

std::expected<void, std::string> ValidateRoomGeometry(
    const RoomGeometry& geometry) {
  for (std::size_t index = 0; index < geometry.groups.size(); ++index) {
    const RoomGeometryGroup& group = geometry.groups[index];
    const auto number = static_cast<std::uint32_t>(index);
    if (auto fields = ValidateGroupFields(group, number); !fields) {
      return fields;
    }
    if (auto valid = ValidatePolygons(group.triangles, number,
                                      RoomPolygonKind::kTriangle);
        !valid) {
      return valid;
    }
    if (auto valid =
            ValidatePolygons(group.quads, number, RoomPolygonKind::kQuad);
        !valid) {
      return valid;
    }
  }
  return {};
}

std::expected<void, std::string> EncodeRoomGeometry(
    const RoomGeometry& geometry, const RoomGeometryImport* import,
    MpdFile& file) {
  const std::size_t count = geometry.groups.size();
  if (count > kRoomGeometryGroupLimit) {
    return std::unexpected(
        std::format("geometry has {} groups; the room file holds at most {}",
                    count, kRoomGeometryGroupLimit));
  }
  if (import != nullptr && import->groups.size() != count) {
    return std::unexpected(
        std::format("geometry import has {} groups; the geometry has {}",
                    import->groups.size(), count));
  }
  if (auto valid = ValidateRoomGeometry(geometry); !valid) {
    return valid;
  }
  const auto section = static_cast<std::size_t>(MpdRoomSection::kGeometry);
  if (count == 0) {
    if (file.room) file.room->at(section).clear();
    return {};
  }
  const RoomGeometryLayout layout = RoomGeometryLayoutOf(geometry);
  std::vector<std::byte> bytes(RoomGeometryBytes(layout));
  PutU32(bytes, 0, static_cast<std::uint32_t>(count));
  for (std::size_t index = 0; index < count; ++index) {
    const RoomGeometryGroupImport canonical;
    const RoomGeometryGroupImport& group_import =
        import != nullptr ? import->groups[index] : canonical;
    if (auto put = PutGroup(bytes, layout, geometry.groups[index],
                            static_cast<std::uint32_t>(index), group_import);
        !put) {
      return put;
    }
  }
  if (!file.room) file.room.emplace();
  file.room->at(section) = std::move(bytes);
  return {};
}

RoomGeometryLayout RoomGeometryLayoutOf(const RoomGeometry& geometry) {
  RoomGeometryLayout layout;
  layout.groups.reserve(geometry.groups.size());
  for (const RoomGeometryGroup& group : geometry.groups) {
    layout.groups.push_back(RoomGeometryGroupCounts{
        .triangles = static_cast<std::uint32_t>(group.triangles.size()),
        .quads = static_cast<std::uint32_t>(group.quads.size())});
  }
  return layout;
}

const RoomPolygon* FindRoomPolygon(const RoomGeometry& geometry,
                                   RoomPolygonRef polygon) {
  if (polygon.group >= geometry.groups.size()) return nullptr;
  const RoomGeometryGroup& group = geometry.groups[polygon.group];
  const std::vector<RoomPolygon>& polygons =
      polygon.kind == RoomPolygonKind::kQuad ? group.quads : group.triangles;
  return polygon.index < polygons.size() ? &polygons[polygon.index] : nullptr;
}

std::expected<std::vector<RoomZoneTexture>, std::string> RoomZoneTexturesOf(
    const ZndFile& zone) {
  std::vector<RoomZoneTexture> textures;
  if (!zone.textures) return textures;
  textures.reserve(zone.textures->size());
  for (std::size_t index = 0; index < zone.textures->size(); ++index) {
    auto tim = DecodeTim((*zone.textures)[index]);
    if (!tim) {
      return std::unexpected(
          std::format("zone texture {}: {}", index, tim.error().message));
    }
    textures.push_back(
        RoomZoneTexture{.index = static_cast<std::uint32_t>(index),
                        .rect = tim->tim.image.rect});
  }
  return textures;
}

std::expected<RoomTextureBinding, std::string> BindRoomPolygon(
    const RoomPolygon& polygon, RoomPolygonKind kind,
    std::span<const RoomZoneTexture> textures) {
  auto image = PageImageOf(polygon, kind, textures);
  if (!image) return std::unexpected(image.error());
  auto palette = PaletteOf(polygon.clut, textures);
  if (!palette) return std::unexpected(palette.error());
  return RoomTextureBinding{
      .image = *image,
      .page = RoomTexturePageColumn(polygon.texture_page),
      .palette = *palette,
  };
}

std::expected<std::vector<RoomBoundPolygon>, std::string> BindRoomGeometry(
    const RoomGeometry& geometry, std::span<const RoomZoneTexture> textures) {
  std::vector<RoomBoundPolygon> bound;
  for (std::size_t group = 0; group < geometry.groups.size(); ++group) {
    for (const RoomPolygonKind kind :
         {RoomPolygonKind::kTriangle, RoomPolygonKind::kQuad}) {
      const std::vector<RoomPolygon>& polygons =
          kind == RoomPolygonKind::kQuad ? geometry.groups[group].quads
                                         : geometry.groups[group].triangles;
      for (std::size_t index = 0; index < polygons.size(); ++index) {
        const RoomPolygonRef ref{.group = static_cast<std::uint32_t>(group),
                                 .kind = kind,
                                 .index = static_cast<std::uint32_t>(index)};
        auto binding = BindRoomPolygon(polygons[index], kind, textures);
        if (!binding) {
          return std::unexpected(
              std::format("{}: {}", PolygonWhere(ref), binding.error()));
        }
        bound.push_back(RoomBoundPolygon{.polygon = ref, .binding = *binding});
      }
    }
  }
  return bound;
}

std::string RoomBoundImageName(std::uint32_t image, std::uint16_t clut) {
  return std::format("{:02}-{:04X}.png", image, clut);
}

std::expected<RoomPaletteBinding, std::string> RoomPaletteOf(
    std::uint16_t clut, std::span<const RoomZoneTexture> textures) {
  return PaletteOf(clut, textures);
}

std::expected<std::uint32_t, std::string> RoomCameraEighthOf(
    const JsonDocument& value, std::string_view where) {
  const std::optional<std::int64_t> degrees = JsonWholeNumber(value);
  if (!degrees || *degrees < 0 ||
      *degrees >= std::int64_t{kRoomCameraYawStep} * kRoomCameraEighths ||
      *degrees % kRoomCameraYawStep != 0) {
    return std::unexpected(std::format(
        "{} must be a camera yaw: 0, 45, 90, 135, 180, 225, 270 or 315",
        where));
  }
  return static_cast<std::uint32_t>(*degrees / kRoomCameraYawStep);
}

}  // namespace VS::Content
