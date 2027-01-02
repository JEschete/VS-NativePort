// Hand-maintained (tools/port/owned.csv).
#include "Battle/SphereDraw.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>

#include "Battle/TargetingDraw.hpp"
#include "Content/RoomNavigation.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/InterfaceArt.hpp"

namespace VS::Battle {
namespace {
namespace math = Core::Math;

constexpr unsigned kHalfwordBits = 16;
constexpr std::uint32_t kHalfwordMask = 0xFFFF;

// ---- Wire line ----
constexpr std::int32_t kOctantRounding = 0x100;
constexpr unsigned kOctantShift = 8;
constexpr std::int32_t kOctantMask = 0xE;
constexpr std::int32_t kNudgeBits = 30;
// Half-pixel nudges per octant: bit pairs of these words picked by the shift.
constexpr std::uint32_t kNudgeX = 0x4FC5;
constexpr std::uint32_t kNudgeY = 0xFC54;
constexpr std::int32_t kMaxIntensity = 63;
constexpr std::uint32_t kRgbMask = 0x00FFFFFF;
constexpr unsigned kByteShift = 8;

[[nodiscard]] std::int32_t OctantNudge(std::uint32_t pattern,
                                       std::int32_t shift) noexcept {
  return static_cast<std::int32_t>(pattern << static_cast<unsigned>(shift)) >>
         kNudgeBits;
}

// ---- Sphere traversal ----
constexpr std::int32_t kSineSampleStep = 128;
constexpr std::size_t kTransformYColumn = 1;
constexpr std::uint8_t kTiltHalfTurn = 0x80;

// Wireframe shapes of volume kinds 1 to 7 (the jump table at 0x80069824).
constexpr std::array<std::int32_t, 7> kWireframeTypeOfKind{0, 1, 1, 2, 2, 3, 4};
// Kind 2 doubles extent 1 and moves half a transformed y axis; kind 4 turns
// extent 3 half over and moves a whole one.
constexpr std::uint8_t kStretchedKind = 2;
constexpr std::uint8_t kTiltedKind = 4;
constexpr std::size_t kStretchedExtent = 1;
constexpr std::size_t kTiltExtent = 3;

void OffsetCentre(SphereDrawVolume& volume, bool halve, SphereDrawPort& port) {
  const math::Mat3 transform =
      port.VolumeTransform(volume.extents, volume.angle);
  for (std::size_t axis = 0; axis < kTargetWireAxes; ++axis) {
    const std::int32_t lift = transform.m[axis][kTransformYColumn];
    volume.position[axis] = math::WrapSigned16(static_cast<std::uint32_t>(
        volume.position[axis] + (halve ? lift >> 1 : lift)));
  }
}

// The volume's wireframe shape, after adjusting kinds 2 and 4.
[[nodiscard]] std::optional<std::int32_t> PrepareVolume(
    SphereDrawVolume& volume, SphereDrawPort& port) {
  const auto index = static_cast<std::size_t>(volume.kind) - 1U;
  if (index >= kWireframeTypeOfKind.size()) {
    return std::nullopt;
  }
  if (volume.kind == kStretchedKind) {
    volume.extents[kStretchedExtent] =
        static_cast<std::uint8_t>(volume.extents[kStretchedExtent] << 1);
    OffsetCentre(volume, true, port);
  } else if (volume.kind == kTiltedKind) {
    volume.extents[kTiltExtent] =
        static_cast<std::uint8_t>(volume.extents[kTiltExtent] + kTiltHalfTurn);
    OffsetCentre(volume, false, port);
  }
  return kWireframeTypeOfKind[index];
}

// ---- Position cursor ----
constexpr std::uint8_t kBlinkMask = 0xF;
constexpr std::int32_t kHighlightedPose = 2;

struct PitchQuadLayout {
  std::array<std::uint32_t, Render::kDrawQuadCorners> offsets;
  std::array<std::uint16_t, Render::kDrawQuadCorners> texcoords;
};

// The up and down pitch arrows: corner offsets from the cursor (x | y << 16,
// wrapping) and their mirrored HUD texels.
constexpr std::array<PitchQuadLayout, kSphereCursorQuads> kPitchQuads{{
    {.offsets = {0xFFF7FFF3, 0xFFF7FFFD, 0xFFFEFFF3, 0xFFFEFFFD},
     .texcoords = {0x38F1, 0x38E7, 0x3FF1, 0x3FE7}},
    {.offsets = {0x0001FFF3, 0x0001FFFD, 0x0008FFF3, 0x0008FFFD},
     .texcoords = {0x40F1, 0x40E7, 0x47F1, 0x47E7}},
}};

[[nodiscard]] SphereCursorQuad BuildPitchQuad(const PitchQuadLayout& layout,
                                              std::uint32_t screen_xy) {
  SphereCursorQuad quad{};
  constexpr auto kTint = Render::kInterfaceNeutral;
  for (std::size_t corner = 0; corner < quad.size(); ++corner) {
    const auto xy = screen_xy + layout.offsets[corner];
    const auto uv = layout.texcoords[corner];
    quad[corner] = {math::WrapSigned16(xy),
                    math::WrapSigned16(xy >> kHalfwordBits),
                    kTint,
                    kTint,
                    kTint,
                    static_cast<std::uint8_t>(uv),
                    static_cast<std::uint8_t>(uv >> kByteShift)};
  }
  return quad;
}

// ---- Terrain cache ----
constexpr std::int32_t kTerrainWindowRadius = 4;
constexpr unsigned kTileShift = 7;
constexpr unsigned kMapWidthShift = 4;
constexpr unsigned kMapHeightShift = 20;
constexpr std::int32_t kOpenTerrain = 0x10000;
constexpr std::uint32_t kBlockedTerrain = 0xF0800000;
constexpr std::uint32_t kBlockedPassability = 5;
constexpr std::uint8_t kGimmickObjectMask = 7;
constexpr std::uint8_t kLowGimmickObjects = 2;
constexpr std::int32_t kLowGimmickLift = 0x20;
constexpr std::int32_t kGimmickLift = 0x10;
constexpr std::int32_t kSampleStep = 0x20;
constexpr std::int32_t kTileSpan = 0x80;
constexpr std::int32_t kHeightLimit = 0x4000;
constexpr unsigned kFloorSignShift = 17;
constexpr unsigned kCeilingLeftShift = 1;
constexpr std::int32_t kCeilingClearance = 0x30;
constexpr unsigned kCeilingShift = 17;
constexpr std::uint32_t kFloorFieldMask = 0x7FFF;
constexpr unsigned kFloorFieldShift = 2;
constexpr std::uint32_t kPassabilityFlagScale = 6;

struct TerrainHeights {
  std::int32_t low = kHeightLimit;
  std::int32_t high = -kHeightLimit;
  std::int32_t top = -kHeightLimit;
};

// The lowest and highest floor (lifted by `offset`) and highest ceiling over
// a 4x4 grid of samples across the tile.
[[nodiscard]] TerrainHeights SampleTile(std::int32_t world_x,
                                        std::int32_t world_z,
                                        std::int32_t offset,
                                        SphereTerrainSource& source) {
  TerrainHeights heights;
  for (std::int32_t dz = 0; dz < kTileSpan; dz += kSampleStep) {
    for (std::int32_t dx = 0; dx < kTileSpan; dx += kSampleStep) {
      const auto sample = static_cast<std::uint32_t>(
          source.FloorAndCeiling(world_x + dx, world_z + dz));
      const std::int32_t floor = math::WrappingAdd(
          static_cast<std::int32_t>(sample << kFloorSignShift) >>
              kFloorSignShift,
          offset);
      heights.low = std::min(heights.low, floor);
      heights.high = std::max(heights.high, floor);
      heights.top = std::max(
          heights.top, static_cast<std::int32_t>(sample << kCeilingLeftShift) >>
                           kFloorSignShift);
    }
  }
  return heights;
}

// One tile's cache word; nullopt when its gimmick stack has no gimmick.
[[nodiscard]] std::optional<std::int32_t> CacheTile(
    std::int32_t tile_x, std::int32_t tile_z, const Content::RoomTileCell& cell,
    std::uint8_t& flag, SphereTerrainSource& source) {
  if (cell.blocks_sphere) {
    flag = 0;
    return static_cast<std::int32_t>(kBlockedTerrain);
  }
  const std::uint32_t passability = std::to_underlying(cell.passability);
  if (passability >= kBlockedPassability && !cell.sphere_floor) {
    return kOpenTerrain;
  }
  std::int32_t value = kOpenTerrain;
  std::int32_t offset = source.TileStackOffset(tile_x, tile_z);
  if (offset != 0) {
    const std::optional<std::uint8_t> object =
        source.TopGimmickObject(tile_x, tile_z);
    if (!object.has_value()) {
      return std::nullopt;
    }
    if ((*object & kGimmickObjectMask) < kLowGimmickObjects) {
      value = 0;
      offset = math::WrappingAdd(offset, kLowGimmickLift);
    } else {
      offset = math::WrappingAdd(offset, kGimmickLift);
    }
  }
  TerrainHeights heights =
      SampleTile(tile_x << kTileShift, tile_z << kTileShift, offset, source);
  if (value != 0) {
    value = heights.low == heights.high ? 1 : 0;
  }
  if (passability - 1U < kBlockedPassability - 1U) {
    heights.low = heights.high;
    flag = static_cast<std::uint8_t>(passability * kPassabilityFlagScale);
  }
  return static_cast<std::int32_t>(
      static_cast<std::uint32_t>(value) |
      (static_cast<std::uint32_t>(heights.top + kCeilingClearance)
       << kCeilingShift) |
      ((static_cast<std::uint32_t>(heights.low) & kFloorFieldMask)
       << kFloorFieldShift));
}
}  // namespace

Render::DrawPolygon SphereLine(
    LabelScreenPoint start, LabelScreenPoint end, std::uint32_t rgb,
    std::optional<Render::BlendMode> blend) noexcept {
  const auto corner = [rgb](LabelScreenPoint p) {
    return Render::DrawCorner{p.x, p.y, static_cast<std::uint8_t>(rgb),
                              static_cast<std::uint8_t>(rgb >> kByteShift),
                              static_cast<std::uint8_t>(rgb >> kHalfwordBits)};
  };
  return {
      .material = {.semi_transparent = blend.has_value(),
                   .solid_blend = blend.value_or(Render::BlendMode::kAverage),
                   .dither = false},
      .corner_count = Render::kFieldLineEndpoints,
      .corners = {corner(start), corner(end)}};
}

namespace {
bool JoinWire(Render::DrawPolygon& draw, const TargetWirePoint& start,
              const TargetWirePoint& end, SphereWireJoint& joint) {
  const float dx = static_cast<float>(start.x - end.x);
  const float dy = static_cast<float>(start.y - end.y);
  const float length = std::hypot(dx, dy);
  if (length == 0) return false;
  constexpr float kRadius = 0.5f;
  const Render::ProjectionDetail normal{-dy * kRadius / length,
                                        dx * kRadius / length};
  auto shared = normal;
  // Traversal emits (new point, previous point). Reuse the exact previous
  // cross-section so the two triangles own opposite sides of the same edge.
  if (end.x == joint.point.x && end.y == joint.point.y &&
      end.depth == joint.point.depth &&
      normal.dx * joint.offset.dx + normal.dy * joint.offset.dy > 0) {
    shared = joint.offset;
  }
  joint = {start, normal};
  draw.corner_count = Render::kDrawQuadCorners;
  draw.corners[2] = draw.corners[0];
  draw.corners.back() = draw.corners[1];
  draw.projection = {normal, shared,
                     Render::ProjectionDetail{-normal.dx, -normal.dy},
                     Render::ProjectionDetail{-shared.dx, -shared.dy}};
  return true;
}
}  // namespace

// decomp: BATTLE.PRG func_800C0990 (src/BATTLE/BATTLE.PRG/57B1C.c:204).
std::optional<SphereWireLine> DrawSphereWireLine(
    const TargetWirePoint& start, const TargetWirePoint& end,
    TargetWireColor color, std::int32_t intensity,
    SphereWireJoint* joint) noexcept {
  const std::int32_t depth =
      (std::int32_t{start.depth} + std::int32_t{end.depth}) >> 1;
  if (static_cast<std::uint32_t>(depth) >= kSphereWireLineSlots) {
    return std::nullopt;
  }
  const auto scale =
      static_cast<std::uint32_t>(std::clamp(intensity, 0, kMaxIntensity));
  const auto rgb = (color.rgb & kRgbMask) * scale;
  const auto blend = color.translucent
                         ? std::optional{Render::BlendMode::kAverage}
                         : std::nullopt;
  if (joint) {
    auto draw = SphereLine({start.x, start.y}, {end.x, end.y}, rgb, blend);
    if (!JoinWire(draw, start, end, *joint)) return std::nullopt;
    return SphereWireLine{depth, draw};
  }
  // ratan2 of the line's direction, from the same D_80040A14 octant table.
  const std::int32_t angle =
      math::Arctangent2(std::int32_t{end.y} - std::int32_t{start.y},
                        std::int32_t{end.x} - std::int32_t{start.x});
  const std::int32_t shift =
      kNudgeBits - (((angle + kOctantRounding) >> kOctantShift) & kOctantMask);
  const std::int32_t start_x = start.x + OctantNudge(kNudgeX, shift);
  const std::int32_t start_y = start.y + OctantNudge(kNudgeY, shift);
  return SphereWireLine{
      .depth = depth,
      .geometry =
          SphereLine({math::WrapSigned16(static_cast<std::uint32_t>(start_x)),
                      math::WrapSigned16(static_cast<std::uint32_t>(start_y))},
                     {end.x, end.y}, rgb, blend)};
}

// decomp: BATTLE.PRG func_800C0D78 (src/BATTLE/BATTLE.PRG/58578.c:104).
void DrawSphere(const std::optional<SphereDrawVolumes>& volumes,
                SphereDrawPort& port) {
  if (!volumes.has_value()) {
    return;
  }
  std::array<std::int16_t, kSphereSineSamples> sine{};
  for (std::size_t index = 0; index < sine.size(); ++index) {
    sine[index] = math::WrapSigned16(static_cast<std::uint32_t>(
        math::Sine(static_cast<std::int32_t>(index) * kSineSampleStep)));
  }
  port.StoreSineSamples(sine);
  std::uint32_t color = kSpherePrimaryVolumeColor;
  for (std::size_t slot = 0; slot < kSphereDrawVolumes; ++slot) {
    SphereDrawVolume volume = (*volumes)[slot];
    port.StageVolume(slot, volume);
    port.CaptureFrameView();
    port.StoreCenterDepth(port.ProjectCenterDepth(volume.position));
    if (const std::optional<std::int32_t> type = PrepareVolume(volume, port)) {
      port.BuildWireframe(*type);
      port.DrawVolumeWireframe(slot, volume, color);
    }
    color = kSphereSecondaryVolumeColor;
  }
  port.UpdateTargetLabels();
  port.DrawTargetPageHint();
}

// decomp: BATTLE.PRG func_800C282C (src/BATTLE/BATTLE.PRG/58578.c:914).
SphereCameraBasis BuildSphereCameraBasis(std::int32_t yaw) noexcept {
  const std::int32_t cosine = math::Cosine(yaw);
  const std::int32_t sine = math::Sine(yaw);
  return {
      .cosine = math::WrapSigned16(static_cast<std::uint32_t>(cosine)),
      .sine = math::WrapSigned16(static_cast<std::uint32_t>(sine)),
      .negated_sine = math::WrapSigned16(0U - static_cast<std::uint32_t>(sine)),
      .yaw = math::WrapSigned16(static_cast<std::uint32_t>(yaw))};
}

// decomp: BATTLE.PRG func_800C28AC (src/BATTLE/BATTLE.PRG/58578.c:933).
std::optional<SpherePositionCursorFrame> DrawSpherePositionCursor(
    std::uint32_t screen_xy, std::int32_t lock_pitch, std::uint8_t blink,
    const SphereCursorTables& tables) noexcept {
  if (lock_pitch != 0 && lock_pitch != 1) {
    return std::nullopt;
  }
  SpherePositionCursorFrame frame;
  frame.blink = static_cast<std::uint8_t>((blink + 1U) & kBlinkMask);
  if (lock_pitch == 0) {
    frame.pitch_quads = std::array<SphereCursorQuad, kSphereCursorQuads>{
        BuildPitchQuad(kPitchQuads[0], screen_xy),
        BuildPitchQuad(kPitchQuads[1], screen_xy)};
  }
  for (std::size_t sprite = 0; sprite < kSphereCursorSprites; ++sprite) {
    const auto pose =
        static_cast<std::int32_t>(sprite) + (lock_pitch * kHighlightedPose);
    const auto index = static_cast<std::size_t>(pose);
    frame.sprites[sprite] = {
        .brightness = pose == kHighlightedPose
                          ? std::int32_t{tables.brightness[frame.blink]}
                          : kSphereCursorPlainBrightness,
        .xy = screen_xy + static_cast<std::uint32_t>(tables.offsets[index]),
        .wh = static_cast<std::uint32_t>(tables.sizes[index]),
        .texcoord = tables.texcoords[index]};
  }
  return frame;
}

// decomp: BATTLE.PRG func_800C2B0C (src/BATTLE/BATTLE.PRG/58578.c:1036).
SphereTerrainRow CacheSphereTerrainRow(std::int16_t x, std::int16_t z,
                                       std::uint32_t row,
                                       SphereTerrainSource& source) {
  SphereTerrainRow result;
  if (row >= kSphereTerrainRows) {
    result.status = SphereTerrainRowStatus::kRowOutOfRange;
    return result;
  }
  const std::int32_t dimensions = source.MapDimensions();
  const std::uint32_t width =
      (static_cast<std::uint32_t>(dimensions) & kHalfwordMask) >>
      kMapWidthShift;
  const auto height = static_cast<std::uint32_t>(dimensions >> kMapHeightShift);
  const std::int32_t tile_z =
      (z >> kTileShift) + static_cast<std::int32_t>(row) - kTerrainWindowRadius;
  for (std::size_t column = 0; column < kSphereTerrainColumns; ++column) {
    const std::int32_t tile_x = (x >> kTileShift) +
                                static_cast<std::int32_t>(column) -
                                kTerrainWindowRadius;
    result.heights[column] = kOpenTerrain;
    if (static_cast<std::uint32_t>(tile_x) >= width ||
        static_cast<std::uint32_t>(tile_z) >= height) {
      continue;
    }
    const std::optional<std::int32_t> value =
        CacheTile(tile_x, tile_z, source.Cell(tile_x, tile_z),
                  result.flags[column], source);
    if (!value.has_value()) {
      result.status = SphereTerrainRowStatus::kMissingGimmick;
      return result;
    }
    result.heights[column] = *value;
  }
  return result;
}
}  // namespace VS::Battle
