// Hand-maintained (tools/port/owned.csv).
// Room geometry drawing (BATTLE.PRG 2EA3C.s) from the room's typed group and
// polygon records and their runtime state. The GTE and the frame's draw list
// are reached only through RoomTransformer and RoomDrawQueue; RoomDrawLive.cpp
// binds both to the running frame.
#include "Render/RoomDraw.hpp"

#include <algorithm>
#include <climits>
#include <cstring>
#include <optional>

#include "Core/Math/Matrix.hpp"
#include "Core/Math/Projection.hpp"
#include "Render/FieldText.hpp"
#include "Render/FrameProjection.hpp"

namespace VS::Render {
namespace {
namespace Math = VS::Core::Math;

using TriangleVertices = std::array<RoomVertex, kRoomTriangleCorners>;
using QuadVertices = std::array<RoomVertex, kRoomQuadCorners>;

constexpr int kFixedFractionBits = 12;
constexpr std::int32_t kFixedOneSquared = 1 << (2 * kFixedFractionBits);
constexpr int kHalfwordBits = 16;
constexpr std::uint32_t kColorMask = 0xFFFFFF;

constexpr std::size_t kFourthCorner = kRoomQuadCorners - 1;
constexpr std::uint32_t kCoordinateShiftMask = 31;
constexpr std::uint32_t kLowDetailUvMask = 0x7F7F;
constexpr std::uint32_t kMinimumSubdivisionArea = 512;
constexpr std::int32_t kProjectedCoordinateBound = 1024;
constexpr std::uint32_t kSubdivisionMode = 1;
constexpr int kSubdivisionDepthShift = 7;
constexpr std::size_t kRecursiveTriangleChildren = 4;

constexpr std::uint32_t kFacingMask = 0xFF;

constexpr std::size_t kSkyColorOffset = 8;
constexpr std::int32_t kSkyDrawHeight = 240;
constexpr std::int64_t kSkyCenterX = kRoomViewportWidth / 2;
constexpr std::int64_t kSkyCenterY = kSkyDrawHeight / 2;

constexpr std::size_t kTintChannels = 3;
constexpr int kTintChannelFractionBits = 4;
constexpr std::int64_t kTintLuminanceRed = 5;
constexpr std::int64_t kTintLuminanceGreen = 9;
constexpr std::int64_t kTintLuminanceBlue = 2;
constexpr int kTintOffsetScale = 4;

template <typename T>
[[nodiscard]] T Read(std::span<const std::byte> bytes, std::size_t offset) {
  T value{};
  std::memcpy(&value, bytes.subspan(offset, sizeof(T)).data(), sizeof(T));
  return value;
}

[[nodiscard]] std::uint32_t ReadByte(std::span<const std::byte> bytes,
                                     std::size_t offset) {
  return std::to_integer<std::uint32_t>(bytes[offset]);
}

[[nodiscard]] RoomPosition ReadPosition(std::span<const std::byte> bytes,
                                        std::size_t offset) {
  return {Read<std::int16_t>(bytes, offset),
          Read<std::int16_t>(bytes, offset + sizeof(std::int16_t)),
          Read<std::int16_t>(bytes, offset + 2 * sizeof(std::int16_t))};
}

[[nodiscard]] std::int32_t ScreenX(std::int32_t screen) {
  return Math::WrapSigned16(static_cast<std::uint32_t>(screen));
}

[[nodiscard]] std::int32_t ScreenY(std::int32_t screen) {
  return Math::WrapSigned16(static_cast<std::uint32_t>(screen) >>
                            kHalfwordBits);
}

// A packed screen position (x in the low halfword, y in the high) and a
// 0xBBGGRR colour as a draw corner.
[[nodiscard]] DrawCorner CornerAt(std::int32_t screen, std::uint32_t color) {
  return {.x = static_cast<std::int16_t>(ScreenX(screen)),
          .y = static_cast<std::int16_t>(ScreenY(screen)),
          .red = static_cast<std::uint8_t>(color),
          .green = static_cast<std::uint8_t>(color >> CHAR_BIT),
          .blue = static_cast<std::uint8_t>(color >> (2 * CHAR_BIT))};
}

[[nodiscard]] std::int32_t Negate(std::int32_t value) {
  return static_cast<std::int32_t>(0U - static_cast<std::uint32_t>(value));
}

[[nodiscard]] std::int16_t Halfword(std::int32_t value) {
  return static_cast<std::int16_t>(
      Math::WrapSigned16(static_cast<std::uint32_t>(value)));
}

// decomp: BATTLE.PRG func_800985AC / func_80098648
// (src/BATTLE/BATTLE.PRG/2EA3C.s:1364, 1429).
[[nodiscard]] RoomView BuildRoomView(const RoomCamera& camera,
                                     const RoomPosition& position,
                                     const Math::Angles3& angles,
                                     bool inverse_scale) {
  Math::Mat3 view = camera.view.rotation;
  if (inverse_scale) {
    if (camera.scale <= 0) {
      return RoomView{};
    }
    Math::Mat3 inverse{};
    const auto diagonal =
        static_cast<std::int16_t>(kFixedOneSquared / camera.scale);
    inverse.m[0][0] = inverse.m[1][1] = inverse.m[2][2] = diagonal;
    view = Math::MultiplyMatrixIntoRight(inverse, view);
  }
  const Math::Angles3 rotation{
      Math::WrapSigned16(static_cast<std::uint32_t>(angles.x)),
      Math::WrapSigned16(static_cast<std::uint32_t>(angles.y)),
      Math::WrapSigned16(static_cast<std::uint32_t>(angles.z))};
  RoomView output;
  output.rotation = Math::MultiplyMatrixIntoRight(
      view, Math::BuildEulerRotationMatrix(rotation));
  const std::array<std::int64_t, kRoomAxes> coordinates{position.x, position.y,
                                                        position.z};
  const std::array<std::int64_t, kRoomAxes> origin{camera.view.translation.x,
                                                   camera.view.translation.y,
                                                   camera.view.translation.z};
  std::array<std::int32_t, kRoomAxes> translated{};
  for (std::size_t row = 0; row < kRoomAxes; ++row) {
    std::int64_t sum = 0;
    for (std::size_t axis = 0; axis < kRoomAxes; ++axis) {
      sum += std::int64_t{view.m[row][axis]} * coordinates[axis];
    }
    translated[row] =
        static_cast<std::int32_t>((sum >> kFixedFractionBits) + origin[row]);
  }
  output.translation = {translated[0], translated[1], translated[2]};
  return output;
}

// The rotation a camera-facing group (flag 0x400) draws with: the camera
// roll in the screen plane, scaled by its zoom (2EA3C.s:1265).
[[nodiscard]] Math::Mat3 CameraFacingRotation(const RoomCamera& camera) {
  const std::int32_t sine =
      Math::MultiplyFixed(Math::Sine(camera.roll), camera.scale);
  const std::int32_t cosine =
      Math::MultiplyFixed(Math::Cosine(camera.roll), camera.scale);
  Math::Mat3 rotation{};
  rotation.m[0][0] = rotation.m[1][1] =
      Math::WrapSigned16(static_cast<std::uint32_t>(cosine));
  rotation.m[0][1] =
      Math::WrapSigned16(static_cast<std::uint32_t>(Negate(sine)));
  rotation.m[1][0] = Math::WrapSigned16(static_cast<std::uint32_t>(sine));
  rotation.m[2][2] =
      Math::WrapSigned16(static_cast<std::uint32_t>(camera.scale));
  return rotation;
}

// A polygon's corners after projection, in packet order.
struct ProjectedPolygon {
  QuadVertices vertices{};
  std::array<std::int32_t, kRoomQuadCorners> screens{};
  std::array<ProjectionDetail, kRoomQuadCorners> details{};
  std::size_t corners = 0;
  // The deepest corner.
  std::int32_t depth = 0;
  RoomScreenBounds bounds{kProjectedCoordinateBound, kProjectedCoordinateBound,
                          -kProjectedCoordinateBound,
                          -kProjectedCoordinateBound};
};

void AddCorner(ProjectedPolygon& polygon, const RoomVertex& vertex,
               const RoomProjectedPoint& point) {
  const std::size_t index = polygon.corners++;
  polygon.vertices[index] = vertex;
  polygon.screens[index] = point.screen;
  polygon.details[index] = point.detail;
  polygon.depth = std::max(polygon.depth, point.depth);
  const std::int32_t x = ScreenX(point.screen);
  const std::int32_t y = ScreenY(point.screen);
  polygon.bounds.left = std::min(polygon.bounds.left, x);
  polygon.bounds.right = std::max(polygon.bounds.right, x);
  polygon.bounds.top = std::min(polygon.bounds.top, y);
  polygon.bounds.bottom = std::max(polygon.bounds.bottom, y);
}

// The record's corners decoded and projected, with the winding of the first
// three and the deepest of those three.
struct RecordProjection {
  ProjectedPolygon polygon;
  std::int32_t winding = 0;
  std::int32_t subdivision_depth = 0;
};

// Corner `corner` of `polygon` at the current shift
// (DecodeRoomPolygonVertices).
[[nodiscard]] RoomPosition PolygonCorner(const Content::RoomPolygon& polygon,
                                         std::size_t corner,
                                         const RoomCoordinateShifts& shifts) {
  const Content::RoomVector& base = polygon.corners[0];
  const Content::RoomVector& position = polygon.corners[corner];
  const bool rescaled = corner != 0 && shifts.authored != shifts.current;
  std::array<std::int16_t, kRoomAxes> axes{};
  for (std::size_t axis = 0; axis < kRoomAxes; ++axis) {
    auto value = static_cast<std::uint32_t>(position[axis]);
    if (rescaled) {
      const std::int64_t offset = (std::int64_t{position[axis]} - base[axis]) >>
                                  (shifts.authored & kCoordinateShiftMask);
      value = static_cast<std::uint32_t>(base[axis]) +
              (static_cast<std::uint32_t>(offset)
               << (shifts.current & kCoordinateShiftMask));
    }
    axes[axis] = static_cast<std::int16_t>(Math::WrapSigned16(value));
  }
  return {axes[0], axes[1], axes[2]};
}

[[nodiscard]] std::uint32_t ColorOf(const Content::RoomColor& color) {
  return std::uint32_t{color.r} | std::uint32_t{color.g} << CHAR_BIT |
         std::uint32_t{color.b} << (2 * CHAR_BIT);
}

[[nodiscard]] std::uint16_t UvOf(const Content::RoomUv& uv) {
  return static_cast<std::uint16_t>(std::uint32_t{uv.u} | std::uint32_t{uv.v}
                                                              << CHAR_BIT);
}

// decomp: BATTLE.PRG func_80097388 (src/BATTLE/BATTLE.PRG/2EA3C.s:97), the
// per-record decode and projection ahead of the cull tests.
[[nodiscard]] RecordProjection ProjectRecord(const Content::RoomPolygon& record,
                                             std::size_t corners,
                                             const RoomCoordinateShifts& shifts,
                                             RoomTransformer& transformer) {
  const RoomTriangleProjection triangle =
      ProjectAndDecodeRoomPolygon(record, shifts, transformer);
  RecordProjection projection;
  projection.winding = triangle.winding;
  for (std::size_t index = 0; index < corners; ++index) {
    RoomVertex vertex;
    vertex.color = ColorOf(record.colors[index]);
    vertex.uv = UvOf(record.uvs[index]);
    RoomProjectedPoint point;
    if (index < kRoomTriangleCorners) {
      vertex.position = triangle.positions[index];
      point = triangle.points[index];
    } else {
      vertex.position = PolygonCorner(record, index, shifts);
      point = transformer.Project(vertex.position);
    }
    AddCorner(projection.polygon, vertex, point);
    if (index == kRoomTriangleCorners - 1) {
      projection.subdivision_depth = projection.polygon.depth;
    }
  }
  return projection;
}

// What every polygon of a group draws with: its coordinate shifts, depth
// bias and subdivision levels, and the pass mode.
struct GroupDraw {
  RoomCoordinateShifts shifts;
  std::int16_t depth_bias = 0;
  int subdivision = 0;
  std::int32_t mode = 0;
};

[[nodiscard]] GroupDraw GroupDrawOf(const Content::RoomGeometryGroup& group,
                                    const RoomGroupState& state,
                                    std::int32_t mode) {
  return {.shifts = {RoomCoordinateShift(group.flags.full_precision),
                     RoomCoordinateShift(state.flags.full_precision)},
          .depth_bias = state.depth_bias,
          .subdivision = std::min<int>(state.flags.subdivision,
                                       kRoomMaximumSubdivisionLevels),
          .mode = mode};
}

// Adds `part` to `total`; false once a part stopped on a full queue.
bool Accumulate(RoomPolygonResult& total, const RoomPolygonResult& part) {
  total.emitted += part.emitted;
  total.status = part.status;
  return part.status == RoomDrawStatus::kDrawn;
}

class RoomPolygonEmitter {
 public:
  RoomPolygonEmitter(const RoomClipState& clip, RoomTransformer& transformer,
                     RoomDrawQueue& queue, std::uint16_t group = 0)
      : clip_(clip), transformer_(transformer), queue_(queue), group_(group) {}

  RoomPolygonResult Queue(const Content::RoomPolygon& record,
                          std::size_t corners, const GroupDraw& group);
  RoomPolygonResult SubdivideTriangle(const TriangleVertices& vertices,
                                      int levels,
                                      const RoomPolygonMaterial& material);
  RoomPolygonResult SubdivideQuad(const QuadVertices& vertices, int levels,
                                  const RoomPolygonMaterial& material);

 private:
  RoomPolygonResult EmitLeaf(std::span<const RoomVertex> vertices,
                             const RoomPolygonMaterial& material);
  RoomPolygonResult Write(const ProjectedPolygon& polygon,
                          const RoomPolygonMaterial& material, bool low_detail);

  const RoomClipState& clip_;
  RoomTransformer& transformer_;
  RoomDrawQueue& queue_;
  std::uint16_t group_;
};

// The polygon write and link shared by whole and subdivided polygons
// (2EA3C.s:395-470): Gouraud-textured, the half-resolution page past the
// level-of-detail depth. The original packed a GT3 or GT4 packet from the
// record's fields; the same fields now form the typed polygon.
RoomPolygonResult RoomPolygonEmitter::Write(const ProjectedPolygon& polygon,
                                            const RoomPolygonMaterial& material,
                                            bool low_detail) {
  auto page = material.page;
  if (low_detail) {
    page = static_cast<std::uint16_t>(page - 1U);
  }
  DrawPolygon draw{.material = {.gouraud = true,
                                .textured = true,
                                .semi_transparent = material.semi_transparent,
                                .page = {page},
                                .palette = {material.clut}},
                   .corner_count = static_cast<std::uint8_t>(polygon.corners)};
  for (std::size_t index = 0; index < polygon.corners; ++index) {
    const RoomVertex& vertex = polygon.vertices[index];
    if (group_ != 0) {
      // Subdivision can change the number and order of faces between views.
      draw.motion.at(index) = RoomMotionKey(group_, vertex.position);
    }
    const std::uint32_t uv =
        low_detail ? (std::uint32_t{vertex.uv} >> 1) & kLowDetailUvMask
                   : std::uint32_t{vertex.uv};
    DrawCorner& corner = draw.corners[index];
    corner = CornerAt(polygon.screens[index], vertex.color);
    draw.projection.at(index) = polygon.details[index];
    corner.u = static_cast<std::uint8_t>(uv);
    corner.v = static_cast<std::uint8_t>(uv >> CHAR_BIT);
  }
  switch (LinkRoomPolygonByDepth(draw, polygon.depth, material.depth_bias,
                                 clip_, queue_)) {
    case RoomLinkStatus::kLinked:
      return {RoomDrawStatus::kDrawn, 1};
    case RoomLinkStatus::kBufferFull:
      return {RoomDrawStatus::kBufferFull, 0};
    case RoomLinkStatus::kRejected:
    case RoomLinkStatus::kInvalidPolygon:
      break;
  }
  return {};
}

// A subdivision leaf: projected afresh, never culled by winding, and drawn
// at full texture detail.
RoomPolygonResult RoomPolygonEmitter::EmitLeaf(
    std::span<const RoomVertex> vertices, const RoomPolygonMaterial& material) {
  ProjectedPolygon polygon;
  for (const RoomVertex& vertex : vertices) {
    AddCorner(polygon, vertex, transformer_.Project(vertex.position));
  }
  if (!IsRoomPolygonOnScreen(polygon.bounds, clip_.screen) ||
      polygon.depth < clip_.near_depth) {
    return {};
  }
  return Write(polygon, material, false);
}

// decomp: BATTLE.PRG func_80097AEC (src/BATTLE/BATTLE.PRG/2EA3C.s:585).
RoomPolygonResult RoomPolygonEmitter::SubdivideTriangle(
    const TriangleVertices& vertices, int levels,
    const RoomPolygonMaterial& material) {
  if (levels == 0) {
    return EmitLeaf(vertices, material);
  }
  const auto& [corner0, corner1, corner2] = vertices;
  const RoomVertex first = InterpolateRoomVertexMidpoint(corner0, corner1);
  const RoomVertex second = InterpolateRoomVertexMidpoint(corner1, corner2);
  const RoomVertex third = InterpolateRoomVertexMidpoint(corner2, corner0);
  constexpr std::size_t kChildren = 7;
  const std::array<TriangleVertices, kChildren> children{
      {{corner0, first, third},
       {second, first, corner1},
       {second, corner2, third},
       {first, second, third},
       {corner2, corner0, third},
       {corner2, second, corner1},
       {first, corner0, corner1}}};
  RoomPolygonResult total;
  for (std::size_t child = 0; child < children.size(); ++child) {
    const int child_levels =
        child < kRecursiveTriangleChildren ? levels - 1 : 0;
    if (!Accumulate(total, SubdivideTriangle(children[child], child_levels,
                                             material))) {
      break;
    }
  }
  return total;
}

// decomp: BATTLE.PRG func_80097CF0 (src/BATTLE/BATTLE.PRG/2EA3C.s:720).
RoomPolygonResult RoomPolygonEmitter::SubdivideQuad(
    const QuadVertices& vertices, int levels,
    const RoomPolygonMaterial& material) {
  if (levels == 0) {
    return EmitLeaf(vertices, material);
  }
  const auto& [corner0, corner1, corner2, corner3] = vertices;
  const RoomVertex top = InterpolateRoomVertexMidpoint(corner0, corner1);
  const RoomVertex right = InterpolateRoomVertexMidpoint(corner1, corner3);
  const RoomVertex bottom = InterpolateRoomVertexMidpoint(corner2, corner3);
  const RoomVertex left = InterpolateRoomVertexMidpoint(corner0, corner2);
  const RoomVertex center = InterpolateRoomVertexMidpoint(corner1, corner2);
  const std::array<QuadVertices, kRoomQuadCorners> children{
      {{corner0, top, left, center},
       {corner1, top, right, center},
       {corner3, bottom, right, center},
       {corner2, bottom, left, center}}};
  const std::array<TriangleVertices, kRoomQuadCorners> edges{
      {{corner2, bottom, corner3},
       {corner2, corner0, left},
       {top, corner0, corner1},
       {corner3, right, corner1}}};
  RoomPolygonResult total;
  for (const QuadVertices& child : children) {
    if (!Accumulate(total, SubdivideQuad(child, levels - 1, material))) {
      return total;
    }
  }
  for (const TriangleVertices& edge : edges) {
    if (!Accumulate(total, SubdivideTriangle(edge, 0, material))) {
      return total;
    }
  }
  return total;
}

// decomp: BATTLE.PRG func_80097388 (src/BATTLE/BATTLE.PRG/2EA3C.s:97), one
// record: screen and near culling, backface culling unless command bit 0 is
// set, then either subdivision or a single packet.
RoomPolygonResult RoomPolygonEmitter::Queue(const Content::RoomPolygon& record,
                                            std::size_t corners,
                                            const GroupDraw& group) {
  const RecordProjection projection =
      ProjectRecord(record, corners, group.shifts, transformer_);
  const ProjectedPolygon& polygon = projection.polygon;
  if (!IsRoomPolygonOnScreen(polygon.bounds, clip_.screen) ||
      polygon.depth < clip_.near_depth) {
    return {};
  }
  const bool culls_backfaces = !record.double_sided;
  const bool is_quad = corners == kRoomQuadCorners;
  // The quad's second triangle: corners 1, 4 and 3.
  const auto far_winding = [&polygon] {
    return RoomPolygonWinding({polygon.screens[1],
                               polygon.screens[kFourthCorner],
                               polygon.screens[2]});
  };
  if (culls_backfaces && projection.winding <= 0 &&
      (!is_quad || far_winding() <= 0)) {
    return {};
  }
  const RoomPolygonMaterial material{group.depth_bias, record.semi_transparent,
                                     record.clut, record.texture_page};
  const int levels =
      group.subdivision - static_cast<int>(static_cast<std::uint32_t>(
                                               projection.subdivision_depth) >>
                                           kSubdivisionDepthShift);
  std::int32_t area = projection.winding;
  if (!is_quad && area < 0) {
    area = Negate(area);
  }
  if (is_quad && projection.winding < 0 && culls_backfaces) {
    area = far_winding();
  }
  if ((static_cast<std::uint32_t>(group.mode) & kSubdivisionMode) != 0 &&
      static_cast<std::uint32_t>(area) >= kMinimumSubdivisionArea &&
      levels > 0) {
    if (is_quad) {
      return SubdivideQuad(polygon.vertices, levels, material);
    }
    const TriangleVertices triangle{polygon.vertices[0], polygon.vertices[1],
                                    polygon.vertices[2]};
    return SubdivideTriangle(triangle, levels, material);
  }
  const auto depth =
      ResolveRoomPolygonDepth(polygon.depth, group.depth_bias, clip_);
  if (!depth) {
    return {};
  }
  return Write(polygon, material,
               !clip_.full_detail && *depth >= clip_.lod_depth);
}

// Hidden or disabled, third-person only while `mode` bit 0 is set, or facing
// away from the first-person view.
[[nodiscard]] bool IsGroupSkipped(const RoomGroupState& state,
                                  const RoomDrawPass& pass) {
  const auto mode = static_cast<std::uint32_t>(pass.mode);
  return state.flags.hidden || state.flags.disabled ||
         (state.flags.third_person_only && (mode & 1U) != 0) ||
         ((pass.view_facing >> kHalfwordBits) == 0 &&
          (~std::uint32_t{state.facing_mask} &
           (pass.view_facing & kFacingMask)) != 0);
}

[[nodiscard]] bool SkyFacesValid(std::span<const std::byte> faces) {
  for (std::size_t face = 0; face < kSkyDomeFaceCount; ++face) {
    for (std::size_t corner = 0; corner < kRoomTriangleCorners; ++corner) {
      if (ReadByte(faces, face * kSkyDomeFaceBytes + corner) >=
          kSkyDomeVertexCount) {
        return false;
      }
    }
  }
  return true;
}

// One sky face as an opaque Gouraud triangle centred on the 320x240 frame, or
// nothing when it is behind the camera or off screen. The original packed the
// same corners into a G3 packet.
[[nodiscard]] std::optional<DrawPolygon> BuildSkyPolygon(
    const std::array<Math::Vec3, kSkyDomeVertexCount>& positions,
    const std::array<std::uint32_t, kSkyDomeVertexCount>& colors,
    const std::array<std::size_t, kRoomTriangleCorners>& indices) {
  if (std::ranges::all_of(indices, [&positions](std::size_t index) {
        return positions[index].z <= 0;
      })) {
    return std::nullopt;
  }
  DrawPolygon polygon{.material = {.gouraud = true},
                      .corner_count = kRoomTriangleCorners};
  std::int64_t left = INT64_MAX;
  std::int64_t right = INT64_MIN;
  std::int64_t top = INT64_MAX;
  std::int64_t bottom = INT64_MIN;
  for (std::size_t corner = 0; corner < kRoomTriangleCorners; ++corner) {
    const Math::Vec3& position = positions[indices[corner]];
    const std::int64_t x = std::int64_t{position.x} + kSkyCenterX;
    const std::int64_t y = std::int64_t{position.y} + kSkyCenterY;
    left = std::min(left, x);
    right = std::max(right, x);
    top = std::min(top, y);
    bottom = std::max(bottom, y);
    const auto screen = static_cast<std::int32_t>(
        static_cast<std::uint16_t>(x) |
        std::uint32_t{static_cast<std::uint16_t>(y)} << kHalfwordBits);
    polygon.corners[corner] = CornerAt(screen, colors[indices[corner]]);
  }
  const auto side = LiveFieldSide();
  if (right < -side || left >= kRoomViewportWidth + side || bottom < 0 ||
      top >= kRoomViewportHeight) {
    return std::nullopt;
  }
  return polygon;
}
}  // namespace

RoomGroupState InitialRoomGroupState(const Content::RoomGeometryGroup& group) {
  return {.facing_mask = group.facing_mask,
          .flags = group.flags,
          .depth_bias = Halfword(group.depth_bias),
          .position = group.origin,
          .angles = group.angles};
}

// decomp: BATTLE.PRG func_800985AC (src/BATTLE/BATTLE.PRG/2EA3C.s:1324).
RoomView BuildRoomGeometryViewMatrix(const RoomCamera& camera,
                                     const RoomPosition& position,
                                     const Core::Math::Angles3& angles) {
  return BuildRoomView(camera, position, angles, false);
}

// decomp: BATTLE.PRG func_80098648 (src/BATTLE/BATTLE.PRG/2EA3C.s:1364).
RoomView BuildScaleCompensatedRoomView(const RoomCamera& camera,
                                       const RoomPosition& position,
                                       const Core::Math::Angles3& angles) {
  return BuildRoomView(camera, position, angles, true);
}

// decomp: BATTLE.PRG func_800983F8 (src/BATTLE/BATTLE.PRG/2EA3C.s:1210).
RoomView RoomGroupView(const RoomGroupState& state, const RoomCamera& camera) {
  const RoomPosition origin{Halfword(state.position[0]),
                            Halfword(state.position[1]),
                            Halfword(state.position[2])};
  RoomView view = BuildRoomGeometryViewMatrix(
      camera, origin, {state.angles[0], state.angles[1], state.angles[2]});
  if (state.flags.camera_facing) {
    view.rotation = CameraFacingRotation(camera);
  }
  return view;
}

// decomp: BATTLE.PRG func_8009797C (src/BATTLE/BATTLE.PRG/2EA3C.s:490).
std::array<RoomPosition, kRoomTriangleCorners> DecodeRoomPolygonVertices(
    const Content::RoomPolygon& polygon, const RoomCoordinateShifts& shifts) {
  std::array<RoomPosition, kRoomTriangleCorners> positions{};
  for (std::size_t corner = 0; corner < kRoomTriangleCorners; ++corner) {
    positions[corner] = PolygonCorner(polygon, corner, shifts);
  }
  return positions;
}

std::int32_t RoomPolygonWinding(
    const std::array<std::int32_t, kRoomTriangleCorners>& screens) {
  std::array<std::int64_t, kRoomTriangleCorners> x{};
  std::array<std::int64_t, kRoomTriangleCorners> y{};
  for (std::size_t corner = 0; corner < kRoomTriangleCorners; ++corner) {
    x[corner] = ScreenX(screens[corner]);
    y[corner] = ScreenY(screens[corner]);
  }
  const std::int64_t cross = x[0] * y[1] + x[1] * y[2] + x[2] * y[0] -
                             x[0] * y[2] - x[1] * y[0] - x[2] * y[1];
  return static_cast<std::int32_t>(cross);
}

// decomp: BATTLE.PRG func_80097A10 (src/BATTLE/BATTLE.PRG/2EA3C.s:530).
RoomTriangleProjection ProjectAndDecodeRoomPolygon(
    const Content::RoomPolygon& polygon, const RoomCoordinateShifts& shifts,
    RoomTransformer& transformer) {
  RoomTriangleProjection projection;
  projection.positions = DecodeRoomPolygonVertices(polygon, shifts);
  std::array<std::int32_t, kRoomTriangleCorners> screens{};
  for (std::size_t corner = 0; corner < kRoomTriangleCorners; ++corner) {
    projection.points[corner] =
        transformer.Project(projection.positions[corner]);
    screens[corner] = projection.points[corner].screen;
  }
  projection.winding = RoomPolygonWinding(screens);
  return projection;
}

// decomp: BATTLE.PRG func_80097F70 (src/BATTLE/BATTLE.PRG/2EA3C.s:887).
RoomVertex InterpolateRoomVertexMidpoint(const RoomVertex& first,
                                         const RoomVertex& second) {
  const auto half = [](std::int32_t left, std::int32_t right) {
    return static_cast<std::int16_t>((left + right) >> 1);
  };
  RoomVertex midpoint;
  midpoint.position = {half(first.position.x, second.position.x),
                       half(first.position.y, second.position.y),
                       half(first.position.z, second.position.z)};
  for (std::size_t channel = 0; channel < kTintChannels; ++channel) {
    const std::size_t shift = channel * CHAR_BIT;
    const std::uint32_t sum = ((first.color >> shift) & UINT8_MAX) +
                              ((second.color >> shift) & UINT8_MAX);
    midpoint.color |= (sum >> 1) << shift;
  }
  const std::uint32_t u =
      ((first.uv & UINT8_MAX) + (second.uv & UINT8_MAX)) >> 1;
  const std::uint32_t v =
      ((first.uv >> CHAR_BIT) + (second.uv >> CHAR_BIT)) >> 1;
  midpoint.uv = static_cast<std::uint16_t>(u | v << CHAR_BIT);
  return midpoint;
}

// decomp: BATTLE.PRG func_80098014 (src/BATTLE/BATTLE.PRG/2EA3C.s:931).
bool IsRoomPolygonOnScreen(const RoomScreenBounds& projected,
                           const RoomScreenBounds& clip) {
  if (projected.left > projected.right || projected.top > projected.bottom) {
    return false;
  }
  return !(projected.right < clip.left || projected.bottom < clip.top ||
           projected.left >= clip.right || projected.top >= clip.bottom);
}

std::optional<std::uint32_t> ResolveRoomPolygonDepth(
    std::int32_t projected_depth, std::int16_t depth_bias,
    const RoomClipState& clip) {
  if (projected_depth < clip.near_depth) {
    return std::nullopt;
  }
  const std::int64_t biased = std::int64_t{projected_depth} + depth_bias;
  if (biased < 0 || biased < clip.near_depth || biased >= clip.far_depth ||
      biased >= kRoomFarDepth) {
    return std::nullopt;
  }
  return static_cast<std::uint32_t>(biased);
}

// decomp: BATTLE.PRG func_800980F8 (src/BATTLE/BATTLE.PRG/2EA3C.s:996).
RoomLinkStatus LinkRoomPolygonByDepth(const DrawPolygon& polygon,
                                      std::int32_t projected_depth,
                                      std::int16_t depth_bias,
                                      const RoomClipState& clip,
                                      RoomDrawQueue& queue) {
  if (!polygon.HasValidCornerCount()) {
    return RoomLinkStatus::kInvalidPolygon;
  }
  const auto depth = ResolveRoomPolygonDepth(projected_depth, depth_bias, clip);
  if (!depth) {
    return RoomLinkStatus::kRejected;
  }
  return queue.Submit(polygon, *depth) ? RoomLinkStatus::kLinked
                                       : RoomLinkStatus::kBufferFull;
}

// decomp: BATTLE.PRG func_80097AEC (src/BATTLE/BATTLE.PRG/2EA3C.s:585).
RoomPolygonResult SubdivideRoomTriangle(
    std::span<const RoomVertex, kRoomTriangleCorners> vertices, int levels,
    const RoomPolygonMaterial& material, const RoomClipState& clip,
    RoomTransformer& transformer, RoomDrawQueue& queue) {
  if (levels < 0 || levels > kRoomMaximumSubdivisionLevels) {
    return {RoomDrawStatus::kInvalidLevels, 0};
  }
  TriangleVertices captured{};
  std::ranges::copy(vertices, captured.begin());
  const RoomPolygonMaterial captured_material = material;
  return RoomPolygonEmitter(clip, transformer, queue)
      .SubdivideTriangle(captured, levels, captured_material);
}

// decomp: BATTLE.PRG func_80097CF0 (src/BATTLE/BATTLE.PRG/2EA3C.s:720).
RoomPolygonResult SubdivideRoomQuad(
    std::span<const RoomVertex, kRoomQuadCorners> vertices, int levels,
    const RoomPolygonMaterial& material, const RoomClipState& clip,
    RoomTransformer& transformer, RoomDrawQueue& queue) {
  if (levels < 0 || levels > kRoomMaximumSubdivisionLevels) {
    return {RoomDrawStatus::kInvalidLevels, 0};
  }
  QuadVertices captured{};
  std::ranges::copy(vertices, captured.begin());
  const RoomPolygonMaterial captured_material = material;
  return RoomPolygonEmitter(clip, transformer, queue)
      .SubdivideQuad(captured, levels, captured_material);
}

// decomp: BATTLE.PRG func_80097388 (src/BATTLE/BATTLE.PRG/2EA3C.s:97).
RoomPolygonResult DrawRoomGeometryPolygons(
    const Content::RoomGeometryGroup& group, const RoomGroupState& state,
    std::int32_t mode, const RoomClipState& clip, RoomTransformer& transformer,
    RoomDrawQueue& queue, std::uint16_t motion_group) {
  const GroupDraw draw = GroupDrawOf(group, state, mode);
  RoomPolygonEmitter emitter(clip, transformer, queue, motion_group);
  RoomPolygonResult total;
  for (const Content::RoomPolygon& triangle : group.triangles) {
    if (!Accumulate(total,
                    emitter.Queue(triangle, kRoomTriangleCorners, draw))) {
      return total;
    }
  }
  for (const Content::RoomPolygon& quad : group.quads) {
    if (!Accumulate(total, emitter.Queue(quad, kRoomQuadCorners, draw))) {
      return total;
    }
  }
  return total;
}

std::uint64_t RoomMotionKey(std::uint16_t group, RoomPosition p) {
  std::uint64_t key = group;
  for (const auto component : {p.x, p.y, p.z}) {
    key = (key << kHalfwordBits) | static_cast<std::uint16_t>(component);
  }
  return key;
}

std::size_t RoomMotionGroup(std::uint64_t key) {
  const auto group = key >> (kRoomAxes * kHalfwordBits);
  return group <= INT16_MAX ? static_cast<std::size_t>(group) : 0;
}

RoomPosition RoomMotionPosition(std::uint64_t key) {
  return {static_cast<std::int16_t>(key >> (2 * kHalfwordBits)),
          static_cast<std::int16_t>(key >> kHalfwordBits),
          static_cast<std::int16_t>(key)};
}

RoomDrawStatus DrawRoomGroup(const Content::RoomGeometryGroup& group,
                             const RoomGroupState& state, const RoomView& view,
                             const RoomDrawPass& pass,
                             const RoomClipState& clip,
                             RoomTransformer& transformer,
                             RoomDrawQueue& queue) {
  if (IsGroupSkipped(state, pass)) {
    return RoomDrawStatus::kDrawn;
  }
  transformer.LoadView(view);
  return DrawRoomGeometryPolygons(group, state, pass.mode, clip, transformer,
                                  queue, pass.motion_group)
      .status;
}

// decomp: BATTLE.PRG func_8009723C (src/BATTLE/BATTLE.PRG/2EA3C.s:7).
RoomDrawStatus DrawRoomGeometry(
    std::span<const Content::RoomGeometryGroup> groups,
    std::span<const RoomGroupState> states, const RoomCamera& camera,
    const RoomDrawPass& pass, const RoomClipState& clip,
    RoomTransformer& transformer, RoomDrawQueue& queue) {
  if (groups.size() != states.size()) {
    return RoomDrawStatus::kInvalidGeometry;
  }
  for (std::size_t index = 0; index < groups.size(); ++index) {
    const RoomGroupState& state = states[index];
    if (IsGroupSkipped(state, pass)) {
      continue;
    }
    auto group_pass = pass;
    if (index < INT16_MAX) {
      group_pass.motion_group = static_cast<std::uint16_t>(index + 1);
    }
    const RoomDrawStatus status =
        DrawRoomGroup(groups[index], state, RoomGroupView(state, camera),
                      group_pass, clip, transformer, queue);
    if (status != RoomDrawStatus::kDrawn) {
      return status;
    }
  }
  return RoomDrawStatus::kDrawn;
}

// decomp: BATTLE.PRG func_80098160.
void SetRoomPolygonNearClip(RoomClipState& clip, std::int32_t depth) {
  clip.near_depth = Math::WrapSigned16(static_cast<std::uint32_t>(depth));
}

// decomp: BATTLE.PRG func_8009817C (src/BATTLE/BATTLE.PRG/2EA3C.s:1035).
void SetRoomPolygonFarClip(RoomClipState& clip, std::int32_t depth) {
  clip.far_depth = Math::WrapSigned16(static_cast<std::uint32_t>(depth));
}

// decomp: BATTLE.PRG func_80098194.
void SetRoomTextureLodDepth(RoomClipState& clip, std::int32_t depth) {
  clip.lod_depth = static_cast<std::uint32_t>(static_cast<std::int32_t>(
      Math::WrapSigned16(static_cast<std::uint32_t>(depth))));
}

// decomp: BATTLE.PRG func_800981B8 (src/BATTLE/BATTLE.PRG/2EA3C.s:1053).
void SetRoomPolygonScreenBounds(RoomClipState& clip,
                                const RoomScreenBounds& bounds) {
  const auto wrap = [](std::int32_t edge) -> std::int32_t {
    return Math::WrapSigned16(static_cast<std::uint32_t>(edge));
  };
  clip.screen = {wrap(bounds.left), wrap(bounds.top), wrap(bounds.right),
                 wrap(bounds.bottom)};
}

// decomp: BATTLE.PRG func_8009820C.
RoomDrawStatus DrawSkyDome(std::span<const std::byte> sky, const RoomView& view,
                           RoomTransformer& transformer, RoomDrawQueue& queue) {
  if (sky.size() < kSkyDomeBytes) {
    return RoomDrawStatus::kInvalidGeometry;
  }
  const auto faces = sky.subspan(kSkyDomeVertexCount * kSkyDomeVertexBytes,
                                 kSkyDomeFaceCount * kSkyDomeFaceBytes);
  if (!SkyFacesValid(faces)) {
    return RoomDrawStatus::kInvalidGeometry;
  }
  transformer.LoadView(view);
  std::array<Math::Vec3, kSkyDomeVertexCount> positions{};
  std::array<std::uint32_t, kSkyDomeVertexCount> colors{};
  for (std::size_t vertex = 0; vertex < kSkyDomeVertexCount; ++vertex) {
    const std::size_t offset = vertex * kSkyDomeVertexBytes;
    positions[vertex] = transformer.Transform(ReadPosition(sky, offset));
    colors[vertex] = Read<std::uint32_t>(sky, offset + kSkyColorOffset);
  }
  for (std::size_t face = 0; face < kSkyDomeFaceCount; ++face) {
    const std::size_t offset = face * kSkyDomeFaceBytes;
    const std::array<std::size_t, kRoomTriangleCorners> indices{
        ReadByte(faces, offset), ReadByte(faces, offset + 1),
        ReadByte(faces, offset + 2)};
    const auto polygon = BuildSkyPolygon(positions, colors, indices);
    if (polygon && !queue.Submit(*polygon, kRoomFarDepth)) {
      return RoomDrawStatus::kBufferFull;
    }
  }
  return RoomDrawStatus::kDrawn;
}

// decomp: BATTLE.PRG func_80098E50 (src/BATTLE/BATTLE.PRG/2EA3C.s:1901).
std::uint32_t TintRoomPrimitiveColor(std::uint32_t color,
                                     const RoomColorAdjustment& adjustment) {
  const std::array<std::int16_t, kTintChannels> offsets{
      adjustment.red, adjustment.green, adjustment.blue};
  const auto channel_of = [color](std::size_t channel) {
    return std::int64_t{(color >> (channel * CHAR_BIT)) & UINT8_MAX};
  };
  const auto clamp = [](std::int64_t value) {
    return static_cast<std::uint32_t>(
        std::clamp<std::int64_t>(value, 0, UINT8_MAX));
  };
  const std::int64_t luminance = channel_of(0) * kTintLuminanceRed +
                                 channel_of(1) * kTintLuminanceGreen +
                                 channel_of(2) * kTintLuminanceBlue;
  constexpr std::int64_t kChannelScale = 1 << kTintChannelFractionBits;
  constexpr std::int64_t kBlendScale =
      std::int64_t{1} << (kFixedFractionBits + kTintChannelFractionBits);
  std::uint32_t result = color & ~kColorMask;
  for (std::size_t channel = 0; channel < kTintChannels; ++channel) {
    std::int64_t value = channel_of(channel);
    if (adjustment.strength != 0) {
      const std::int64_t numerator =
          value * kBlendScale +
          adjustment.strength * (luminance - value * kChannelScale);
      value = clamp(numerator <= 0 ? 0 : numerator / kBlendScale);
    }
    result |= clamp(value + offsets[channel]) << (channel * CHAR_BIT);
  }
  return result;
}

RoomColorAdjustment RoomTintAdjustment(const RoomTint& tint) {
  return {tint.strength, static_cast<std::int16_t>(tint.red * kTintOffsetScale),
          static_cast<std::int16_t>(tint.green * kTintOffsetScale),
          static_cast<std::int16_t>(tint.blue * kTintOffsetScale)};
}

// decomp: BATTLE.PRG func_80098D6C (src/BATTLE/BATTLE.PRG/2EA3C.s:1837), the
// per-packet body: every corner colour through func_80098E50. The walk over
// the frame's packets is now TintLiveRoomGeometry's walk over typed draws.
void TintRoomPolygon(DrawPolygon& polygon,
                     const RoomColorAdjustment& adjustment) {
  const std::size_t corners =
      std::min<std::size_t>(polygon.corner_count, polygon.corners.size());
  for (std::size_t index = 0; index < corners; ++index) {
    DrawCorner& corner = polygon.corners[index];
    const std::uint32_t tinted = TintRoomPrimitiveColor(
        corner.red | std::uint32_t{corner.green} << CHAR_BIT |
            std::uint32_t{corner.blue} << (2 * CHAR_BIT),
        adjustment);
    corner.red = static_cast<std::uint8_t>(tinted);
    corner.green = static_cast<std::uint8_t>(tinted >> CHAR_BIT);
    corner.blue = static_cast<std::uint8_t>(tinted >> (2 * CHAR_BIT));
  }
}

// decomp: BATTLE.PRG vs_battle_getGeomOffset
// (src/BATTLE/BATTLE.PRG/2EA3C.s:2341).
RoomScreenOffset GetProjectionScreenOffset(const RoomTransformer& transformer) {
  const RoomScreenOffset offset = transformer.ScreenOffset();
  return {static_cast<std::uint16_t>(offset.x),
          static_cast<std::uint16_t>(offset.y)};
}

// decomp: BATTLE.PRG vs_battle_setGeomOffset
// (src/BATTLE/BATTLE.PRG/2EA3C.s:2352).
void SetProjectionScreenOffset(RoomTransformer& transformer,
                               const RoomScreenOffset& offset) {
  transformer.SetScreenOffset(offset);
}

void PerspectiveRoomTransformer::LoadView(const RoomView& view) {
  view_ = {view.rotation, view.translation};
}

// SDK RotTransPers: the packed SXY2 and SZ3 / 4.
RoomProjectedPoint PerspectiveRoomTransformer::Project(
    const RoomPosition& position) {
  const Math::PerspectiveVertex vertex = Math::ProjectVertex(
      view_, projection_, {position.x, position.y, position.z});
  return {vertex.PackedScreen(), vertex.QuarterDepth(),
          ProjectedDetail(vertex)};
}

// SDK RotTrans: MAC1-3.
Math::Vec3 PerspectiveRoomTransformer::Transform(const RoomPosition& position) {
  return Math::RotateTranslateVertex(view_,
                                     {position.x, position.y, position.z})
      .mac;
}

RoomScreenOffset PerspectiveRoomTransformer::ScreenOffset() const {
  return {Math::ScreenOffsetPixels(projection_.offset_x),
          Math::ScreenOffsetPixels(projection_.offset_y)};
}

void PerspectiveRoomTransformer::SetScreenOffset(
    const RoomScreenOffset& offset) {
  projection_.offset_x = Math::ScreenOffsetFixed(offset.x);
  projection_.offset_y = Math::ScreenOffsetFixed(offset.y);
}
}  // namespace VS::Render
