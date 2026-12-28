// Hand-maintained (tools/port/owned.csv).
// Live binding for the SHP model packets (ModelGeometry.cpp).
#include "Render/ModelGeometryLive.hpp"

#include <algorithm>
#include <bit>
#include <cinttypes>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

#include "Actors/ActorGeometry.hpp"
#include "Actors/ActorRecord.hpp"
#include "Actors/ActorTexture.hpp"
#include "Actors/ModelDraw.hpp"
#include "Actors/ModelInstance.hpp"
#include "Actors/ModelRendering.hpp"
#include "Actors/ModelRenderingLiveState.hpp"
#include "Actors/Movement.hpp"
#include "Actors/Shadow.hpp"
#include "Actors/WeaponGeometry.hpp"
#include "Actors/WeaponModel.hpp"
#include "Content/ModuleData.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/Math/MatrixLive.hpp"
#include "Core/Math/Projection.hpp"
#include "Core/Math/Records.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Field/ActorCollisionLive.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/RoomLoadingLive.hpp"
#include "Render/Display.hpp"
#include "Render/DrawList.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/Frame.hpp"
#include "Render/FrameProjection.hpp"
#include "Render/ModelDraw.hpp"
#include "Render/ModelWorkspace.hpp"
#include "Render/PaletteAnimationLive.hpp"
#include "Render/Render.hpp"
#include "Render/RoomTextures.hpp"
#include "Render/UiPrimitives.hpp"

using VS::Core::Math::CVECTOR;
using VS::Core::Math::MATRIX;
using VS::Core::Math::SVECTOR;

using VS::Legacy::AddPrim;
using VS::Legacy::setlen;

// The shadow mesh in the module image matches the native draw extents.
static_assert(VS::Content::kBattleShadowVertexWords ==
              VS::Render::kShadowVertexCount);
static_assert(VS::Content::kBattleShadowFaceWords ==
              VS::Render::kShadowFaceCount);

namespace VS::Render {
namespace {
namespace Math = VS::Core::Math;

constexpr const char* kChannel = "render";
// The frame primitive buffers are low-end allocations of this size
// (Field/RoomLoading.cpp, Ending/Credits/StaffRollCore.cpp).
constexpr std::size_t kPrimitiveBufferBytes = 0x20000;
constexpr int kShadowSupportMode = 3;
constexpr std::size_t kWeaponPaletteMatrix = 2;
constexpr std::size_t kWeaponPaletteColumn = 2;
static_assert(sizeof(ModelCounts) == sizeof(std::uint64_t) &&
              std::is_trivially_copyable_v<ModelCounts>);
static_assert(std::is_same_v<decltype(VS::Actors::ModelRenderContext::
                                          projected_vertices)::value_type,
                             int>);

struct ModelExtent {
  std::uintptr_t begin = 0;
  std::size_t bytes = 0;
};

std::vector<ModelExtent>& Extents() {
  static std::vector<ModelExtent> extents;
  return extents;
}

std::uint64_t unrecordedModels = 0;

// The instance's eight-byte bone, group and polygon count prefix.
template <typename Instance>
[[nodiscard]] ModelCounts CountsOf(const Instance& instance) {
  static_assert(sizeof(Instance) >= sizeof(ModelCounts));
  ModelCounts counts;
  std::memcpy(&counts, &instance, sizeof counts);
  return counts;
}

[[nodiscard]] Math::Vec3 TranslationOf(const MATRIX& matrix) {
  return {static_cast<std::int32_t>(matrix.t[0]),
          static_cast<std::int32_t>(matrix.t[1]),
          static_cast<std::int32_t>(matrix.t[2])};
}

// The bone or shadow transform and the frame's projection, held by the draw
// rather than loaded into the shared GTE state (EC-03).
class LiveModelTransformer final : public ModelTransformer {
 public:
  explicit LiveModelTransformer(std::span<const MATRIX> matrices = {})
      : matrices_(matrices), projection_(VS::Render::LiveFrameProjection()) {}

  void LoadBone(std::size_t bone) override {
    transform_ = Math::TransformOf(matrices_[bone]);
  }
  void LoadTransform(const ModelTransform& transform) override {
    transform_ = {transform.rotation, transform.translation};
  }
  // SDK RotTrans: MAC1-3.
  Math::Vec3 Transform(const ModelVertex& vertex) override {
    return Math::RotateTranslateVertex(transform_,
                                       {vertex.x, vertex.y, vertex.z})
        .mac;
  }
  // SDK RotTransPers' SXY2 and the MAC3 the original then stored (gte_stlvnl).
  ProjectedPoint Project(const ModelVertex& vertex) override {
    const Math::PerspectiveVertex projected = Math::ProjectVertex(
        transform_, projection_, {vertex.x, vertex.y, vertex.z});
    return {projected.PackedScreen(), projected.mac.z};
  }

 private:
  std::span<const MATRIX> matrices_;
  Math::Transform3 transform_{Math::IdentityRotation(), {}};
  Math::PerspectiveProjection projection_;
};

// The end of the current frame's primitive buffer, or nothing when the
// cursor is not inside it.
[[nodiscard]] std::uintptr_t PrimitiveLimit() {
  const auto base =
      reinterpret_cast<std::uintptr_t>(legacyPrimitiveBuffers[frameBuf & 1]);
  const auto cursor =
      reinterpret_cast<std::uintptr_t>(FrameScratchpad().primitive_cursor);
  return base != 0 && cursor >= base && cursor - base <= kPrimitiveBufferBytes
             ? base + kPrimitiveBufferBytes
             : 0;
}

class LivePacketQueue final : public ModelPacketQueue {
 public:
  explicit LivePacketQueue(std::uintptr_t limit) : limit_(limit) {}

  bool Emit(std::span<const std::uint32_t> packet,
            std::uint32_t depth) override {
    auto* ordering =
        static_cast<std::uint32_t*>(FrameScratchpad().ordering_table);
    if (ordering == nullptr) {
      return true;
    }
    const auto cursor =
        reinterpret_cast<std::uintptr_t>(FrameScratchpad().primitive_cursor);
    if (packet.empty() || cursor > limit_ ||
        packet.size_bytes() > limit_ - cursor) {
      return false;
    }
    auto* slot =
        static_cast<std::uint32_t*>(FrameScratchpad().primitive_cursor);
    std::ranges::copy(packet, slot);
    setlen(slot, packet.size() - 1);
    AddPrim(ordering + depth, slot);
    FrameScratchpad().primitive_cursor = slot + packet.size();
    return true;
  }

 private:
  std::uintptr_t limit_;
};

class LiveModelPolygonQueue final : public ModelPolygonQueue {
 public:
  explicit LiveModelPolygonQueue(std::uintptr_t limit) : limit_(limit) {
    first_slot_ = GameFrameDrawList().SlotOf(
        static_cast<const std::uint32_t*>(FrameScratchpad().ordering_table));
    if (!first_slot_) {
      Core::Warnf(kChannel, "native actor draw requires an open scene table");
    }
  }

  bool Emit(const DrawPolygon& polygon, std::uint32_t depth) override {
    const auto cursor =
        reinterpret_cast<std::uintptr_t>(FrameScratchpad().primitive_cursor);
    const std::size_t words =
        (polygon.material.gouraud ? 1U : 2U) +
        polygon.corner_count * (polygon.material.gouraud ? 3U : 2U);
    const auto bytes = words * sizeof(std::uint32_t);
    if (!first_slot_ || cursor > limit_ || bytes > limit_ - cursor ||
        !GameFrameDrawList().Submit(polygon, *first_slot_ + depth)) {
      return false;
    }
    FrameScratchpad().primitive_cursor =
        static_cast<std::byte*>(FrameScratchpad().primitive_cursor) + bytes;
    return true;
  }

 private:
  std::uintptr_t limit_;
  std::optional<std::size_t> first_slot_;
};

class LiveShadowGround final : public ShadowGround {
 public:
  explicit LiveShadowGround(SVECTOR& position) : position_(position) {}

  std::int32_t SupportHeight(std::int32_t dx, std::int32_t dz) override {
    return VS::Field::LiveSampleActorSupportHeight(queries_, &position_, dx, dz,
                                                   kShadowSupportMode);
  }
  [[nodiscard]] bool OnPlatform() const override {
    return static_cast<std::int8_t>(
               queries_.SupportingPlatform().supporting_layer) > 0;
  }

 private:
  SVECTOR& position_;
  VS::Field::ActorCollisionContext queries_ =
      VS::Field::CaptureLiveActorCollisionContext();
};

[[nodiscard]] ModelSurface WorkspaceSurface() {
  const ModelScratchpad* workspace = ModelWorkspace();
  return {workspace->palette, workspace->texture_page};
}

[[nodiscard]] std::uint32_t TintOf(const CVECTOR& tint) {
  std::uint32_t color = 0;
  std::memcpy(&color, &tint, sizeof color);
  return color;
}

[[nodiscard]] ModelProjectionView ProjectedVertices() {
  const VS::Actors::ModelRenderContext& context =
      VS::Actors::modelRenderContext;
  const std::size_t count = std::min<std::size_t>(
      context.projected_vertex_count, std::size(context.projected_vertices));
  return {
      std::span<const std::int32_t>(context.projected_vertices).first(count),
      std::span<const std::int32_t>(context.vertex_depths).first(count)};
}

[[nodiscard]] std::span<const std::byte> ActorModelBytes(
    const VS::Actors::ActorRecord& geometry) {
  if (geometry.instance.model == nullptr) {
    return {};
  }
  return {reinterpret_cast<const std::byte*>(geometry.instance.model),
          geometry.model_data_size};
}

// The recorded bytes of a gimmick or weapon model; logs (at powers of two)
// a model no loader recorded.
[[nodiscard]] std::span<const std::byte> RecordedModelBytes(const void* model) {
  const std::span<const std::byte> bytes = LiveModelBytes(model);
  if (bytes.empty() && model != nullptr &&
      std::has_single_bit(++unrecordedModels)) {
    VS::Core::Errorf(kChannel,
                     "model %p has no recorded extent (%" PRIu64 " refused)",
                     model, unrecordedModels);
  }
  return bytes;
}

bool ProjectLive(const ModelCounts& counts, std::span<const std::byte> model,
                 std::span<const MATRIX> matrices) {
  VS::Actors::ModelRenderContext& context = VS::Actors::modelRenderContext;
  context.projected_vertex_count = 0;
  LiveModelTransformer transformer(matrices);
  const ModelProjectionResult result =
      ProjectModelVertices(counts, model, matrices.size(), transformer,
                           std::span<std::int32_t>(context.projected_vertices),
                           std::span<std::int32_t>(context.vertex_depths));
  context.projected_vertex_count = result.vertex_count;
  return result.combined_depth != 0;
}

void ReportDraw(ModelDrawStatus status) {
  switch (status) {
    case ModelDrawStatus::kInvalidLimbRanges:
      VS::Core::Debugf(kChannel, "Invalid model limb polygon ranges");
      return;
    case ModelDrawStatus::kInvalidPolygon:
      VS::Core::Debugf(kChannel, "Invalid model polygon command");
      return;
    case ModelDrawStatus::kTruncatedModel:
      VS::Core::Debugf(kChannel, "Model polygons run past the model data");
      return;
    case ModelDrawStatus::kDrawn:
    case ModelDrawStatus::kNoVertices:
    case ModelDrawStatus::kInvalidVertexIndex:
    case ModelDrawStatus::kBufferFull:
    case ModelDrawStatus::kInvalidMaterial:
      return;
  }
}

enum class PolygonKind : std::uint8_t {
  kFlat,
  kGouraud,
  kFlatOverrides,
  kGouraudOverrides
};

void DrawLive(PolygonKind kind, const ModelCounts& counts,
              std::span<const std::byte> model, std::uint32_t tint,
              const ModelOverrides& overrides) {
  const std::uintptr_t limit = PrimitiveLimit();
  if (model.empty() || limit == 0) {
    return;
  }
  LivePacketQueue queue(limit);
  const ModelPolygonSource source{counts, model, ProjectedVertices()};
  const ModelSurface surface = WorkspaceSurface();
  switch (kind) {
    case PolygonKind::kFlat:
      ReportDraw(DrawModelFlatPolygons(source, tint, surface, queue));
      return;
    case PolygonKind::kGouraud:
      ReportDraw(DrawModelGouraudPolygons(source, tint, surface, queue));
      return;
    case PolygonKind::kFlatOverrides:
      ReportDraw(DrawModelFlatPolygonsWithOverrides(source, tint, surface,
                                                    overrides, queue));
      return;
    case PolygonKind::kGouraudOverrides:
      ReportDraw(DrawModelGouraudPolygonsWithOverrides(source, tint, surface,
                                                       overrides, queue));
      return;
  }
}

[[nodiscard]] ModelOverrides WeaponOverrides(
    const VS::Actors::WeaponModel& weapon) {
  // Original 3A1A0.h places unk20[2].m[0][2] at byte 0x64; the low byte of
  // that matrix element is the pulse mask.
  return {static_cast<std::uint32_t>(
              static_cast<std::uint16_t>(
                  weapon.bone_world_matrices[kWeaponPaletteMatrix]
                      .m[0][kWeaponPaletteColumn]) &
              UINT8_MAX),
          weapon.owner_motion_state};
}

std::optional<ModelCounts> LegacyWeaponCounts(
    const VS::Actors::WeaponModel& weapon) {
  if (!std::in_range<std::uint8_t>(weapon.bone_count) ||
      !std::in_range<std::uint8_t>(weapon.vertex_group_count) ||
      !std::in_range<std::uint16_t>(weapon.triangle_count) ||
      !std::in_range<std::uint16_t>(weapon.quad_count) ||
      !std::in_range<std::uint16_t>(weapon.other_primitive_count)) {
    Core::Warnf(kChannel, "weapon counts require owned native geometry");
    return std::nullopt;
  }
  return ModelCounts{static_cast<std::uint8_t>(weapon.bone_count),
                     static_cast<std::uint8_t>(weapon.vertex_group_count),
                     static_cast<std::uint16_t>(weapon.triangle_count),
                     static_cast<std::uint16_t>(weapon.quad_count),
                     static_cast<std::uint16_t>(weapon.other_primitive_count)};
}

void DrawWeaponLive(const VS::Actors::WeaponModel& weapon, const CVECTOR& tint,
                    bool overrides) {
  const auto appearance =
      overrides ? WeaponOverrides(weapon) : ModelOverrides{};
  if (const auto* native = Actors::LiveWeaponGeometry(weapon)) {
    const auto limit = PrimitiveLimit();
    if (!native->projected || limit == 0) return;
    LivePacketQueue queue(limit);
    ReportDraw(DrawModelMesh(
        {native->resource->mesh, {native->screens, native->depths}},
        TintOf(tint), WorkspaceSurface(), appearance, queue));
    return;
  }
  if (const auto counts = LegacyWeaponCounts(weapon)) {
    DrawLive(overrides ? PolygonKind::kFlatOverrides : PolygonKind::kFlat,
             *counts, LiveModelBytes(weapon.section_offsets), TintOf(tint),
             appearance);
  }
}

[[nodiscard]] ModelOverrides GimmickOverrides(
    const VS::Field::GimmickInstance& object) {
  return {object.palette_pulse.kind, object.motion_state};
}

class FieldModelQueue final : public ModelPolygonQueue {
 public:
  bool Emit(const DrawPolygon& polygon, std::uint32_t depth) override {
    return SubmitFieldDraw(polygon, depth);
  }
};

void DrawGimmickLive(const Field::GimmickInstance& object,
                     const ModelOverrides& overrides) {
  const auto bytes = LiveModelBytes(object.model);
  if (bytes.empty()) return;
  const bool pulse = Actors::GimmickUsesPulse(object.palette_pulse.kind != 0,
                                              object.motion_state);
  constexpr auto kColors = Field::kGimmickPaletteColorCount;
  const auto& row =
      LivePaletteAnimation().palettes.at(kSceneEffectClutRow).colors;
  if (object.slot >= row.size() / kColors) {
    Core::Warnf(kChannel, "invalid gimmick palette slot %u",
                static_cast<unsigned>(object.slot));
    return;
  }
  const auto normal =
      std::span(row).subspan(std::size_t{object.slot} * kColors, kColors);
  auto& textures = Field::LiveRoomTextures();
  auto texture = textures.BindGimmick(
      object.slot, pulse,
      pulse ? std::span(object.pulsed_palette) : normal.first<kColors>());
  if (!texture) {
    Core::Warnf(kChannel, "gimmick material refused: %s",
                texture.error().c_str());
    return;
  }
  FieldModelQueue queue;
  const NativeModelSurface surface{.texture = *texture,
                                   .pulsed_palette_row = texture->palette_row};
  ReportDraw(
      DrawNativeGimmickPolygons({CountsOf(object), bytes, ProjectedVertices()},
                                static_cast<std::uint32_t>(object.base_color),
                                surface, overrides, queue));
}

void DrawActorLive(PolygonKind kind, const VS::Actors::ActorRecord& geometry,
                   const CVECTOR& tint, const ModelOverrides& overrides) {
  if (const auto* native = Actors::LiveActorGeometry(geometry)) {
    const auto limit = PrimitiveLimit();
    if (!native->projected || limit == 0) return;
    const auto surface = Actors::BindActorTextureSurface(
        Actors::LiveActorTexture(geometry), overrides.pulse_mask != 0,
        static_cast<BlendMode>((ModelWorkspace()->texture_page >> 5) & 3));
    if (!surface) {
      Core::Warnf(kChannel, "actor=%u native material refused: %s",
                  static_cast<unsigned>(geometry.instance.slot),
                  surface.error().c_str());
      return;
    }
    LiveModelPolygonQueue queue(limit);
    ReportDraw(DrawNativeModelMesh(
        {native->resource->mesh, {native->screens, native->depths}},
        TintOf(tint), *surface, overrides, queue));
    return;
  }
  DrawLive(kind, CountsOf(geometry.instance), ActorModelBytes(geometry),
           TintOf(tint), overrides);
}
}  // namespace

void RecordLiveModelExtent(const void* model, std::size_t bytes) {
  if (model == nullptr) {
    return;
  }
  const auto begin = reinterpret_cast<std::uintptr_t>(model);
  const std::uintptr_t end = begin + bytes;
  std::erase_if(Extents(), [&](const ModelExtent& known) {
    return known.begin == begin ||
           (known.begin < end && begin < known.begin + known.bytes);
  });
  Extents().push_back({begin, bytes});
}

void RecordLiveModelCopy(const void* destination, const void* source,
                         std::size_t capacity) {
  const std::span<const std::byte> copied = LiveModelBytes(source);
  if (copied.empty()) {
    ForgetLiveModelExtent(destination);
    VS::Core::Errorf(kChannel,
                     "model copy %p came from %p, which has no recorded extent",
                     destination, source);
    return;
  }
  RecordLiveModelExtent(destination, std::min(copied.size(), capacity));
}

void ForgetLiveModelExtent(const void* model) {
  const auto begin = reinterpret_cast<std::uintptr_t>(model);
  std::erase_if(Extents(),
                [&](const ModelExtent& known) { return known.begin == begin; });
}

std::span<const std::byte> LiveModelBytes(const void* model) {
  const auto begin = reinterpret_cast<std::uintptr_t>(model);
  const auto found = std::ranges::find(Extents(), begin, &ModelExtent::begin);
  if (model == nullptr || found == Extents().end()) {
    return {};
  }
  return {static_cast<const std::byte*>(model), found->bytes};
}

bool ValidateLiveActorModel(const VS::Actors::ActorRecord& geometry) {
  if (const auto* native = Actors::LiveActorGeometry(geometry)) {
    return native->vertices.size() == native->resource->mesh.vertices.size() &&
           geometry.instance.bone_count ==
               native->resource->definition->shp.bones.size();
  }
  return ValidateModelData(CountsOf(geometry.instance),
                           geometry.instance.uv_layout != 0,
                           ActorModelBytes(geometry));
}

bool MoveLiveActorModelVertex(VS::Actors::ActorRecord& actor,
                              std::size_t vertex, const ModelVertex& delta) {
  if (auto* native = Actors::LiveActorGeometry(actor)) {
    return Actors::MoveActorGeometryVertex(*native, vertex, delta);
  }
  if (actor.instance.model == nullptr) {
    return false;
  }
  return MoveModelVertex(CountsOf(actor.instance),
                         {reinterpret_cast<std::byte*>(actor.instance.model),
                          actor.model_data_size},
                         vertex, delta);
}

bool ProjectLiveActorModel(const VS::Actors::ActorRecord& geometry,
                           std::span<const MATRIX> matrices) {
  if (auto* native = Actors::LiveActorGeometry(geometry)) {
    native->projected = false;
    LiveModelTransformer transformer(matrices);
    const auto result = ProjectModelMesh(
        native->resource->mesh, native->vertices, matrices.size(), transformer,
        native->screens, native->depths);
    if (!result) {
      Core::Warnf(kChannel, "native actor projection refused: %u",
                  static_cast<unsigned>(result.error()));
      return false;
    }
    native->projected = result->combined_depth != 0;
    return native->projected;
  }
  return ProjectLive(CountsOf(geometry.instance), ActorModelBytes(geometry),
                     matrices);
}

void DrawLiveActorPolygonsWithOverrides(const VS::Actors::ActorRecord& geometry,
                                        bool colored, const CVECTOR& tint,
                                        const ModelOverrides& overrides) {
  DrawActorLive(
      colored ? PolygonKind::kGouraudOverrides : PolygonKind::kFlatOverrides,
      geometry, tint, overrides);
}

void DrawLiveActorGouraudPolygons(const VS::Actors::ActorRecord& geometry,
                                  const CVECTOR& tint) {
  DrawActorLive(PolygonKind::kGouraud, geometry, tint, {});
}

void DrawLiveActorFlatPolygons(const VS::Actors::ActorRecord& geometry,
                               const CVECTOR& tint) {
  DrawActorLive(PolygonKind::kFlat, geometry, tint, {});
}

void DrawLiveActorGroundShadow(VS::Actors::ActorRecord& actor,
                               const MATRIX& camera,
                               const SVECTOR& root_offset) {
  const std::uintptr_t limit = PrimitiveLimit();
  if (limit == 0 || FrameScratchpad().ordering_table == nullptr) {
    VS::Core::Errorf(kChannel,
                     "Actor shadow requires actor, view and packet buffers");
    std::abort();
  }
  const VS::Actors::ModelInstance& instance = actor.instance;
  const ActorShadowSource source{
      .height = instance.position.vy,
      .radius = actor.shadow_radius,
      .rotation_x = instance.rotation_x,
      .facing = instance.facing,
      .rotation_z = instance.rotation_z,
      .scale_x = instance.scale_x,
      .scale_y = instance.scale_y,
      .scale_z = instance.scale_z,
      .blend_level = actor.shadow_blend.level,
      .radius_shrink_rate = actor.shadow_blend.radius_shrink_rate,
      .radius_expand_rate = actor.shadow_blend.radius_expand_rate,
      .blend_color = static_cast<std::uint32_t>(actor.shadow_blend.color),
      .fade_red = static_cast<std::int8_t>(actor.fade_red)};
  LiveShadowGround ground(actor.instance.position);
  LiveModelTransformer transformer;
  LivePacketQueue queue(limit);
  const ActorShadowResult result = DrawActorGroundShadow(
      source, {Math::MatrixOf(camera), TranslationOf(camera)},
      {root_offset.vx, root_offset.vy, root_offset.vz},
      {VS::Content::battleShadowVertices, VS::Content::battleShadowFaces},
      ground, transformer, queue);
  if (result.status == ActorShadowStatus::kInvalidMesh) {
    VS::Core::Errorf(kChannel, "Invalid actor shadow vertex offset");
    std::abort();
  }
  actor.sound_position = {result.anchor[0], result.anchor[1], result.anchor[2],
                          0};
  if (result.status == ActorShadowStatus::kBufferFull) {
    VS::Core::Debugf(kChannel, "Actor shadow primitive buffer exhausted");
  }
}

bool ProjectLiveGimmickModel(const VS::Field::GimmickInstance& object) {
  return ProjectLive(CountsOf(object), RecordedModelBytes(object.model),
                     object.matrices);
}

void DrawLiveGimmickGouraudPolygons(const VS::Field::GimmickInstance& object) {
  DrawGimmickLive(object, {});
}

void DrawLiveGimmickGouraudPolygonsWithOverrides(
    const VS::Field::GimmickInstance& object) {
  DrawGimmickLive(object, GimmickOverrides(object));
}

bool ProjectLiveWeaponModel(const VS::Actors::WeaponModel& weapon) {
  if (auto* native = Actors::LiveWeaponGeometry(weapon)) {
    native->projected = false;
    LiveModelTransformer transformer(native->matrices);
    const auto result =
        ProjectModelMesh(native->resource->mesh, native->matrices.size(),
                         transformer, native->screens, native->depths);
    if (!result) {
      Core::Warnf(kChannel, "native weapon projection refused: %u",
                  static_cast<unsigned>(result.error()));
      return false;
    }
    native->projected = result->combined_depth != 0;
    return native->projected;
  }
  const auto counts = LegacyWeaponCounts(weapon);
  return counts &&
         ProjectLive(*counts, RecordedModelBytes(weapon.section_offsets),
                     weapon.bone_world_matrices);
}

void DrawLiveWeaponFlatPolygons(const VS::Actors::WeaponModel& weapon,
                                const CVECTOR& tint) {
  DrawWeaponLive(weapon, tint, false);
}

void DrawLiveWeaponFlatPolygonsWithOverrides(
    const VS::Actors::WeaponModel& weapon, const CVECTOR& tint) {
  DrawWeaponLive(weapon, tint, true);
}
}  // namespace VS::Render
