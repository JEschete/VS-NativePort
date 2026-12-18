#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "Actors/Skeleton.hpp"
#include "Core/Math/Matrix.hpp"
#include "Core/Math/Records.hpp"

namespace VS::Actors {
struct ActorRecord;
}

// Bindings from the actor records, the field gimmicks that share their ids
// and the weapon models to the typed skeleton queries (Skeleton.cpp), in the
// original argument order for the generated callers (tools/port/copy_fixups.py
// OWNED_CALL_BINDINGS). An id names the actor in its slot, else the gimmick
// in that slot. Selectors past the bone matrices, bones past the loaded bone
// table, weapon slots past the weapon table and null outputs are reported on
// the "actors" channel and refused with kSkeletonNoOwner; the originals read
// past them. The bone queries compute without the GTE and leave the model
// workspace alone; only the projections use the GTE.
namespace VS::Actors {
// func_8009E228: the pitch from the actor towards `target`; 0 for no target.
int LiveActorPitchToPoint(const VS::Actors::ActorRecord* actor,
                          const VS::Core::Math::SVECTOR* target);
// func_8009FC60: starts head tracking towards `target`; a null `aim` looks
// along the actor's look angles and kHeadTrackingUsesRadiusStep picks the
// actor's default turn step. kSkeletonNoOwner for no actor and
// kSkeletonNoHeadBone for a model without the head's auxiliary tag.
int SetLiveActorHeadTracking(int actor_id, int target,
                             const VS::Core::Math::SVECTOR* aim, int step);
// func_8009FD38: the actor's default head turn step.
void ResetLiveActorHeadTrackingSpeed(VS::Actors::ActorRecord* actor);

// func_800A1178: the stored matrix and length of the bone with `tag`.
int LiveActorTaggedBoneMatrix(int actor_id, int tag,
                              VS::Core::Math::MATRIX* matrix_out,
                              std::uint32_t* length_out);
// func_800A11D8: the stored matrix and length of `bone`; nothing for an empty
// slot.
void LiveActorBoneMatrix(int actor_id, int bone,
                         VS::Core::Math::MATRIX* matrix_out,
                         std::uint32_t* length_out);

// func_800A1280: the screen position of the bone with `tag`. The target-point
// selector projects the target point to vx, vy (screen) and vz (depth);
// another tag packs the screen word and depth word of the bone endpoint into
// the record's two words. An actor taking a reaction has no target point.
int ProjectLiveActorTaggedBone(int actor_id, int tag,
                               VS::Core::Math::SVECTOR* screen_out,
                               int endpoint);
// func_800A13EC: the packed screen word and depth of a bone endpoint.
int ProjectLiveActorBone(int actor_id, int bone, int* screen_out, int endpoint);

// func_800A152C: the first bone whose label of `kind` matches `tag`, or
// kSkeletonTagNotFound.
int FindLiveActorBoneTag(int actor_id, int tag, int kind);
[[nodiscard]] int FindLiveActorBodyPartBone(int actor_id, int part);
[[nodiscard]] int FindLiveActorTargetPartBone(int actor_id, int part);
[[nodiscard]] int LiveActorBodyPartPaletteGroup(int actor_id, int part);
// func_800A1648: the bone's label of `kind`, or kSkeletonNoLimbGroup for a
// bone outside every limb group.
int LiveActorBoneTag(int actor_id, int bone, int kind);

// func_800A1720: LiveActorBoneWorldMatrix; the ground-anchor selector reads
// bone 0 lowered to the actor's ground height.
int LiveActorAnchorMatrix(int actor_id, int selector,
                          VS::Core::Math::MATRIX* matrix_out, int* length_out);
// func_800A17BC: the camera-relative transform of the selected bone and its
// length (0 for the root selector).
int LiveActorBoneWorldMatrix(int actor_id, int selector,
                             VS::Core::Math::MATRIX* matrix_out,
                             int* length_out);

// func_800A190C: the camera-relative endpoint of the bone with `tag`, or the
// target, ground or anchor point for those selectors.
int LiveActorTaggedBonePosition(int actor_id, int tag,
                                VS::Core::Math::SVECTOR* position_out,
                                int endpoint);
// func_800A1AF8: the camera-relative endpoint of `bone`.
int LiveActorBonePosition(int actor_id, int bone,
                          VS::Core::Math::SVECTOR* position_out, int endpoint);
// func_800A1B28 and func_800A1B9C: the endpoint of the first bone of a limb
// group, by the high or low limb nibble.
int LiveActorHighGroupBonePosition(int actor_id, int limb,
                                   VS::Core::Math::SVECTOR* position_out,
                                   int endpoint);
int LiveActorLowGroupBonePosition(int actor_id, int limb,
                                  VS::Core::Math::SVECTOR* position_out,
                                  int endpoint);
// func_800A1C10: the camera-relative endpoint of the selected bone.
int LiveActorBoneEndpointPosition(int actor_id, int selector,
                                  VS::Core::Math::SVECTOR* position_out,
                                  int endpoint);
// func_800A1DE8: the selected bone's transform seen from the bone camera; the
// root selector gives the actor's root transform. None for an empty slot or a
// missing weapon.
[[nodiscard]] std::optional<Core::Math::Transform3> LiveActorBoneViewTransform(
    int actor_id, int selector);

// func_800A4828: builds the actor's pose from `camera` without drawing it.
void BuildLiveActorPoseAtMatrix(int actor_id, VS::Core::Math::MATRIX* camera);

// The bone geometry of one skeleton id copied at capture: its readable bones,
// bone transforms, root transform, first weapon and the bone camera. The
// queries answer as FindLiveActorBoneTag, LiveActorBoneEndpointPosition and
// LiveActorLowGroupBonePosition did at capture, with the same warnings, so a
// captured frame never reads the live actor, gimmick or weapon tables.
class SkeletonSnapshot {
 public:
  [[nodiscard]] static SkeletonSnapshot CaptureLive(int actor_id);

  [[nodiscard]] std::optional<std::size_t> FindBoneTag(int tag,
                                                       BoneTagKind kind) const;
  [[nodiscard]] std::optional<Core::Math::Vec3> BoneEndpointPosition(
      int selector, BoneEndpoint endpoint) const;
  [[nodiscard]] std::optional<Core::Math::Vec3> LowGroupBonePosition(
      int limb, BoneEndpoint endpoint) const;

 private:
  class Reader;
  enum class Owner : std::uint8_t { kNone, kActor, kGimmick };
  struct Weapon {
    std::vector<Core::Math::Transform3> matrices;
    std::vector<SkeletonBone> bones;
  };

  int actor_id_ = -1;
  bool in_actor_table_ = false;
  Owner owner_ = Owner::kNone;
  std::size_t bone_count_ = 0;
  // Bones are kept up to the larger of the bone count and the matrix count,
  // ending early where the loaded bone table does.
  std::vector<SkeletonBone> bones_;
  std::vector<Core::Math::Transform3> matrices_;
  Core::Math::Transform3 root_{};
  Core::Math::Transform3 camera_{};
  bool has_weapon_slot_ = false;
  std::optional<Weapon> weapon_;
};
}  // namespace VS::Actors
