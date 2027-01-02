// Hand-maintained (tools/port/owned.csv).
// Live binding for projected actor, equipment and gimmick geometry.
#include "Render/ModelGeometryLive.hpp"

#include <algorithm>
#include <bit>
#include <cinttypes>
#include <cstdint>
#include <cstdlib>
#include <cstring>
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
#include "Render/FieldDraws.hpp"
#include "Render/FieldText.hpp"
#include "Render/FrameProjection.hpp"
#include "Render/ModelDraw.hpp"
#include "Render/PaletteAnimationLive.hpp"
#include "Render/RoomTextures.hpp"

using VS::Core::Math::CVECTOR;
using VS::Core::Math::MATRIX;
using VS::Core::Math::SVECTOR;

// The shadow mesh in the module image matches the native draw extents.
static_assert(VS::Content::kBattleShadowVertexWords ==
              VS::Render::kShadowVertexCount);
static_assert(VS::Content::kBattleShadowFaceWords ==
              VS::Render::kShadowFaceCount);

namespace VS::Render {
namespace {
namespace Math = VS::Core::Math;

constexpr const char* kChannel = "render";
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
  std::uint32_t motion_id = 0;
};

std::vector<ModelExtent>& Extents() {
  static std::vector<ModelExtent> extents;
  return extents;
}

ModelExtent ExtentOf(const void* model) {
  const auto begin = reinterpret_cast<std::uintptr_t>(model);
  const auto found = std::ranges::find(Extents(), begin, &ModelExtent::begin);
  return found == Extents().end() ? ModelExtent{} : *found;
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
    return {projected.PackedScreen(), projected.mac.z,
            ProjectedDetail(projected)};
  }

 private:
  std::span<const MATRIX> matrices_;
  Math::Transform3 transform_{Math::IdentityRotation(), {}};
  Math::PerspectiveProjection projection_;
};

class FieldModelQueue final : public ModelPolygonQueue {
 public:
  explicit FieldModelQueue(int depth_bias) : depth_bias_(depth_bias) {}

  bool Emit(const DrawPolygon& polygon, std::uint32_t depth) override {
    const auto adjusted = std::int64_t{depth} + depth_bias_;
    if (!std::in_range<std::uint32_t>(adjusted)) {
      Core::Warnf(kChannel, "model depth %u with bias %d out of range", depth,
                  depth_bias_);
      return false;
    }
    return SubmitFieldDraw(polygon, static_cast<std::uint32_t>(adjusted));
  }

 private:
  int depth_bias_;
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

[[nodiscard]] std::uint32_t TintOf(const CVECTOR& tint) {
  std::uint32_t color = 0;
  std::memcpy(&color, &tint, sizeof color);
  return color;
}

// Gimmick projections share the current model context, not its packed layout.
std::array<ProjectionDetail, kModelVertexCapacity> gimmickDetails{};

ModelProjectionView LiveProjection(ModelProjectionView view) {
  if (!LiveTextureStability()) view.details = {};
  return view;
}

[[nodiscard]] ModelProjectionView ProjectedVertices() {
  const VS::Actors::ModelRenderContext& context =
      VS::Actors::modelRenderContext;
  const std::size_t count = std::min<std::size_t>(
      context.projected_vertex_count, std::size(context.projected_vertices));
  return LiveProjection(
      {std::span<const std::int32_t>(context.projected_vertices).first(count),
       std::span<const std::int32_t>(context.vertex_depths).first(count),
       std::span(gimmickDetails).first(count)});
}

[[nodiscard]] std::span<const std::byte> ActorModelBytes(
    const VS::Actors::ActorRecord& geometry) {
  if (geometry.instance.model == nullptr) {
    return {};
  }
  return {reinterpret_cast<const std::byte*>(geometry.instance.model),
          geometry.model_data_size};
}

// The recorded bytes of a gimmick model; logs (at powers of two)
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
  const ModelProjectionResult result = ProjectModelVertices(
      counts, model, matrices.size(), transformer,
      std::span<std::int32_t>(context.projected_vertices),
      std::span<std::int32_t>(context.vertex_depths), gimmickDetails);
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

[[nodiscard]] ModelOverrides GimmickOverrides(
    const VS::Field::GimmickInstance& object) {
  return {object.palette_pulse.kind, object.motion_state};
}

void DrawGimmickLive(const Field::GimmickInstance& object,
                     const ModelOverrides& overrides, int depth_bias) {
  const auto extent = ExtentOf(object.model);
  if (!extent.bytes) return;
  const std::span bytes{reinterpret_cast<const std::byte*>(object.model),
                        extent.bytes};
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
  FieldModelQueue queue(depth_bias);
  const NativeModelSurface surface{.texture = *texture,
                                   .pulsed_palette_row = texture->palette_row,
                                   .motion_id = extent.motion_id};
  ReportDraw(
      DrawNativeGimmickPolygons({CountsOf(object), bytes, ProjectedVertices()},
                                static_cast<std::uint32_t>(object.base_color),
                                surface, overrides, queue));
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
  // Gimmicks can reuse both the room slot and heap address after removal.
  Extents().push_back({begin, bytes, NewModelMotionId()});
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
  const auto extent = ExtentOf(model);
  if (!extent.bytes) return {};
  return {static_cast<const std::byte*>(model), extent.bytes};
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
        native->screens, native->depths, native->details);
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

void DrawLiveActorPolygons(const VS::Actors::ActorRecord& geometry,
                           const CVECTOR& tint, const ModelOverrides& overrides,
                           int depth_bias) {
  const auto* native = Actors::LiveActorGeometry(geometry);
  if (!native) {
    Core::Warnf(kChannel, "actor=%u draw without owned geometry",
                static_cast<unsigned>(geometry.instance.slot));
    return;
  }
  if (!native->projected) return;
  auto surface = Actors::BindActorTextureSurface(
      Actors::LiveActorTexture(geometry), overrides.pulse_mask != 0,
      BlendMode::kAverage);
  if (!surface) {
    Core::Warnf(kChannel, "actor=%u native material refused: %s",
                static_cast<unsigned>(geometry.instance.slot),
                surface.error().c_str());
    return;
  }
  FieldModelQueue queue(depth_bias);
  surface->motion_id = native->motion_id;
  TrackActorMotion(native->motion_id,
                   Math::PositionOf(geometry.instance.position));
  ReportDraw(DrawNativeModelMesh(
      {native->resource->mesh,
       LiveProjection({native->screens, native->depths, native->details})},
      TintOf(tint), *surface, overrides, queue));
}

void DrawLiveActorGroundShadow(VS::Actors::ActorRecord& actor,
                               const MATRIX& camera, const SVECTOR& root_offset,
                               int depth_bias) {
  if (!FieldDrawsReady()) {
    VS::Core::Errorf(kChannel, "Actor shadow requires an open field scene");
    std::abort();
  }
  const VS::Actors::ModelInstance& instance = actor.instance;
  const auto* geometry = Actors::LiveActorGeometry(actor);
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
      .fade_red = static_cast<std::int8_t>(actor.fade_red),
      .motion_id = geometry ? geometry->shadow_motion_id : 0};
  TrackActorMotion(source.motion_id, Math::PositionOf(instance.position));
  LiveShadowGround ground(actor.instance.position);
  LiveModelTransformer transformer;
  FieldModelQueue queue(depth_bias);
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

void DrawLiveGimmickGouraudPolygons(const VS::Field::GimmickInstance& object,
                                    int depth_bias) {
  DrawGimmickLive(object, {}, depth_bias);
}

void DrawLiveGimmickGouraudPolygonsWithOverrides(
    const VS::Field::GimmickInstance& object, int depth_bias) {
  DrawGimmickLive(object, GimmickOverrides(object), depth_bias);
}

bool ProjectLiveWeaponModel(const VS::Actors::WeaponModel& weapon) {
  if (auto* native = Actors::LiveWeaponGeometry(weapon)) {
    native->projected = false;
    LiveModelTransformer transformer(native->matrices);
    const auto result = ProjectModelMesh(
        native->resource->mesh, native->matrices.size(), transformer,
        native->screens, native->depths, native->details);
    if (!result) {
      Core::Warnf(kChannel, "native weapon projection refused: %u",
                  static_cast<unsigned>(result.error()));
      return false;
    }
    native->projected = result->combined_depth != 0;
    return native->projected;
  }
  Actors::modelRenderContext.projected_vertex_count = 0;
  Core::Warnf(kChannel, "weapon projection requires owned native geometry");
  return false;
}

ModelOverrides WeaponOverrides(const VS::Actors::WeaponModel& weapon) {
  // The low byte of the third matrix's m02 is also the pulse mask.
  return {static_cast<std::uint32_t>(
              static_cast<std::uint16_t>(
                  weapon.bone_world_matrices[kWeaponPaletteMatrix]
                      .m[0][kWeaponPaletteColumn]) &
              UINT8_MAX),
          weapon.owner_motion_state};
}

void DrawLiveWeaponFlatPolygons(const VS::Actors::WeaponModel& weapon,
                                const CVECTOR& tint,
                                const ModelOverrides& overrides,
                                int depth_bias) {
  const auto* native = Actors::LiveWeaponGeometry(weapon);
  if (!native) {
    Core::Warnf(kChannel, "weapon draw requires owned native geometry");
    return;
  }
  if (!native->projected) return;
  FieldModelQueue queue(depth_bias);
  const auto& mesh = native->resource->mesh;
  auto style = overrides;
  // The matrix byte can be nonzero even on weapons with no limb faces.
  if (style.pulse_mask != 0 &&
      mesh.limb_ranges == decltype(mesh.limb_ranges){}) {
    style.pulse_mask = 0;
  }
  const NativeModelSurface surface{.texture = {.texture = native->texture},
                                   .pulsed_palette_row = 1,
                                   .motion_id = native->motion_id};
  ReportDraw(DrawNativeModelMesh(
      {mesh,
       LiveProjection({native->screens, native->depths, native->details})},
      TintOf(tint), surface, style, queue));
}
}  // namespace VS::Render
