#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "Content/RoomGeometry.hpp"
#include "Core/Math/Matrix.hpp"
#include "Core/Math/Projection.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Render/DrawPolygon.hpp"

// Room geometry: group views, polygon projection, subdivision, depth
// linking, the sky dome and the room tint post-pass. Groups and polygons are
// the room's typed records (Content/RoomGeometry.hpp) beside the owned
// runtime state effects change (RoomGroupState); clip settings are passed
// explicitly, and polygons reach the frame only as typed draws
// (Render/DrawPolygon.hpp) through a RoomDrawQueue; no GP0 packet is built.
namespace VS::Render {
// The GP0 packets the original wrote, tag included: Gouraud-textured triangles
// and quads, and the sky's Gouraud triangles. The frame buffer budget still
// counts them (RoomPacketEquivalentWords).
inline constexpr std::size_t kRoomTrianglePacketWords = 10;
inline constexpr std::size_t kRoomQuadPacketWords = 13;
inline constexpr int kRoomMaximumSubdivisionLevels = 3;
inline constexpr std::uint32_t kRoomLastOrderingSlot = 2047;
inline constexpr std::size_t kSkyDomeVertexCount = 34;
inline constexpr std::size_t kSkyDomeFaceCount = 64;
inline constexpr std::size_t kSkyDomeVertexBytes = 12;
inline constexpr std::size_t kSkyDomeFaceBytes = 4;
inline constexpr std::size_t kSkyDomeBytes = 664;
static_assert(kSkyDomeBytes == kSkyDomeVertexCount * kSkyDomeVertexBytes +
                                   kSkyDomeFaceCount * kSkyDomeFaceBytes);
inline constexpr std::size_t kSkyDomePacketWords = 7;
inline constexpr std::size_t kRoomAxes = 3;
inline constexpr std::size_t kRoomTriangleCorners = 3;
inline constexpr std::size_t kRoomQuadCorners = 4;
inline constexpr std::int32_t kRoomDefaultNearDepth = 8;
inline constexpr std::uint32_t kRoomDefaultLodDepth = 512;
inline constexpr std::int32_t kRoomViewportWidth = 320;
inline constexpr std::int32_t kRoomViewportHeight = 224;
// One in the GTE's Q12 fixed point.
inline constexpr std::int32_t kRoomUnitScale = 4096;

struct RoomPosition {
  std::int16_t x = 0;
  std::int16_t y = 0;
  std::int16_t z = 0;

  friend bool operator==(const RoomPosition&, const RoomPosition&) = default;
};

// A subdivision vertex: the 0xBBGGRR colour and the texture coordinate with
// u in the low byte and v in the high byte.
struct RoomVertex {
  RoomPosition position;
  std::uint32_t color = 0;
  std::uint16_t uv = 0;

  friend bool operator==(const RoomVertex&, const RoomVertex&) = default;
};

// Projected screen extrema, or a clip rectangle whose left and top edges are
// inclusive and whose right and bottom edges are exclusive.
struct RoomScreenBounds {
  std::int32_t left = 0;
  std::int32_t top = 0;
  std::int32_t right = 0;
  std::int32_t bottom = 0;

  friend bool operator==(const RoomScreenBounds&,
                         const RoomScreenBounds&) = default;
};

// What a Gouraud-textured room polygon draws with besides its corners: its
// group's depth bias, its blend, palette and texture page.
struct RoomPolygonMaterial {
  std::int16_t depth_bias = 0;
  bool semi_transparent = false;
  std::uint16_t clut = 0;
  std::uint16_t page = 0;
};

// The clip and texture level-of-detail settings room polygons draw with.
struct RoomClipState {
  std::int32_t near_depth = kRoomDefaultNearDepth;
  std::int32_t far_depth = static_cast<std::int32_t>(kRoomLastOrderingSlot);
  std::uint32_t lod_depth = kRoomDefaultLodDepth;
  RoomScreenBounds screen{0, 0, kRoomViewportWidth, kRoomViewportHeight};
};

// A rotation and translation in the GTE's Q12 convention.
struct RoomView {
  Core::Math::Mat3 rotation{};
  Core::Math::Vec3 translation{};

  friend bool operator==(const RoomView&, const RoomView&) = default;
};

// The frame camera a room view is built from: its view, its zoom scale (the
// camera far clip, Q12) and its roll angle.
struct RoomCamera {
  RoomView view;
  std::int32_t scale = kRoomUnitScale;
  std::int32_t roll = 0;
};

// A vertex after perspective: the packed screen position (x in the low
// halfword, y in the high) and the quarter depth (SZ3 >> 2).
struct RoomProjectedPoint {
  std::int32_t screen = 0;
  std::int32_t depth = 0;
};

struct RoomScreenOffset {
  std::int32_t x = 0;
  std::int32_t y = 0;

  friend bool operator==(const RoomScreenOffset&,
                         const RoomScreenOffset&) = default;
};

class RoomTransformer {
 public:
  virtual ~RoomTransformer() = default;
  virtual void LoadView(const RoomView& view) = 0;
  [[nodiscard]] virtual RoomProjectedPoint Project(
      const RoomPosition& position) = 0;
  // Rotates and translates without perspective.
  [[nodiscard]] virtual Core::Math::Vec3 Transform(
      const RoomPosition& position) = 0;
  [[nodiscard]] virtual RoomScreenOffset ScreenOffset() const = 0;
  virtual void SetScreenOffset(const RoomScreenOffset& offset) = 0;
};

// The GTE's fixed-point rotate-translate-perspective (Core/Math/Projection)
// over a view and projection this transformer owns, so drawing with it reads
// and writes no shared GTE state and independent draws cannot interfere.
class PerspectiveRoomTransformer final : public RoomTransformer {
 public:
  explicit PerspectiveRoomTransformer(
      const Core::Math::PerspectiveProjection& projection) noexcept
      : projection_(projection) {}

  void LoadView(const RoomView& view) override;
  [[nodiscard]] RoomProjectedPoint Project(
      const RoomPosition& position) override;
  [[nodiscard]] Core::Math::Vec3 Transform(
      const RoomPosition& position) override;
  [[nodiscard]] RoomScreenOffset ScreenOffset() const override;
  void SetScreenOffset(const RoomScreenOffset& offset) override;

  [[nodiscard]] const Core::Math::PerspectiveProjection& Projection()
      const noexcept {
    return projection_;
  }

 private:
  Core::Math::Transform3 view_{Core::Math::IdentityRotation(), {}};
  Core::Math::PerspectiveProjection projection_;
};

// The words, tag included, of the GP0 packet the original wrote for
// `polygon`: the measure the frame buffer budget still counts.
[[nodiscard]] constexpr std::size_t RoomPacketEquivalentWords(
    const DrawPolygon& polygon) noexcept {
  const std::size_t corners = polygon.corner_count;
  return 1 + corners * (polygon.material.textured ? 2 : 1) +
         (polygon.material.gouraud ? corners : 1);
}

class RoomDrawQueue {
 public:
  virtual ~RoomDrawQueue() = default;
  // Adds `polygon` at ordering slot `slot` (0 nearest to the viewer is drawn
  // last). False when it does not fit in the space the queue was given.
  virtual bool Submit(const DrawPolygon& polygon, std::uint32_t slot) = 0;
};

enum class RoomDrawStatus : std::uint8_t {
  kDrawn,
  kInvalidGeometry,
  kInvalidLevels,
  kBufferFull,
};

struct RoomPolygonResult {
  RoomDrawStatus status = RoomDrawStatus::kDrawn;
  std::uint32_t emitted = 0;
};

// The runtime state of one room geometry group: the values of its record
// (Content::RoomGeometryGroup) that effects, platforms and view occlusion
// change while the room is loaded. Its polygons stay the record's.
struct RoomGroupState {
  std::uint8_t facing_mask = Content::kRoomAllFacings;
  Content::RoomGroupFlags flags;
  std::int16_t depth_bias = 0;
  // The translation; it draws as a signed halfword per axis.
  Content::RoomVector position{};
  // The rotation, 4096 = 360 degrees; it draws as a signed halfword per axis.
  Content::RoomVector angles{};

  friend bool operator==(const RoomGroupState&,
                         const RoomGroupState&) = default;
};

// The state `group` loads with.
[[nodiscard]] RoomGroupState InitialRoomGroupState(
    const Content::RoomGeometryGroup& group);

// BATTLE.PRG func_800985AC (2EA3C.s:1383): the group rotation applied after
// the camera, translated by the camera-rotated origin.
[[nodiscard]] RoomView BuildRoomGeometryViewMatrix(
    const RoomCamera& camera, const RoomPosition& position,
    const Core::Math::Angles3& angles);
// BATTLE.PRG func_80098648 (2EA3C.s:1429): as above with the camera rotation
// divided by its zoom scale; a non-positive scale yields a zero view.
[[nodiscard]] RoomView BuildScaleCompensatedRoomView(
    const RoomCamera& camera, const RoomPosition& position,
    const Core::Math::Angles3& angles);
// BATTLE.PRG func_800983F8 (2EA3C.s:1265), per group: the view a group draws
// through, facing the viewer when it is camera-facing. The original stored
// every view not flagged 0x100 in the group record each frame, right before
// the draw that read them; the draw now builds each drawn group's view.
[[nodiscard]] RoomView RoomGroupView(const RoomGroupState& state,
                                     const RoomCamera& camera);

// The shift of corner offsets packed in eighths.
inline constexpr std::uint32_t kRoomEighthShift = 3U;

// The packed scale of a group's corner offsets from corner 0: whole units at
// full precision (flag 0x800), else eighths.
[[nodiscard]] constexpr std::uint32_t RoomCoordinateShift(
    bool full_precision) noexcept {
  return full_precision ? 0U : kRoomEighthShift;
}

// The scales a polygon record's corners were decoded at (its group's
// authored precision) and draw at (the group's current precision).
struct RoomCoordinateShifts {
  std::uint32_t authored = 0;
  std::uint32_t current = 0;
};

// BATTLE.PRG func_8009797C (2EA3C.s:506): the first three corners. The
// record holds them decoded at the authored shift; when a group's precision
// changed since (Field::SwapRoomGeometryGroupFlags), the same signed offsets
// from corner 0 are read at the current shift, as the original's packed
// deltas were. Each axis wraps to a signed halfword.
[[nodiscard]] std::array<RoomPosition, kRoomTriangleCorners>
DecodeRoomPolygonVertices(const Content::RoomPolygon& polygon,
                          const RoomCoordinateShifts& shifts);

struct RoomTriangleProjection {
  std::array<RoomPosition, kRoomTriangleCorners> positions{};
  std::array<RoomProjectedPoint, kRoomTriangleCorners> points{};
  std::int32_t winding = 0;
};

// The GTE NCLIP cross product of three packed screen positions, truncated to
// a word: positive for clockwise screen winding.
[[nodiscard]] std::int32_t RoomPolygonWinding(
    const std::array<std::int32_t, kRoomTriangleCorners>& screens);
// BATTLE.PRG func_80097A10 (2EA3C.s:548): decodes, projects and winds the
// first three corners.
[[nodiscard]] RoomTriangleProjection ProjectAndDecodeRoomPolygon(
    const Content::RoomPolygon& polygon, const RoomCoordinateShifts& shifts,
    RoomTransformer& transformer);

// BATTLE.PRG func_80097F70 (2EA3C.s:921): floor midpoints of the position,
// each colour channel and each texture coordinate byte.
[[nodiscard]] RoomVertex InterpolateRoomVertexMidpoint(
    const RoomVertex& first, const RoomVertex& second);
// BATTLE.PRG func_80098014 (2EA3C.s:969). Inverted projected bounds are
// never on screen.
[[nodiscard]] bool IsRoomPolygonOnScreen(const RoomScreenBounds& projected,
                                         const RoomScreenBounds& clip);
// The ordering entry a projected depth plus the group's signed depth bias
// links at, or nothing when it is clipped.
[[nodiscard]] std::optional<std::uint32_t> ResolveRoomPolygonDepth(
    std::int32_t projected_depth, std::int16_t depth_bias,
    const RoomClipState& clip);

enum class RoomLinkStatus : std::uint8_t {
  kLinked,
  kRejected,
  kInvalidPolygon,
  kBufferFull,
};

// BATTLE.PRG func_800980F8 (2EA3C.s:1036): queues a triangle or quad at its
// resolved depth, where the original linked its ten- or thirteen-word packet.
RoomLinkStatus LinkRoomPolygonByDepth(const DrawPolygon& polygon,
                                      std::int32_t projected_depth,
                                      std::int16_t depth_bias,
                                      const RoomClipState& clip,
                                      RoomDrawQueue& queue);

// BATTLE.PRG func_80097AEC (2EA3C.s:612): splits into seven children per
// level, recursing into the first four.
RoomPolygonResult SubdivideRoomTriangle(
    std::span<const RoomVertex, kRoomTriangleCorners> vertices, int levels,
    const RoomPolygonMaterial& material, const RoomClipState& clip,
    RoomTransformer& transformer, RoomDrawQueue& queue);
// BATTLE.PRG func_80097CF0 (2EA3C.s:752): four child quads per level plus
// four edge triangles.
RoomPolygonResult SubdivideRoomQuad(
    std::span<const RoomVertex, kRoomQuadCorners> vertices, int levels,
    const RoomPolygonMaterial& material, const RoomClipState& clip,
    RoomTransformer& transformer, RoomDrawQueue& queue);

// BATTLE.PRG func_80097388 (2EA3C.s:104): `group`'s triangles then quads in
// record order, at the precision, depth bias and subdivision levels of its
// state. Bit 0 of `mode` enables subdivision.
RoomPolygonResult DrawRoomGeometryPolygons(
    const Content::RoomGeometryGroup& group, const RoomGroupState& state,
    std::int32_t mode, const RoomClipState& clip, RoomTransformer& transformer,
    RoomDrawQueue& queue);

struct RoomDrawPass {
  // Bit 0 enables subdivision and skips third-person-only groups.
  std::int32_t mode = 0;
  // The first-person facing mask
  // (VS::Render::FrameScratch.firstPersonViewFacing).
  std::uint32_t view_facing = 0;
};

// One group through `view`, unless it is hidden or disabled, third-person
// only in a first-person pass, or outside the first-person facing mask.
RoomDrawStatus DrawRoomGroup(const Content::RoomGeometryGroup& group,
                             const RoomGroupState& state, const RoomView& view,
                             const RoomDrawPass& pass,
                             const RoomClipState& clip,
                             RoomTransformer& transformer,
                             RoomDrawQueue& queue);

// BATTLE.PRG func_8009723C (2EA3C.s:10): every group the pass draws, through
// its view from `camera`. `states` holds one state per group; invalid
// geometry when it does not.
RoomDrawStatus DrawRoomGeometry(
    std::span<const Content::RoomGeometryGroup> groups,
    std::span<const RoomGroupState> states, const RoomCamera& camera,
    const RoomDrawPass& pass, const RoomClipState& clip,
    RoomTransformer& transformer, RoomDrawQueue& queue);

// BATTLE.PRG func_80098160: the near depth, as a signed halfword.
void SetRoomPolygonNearClip(RoomClipState& clip, std::int32_t depth);
// BATTLE.PRG func_8009817C (2EA3C.s:1078): the far depth, as a signed
// halfword.
void SetRoomPolygonFarClip(RoomClipState& clip, std::int32_t depth);
// BATTLE.PRG func_80098194: the depth past which packets use the
// half-resolution page, sign-extended from a halfword.
void SetRoomTextureLodDepth(RoomClipState& clip, std::int32_t depth);
// BATTLE.PRG func_800981B8 (2EA3C.s:1101): each edge as a signed halfword.
void SetRoomPolygonScreenBounds(RoomClipState& clip,
                                const RoomScreenBounds& bounds);

// BATTLE.PRG func_8009820C: the 34-vertex, 64-face Gouraud sky behind the
// room, rotated by `view` without perspective and centred on the 320x240
// frame. The original rotated by whatever view the caller had loaded into the
// GTE; the view is now an argument.
RoomDrawStatus DrawSkyDome(std::span<const std::byte> sky, const RoomView& view,
                           RoomTransformer& transformer, RoomDrawQueue& queue);

// The tint parameters (D_800F1BB0_t): signed channel offsets and the Q12
// strength of the fade toward grey.
struct RoomTint {
  std::int8_t red = 0;
  std::int8_t green = 0;
  std::int8_t blue = 0;
  std::int16_t strength = 0;
};

// The fade strength and the channel offsets (already scaled by four) one
// colour is tinted with.
struct RoomColorAdjustment {
  std::int16_t strength = 0;
  std::int16_t red = 0;
  std::int16_t green = 0;
  std::int16_t blue = 0;
};

// BATTLE.PRG func_80098E50 (2EA3C.s:2018): fades a 0xBBGGRR colour toward
// its 5:9:2 luminance by `strength` / 4096, then adds the offsets, each
// channel clamped to 0..255. The high byte passes through.
[[nodiscard]] std::uint32_t TintRoomPrimitiveColor(
    std::uint32_t color, const RoomColorAdjustment& adjustment);

// The adjustment `tint` applies: its strength and its offsets scaled by four.
[[nodiscard]] RoomColorAdjustment RoomTintAdjustment(const RoomTint& tint);

// BATTLE.PRG func_80098D6C (2EA3C.s:1944), per polygon: tints every corner
// colour. The original walked the frame's room packets; the live post-pass
// (TintLiveRoomGeometry) now walks the room's typed draws instead.
void TintRoomPolygon(DrawPolygon& polygon,
                     const RoomColorAdjustment& adjustment);

// BATTLE.PRG vs_battle_getGeomOffset (2EA3C.s:2470): each offset as an
// unsigned halfword.
[[nodiscard]] RoomScreenOffset GetProjectionScreenOffset(
    const RoomTransformer& transformer);
// BATTLE.PRG vs_battle_setGeomOffset (2EA3C.s:2482).
void SetProjectionScreenOffset(RoomTransformer& transformer,
                               const RoomScreenOffset& offset);
}  // namespace VS::Render
