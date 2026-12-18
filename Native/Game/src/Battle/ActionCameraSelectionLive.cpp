// Hand-maintained (tools/port/owned.csv).
#include "Battle/ActionCameraSelectionLive.hpp"

#include <bit>
#include <cstdlib>
#include <iterator>
#include <memory>
#include <vector>

#include "Actors/SkeletonLive.hpp"
#include "Battle/Action.hpp"
#include "Battle/ActionCameraSelection.hpp"
#include "Battle/ActionCategoryCatalogLive.hpp"
#include "Battle/ActionFlow.hpp"
#include "Battle/ActionPresentationLive.hpp"
#include "Battle/ActionPreviewLive.hpp"
#include "Battle/ActionTable.hpp"
#include "Battle/CombatActionLive.hpp"
#include "Battle/Sphere.hpp"
#include "Battle/SphereLifecycleLive.hpp"
#include "Battle/TargetingLive.hpp"
#include "Battle/TargetingState.hpp"
#include "Core/Diagnostics.hpp"
#include "Field/CameraLive.hpp"
#include "Field/CameraLiveState.hpp"
#include "Render/Camera.hpp"
#include "Render/CameraViewLive.hpp"

using VS::Core::Math::SVECTOR;
using VS::Core::Math::VECTOR;

using VS::Battle::ActionRequestRecord;
using VS::Battle::ActionState;

namespace VS::Battle {
namespace {
[[noreturn]] void Refuse() {
  VS::Core::Errorf(
      "battle",
      "Action camera/selection refused: missing used state, output "
      "or skeleton position, unmasked queue index outside 0..3, "
      "invalid cancel action, or negative wrapped root argument");
  std::abort();
}
void Require(bool valid) {
  if (!valid) Refuse();
}
ActionState& State() {
  Require(VS::Battle::actionState != nullptr);
  return *VS::Battle::actionState;
}
struct LiveQueue final : ActionCameraRequest {
  explicit LiveQueue(ActionRequestRecord& value) : record(value) {
    if (const auto* result =
            FindLiveCombatAction(LiveCombatActionForRequest(value))) {
      native = *result;
    }
  }
  ActionRequestRecord& record;
  std::optional<CombatActionResult> native;
  std::uint8_t PrimaryActor() const override {
    return native ? native->source.changes.target
                  : record.primary_target.target.target_actor;
  }
  ActionHit FirstTarget() const override {
    if (native) {
      return native->hits.empty() ? ActionHit{}
                                  : ProjectLiveCombatHit(native->hits.front());
    }
    return ReadLiveActionHit(record.targets[0]);
  }
  std::uint16_t Count() const override {
    return native ? static_cast<std::uint16_t>(native->hits.size())
                  : record.target_count;
  }
  ActionPoint Focus() const override {
    if (native) return native->intent.focus;
    return std::bit_cast<ActionPoint>(record.focus_position);
  }
};
class LiveCamera final : public ActionCameraWorld {
 public:
  ActionCameraRequest* Queued() override {
    auto& state = State();
    Require(state.queue_index < std::size(state.queue));
    auto& record = state.queue[state.queue_index];
    for (auto& owner : queues_) {
      if (&owner->record == &record) return owner.get();
    }
    return queues_.emplace_back(std::make_unique<LiveQueue>(record)).get();
  }
  int BoneTag(int actor, int limb) override {
    return Actors::FindLiveActorBodyPartBone(actor, limb);
  }
  bool BonePosition(int actor, int bone, ActionPoint& output) override {
    auto point = std::bit_cast<SVECTOR>(output);
    // Skeleton's negative result specifically means it produced no position.
    // Its successful result is zero, which the original caller ignored.
    const bool produced =
        Actors::LiveActorBonePosition(actor, bone, &point, 0) >= 0;
    if (produced) output = std::bit_cast<ActionPoint>(point);
    return produced;
  }
  void StepCamera(ActionPoint point) override {
    const auto live = std::bit_cast<SVECTOR>(point);
    constexpr int kTrackingSpeed = 40;
    Field::LiveStepCameraLookAtTowardTarget(&live, 1, kTrackingSpeed);
  }
  Core::Math::Vec3 TrackingDisplacement(ActionPoint point) override {
    const auto live = std::bit_cast<SVECTOR>(point);
    VECTOR step{}, displacement{};
    constexpr int kTrackingSpeed = 40;
    Field::LiveComputeCameraTrackingStep(&live, &step, &displacement, 1,
                                         kTrackingSpeed);
    VS::Core::Debugf("combat-flow", "tracking error=%ld,%ld,%ld",
                     displacement.vx, displacement.vy, displacement.vz);
    return Core::Math::VectorOf(displacement);
  }
  std::int32_t CameraMode() override {
    return VS::Field::sphericalCamera.motion.zoom_mode;
  }
  std::optional<std::int16_t> Zoom() override {
    auto& state = State();
    VS::Core::Debugf(
        "combat-flow",
        "camera mode=%d zoom=%d yaw=%d distance=%d action=%u targets=%u",
        CameraMode(), state.camera_zoom_state, YawDelta(), Distance(),
        static_cast<unsigned>(state.selection.action_id),
        static_cast<unsigned>(state.selection.target_count));
    return state.camera_zoom_state;
  }
  std::int32_t YawDelta() override {
    return VS::Field::sphericalCamera.motion.turn;
  }
  std::int32_t Distance() override {
    return VS::Field::sphericalCamera.values.distance;
  }
  void SetDistance(std::int32_t distance) override {
    VS::Field::sphericalCamera.values.distance = distance;
  }
  std::int32_t Projection() override { return VS::Render::projectionDistance; }
  void SetProjection(std::int32_t projection) override {
    VS::Render::projectionDistance = projection;
  }
  void ApplyProjection(std::int32_t projection) override {
    Render::SetLiveCameraProjectionDistance(projection);
  }
  void StartPresentation() override { StartLiveActionPresentation(); }

 private:
  std::vector<std::unique_ptr<LiveQueue>> queues_;
};
struct LiveSelection final : ActionSelectionState {
  explicit LiveSelection(ActionState& value) : state(value) {}
  ActionState& state;
  bool Selecting() const override { return state.is_player_action != 0; }
  std::uint8_t SourceActor() const override {
    return state.selection.primary_target.target.target_actor;
  }
  std::uint8_t Frames() const override {
    return static_cast<std::uint8_t>(state.selection_frames);
  }
  void SetFrames(std::uint8_t frames) override {
    state.selection_frames = static_cast<char>(frames);
  }
  std::uint8_t Preview() const override { return state.camera_preview; }
  std::uint8_t Selected() const override { return state.selected_preview; }
  void SetSelected(std::uint8_t selected) override {
    state.selected_preview = selected;
  }
  std::uint16_t ActionId() const override { return state.selection.action_id; }
  int UpdateMenu() override {
    return LiveUpdateTargetSelectionMenu(&state.camera_preview);
  }
  int UpdateArea() override {
    return LiveUpdateSphereTargetPosition(&state.area_center);
  }
};
class LiveSelectionWorld final : public ActionSelectionWorld {
 public:
  ActionSelectionState* Current() override {
    auto& state = State();
    for (auto& owner : states_) {
      if (&owner->state == &state) return owner.get();
    }
    return states_.emplace_back(std::make_unique<LiveSelection>(state)).get();
  }
  void Commit(int mode) override { CommitLiveSelectedAction(mode); }
  void FilterArea() override { LiveFilterAreaActionTargets(); }
  std::optional<bool> NeedsTargeting(std::uint16_t action) override {
    Require(action < std::size(VS::Battle::actionDefinitions));
    const auto category = VS::Battle::actionDefinitions[action].category;
    return RequireLiveActionCategory(category).needs_target_selection;
  }
  void InitializeTargeting(std::uint16_t action) override {
    LiveInitializeActionTargeting(action);
  }
  void ClearSphereTargets() override { ClearSphereTargetsEntry(); }
  void ClearPrimaryVolume() override { ClearPrimarySphereVolumeEntry(); }
  void ClearSecondaryVolume() override { ClearSecondarySphereVolumeEntry(); }
  void FreeSphere() override { FreeSphereEntry(); }
  void ReturnToMenu() override { LiveReturnToBattleActionMenu(); }

 private:
  std::vector<std::unique_ptr<LiveSelection>> states_;
};
}  // namespace

// decomp: func_80077F14 (src/BATTLE/BATTLE.PRG/146C.c:6668)
void LiveActionTargetLimbPosition(int actor, int limb, SVECTOR* output) {
  Require(output != nullptr);
  ActionPoint point{};
  LiveCamera world;
  Require(ActionTargetLimbPosition(actor, limb, point, world));
  output->vx = point.x;
  output->vy = point.y;
  output->vz = point.z;
}
// decomp: func_80077F70 (src/BATTLE/BATTLE.PRG/146C.c:6680)
int LiveActionTargetDistance() {
  LiveCamera world;
  const auto distance = ActionTargetDistance(world);
  if (!distance) Refuse();
  return distance.value();
}
// decomp: func_800780A8 (src/BATTLE/BATTLE.PRG/146C.c:6710)
void LiveActionCameraMidpoint(SVECTOR* output) {
  Require(output != nullptr);
  ActionPoint point{};
  LiveCamera world;
  Require(ActionCameraMidpoint(point, world));
  output->vx = point.x;
  output->vz = point.z;
  output->vy = point.y;
}
// decomp: func_8007820C (src/BATTLE/BATTLE.PRG/146C.c:6733)
void LiveStepCameraTowardActionMidpoint(int execute) {
  LiveCamera world;
  Require(StepCameraTowardActionMidpoint(execute, world));
}
// decomp: func_80078248 (src/BATTLE/BATTLE.PRG/146C.c:6743)
void LiveUpdateInitialTargetSelection() {
  LiveSelectionWorld world;
  Require(UpdateInitialTargetSelection(world));
}
// decomp: func_800782E4 (src/BATTLE/BATTLE.PRG/146C.c:6759)
void LiveUpdateActionAreaSelection() {
  LiveSelectionWorld world;
  Require(UpdateActionAreaSelection(world));
}
// decomp: func_80078364 (src/BATTLE/BATTLE.PRG/146C.c:6774)
void LiveUpdateFinalTargetSelection() {
  LiveSelectionWorld world;
  Require(UpdateFinalTargetSelection(world));
}
// decomp: handleCombatCameraZoom (src/BATTLE/BATTLE.PRG/146C.c:6805; was
// _handleCombatCameraZoom)
void LiveUpdateActionCameraZoom() {
  LiveCamera world;
  const int mode = world.CameraMode();
  if (mode != 1 && mode != kAlternateActionCameraMode) {
    VS::Core::Debugf("combat-flow",
                     "camera mode=%d yaw=%d distance=%d (inactive)", mode,
                     world.YawDelta(), world.Distance());
  }
  Require(UpdateActionCameraZoom(world));
}
}  // namespace VS::Battle
