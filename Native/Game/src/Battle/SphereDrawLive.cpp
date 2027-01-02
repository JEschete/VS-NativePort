// Hand-maintained (tools/port/owned.csv).
#include "Battle/SphereDrawLive.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <span>

#include "Battle/BattleTypes.hpp"
#include "Battle/Sphere.hpp"
#include "Battle/SphereDraw.hpp"
#include "Battle/SphereGeometryLive.hpp"
#include "Battle/SphereTargetLabelsLive.hpp"
#include "Battle/TargetPages.hpp"
#include "Battle/TargetVolume.hpp"
#include "Battle/TargetingDraw.hpp"
#include "Battle/TargetingDrawLive.hpp"
#include "Content/RoomNavigation.hpp"
#include "Core/Log.hpp"
#include "Core/Math/MatrixLive.hpp"
#include "Core/Math/Projection.hpp"
#include "Core/Math/Records.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Field/CameraLive.hpp"
#include "Field/CollisionMapLive.hpp"
#include "Field/GimmickLookup.hpp"
#include "Field/GimmickPlacementLive.hpp"
#include "Field/Gimmicks.hpp"
#include "Menu/Framework/Menus.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/FieldText.hpp"
#include "Render/FrameProjection.hpp"
#include "Render/InterfaceArt.hpp"
#include "Render/ModelGeometry.hpp"
#include "Render/Render.hpp"

using VS::Core::Math::SVECTOR;

namespace VS::Battle {
namespace {
namespace math = Core::Math;

// The yaw basis entries of the camera basis rows (halfwords).
constexpr std::size_t kBasisCosine = 0;
constexpr std::size_t kBasisSine = 2;
constexpr std::size_t kBasisNegatedSine = 8;
constexpr std::size_t kBasisCosineAgain = 10;
constexpr std::uint32_t kTranslucentLineBit = 0x02000000;
constexpr std::uint32_t kCursorPaletteId = 0x37FD;
constexpr int kCursorDepth = -1;
constexpr unsigned kHalfwordBits = 16;

static_assert(kBasisCosineAgain < kSphereCameraBasisHalfwords);
constexpr std::size_t kTargetVolumeBytes = 16;
static_assert(sizeof(TargetVolume) == kTargetVolumeBytes);
static_assert(std::size(VS::Battle::TargetSphereRecord{}.terrain_heights) ==
              kSphereTerrainRows * kSphereTerrainColumns);
static_assert(std::size(VS::Battle::TargetSphereRecord{}.terrain_row_flags) ==
              kSphereTerrainRows * kSphereTerrainColumns);

std::uint64_t refusals = 0;

void Refuse(const char* what) {
  if (std::has_single_bit(++refusals)) {
    VS::Core::LogWarn("battle.sphere",
                      "Sphere drawing refused: {} ({} refusals)", what,
                      refusals);
  }
}

[[nodiscard]] VS::Battle::TargetSphereRecord* LiveSphere() {
  return reinterpret_cast<VS::Battle::TargetSphereRecord*>(
      VS::Battle::targetSphere);
}

[[nodiscard]] SphereDrawVolume VolumeOf(const TargetVolume& source) {
  SphereDrawVolume volume{.kind = source.kind,
                          .reserved = source.range_kind,
                          .angle = source.angle,
                          .position_pad = source.position[kTargetWireAxes]};
  std::copy_n(std::begin(source.scale.extents), volume.extents.size(),
              volume.extents.begin());
  std::copy_n(std::begin(source.position), volume.position.size(),
              volume.position.begin());
  return volume;
}

[[nodiscard]] TargetVolume RecordOf(const SphereDrawVolume& volume) {
  TargetVolume record{};
  record.kind = volume.kind;
  record.range_kind = volume.reserved;
  record.angle = volume.angle;
  std::copy(volume.extents.begin(), volume.extents.end(),
            std::begin(record.scale.extents));
  std::copy(volume.position.begin(), volume.position.end(),
            std::begin(record.position));
  record.position[kTargetWireAxes] = volume.position_pad;
  return record;
}

// The working copy of volume `slot`; null (and refused) past the two volumes.
[[nodiscard]] TargetVolume* StagedVolume(std::size_t slot) {
  auto& staged = LiveSphereWorkspace().staged_volumes;
  if (slot >= staged.size()) {
    Refuse("staged volume past the sphere's two volumes");
    return nullptr;
  }
  return &staged.at(slot);
}

class LiveSphereDrawPort final : public SphereDrawPort {
 public:
  explicit LiveSphereDrawPort(VS::Battle::TargetSphereRecord& sphere)
      : sphere_(sphere) {}

  void StoreSineSamples(
      std::span<const std::int16_t, kSphereSineSamples> samples) override {
    std::ranges::copy(samples, LiveSphereWorkspace().sine_samples.begin());
  }

  void StageVolume(std::size_t slot, const SphereDrawVolume& volume) override {
    if (TargetVolume* staged = StagedVolume(slot)) {
      *staged = RecordOf(volume);
      // The opening animation changes the wire command list before the
      // builder decrements wire_shape. Only pair identical source topology.
      auto& motion = LiveSphereWorkspace().wire_motion.at(slot);
      if (!motion.generation || motion.volume != volume ||
          motion.shape != sphere_.wire_shape) {
        motion = {volume, sphere_.wire_shape, Render::NewModelMotionId()};
      }
    }
  }

  // The center depth projects from the view and projection captured here.
  void CaptureFrameView() override {
    view_ = math::TransformOf(VS::Render::FrameScratchpad().view_matrix);
    projection_ = VS::Render::LiveFrameProjection();
  }

  std::int32_t ProjectCenterDepth(const TargetWorldPoint& position) override {
    return math::ProjectVertex(view_, projection_,
                               {position[0], position[1], position[2]})
        .QuarterDepth();
  }

  // The original's word store also clears the camera yaw halfword.
  void StoreCenterDepth(std::int32_t depth) override {
    const auto word = static_cast<std::uint32_t>(depth);
    sphere_.depth = math::WrapSigned16(word);
    sphere_.camera_yaw = math::WrapSigned16(word >> kHalfwordBits);
  }

  math::Mat3 VolumeTransform(const TargetVolumeExtents& extents,
                             std::int16_t angle) override {
    std::array<std::uint8_t, kTargetVolumeExtents> scale{};
    std::copy(extents.begin(), extents.end(), scale.begin());
    return math::MatrixOf(
        *BuildSphereVolumeTransformEntry(scale.data(), angle));
  }

  void BuildWireframe(std::int32_t type) override {
    BuildSphereWireframeEntry(type);
  }

  void DrawVolumeWireframe(std::size_t slot, const SphereDrawVolume& volume,
                           std::uint32_t color) override {
    TargetVolume* staged = StagedVolume(slot);
    if (staged == nullptr) {
      return;
    }
    *staged = RecordOf(volume);
    DrawLiveSphereVolumeWireframe(
        staged, static_cast<int>(color),
        LiveSphereWorkspace().wire_motion.at(slot).generation);
  }

  void UpdateTargetLabels() override { UpdateSphereTargetLabelsEntry(); }

  void DrawTargetPageHint() override { VS::Battle::DrawTargetPageHint(); }

 private:
  VS::Battle::TargetSphereRecord& sphere_;
  math::Transform3 view_{};
  math::PerspectiveProjection projection_{};
};

[[nodiscard]] std::optional<SphereCursorTables> LiveCursorTables() {
  SphereCursorTables tables;
  std::copy_n(std::begin(VS::Battle::positionCursorSpriteOffsets),
              kSphereCursorPoses, tables.offsets.begin());
  std::copy_n(std::begin(VS::Battle::positionCursorSpriteSizes),
              kSphereCursorPoses, tables.sizes.begin());
  for (std::size_t pose = 0; pose < tables.texcoords.size(); ++pose) {
    const auto sample =
        static_cast<std::uint32_t>(positionCursorSpriteTexCoords[pose]);
    if ((sample >> kHalfwordBits) != kCursorPaletteId) {
      Refuse("unknown position cursor palette");
      return std::nullopt;
    }
    tables.texcoords[pose] = static_cast<std::uint16_t>(sample);
  }
  // D_800EC270 is read with lbu: the brightness bytes are unsigned.
  for (std::size_t frame = 0; frame < kSphereCursorBlinkFrames; ++frame) {
    tables.brightness[frame] = static_cast<std::uint8_t>(
        VS::Menu::Framework::cursorBrightnessAnimation[frame]);
  }
  return tables;
}

class LiveTerrainSource final : public SphereTerrainSource {
 public:
  std::int32_t MapDimensions() override {
    return VS::Field::LiveCollisionMapDimensions(0);
  }

  VS::Content::RoomTileCell Cell(std::int32_t tile_x,
                                 std::int32_t tile_z) override {
    return *VS::Field::LiveCollisionCellOrAbsent(
        static_cast<unsigned>(tile_x), static_cast<unsigned>(tile_z), 0);
  }

  std::int32_t TileStackOffset(std::int32_t tile_x,
                               std::int32_t tile_z) override {
    int offset = 0;
    static_cast<void>(
        VS::Field::MeasureTileStackEntry(tile_x, tile_z, &offset));
    return offset;
  }

  std::optional<std::uint8_t> TopGimmickObject(std::int32_t tile_x,
                                               std::int32_t tile_z) override {
    const VS::Field::GimmickInstance* gimmick =
        VS::Field::FindGimmickForActorSlot(
            VS::Field::FindTopGimmickAtTileEntry(tile_x, tile_z, 0));
    if (gimmick == nullptr) {
      return std::nullopt;
    }
    return static_cast<std::uint8_t>(gimmick->object_info.object_id);
  }

  std::int32_t FloorAndCeiling(std::int32_t world_x,
                               std::int32_t world_z) override {
    return VS::Field::LiveFloorAndCeilingHeightsAt(world_x, world_z);
  }
};

void DrawCursor(const Render::InterfaceArt& art,
                const SpherePositionCursorFrame& frame) {
  std::array<Render::DrawPolygon, kSphereCursorQuads + kSphereCursorSprites>
      draws{};
  std::size_t count = 0;
  constexpr auto kPalette = Render::InterfacePalette::kPointer;
  if (frame.pitch_quads) {
    for (const auto& corners : *frame.pitch_quads) {
      draws.at(count++) = {
          .material = {.textured = true,
                       .native_texture =
                           art.Material(Render::InterfaceSheet::kHud, kPalette),
                       .dither = false},
          .corner_count = Render::kDrawQuadCorners,
          .corners = corners};
    }
  }
  for (const auto& sprite : frame.sprites) {
    draws.at(count++) =
        art.Sprite({.palette = kPalette, .uv = sprite.texcoord},
                   {.brightness_transparency = sprite.brightness,
                    .packed_position = static_cast<int>(sprite.xy),
                    .packed_size = static_cast<int>(sprite.wh)});
  }
  if (!Render::SubmitSceneOverlay(kCursorDepth, std::span(draws).first(count),
                                  Render::OverlaySpace::kScene)) {
    Refuse("position cursor outside field capacity");
  }
}
}  // namespace

void SubmitSphereWireLine(const TargetWirePoint& start,
                          const TargetWirePoint& end, TargetWireColor color,
                          int intensity, SphereWireJoint* joint,
                          std::uint64_t first_corner) {
  auto line = DrawSphereWireLine(start, end, color, intensity, joint);
  if (!line) return;
  if (first_corner) {
    for (std::size_t i = 0; i < line->geometry.corner_count; ++i) {
      line->geometry.motion.at(i) = first_corner + i;
    }
  }
  if (!Render::SubmitSceneOverlay(line->depth, std::span(&line->geometry, 1),
                                  Render::OverlaySpace::kScene)) {
    Refuse("wire line outside field capacity");
  }
}

// decomp: BATTLE.PRG func_800C0990 (src/BATTLE/BATTLE.PRG/57B1C.c:204).
void LiveDrawSphereWireLine(SVECTOR* start, SVECTOR* end, std::uint32_t color,
                            int intensity) {
  if (start == nullptr || end == nullptr) {
    Refuse("wire line without both endpoints");
    return;
  }
  SubmitSphereWireLine(
      {.x = start->vx, .y = start->vy, .depth = start->vz},
      {.x = end->vx, .y = end->vy, .depth = end->vz},
      {.rgb = color, .translucent = (color & kTranslucentLineBit) != 0},
      intensity);
}

// decomp: BATTLE.PRG func_800C0D78 (src/BATTLE/BATTLE.PRG/58578.c:53).
void LiveDrawSphere() {
  VS::Battle::TargetSphereRecord* sphere = LiveSphere();
  if (sphere == nullptr) {
    return;
  }
  LiveSphereDrawPort port(*sphere);
  DrawSphere(SphereDrawVolumes{VolumeOf(sphere->volumes[0]),
                               VolumeOf(sphere->volumes[1])},
             port);
}

// decomp: BATTLE.PRG func_800C282C (src/BATTLE/BATTLE.PRG/58578.c:914).
void* LiveBuildSphereCameraBasis() {
  VS::Field::SphericalCamera camera{};
  static_cast<void>(VS::Field::LiveSyncCameraAnglesFromPosition(&camera));
  const SphereCameraBasis basis = BuildSphereCameraBasis(camera.values.yaw);
  auto& entries = LiveSphereWorkspace().camera_basis;
  entries[kBasisCosine] = basis.cosine;
  entries[kBasisSine] = basis.sine;
  entries[kBasisNegatedSine] = basis.negated_sine;
  entries[kBasisCosineAgain] = basis.cosine;
  if (VS::Battle::TargetSphereRecord* sphere = LiveSphere()) {
    sphere->camera_yaw = basis.yaw;
  } else {
    Refuse("camera yaw without a target sphere");
  }
  return entries.data();
}

// decomp: BATTLE.PRG func_800C28AC (src/BATTLE/BATTLE.PRG/58578.c:933).
void LiveDrawSpherePositionCursor(SVECTOR* position, int lock_pitch) {
  if (position == nullptr) {
    Refuse("position cursor without a position");
    return;
  }
  const auto* field = Render::LiveFieldText();
  if (!field) {
    Refuse("position cursor without a field scene");
    return;
  }
  const auto tables = LiveCursorTables();
  if (!tables) return;
  // The registered entry projects through the current frame view and
  // projection; its caller has loaded the same view.
  const math::PerspectiveVertex screen = math::ProjectVertex(
      math::TransformOf(VS::Render::FrameScratchpad().view_matrix),
      VS::Render::LiveFrameProjection(),
      {position->vx, position->vy, position->vz});
  const std::optional<SpherePositionCursorFrame> frame =
      DrawSpherePositionCursor(
          static_cast<std::uint32_t>(screen.PackedScreen()), lock_pitch,
          VS::Battle::positionCursorBlinkFrame, *tables);
  if (!frame.has_value()) {
    Refuse("position cursor with an unknown pitch lock");
    return;
  }
  VS::Battle::positionCursorBlinkFrame = frame->blink;
  DrawCursor(field->Art(), *frame);
}

// decomp: BATTLE.PRG func_800C2B0C (src/BATTLE/BATTLE.PRG/58578.c:985).
void LiveCacheSphereTerrainRow(SVECTOR* position, std::uint32_t row) {
  if (row >= kSphereTerrainRows) {
    return;
  }
  VS::Battle::TargetSphereRecord* sphere = LiveSphere();
  if (position == nullptr || sphere == nullptr) {
    Refuse("terrain row without a position or target sphere");
    return;
  }
  LiveTerrainSource source;
  const SphereTerrainRow cached =
      CacheSphereTerrainRow(position->vx, position->vz, row, source);
  if (cached.status == SphereTerrainRowStatus::kMissingGimmick) {
    Refuse("terrain row over a gimmick stack with no gimmick");
    return;
  }
  if (cached.status != SphereTerrainRowStatus::kCached) {
    return;
  }
  const std::size_t first = row * kSphereTerrainColumns;
  std::copy(cached.heights.begin(), cached.heights.end(),
            std::next(std::begin(sphere->terrain_heights),
                      static_cast<std::ptrdiff_t>(first)));
  std::copy(cached.flags.begin(), cached.flags.end(),
            std::next(std::begin(sphere->terrain_row_flags),
                      static_cast<std::ptrdiff_t>(first)));
}
}  // namespace VS::Battle
