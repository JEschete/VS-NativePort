// Hand-maintained (tools/port/owned.csv).
// Live binding for the skeleton queries (Skeleton.hpp): the actor records, the
// field gimmicks that share their ids, the weapon models of each actor slot
// and the bone camera.
#include "Actors/SkeletonLive.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <limits>
#include <optional>
#include <span>
#include <type_traits>
#include <vector>

#include "Actors/ActorGeometry.hpp"
#include "Actors/ActorRecord.hpp"
#include "Actors/ActorTableLive.hpp"
#include "Actors/Animation.hpp"
#include "Actors/Appearance.hpp"
#include "Actors/ModelDrawing.hpp"
#include "Actors/ModelDrawingLive.hpp"
#include "Actors/ModelInstance.hpp"
#include "Actors/ModelRenderingLive.hpp"
#include "Actors/ShpModel.hpp"
#include "Actors/Skeleton.hpp"
#include "Actors/SkeletonLiveState.hpp"
#include "Actors/WeaponGeometry.hpp"
#include "Actors/WeaponModel.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Damage.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/Math/MatrixLive.hpp"
#include "Core/Math/Projection.hpp"
#include "Core/Math/Records.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Field/GimmickLookup.hpp"
#include "Field/Gimmicks.hpp"
#include "Legacy/Psx.hpp"
#include "Render/CameraViewLive.hpp"
#include "Render/Frame.hpp"
#include "Render/FrameProjection.hpp"
#include "Render/ModelGeometryLive.hpp"
#include "Render/Render.hpp"
#include "Render/UiPrimitives.hpp"

using VS::Core::Math::MATRIX;
using VS::Core::Math::SVECTOR;

// decomp: D_800F3C58 (D_800F3C58@BATTLE/BATTLE.PRG)
VS::Actors::SkeletonPose VS::Actors::skeletonPose;

// decomp: D_800F3C78 (D_800F3C78@BATTLE/BATTLE.PRG)
MATRIX VS::Actors::skeletonRootMatrix;

// decomp: vs_battle_wepModels (vs_battle_wepModels@BATTLE/BATTLE.PRG)
VS::Actors::WeaponModel*
    VS::Actors::weaponModels[VS::Actors::kWeaponModelCount];

// decomp: D_800F49B8 (D_800F49B8@BATTLE/BATTLE.PRG)
MATRIX VS::Actors::boneMatrixScratch;

namespace VS::Actors {
namespace {
using Core::Math::StoreTransform;
using Core::Math::StoreVector;
using Core::Math::Transform3;
using Core::Math::TransformOf;
using Core::Math::Vec3;
using Core::Math::VectorOf;

using PoseKeys = decltype(AnimationPose::bone_keys);
// The root key is the last key of the blended pose.
constexpr std::size_t kRootKey = std::extent_v<PoseKeys> - 1;
constexpr std::size_t kWeaponTableSize = std::size(weaponModels);
constexpr std::size_t kWeaponSlots = kWeaponTableSize / kWeaponsPerActor;
// SHP bone counts are bytes.
constexpr std::size_t kBoneLabelCapacity = 256;
// The head bone carries this auxiliary tag.
constexpr int kHeadAuxiliaryTag = 2;

static_assert(kWeaponTableSize % kWeaponsPerActor == 0);

// The bones of a loaded SHP model; a bone past the loaded table is absent.
class LiveBoneTable {
 public:
  explicit LiveBoneTable(std::span<const std::byte> model) : model_(model) {}
  explicit LiveBoneTable(std::span<const Content::ShpBone> bones)
      : native_(bones) {}

  [[nodiscard]] std::optional<SkeletonBone> Bone(int index) const {
    if (index < 0) return std::nullopt;
    if (!native_.empty()) {
      if (static_cast<std::size_t>(index) >= native_.size()) {
        return std::nullopt;
      }
      const auto& bone = native_[static_cast<std::size_t>(index)];
      return SkeletonBone{.labels = {.tag = bone.tag,
                                     .limb_ids = bone.limb_ids,
                                     .auxiliary_tag = bone.auxiliary_tag},
                          .length = bone.length};
    }
    const std::size_t offset =
        sizeof(VS::Actors::ShpModel) +
        (static_cast<std::size_t>(index) * sizeof(VS::Actors::ShpBone));
    if (model_.size() < offset + sizeof(VS::Actors::ShpBone)) {
      return std::nullopt;
    }
    VS::Actors::ShpBone stored;
    std::memcpy(&stored, model_.data() + offset, sizeof stored);
    return SkeletonBone{.labels = {.tag = stored.tag,
                                   .limb_ids = stored.limb_ids,
                                   .auxiliary_tag = stored.auxiliary_tag},
                        .length = stored.length};
  }

 private:
  std::span<const std::byte> model_;
  std::span<const Content::ShpBone> native_;
};

// The bones a snapshot kept: the loaded table's prefix.
class CapturedBoneTable {
 public:
  explicit CapturedBoneTable(std::span<const SkeletonBone> bones)
      : bones_(bones) {}

  [[nodiscard]] std::optional<SkeletonBone> Bone(int index) const {
    if (index < 0 || static_cast<std::size_t>(index) >= bones_.size()) {
      return std::nullopt;
    }
    return bones_[static_cast<std::size_t>(index)];
  }

 private:
  std::span<const SkeletonBone> bones_;
};

// The loaded bones before `limit`, ending at the first one past the table: a
// bone past the table has every later bone past it too.
[[nodiscard]] std::vector<SkeletonBone> CaptureBones(const LiveBoneTable& table,
                                                     std::size_t limit) {
  std::vector<SkeletonBone> bones;
  bones.reserve(limit);
  for (std::size_t index = 0; index < limit; ++index) {
    const std::optional<SkeletonBone> bone =
        table.Bone(static_cast<int>(index));
    if (!bone) break;
    bones.push_back(*bone);
  }
  return bones;
}

struct LiveWeapon {
  const VS::Actors::WeaponModel* model = nullptr;

  [[nodiscard]] std::span<const MATRIX> Matrices() const {
    if (const auto* native = LiveWeaponGeometry(*model)) {
      return native->matrices;
    }
    return model->bone_world_matrices;
  }
  [[nodiscard]] LiveBoneTable Bones() const {
    if (const auto* native = LiveWeaponGeometry(*model)) {
      return LiveBoneTable(native->resource->definition->wep.bones);
    }
    return LiveBoneTable(Render::LiveModelBytes(model->section_offsets));
  }
};

struct CapturedWeapon {
  std::span<const Transform3> matrices;
  std::span<const SkeletonBone> bones;

  [[nodiscard]] std::span<const Transform3> Matrices() const {
    return matrices;
  }
  [[nodiscard]] CapturedBoneTable Bones() const {
    return CapturedBoneTable(bones);
  }
};

[[nodiscard]] bool HasWeaponSlot(int actor_id) {
  return actor_id >= 0 && static_cast<std::size_t>(actor_id) < kWeaponSlots;
}

// The first weapon model of a slot `HasWeaponSlot` admits.
[[nodiscard]] const VS::Actors::WeaponModel* SlotFirstWeapon(int actor_id) {
  return weaponModels[static_cast<std::size_t>(actor_id) * kWeaponsPerActor];
}

void WarnNoWeaponSlot(int actor_id, const char* operation) {
  VS::Core::Warnf("actors", "%s refused: actor %d has no weapon slot",
                  operation, actor_id);
}

[[nodiscard]] Core::Math::Angles3 ActorAngles(
    const VS::Actors::ModelInstance& instance) {
  return {instance.rotation_x, instance.facing, instance.rotation_z};
}

[[nodiscard]] Vec3 GimmickPosition(const VS::Field::GimmickInstance& gimmick) {
  return {gimmick.position_x, gimmick.position_y, gimmick.position_z};
}

// The skeleton an id names: the actor in its slot, else the gimmick in that
// slot.
struct LiveSkeleton {
  int actor_id = -1;
  VS::Actors::ActorRecord* actor = nullptr;
  VS::Field::GimmickInstance* gimmick = nullptr;

  [[nodiscard]] bool Present() const {
    return actor != nullptr || gimmick != nullptr;
  }
  [[nodiscard]] bool IsActor() const { return actor != nullptr; }

  // The model bytes its loader recorded.
  [[nodiscard]] std::span<const std::byte> ModelBytes() const {
    if (actor != nullptr) {
      if (actor->instance.model == nullptr) return {};
      return {reinterpret_cast<const std::byte*>(actor->instance.model),
              actor->model_data_size};
    }
    if (gimmick == nullptr) return {};
    return Render::LiveModelBytes(gimmick->model);
  }

  [[nodiscard]] LiveBoneTable Bones() const {
    if (actor != nullptr) {
      if (const auto* native = LiveActorGeometry(*actor)) {
        return LiveBoneTable(native->resource->definition->shp.bones);
      }
    }
    return LiveBoneTable(ModelBytes());
  }

  [[nodiscard]] std::size_t BoneCount() const {
    if (actor != nullptr) return actor->instance.bone_count;
    if (gimmick == nullptr) return 0;
    return static_cast<std::uint8_t>(gimmick->bone_count);
  }

  [[nodiscard]] std::span<const MATRIX> Matrices() const {
    if (actor != nullptr) return actor->bone_matrices;
    if (gimmick != nullptr) return gimmick->matrices;
    return {};
  }

  [[nodiscard]] static Transform3 Camera() {
    return TransformOf(boneMatrixScratch);
  }

  // The root selector's transform; the skeleton is an actor.
  [[nodiscard]] Transform3 Root() const {
    return RootSelectorTransform(
        ActorAngles(actor->instance),
        VectorOf(actor->blend_pose.bone_keys[kRootKey]), actor->scale,
        VectorOf(actor->instance.position));
  }

  // The first weapon model of the actor's slot; none for an empty weapon slot
  // or an actor slot past the weapon table (which the original read past).
  [[nodiscard]] std::optional<LiveWeapon> FirstWeapon(
      const char* operation) const {
    if (!HasWeaponSlot(actor_id)) {
      WarnNoWeaponSlot(actor_id, operation);
      return std::nullopt;
    }
    const VS::Actors::WeaponModel* weapon = SlotFirstWeapon(actor_id);
    if (weapon == nullptr) return std::nullopt;
    return LiveWeapon{.model = weapon};
  }
};

[[nodiscard]] LiveSkeleton FindLiveSkeleton(int actor_id,
                                            const char* operation) {
  VS::Actors::ActorRecord* actor = LiveActorRecord(actor_id, operation);
  if (actor != nullptr) {
    return {.actor_id = actor_id, .actor = actor, .gimmick = nullptr};
  }
  return {.actor_id = actor_id,
          .actor = nullptr,
          .gimmick = VS::Field::FindGimmickForActorSlot(actor_id)};
}

struct BoneLabelTable {
  std::array<BoneLabels, kBoneLabelCapacity> labels{};
  std::size_t count = 0;

  [[nodiscard]] std::span<const BoneLabels> View() const {
    return std::span<const BoneLabels>(labels).first(count);
  }
};

// The labels of the skeleton's bones; a bone count past the loaded bone table
// is reported and only the loaded bones are searched.
template <typename Source>
[[nodiscard]] BoneLabelTable BoneLabelsOf(const Source& skeleton,
                                          const char* operation) {
  BoneLabelTable table;
  const auto bones = skeleton.Bones();
  const std::size_t count = skeleton.BoneCount();
  for (; table.count < count; ++table.count) {
    const std::optional<SkeletonBone> bone =
        bones.Bone(static_cast<int>(table.count));
    if (!bone) {
      VS::Core::Warnf(
          "actors", "%s refused: bone %u of %u lies past the loaded bone table",
          operation, static_cast<unsigned>(table.count),
          static_cast<unsigned>(count));
      break;
    }
    table.labels[table.count] = bone->labels;
  }
  return table;
}

// func_800A152C's search once the skeleton is found; another kind matches no
// bone, but the root selector is still found.
template <typename Source>
[[nodiscard]] std::optional<std::size_t> SearchBoneTag(
    const Source& skeleton, int tag, std::optional<BoneTagKind> kind,
    const char* operation) {
  const BoneLabelTable labels =
      kind ? BoneLabelsOf(skeleton, operation) : BoneLabelTable{};
  return FindBoneTag(labels.View(), tag, kind.value_or(BoneTagKind::kTag));
}

[[nodiscard]] std::optional<std::int32_t> StoredBoneLength(
    const std::optional<SkeletonBone>& stored, int bone,
    const char* operation) {
  if (!stored) {
    VS::Core::Warnf("actors",
                    "%s refused: bone %d lies past the loaded bone table",
                    operation, bone);
    return std::nullopt;
  }
  return stored->length;
}

template <typename Stored>
[[nodiscard]] const Stored* StoredBone(std::span<const Stored> matrices,
                                       int bone, const char* operation) {
  if (bone < 0 || static_cast<std::size_t>(bone) >= matrices.size()) {
    VS::Core::Warnf("actors",
                    "%s refused: bone %d lies past the %u bone matrices",
                    operation, bone, static_cast<unsigned>(matrices.size()));
    return nullptr;
  }
  return &matrices[static_cast<std::size_t>(bone)];
}

template <typename Stored>
[[nodiscard]] const Stored* WeaponBone(std::span<const Stored> matrices,
                                       int selector, const char* operation) {
  const int bone = WeaponBoneIndex(selector);
  if (bone < 0 || static_cast<std::size_t>(bone) >= matrices.size()) {
    VS::Core::Warnf(
        "actors",
        "%s refused: weapon bone selector 0x%X lies past the %d weapon "
        "bone matrices",
        operation, static_cast<unsigned>(selector),
        static_cast<int>(matrices.size()));
    return nullptr;
  }
  return &matrices[static_cast<std::size_t>(bone)];
}

[[nodiscard]] Transform3 StoredTransform(const MATRIX& stored) {
  return TransformOf(stored);
}
[[nodiscard]] Transform3 StoredTransform(const Transform3& stored) {
  return stored;
}

template <typename Stored>
[[nodiscard]] std::optional<Transform3> ViewOfBone(const Transform3& camera,
                                                   const Stored* bone) {
  if (bone == nullptr) return std::nullopt;
  return BoneViewTransform(camera, StoredTransform(*bone));
}

// func_800A1DE8 over a skeleton source.
template <typename Source>
[[nodiscard]] std::optional<Transform3> SelectedBoneViewTransform(
    const Source& skeleton, int selector, const char* operation) {
  if (!skeleton.Present()) return std::nullopt;
  if (skeleton.IsActor()) {
    if (IsWeaponBoneSelector(selector)) {
      const auto weapon = skeleton.FirstWeapon(operation);
      if (!weapon) return std::nullopt;
      return ViewOfBone(skeleton.Camera(),
                        WeaponBone(weapon->Matrices(), selector, operation));
    }
    if (selector == kRootSelector) return skeleton.Root();
  }
  return ViewOfBone(skeleton.Camera(),
                    StoredBone(skeleton.Matrices(), selector, operation));
}

// The length of the selected bone. The actor root has none: func_800A17BC
// gives 0, where func_800A1C10 read bone 255 past the bone table.
template <typename Source>
[[nodiscard]] std::optional<std::int32_t> SelectedBoneLength(
    const Source& skeleton, int selector, const char* operation) {
  if (skeleton.IsActor()) {
    if (selector == kRootSelector) return 0;
    if (IsWeaponBoneSelector(selector)) {
      const auto weapon = skeleton.FirstWeapon(operation);
      if (!weapon) return std::nullopt;
      const int bone = WeaponBoneIndex(selector);
      return StoredBoneLength(weapon->Bones().Bone(bone), bone, operation);
    }
  }
  return StoredBoneLength(skeleton.Bones().Bone(selector), selector, operation);
}

// func_800A1C10 once the skeleton is found.
template <typename Source>
[[nodiscard]] std::optional<Vec3> SelectedBoneEndpoint(const Source& skeleton,
                                                       int selector,
                                                       BoneEndpoint endpoint,
                                                       const char* operation) {
  const std::optional<Transform3> transform =
      SelectedBoneViewTransform(skeleton, selector, operation);
  if (!transform) return std::nullopt;
  std::int32_t length = 0;
  if (endpoint != BoneEndpoint::kBase) {
    const std::optional<std::int32_t> stored =
        SelectedBoneLength(skeleton, selector, operation);
    if (!stored) return std::nullopt;
    length = *stored;
  }
  return BoneEndpointPoint(*transform, length, endpoint);
}
// The perspective projection of a world point through the view matrix: the
// packed screen word and the depth RotTransPers returns.
struct ProjectedPoint {
  WordHalves screen;
  std::int32_t depth = 0;
};

[[nodiscard]] ProjectedPoint ProjectViewPoint(Vec3 point) {
  const auto transform = TransformOf(Render::FrameScratchpad().view_matrix);
  const auto projection = VS::Render::LiveFrameProjection();
  const auto projected =
      Core::Math::ProjectVertex(transform, projection,
                                {.x = static_cast<std::int16_t>(point.x),
                                 .y = static_cast<std::int16_t>(point.y),
                                 .z = static_cast<std::int16_t>(point.z)});
  return {.screen = {projected.screen_x, projected.screen_y},
          .depth = projected.QuarterDepth()};
}

[[nodiscard]] HeadTracking LoadHeadTracking(
    const VS::Actors::ActorRecord& actor) {
  return {.target = actor.head_track_target,
          .aim_x = actor.head_tracking.vx,
          .aim_y = actor.head_tracking.vy,
          .aim_z = actor.head_tracking.vz,
          .speed = actor.head_tracking.pad};
}

void StoreHeadTracking(const HeadTracking& tracking,
                       VS::Actors::ActorRecord& actor) {
  actor.head_track_target = tracking.target;
  actor.head_tracking.vx = tracking.aim_x;
  actor.head_tracking.vy = tracking.aim_y;
  actor.head_tracking.vz = tracking.aim_z;
  actor.head_tracking.pad = tracking.speed;
}

[[nodiscard]] int LimbGroupBonePosition(int actor_id, int limb,
                                        BoneTagKind kind, SVECTOR* position_out,
                                        int endpoint) {
  const int bone = FindLiveActorBoneTag(actor_id, limb, static_cast<int>(kind));
  if (bone < 0) return bone;
  return LiveActorBoneEndpointPosition(actor_id, bone, position_out, endpoint);
}
}  // namespace

// decomp: BATTLE.PRG func_8009E228 (src/BATTLE/BATTLE.PRG/30DB0.c:2591)
int LiveActorPitchToPoint(const VS::Actors::ActorRecord* actor,
                          const SVECTOR* target) {
  if (target == nullptr) return 0;
  if (actor == nullptr) {
    WarnActorRefused("ActorPitchToPoint", "no actor record");
    return 0;
  }
  // The original left the root position unset when the query failed.
  SVECTOR root{};
  LiveActorBonePosition(actor->instance.slot, 0, &root, 0);
  return PitchToPoint(VectorOf(actor->instance.position), VectorOf(*target),
                      root.vy);
}

// decomp: BATTLE.PRG setActorLook (src/BATTLE/BATTLE.PRG/30DB0.c:3612; was
// func_8009FC60)
int SetLiveActorHeadTracking(int actor_id, int target, const SVECTOR* aim,
                             int step) {
  VS::Actors::ActorRecord* actor =
      LiveActorRecord(actor_id, "SetActorHeadTracking");
  if (actor == nullptr) return kSkeletonNoOwner;
  if (FindLiveActorBoneTag(actor_id, kHeadAuxiliaryTag,
                           static_cast<int>(BoneTagKind::kAuxiliary)) < 0) {
    return kSkeletonNoHeadBone;
  }
  const HeadTrackingRequest request{
      .target = target,
      .aim =
          aim != nullptr ? std::optional<Vec3>(VectorOf(*aim)) : std::nullopt,
      .step = step};
  const ActorLook look{.pitch = actor->instance.look_pitch,
                       .yaw = actor->instance.look_yaw,
                       .collision_radius = actor->collision_radius};
  StoreHeadTracking(StartHeadTracking(LoadHeadTracking(*actor), request, look),
                    *actor);
  return 0;
}

// decomp: BATTLE.PRG func_8009FD38 (src/BATTLE/BATTLE.PRG/30DB0.c:3640)
void ResetLiveActorHeadTrackingSpeed(VS::Actors::ActorRecord* actor) {
  if (actor == nullptr) {
    WarnActorRefused("ResetActorHeadTrackingSpeed", "no actor record");
    return;
  }
  actor->head_tracking.pad = HeadTrackingSpeed(actor->collision_radius);
}

// decomp: BATTLE.PRG func_800A1178 (src/BATTLE/BATTLE.PRG/30DB0.c:4317)
int LiveActorTaggedBoneMatrix(int actor_id, int tag, MATRIX* matrix_out,
                              std::uint32_t* length_out) {
  const int bone =
      FindLiveActorBoneTag(actor_id, tag, static_cast<int>(BoneTagKind::kTag));
  if (bone < 0) return bone;
  LiveActorBoneMatrix(actor_id, bone, matrix_out, length_out);
  return 0;
}

// decomp: BATTLE.PRG func_800A11D8 (src/BATTLE/BATTLE.PRG/30DB0.c:4327)
void LiveActorBoneMatrix(int actor_id, int bone, MATRIX* matrix_out,
                         std::uint32_t* length_out) {
  constexpr const char* kOperation = "ActorBoneMatrix";
  const LiveSkeleton skeleton = FindLiveSkeleton(actor_id, kOperation);
  if (!skeleton.Present()) return;
  if (matrix_out == nullptr || length_out == nullptr) {
    WarnActorRefused(kOperation, "no matrix or length output");
    return;
  }
  const MATRIX* matrix = StoredBone(skeleton.Matrices(), bone, kOperation);
  if (matrix == nullptr) return;
  const std::optional<std::int32_t> length =
      StoredBoneLength(skeleton.Bones().Bone(bone), bone, kOperation);
  if (!length) return;
  *matrix_out = *matrix;
  *length_out = static_cast<std::uint32_t>(*length);
}

// decomp: BATTLE.PRG func_800A1280 (src/BATTLE/BATTLE.PRG/30DB0.c:4341)
int ProjectLiveActorTaggedBone(int actor_id, int tag, SVECTOR* screen_out,
                               int endpoint) {
  constexpr const char* kOperation = "ProjectActorTaggedBone";
  if (screen_out == nullptr) {
    WarnActorRefused(kOperation, "no screen output");
    return kSkeletonNoOwner;
  }
  if (tag == kTargetPointSelector) {
    const LiveSkeleton skeleton = FindLiveSkeleton(actor_id, kOperation);
    Vec3 point;
    if (skeleton.actor != nullptr) {
      if (skeleton.actor->instance.reaction_state != 0) return kSkeletonNoOwner;
      point = TargetPoint(VectorOf(skeleton.actor->instance.position),
                          skeleton.actor->target_point_height);
    } else if (skeleton.gimmick != nullptr) {
      point =
          TargetPoint(GimmickPosition(*skeleton.gimmick), kGimmickTargetHeight);
    } else {
      return kSkeletonNoOwner;
    }
    const ProjectedPoint projected = ProjectViewPoint(point);
    screen_out->vx = projected.screen.low;
    screen_out->vy = projected.screen.high;
    screen_out->vz = static_cast<std::int16_t>(projected.depth);
    return 0;
  }
  const int bone =
      FindLiveActorBoneTag(actor_id, tag, static_cast<int>(BoneTagKind::kTag));
  if (bone < 0) return bone;
  std::array<int, 2> projected{};
  const int status =
      ProjectLiveActorBoneEndpoint(actor_id, bone, projected.data(), endpoint);
  if (status < 0) return status;
  // The original stored the packed screen word and the depth word over the
  // record's four halfwords.
  const WordHalves screen = SplitWord(projected[0]);
  const WordHalves depth = SplitWord(projected[1]);
  screen_out->vx = screen.low;
  screen_out->vy = screen.high;
  screen_out->vz = depth.low;
  screen_out->pad = depth.high;
  return 0;
}

// decomp: BATTLE.PRG func_800A13EC (src/BATTLE/BATTLE.PRG/30DB0.c:4397)
int ProjectLiveActorBone(int actor_id, int bone, int* screen_out,
                         int endpoint) {
  const int status =
      ProjectLiveActorBoneEndpoint(actor_id, bone, screen_out, endpoint);
  return status < 0 ? status : 0;
}

// decomp: BATTLE.PRG func_800A152C (src/BATTLE/BATTLE.PRG/38C1C.c:103)
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
int FindLiveActorBoneTag(int actor_id, int tag, int kind) {
  constexpr const char* kOperation = "FindActorBoneTag";
  const LiveSkeleton skeleton = FindLiveSkeleton(actor_id, kOperation);
  if (!skeleton.Present()) return kSkeletonNoOwner;
  const std::optional<std::size_t> bone =
      SearchBoneTag(skeleton, tag, ClassifyBoneTagKind(kind), kOperation);
  return bone ? static_cast<int>(*bone) : kSkeletonTagNotFound;
}

int FindLiveActorBodyPartBone(int actor_id, int part) {
  if (actor_id >= 0 &&
      static_cast<std::size_t>(actor_id) < Battle::actors.size()) {
    const auto* actor = Battle::actors[actor_id];
    if (actor != nullptr && actor->stats != nullptr) {
      const auto anchor =
          actor->stats->BodyPartAnchor(static_cast<std::size_t>(part));
      if (anchor) {
        if (*anchor >
            static_cast<std::uint32_t>(std::numeric_limits<int>::max())) {
          WarnActorRefused("BodyPartBone",
                           "anchor exceeds the bone index range");
          return kSkeletonNoOwner;
        }
        return static_cast<int>(*anchor);
      }
    }
  }
  return FindLiveActorBoneTag(actor_id, part,
                              static_cast<int>(BoneTagKind::kLowLimb));
}

int FindLiveActorTargetPartBone(int actor_id, int part) {
  if (actor_id >= 0 &&
      static_cast<std::size_t>(actor_id) < Battle::actors.size()) {
    const auto* actor = Battle::actors[actor_id];
    if (actor != nullptr && actor->stats != nullptr &&
        actor->stats->HasBodyPartLabel(static_cast<std::size_t>(part))) {
      return FindLiveActorBodyPartBone(actor_id, part);
    }
  }
  return FindLiveActorBoneTag(actor_id, part,
                              static_cast<int>(BoneTagKind::kLowLimb));
}

int LiveActorBodyPartPaletteGroup(int actor_id, int part) {
  if (part < 0 || actor_id < 0 ||
      static_cast<std::size_t>(actor_id) >= Battle::actors.size()) {
    return part;
  }
  const auto* actor = Battle::actors[actor_id];
  if (actor == nullptr || actor->stats == nullptr ||
      !actor->stats->BodyPartAnchor(static_cast<std::size_t>(part))) {
    return part;
  }
  const int bone = FindLiveActorBodyPartBone(actor_id, part);
  if (bone < 0) return bone;
  const int group =
      LiveActorBoneTag(actor_id, bone, static_cast<int>(BoneTagKind::kLowLimb));
  return group > 0 ? group - 1 : kEveryPalettePulseSlot;
}

// decomp: BATTLE.PRG func_800A1648 (src/BATTLE/BATTLE.PRG/38C1C.c:161)
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
int LiveActorBoneTag(int actor_id, int bone, int kind) {
  constexpr const char* kOperation = "ActorBoneTag";
  const LiveSkeleton skeleton = FindLiveSkeleton(actor_id, kOperation);
  if (!skeleton.Present()) return kSkeletonNoOwner;
  const std::optional<BoneTagKind> tag_kind = ClassifyBoneTagKind(kind);
  if (!tag_kind) {
    VS::Core::Warnf("actors", "%s refused: kind %d names no bone label",
                    kOperation, kind);
    return kSkeletonNoOwner;
  }
  const std::optional<SkeletonBone> stored = skeleton.Bones().Bone(bone);
  if (!stored) {
    VS::Core::Warnf("actors",
                    "%s refused: bone %d lies past the loaded bone table",
                    kOperation, bone);
    return kSkeletonNoOwner;
  }
  const std::optional<std::int32_t> value =
      BoneTagValue(stored->labels, *tag_kind);
  return value ? *value : kSkeletonNoLimbGroup;
}

// decomp: BATTLE.PRG func_800A1720 (src/BATTLE/BATTLE.PRG/38C1C.c:166)
int LiveActorAnchorMatrix(int actor_id, int selector, MATRIX* matrix_out,
                          int* length_out) {
  if (selector != kGroundAnchorSelector) {
    return LiveActorBoneWorldMatrix(actor_id, selector, matrix_out, length_out);
  }
  constexpr const char* kOperation = "ActorAnchorMatrix";
  const VS::Actors::ActorRecord* actor = LiveActorRecord(actor_id, kOperation);
  if (actor == nullptr) {
    WarnActorRefused(kOperation, "the ground anchor needs an actor");
    return kSkeletonNoOwner;
  }
  const int status =
      LiveActorBoneWorldMatrix(actor_id, 0, matrix_out, length_out);
  if (status < 0) return status;
  matrix_out->t[1] = actor->instance.position.vy;
  return 0;
}

// decomp: BATTLE.PRG func_800A17BC (src/BATTLE/BATTLE.PRG/38C1C.c:187)
int LiveActorBoneWorldMatrix(int actor_id, int selector, MATRIX* matrix_out,
                             int* length_out) {
  constexpr const char* kOperation = "ActorBoneWorldMatrix";
  if (matrix_out == nullptr || length_out == nullptr) {
    WarnActorRefused(kOperation, "no matrix or length output");
    return kSkeletonNoOwner;
  }
  const LiveSkeleton skeleton = FindLiveSkeleton(actor_id, kOperation);
  const std::optional<Transform3> transform =
      SelectedBoneViewTransform(skeleton, selector, kOperation);
  if (!transform) return kSkeletonNoOwner;
  const std::optional<std::int32_t> length =
      SelectedBoneLength(skeleton, selector, kOperation);
  if (!length) return kSkeletonNoOwner;
  StoreTransform(*matrix_out, *transform);
  *length_out = *length;
  return 0;
}

// decomp: BATTLE.PRG func_800A190C (src/BATTLE/BATTLE.PRG/38C1C.c:246)
int LiveActorTaggedBonePosition(int actor_id, int tag, SVECTOR* position_out,
                                int endpoint) {
  constexpr const char* kOperation = "ActorTaggedBonePosition";
  if (position_out == nullptr) {
    WarnActorRefused(kOperation, "no position output");
    return kSkeletonNoOwner;
  }
  if (tag == kTargetPointSelector) {
    const LiveSkeleton skeleton = FindLiveSkeleton(actor_id, kOperation);
    if (skeleton.actor != nullptr) {
      const SVECTOR& position = skeleton.actor->instance.position;
      *position_out = position;
      StoreVector(
          *position_out,
          TargetPoint(VectorOf(position), skeleton.actor->target_point_height));
      return 0;
    }
    if (skeleton.gimmick == nullptr) return kSkeletonNoOwner;
    // The original copied the position record, its padding included.
    position_out->pad = skeleton.gimmick->position_pad;
    StoreVector(*position_out, TargetPoint(GimmickPosition(*skeleton.gimmick),
                                           kGimmickTargetHeight));
    return 0;
  }
  if (tag == kGroundAnchorSelector || tag == kAnchorHeightSelector) {
    const VS::Actors::ActorRecord* actor =
        LiveActorRecord(actor_id, kOperation);
    if (actor == nullptr) {
      WarnActorRefused(kOperation,
                       "the ground and anchor points need an actor");
      return kSkeletonNoOwner;
    }
    const SVECTOR& position = actor->instance.position;
    *position_out = position;
    if (tag == kAnchorHeightSelector) {
      StoreVector(
          *position_out,
          AnchorPoint(VectorOf(position), actor->anchor_height, actor->scale));
    }
    return 0;
  }
  int bone = tag;
  if (!IsWeaponBoneSelector(tag)) {
    bone = FindLiveActorBoneTag(actor_id, tag,
                                static_cast<int>(BoneTagKind::kTag));
    if (bone < 0) return bone;
  }
  return LiveActorBoneEndpointPosition(actor_id, bone, position_out, endpoint);
}

// decomp: BATTLE.PRG func_800A1AF8 (src/BATTLE/BATTLE.PRG/38C1C.c:271)
int LiveActorBonePosition(int actor_id, int bone, SVECTOR* position_out,
                          int endpoint) {
  return LiveActorBoneEndpointPosition(actor_id, bone, position_out, endpoint);
}

// decomp: BATTLE.PRG func_800A1B28 (src/BATTLE/BATTLE.PRG/38C1C.c:282)
int LiveActorHighGroupBonePosition(int actor_id, int limb,
                                   SVECTOR* position_out, int endpoint) {
  return LimbGroupBonePosition(actor_id, limb, BoneTagKind::kHighLimb,
                               position_out, endpoint);
}

// decomp: BATTLE.PRG func_800A1B9C (src/BATTLE/BATTLE.PRG/38C1C.c:299)
int LiveActorLowGroupBonePosition(int actor_id, int limb, SVECTOR* position_out,
                                  int endpoint) {
  return LimbGroupBonePosition(actor_id, limb, BoneTagKind::kLowLimb,
                               position_out, endpoint);
}

// decomp: BATTLE.PRG func_800A1C10 (src/BATTLE/BATTLE.PRG/38C1C.c:345)
int LiveActorBoneEndpointPosition(int actor_id, int selector,
                                  SVECTOR* position_out, int endpoint) {
  constexpr const char* kOperation = "ActorBoneEndpointPosition";
  if (position_out == nullptr) {
    WarnActorRefused(kOperation, "no position output");
    return kSkeletonNoOwner;
  }
  const std::optional<Vec3> point =
      SelectedBoneEndpoint(FindLiveSkeleton(actor_id, kOperation), selector,
                           ClassifyBoneEndpoint(endpoint), kOperation);
  if (!point) return kSkeletonNoOwner;
  StoreVector(*position_out, *point);
  return 0;
}

// decomp: BATTLE.PRG func_800A1DE8 (src/BATTLE/BATTLE.PRG/38C1C.c:400)
std::optional<Transform3> LiveActorBoneViewTransform(int actor_id,
                                                     int selector) {
  constexpr const char* kOperation = "ActorBoneWorldTransform";
  return SelectedBoneViewTransform(FindLiveSkeleton(actor_id, kOperation),
                                   selector, kOperation);
}

// decomp: BATTLE.PRG func_800A4828 (src/BATTLE/BATTLE.PRG/3A1A0.c:1036)
void BuildLiveActorPoseAtMatrix(int actor_id, MATRIX* camera) {
  constexpr const char* kOperation = "BuildActorPoseAtMatrix";
  VS::Actors::ActorRecord* actor = LiveActorRecord(actor_id, kOperation);
  if (actor == nullptr || camera == nullptr) {
    WarnActorRefused(kOperation, "no actor record or camera matrix");
    return;
  }
  const char visible = actor->instance.is_visible;
  actor->instance.is_visible = 0;
  actor->frames_per_step = 1;
  Render::PrepareLiveActorCameraMatrices(camera);
  PrepareLiveActorRootTransform(actor);
  // A hidden actor's draw builds its bone matrices without drawing it.
  DrawLiveActorModel(*actor, *camera, 0);
  actor->instance.is_visible = visible;
}

// A snapshot read as the live queries read the tables: an id past the actor
// table is reported on each query, as LiveActorRecord reports it.
class SkeletonSnapshot::Reader {
 public:
  Reader(const SkeletonSnapshot& snapshot, const char* operation)
      : snapshot_(snapshot) {
    if (!snapshot.in_actor_table_) {
      VS::Core::Warnf("actors",
                      "%s refused: actor id %d is outside the actor table",
                      operation, snapshot.actor_id_);
    }
  }

  [[nodiscard]] bool Present() const {
    return snapshot_.owner_ != Owner::kNone;
  }
  [[nodiscard]] bool IsActor() const {
    return snapshot_.owner_ == Owner::kActor;
  }
  [[nodiscard]] std::size_t BoneCount() const { return snapshot_.bone_count_; }
  [[nodiscard]] CapturedBoneTable Bones() const {
    return CapturedBoneTable(snapshot_.bones_);
  }
  [[nodiscard]] std::span<const Transform3> Matrices() const {
    return snapshot_.matrices_;
  }
  [[nodiscard]] const Transform3& Camera() const { return snapshot_.camera_; }
  [[nodiscard]] const Transform3& Root() const { return snapshot_.root_; }

  [[nodiscard]] std::optional<CapturedWeapon> FirstWeapon(
      const char* operation) const {
    if (!snapshot_.has_weapon_slot_) {
      WarnNoWeaponSlot(snapshot_.actor_id_, operation);
      return std::nullopt;
    }
    if (!snapshot_.weapon_) return std::nullopt;
    return CapturedWeapon{.matrices = snapshot_.weapon_->matrices,
                          .bones = snapshot_.weapon_->bones};
  }

 private:
  const SkeletonSnapshot& snapshot_;
};

SkeletonSnapshot SkeletonSnapshot::CaptureLive(int actor_id) {
  SkeletonSnapshot snapshot;
  snapshot.actor_id_ = actor_id;
  snapshot.in_actor_table_ = IsActorTableId(actor_id);
  LiveSkeleton skeleton{
      .actor_id = actor_id, .actor = nullptr, .gimmick = nullptr};
  if (snapshot.in_actor_table_) {
    skeleton.actor = LiveActorRecord(actor_id, "CaptureSkeleton");
  }
  if (skeleton.actor == nullptr) {
    skeleton.gimmick = VS::Field::FindGimmickForActorSlot(actor_id);
  }
  if (!skeleton.Present()) return snapshot;
  snapshot.owner_ = skeleton.IsActor() ? Owner::kActor : Owner::kGimmick;
  snapshot.bone_count_ = skeleton.BoneCount();
  for (const MATRIX& matrix : skeleton.Matrices()) {
    snapshot.matrices_.push_back(TransformOf(matrix));
  }
  // The label search reads the counted bones and the length reads go no
  // further than the bone matrices.
  snapshot.bones_ =
      CaptureBones(skeleton.Bones(),
                   std::max(snapshot.bone_count_, snapshot.matrices_.size()));
  snapshot.camera_ = LiveSkeleton::Camera();
  if (!skeleton.IsActor()) return snapshot;
  snapshot.root_ = skeleton.Root();
  snapshot.has_weapon_slot_ = HasWeaponSlot(actor_id);
  if (!snapshot.has_weapon_slot_) return snapshot;
  const VS::Actors::WeaponModel* model = SlotFirstWeapon(actor_id);
  if (model == nullptr) return snapshot;
  const LiveWeapon weapon{.model = model};
  Weapon& captured = snapshot.weapon_.emplace();
  for (const MATRIX& matrix : weapon.Matrices()) {
    captured.matrices.push_back(TransformOf(matrix));
  }
  captured.bones = CaptureBones(weapon.Bones(), captured.matrices.size());
  return snapshot;
}

std::optional<std::size_t> SkeletonSnapshot::FindBoneTag(
    int tag, BoneTagKind kind) const {
  constexpr const char* kOperation = "FindActorBoneTag";
  const Reader skeleton(*this, kOperation);
  if (!skeleton.Present()) return std::nullopt;
  return SearchBoneTag(skeleton, tag, kind, kOperation);
}

std::optional<Vec3> SkeletonSnapshot::BoneEndpointPosition(
    int selector, BoneEndpoint endpoint) const {
  constexpr const char* kOperation = "ActorBoneEndpointPosition";
  return SelectedBoneEndpoint(Reader(*this, kOperation), selector, endpoint,
                              kOperation);
}

std::optional<Vec3> SkeletonSnapshot::LowGroupBonePosition(
    int limb, BoneEndpoint endpoint) const {
  const std::optional<std::size_t> bone =
      FindBoneTag(limb, BoneTagKind::kLowLimb);
  if (!bone) return std::nullopt;
  return BoneEndpointPosition(static_cast<int>(*bone), endpoint);
}
}  // namespace VS::Actors
