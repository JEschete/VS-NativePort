// Hand-maintained (tools/port/owned.csv).
#include "Field/CameraLive.hpp"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <type_traits>

#include "Actors/ActorMotionLive.hpp"
#include "Actors/ActorMovementLive.hpp"
#include "Actors/ActorStateLive.hpp"
#include "Actors/AnimationControlLive.hpp"
#include "Actors/Location.hpp"
#include "Battle/Action.hpp"
#include "Battle/ActionFlow.hpp"
#include "Battle/Feedback.hpp"
#include "Battle/Hud.hpp"
#include "Battle/HudOrchestrationLive.hpp"
#include "Battle/HudStateLive.hpp"
#include "Battle/Sphere.hpp"
#include "Battle/SphereLifecycleLive.hpp"
#include "Battle/TargetPages.hpp"
#include "Battle/TargetingState.hpp"
#include "Content/RoomNavigation.hpp"
#include "Core/Log.hpp"
#include "Core/Math/MatrixLive.hpp"
#include "Core/Math/Projection.hpp"
#include "Core/Math/Records.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Field/CameraLiveState.hpp"
#include "Field/CollisionMapLive.hpp"
#include "Field/GameModeLive.hpp"
#include "Field/GameModeLiveState.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/Interactions.hpp"
#include "Field/MapLive.hpp"
#include "Field/PlatformPlacementLive.hpp"
#include "Field/RoomLoadingLiveState.hpp"
#include "Field/RoomRenderingLive.hpp"
#include "Field/TransitionsLiveState.hpp"
#include "Field/Zone.hpp"
#include "Input/ControllerLive.hpp"
#include "Legacy/Psx.hpp"
#include "Render/Camera.hpp"
#include "Render/CameraViewLive.hpp"
#include "Render/FrameProjection.hpp"
#include "Render/Render.hpp"

using VS::Core::Math::SVECTOR;
using VS::Core::Math::VECTOR;

using VS::Battle::ActionState;

// decomp: _firstPersonViewEnabled (_firstPersonViewEnabled@BATTLE/BATTLE.PRG)
int VS::Field::isFirstPersonViewEnabled;
// decomp: vs_battle_cameraTransition
// (vs_battle_cameraTransition@BATTLE/BATTLE.PRG)
VS::Field::CameraTransitionRecord* VS::Field::cameraTransition;
// decomp: D_800F19C8 (D_800F19C8@BATTLE/BATTLE.PRG)
int VS::Field::roomGeometryDrawMode;
// decomp: vs_battle_cameraCurrentSpherical
// (vs_battle_cameraCurrentSpherical@BATTLE/BATTLE.PRG)
VS::Field::SphericalCamera VS::Field::sphericalCamera;

namespace {
// The original's layouts (146C.h:738-823 and scratch.h:10).
constexpr std::size_t kSphericalValuesBytes = 0x10;
constexpr std::size_t kSphericalCameraBytes = 0x2C;
constexpr std::size_t kSphericalDeltaAt = 0x10;
constexpr std::size_t kSphericalSpeedAt = 0x28;
constexpr std::size_t kViewCameraBytes = 0x34;
constexpr std::size_t kViewCameraFarClipAt = 0x30;
constexpr std::size_t kTransitionBytes = 0xF8;
constexpr std::size_t kTransitionFromSphericalAt = 0x34;
constexpr std::size_t kTransitionToSphericalAt = 0x6C;
constexpr std::size_t kTransitionTargetPositionAt = 0xA4;
constexpr std::size_t kTransitionFramesAt = 0xF4;
}  // namespace

static_assert(sizeof(VS::Field::OrbitAngles) == kSphericalValuesBytes);
static_assert(sizeof(VS::Field::OrbitMotion) == kSphericalValuesBytes);
static_assert(sizeof(VS::Field::SphericalCamera) == kSphericalCameraBytes);
static_assert(offsetof(VS::Field::SphericalCamera, motion) ==
              kSphericalDeltaAt);
static_assert(offsetof(VS::Field::SphericalCamera, tracking_speed) ==
              kSphericalSpeedAt);
static_assert(std::is_trivially_copyable_v<VS::Field::SphericalCamera>);
static_assert(sizeof(VS::Render::Camera) == kViewCameraBytes);
static_assert(offsetof(VS::Render::Camera, far_clip) == kViewCameraFarClipAt);
static_assert(sizeof(VS::Field::CameraTransitionRecord) == kTransitionBytes);
static_assert(offsetof(VS::Field::CameraTransitionRecord, from_spherical) ==
              kTransitionFromSphericalAt);
static_assert(offsetof(VS::Field::CameraTransitionRecord, to_spherical) ==
              kTransitionToSphericalAt);
static_assert(offsetof(VS::Field::CameraTransitionRecord, target_position) ==
              kTransitionTargetPositionAt);
static_assert(offsetof(VS::Field::CameraTransitionRecord, transition_frames) ==
              kTransitionFramesAt);

namespace VS::Field {
namespace {
CameraControls playerCamera;
std::optional<int> playerZoom;

bool OrbitAvailable() {
  return screenTransitionStep == 0 && cameraTransition == nullptr;
}

bool ModernOrbitActive() {
  return controlMode == static_cast<unsigned>(FieldControlMode::kExploration) &&
         OrbitAvailable();
}

bool PlayerTargeting() {
  return controlMode == kControlModeAction && Battle::actionState &&
         Battle::actionState->is_player_action != 0 &&
         Battle::actionFlowMode >= kFlowChooseDirectTarget &&
         Battle::actionFlowMode <= kFlowChooseAreaTarget;
}

OrbitInput StickOrbitInput() {
  const auto stick = Input::LiveSticks().right;
  const auto buttons = Input::LivePadButtons();
  const int zoom = static_cast<int>((buttons & Input::L3) != 0) -
                   static_cast<int>((buttons & Input::R3) != 0);
  return {Input::MapStickDeadZone(stick.x), Input::MapStickDeadZone(stick.y),
          zoom};
}

namespace Math = VS::Core::Math;

constexpr std::string_view kChannel = "field.camera";
// VS::Battle::ActionState::cameraPreview when no preview is framed.
constexpr std::uint8_t kNoCameraPreview = 0xFF;

std::uint64_t refusedCalls = 0;

// True on the 1st, 2nd, 4th, 8th... occurrence, to keep repeated
// diagnostics readable.
[[nodiscard]] bool ShouldReport(std::uint64_t& count) {
  return std::has_single_bit(++count);
}

void RefuseNull(std::string_view entry) {
  if (ShouldReport(refusedCalls)) {
    VS::Core::LogWarn(kChannel,
                      "{} was given a null record; the call is refused", entry);
  }
}

[[nodiscard]] VS::Render::FrameScratch& Scratch() {
  return VS::Render::FrameScratchpad();
}

[[nodiscard]] Actors::MotionVector MotionOf(const SVECTOR& vector) {
  return {.x = vector.vx, .y = vector.vy, .z = vector.vz, .w = 0};
}

[[nodiscard]] ViewCamera ViewCameraOf(const VS::Render::Camera& camera) {
  return {.position = Math::VectorOf(camera.position),
          .look_at = Math::VectorOf(camera.look_at),
          .angles = Math::VectorOf(camera.angles),
          .far_clip = camera.far_clip};
}

void StoreViewCamera(VS::Render::Camera& record, const ViewCamera& camera) {
  Math::StoreVector(record.position, camera.position);
  Math::StoreVector(record.look_at, camera.look_at);
  Math::StoreVector(record.angles, camera.angles);
  record.far_clip = camera.far_clip;
}

[[nodiscard]] FirstPersonTransition TransitionOf(
    const CameraTransitionRecord& record) {
  return {.from_camera = ViewCameraOf(record.from_camera_state),
          .from_spherical = record.from_spherical,
          .from_near_clip = record.from_near_clip,
          .from_projection_distance = record.from_projection_distance,
          .from_far_clip = record.from_far_clip,
          .to_spherical = record.to_spherical,
          .to_near_clip = record.to_near_clip,
          .to_projection_distance = record.to_projection_distance,
          .to_far_clip = record.to_far_clip,
          .target_position = Math::VectorOf(record.target_position),
          .target_look_at = Math::VectorOf(record.target_look_at),
          .direction = Math::VectorOf(record.direction),
          .look_at_step = Math::VectorOf(record.look_at_step),
          .far_clip_step = record.far_clip_step,
          .near_clip_step = record.near_clip_step,
          .projection_distance_step = record.projection_distance_step,
          .speed = record.transition_speed,
          .frames = record.transition_frames};
}

void StoreTransition(CameraTransitionRecord& record,
                     const FirstPersonTransition& transition) {
  StoreViewCamera(record.from_camera_state, transition.from_camera);
  record.from_spherical = transition.from_spherical;
  record.from_near_clip = transition.from_near_clip;
  record.from_projection_distance = transition.from_projection_distance;
  record.from_far_clip = transition.from_far_clip;
  record.to_spherical = transition.to_spherical;
  record.to_near_clip = transition.to_near_clip;
  record.to_projection_distance = transition.to_projection_distance;
  record.to_far_clip = transition.to_far_clip;
  Math::StoreVector(record.target_position, transition.target_position);
  Math::StoreVector(record.target_look_at, transition.target_look_at);
  Math::StoreVector(record.direction, transition.direction);
  Math::StoreVector(record.look_at_step, transition.look_at_step);
  record.far_clip_step = transition.far_clip_step;
  record.near_clip_step = transition.near_clip_step;
  record.projection_distance_step = transition.projection_distance_step;
  record.transition_speed = transition.speed;
  record.transition_frames = transition.frames;
}

// Runs a rule over the loaded globals and stores them back before returning
// its result.
template <typename Rule>
auto RunLive(Rule rule) {
  FieldCameraState state = LoadLiveFieldCameraState();
  LiveCameraHost host(state);
  if constexpr (std::is_void_v<decltype(rule(host, state))>) {
    rule(host, state);
    StoreLiveFieldCameraState(state);
  } else {
    auto result = rule(host, state);
    StoreLiveFieldCameraState(state);
    return result;
  }
}
}  // namespace

FieldCameraState LoadLiveFieldCameraState() {
  const VS::Render::FrameScratch& scratch = Scratch();
  FieldCameraState state{.camera = ViewCameraOf(scratch.camera),
                         .spherical = sphericalCamera,
                         .transition = std::nullopt,
                         .first_person_view_enabled = isFirstPersonViewEnabled,
                         .geometry_draw_mode = roomGeometryDrawMode,
                         .view_facing_word = scratch.first_person_view_facing};
  if (cameraTransition != nullptr) {
    state.transition = TransitionOf(*cameraTransition);
  }
  return state;
}

void StoreLiveFieldCameraState(const FieldCameraState& state) {
  VS::Render::FrameScratch& scratch = Scratch();
  StoreViewCamera(scratch.camera, state.camera);
  sphericalCamera = state.spherical;
  if (state.transition && cameraTransition != nullptr) {
    StoreTransition(*cameraTransition, *state.transition);
  }
  isFirstPersonViewEnabled = state.first_person_view_enabled;
  roomGeometryDrawMode = state.geometry_draw_mode;
  scratch.first_person_view_facing = state.view_facing_word;
}

template <typename Call>
void LiveCameraHost::Escape(Call call) {
  StoreLiveFieldCameraState(state_);
  call();
  state_ = LoadLiveFieldCameraState();
}

std::optional<Actors::ActorPlacementView> LiveCameraHost::ActorPlacement(
    int actor_id) {
  return Actors::LiveActorPlacementView(actor_id);
}

void LiveCameraHost::UpdateRoomActorMovement() {
  Escape([] { Actors::UpdateLiveRoomActorMovement(); });
}

void LiveCameraHost::TurnActorTo(int actor_id, std::int32_t yaw) {
  Escape([actor_id, yaw] {
    Actors::TurnLiveActorToOverTime(actor_id, static_cast<std::uint16_t>(yaw),
                                    0);
  });
}

std::uint32_t LiveCameraHost::ActorStateFlags(int actor_id) {
  return Actors::LiveActorStateFlags(actor_id);
}

void LiveCameraHost::SetActorDisplayFlags(int actor_id, std::uint32_t flags) {
  Escape([actor_id, flags] {
    Actors::SetLiveActorDisplayFlags(actor_id, static_cast<int>(flags));
  });
}

void LiveCameraHost::RestoreActorIdlePose(int actor_id) {
  Escape([actor_id] { Actors::RestoreLiveActorIdlePose(actor_id); });
}

void LiveCameraHost::SetActorTransitionMode(int mode) {
  Escape([mode] { Actors::SetLiveActorTransitionMode(mode); });
}

bool LiveCameraHost::IsInteractionPaused() { return isInteractionPaused != 0; }

CameraBounds LiveCameraHost::ZoneBounds() {
  const auto& bounds = zoneContext.bounds;
  return {.min_x = bounds.min_x,
          .min_z = bounds.min_z,
          .max_x = bounds.max_x,
          .max_z = bounds.max_z};
}

std::optional<bool> LiveCameraHost::CellOccludesView(int tile_x, int tile_z,
                                                     int layer) {
  const VS::Content::RoomTileCell* const cell =
      LiveCollisionCellAt(static_cast<unsigned int>(tile_x),
                          static_cast<unsigned int>(tile_z), layer);
  if (cell == nullptr) return std::nullopt;
  return cell->occludes_view;
}

void LiveCameraHost::ApplyGeometryOcclusion(int tile_x, int tile_z, int layer,
                                            bool far_camera) {
  Escape([tile_x, tile_z, layer, far_camera] {
    static_cast<void>(VS::Field::LiveApplyCameraGeometryOcclusion(
        tile_x, tile_z, layer, far_camera ? 1 : 0));
  });
}

void LiveCameraHost::ClearGeometryOcclusion() {
  Escape([] { VS::Field::LiveClearGeometryOcclusion(); });
}

void LiveCameraHost::SetMinimapVisible(bool visible) {
  Escape(
      [visible] { static_cast<void>(SetLiveMinimapVisible(visible ? 1 : 0)); });
}

void LiveCameraHost::SetMovingPlatformsPaused(bool paused) {
  Escape([paused] { SetMovingPlatformsPausedEntry(paused ? 1 : 0); });
}

void LiveCameraHost::EnterFieldExploration() {
  Escape([] { LiveEnterFieldExplorationMode(); });
}

std::uint32_t LiveCameraHost::ControlMode() { return controlMode; }

void LiveCameraHost::SetControlMode(std::uint32_t mode) { controlMode = mode; }

std::uint32_t LiveCameraHost::ActionFlowMode() {
  return VS::Battle::actionFlowMode;
}

void LiveCameraHost::SetActionFlowMode(std::uint32_t mode) {
  VS::Battle::actionFlowMode = mode;
}

bool LiveCameraHost::TargetPagesUseShoulders() {
  return VS::Battle::TargetPagesUseShoulders() != 0;
}

int LiveCameraHost::SphereInteractionMode() {
  return VS::Battle::SphereInteractionModeEntry();
}

// The core reports a missing action itself.
std::optional<ActionCameraTargets> LiveCameraHost::ActionTargets() {
  const ActionState* const action = VS::Battle::actionState;
  if (action == nullptr) return std::nullopt;
  ActionCameraTargets targets{.preview = std::nullopt,
                              .area_center = MotionOf(action->area_center)};
  // previews has 255 entries, so every preview index but 0xFF is in range.
  if (action->camera_preview != kNoCameraPreview &&
      action->preview_count != 0) {
    targets.preview =
        MotionOf(action->previews[action->camera_preview].position);
  }
  return targets;
}

void LiveCameraHost::SetPreferredActionCameraDistance(std::int32_t distance) {
  if (VS::Battle::actionState == nullptr) {
    if (ShouldReport(refusedCalls)) {
      VS::Core::LogWarn(
          kChannel, "no battle action to keep the preferred camera distance {}",
          distance);
    }
    return;
  }
  VS::Battle::actionState->preferred_camera_distance =
      static_cast<std::int16_t>(distance);
}

void LiveCameraHost::SetHudHidden(bool hidden) {
  Escape([hidden] { VS::Battle::SetLiveHudHidden(hidden ? 1 : 0); });
}

void LiveCameraHost::SetActorMarkersHidden(bool hidden) {
  Escape([hidden] { VS::Battle::SetLiveActorMarkersHidden(hidden ? 1 : 0); });
}

std::uint32_t LiveCameraHost::HeldButtons() {
  return VS::Input::LiveButtons().previous;
}

std::uint32_t LiveCameraHost::PressedButtons() {
  const auto pressed = VS::Input::LiveButtons().pressed;
  return playerCamera.modern ? pressed & ~kPadRightStickButton : pressed;
}

std::optional<StickPosition> LiveCameraHost::AnalogRightStick() {
  const auto port = VS::Input::LivePorts().front();
  if (port.kind != VS::Input::ControllerKind::kAnalogPad) {
    return std::nullopt;
  }
  if (playerCamera.modern) {
    return StickPosition{port.right_stick.x, port.right_stick.y};
  }
  // The original camera route consumes the physical left stick.
  return StickPosition{.x = port.left_stick.x, .y = port.left_stick.y};
}

std::int32_t LiveCameraHost::ProjectToScreen(
    const Actors::MotionVector& point) {
  return Math::ProjectVertex(Math::TransformOf(Scratch().view_matrix),
                             VS::Render::LiveFrameProjection(),
                             {.x = point.x, .y = point.y, .z = point.z})
      .PackedScreen();
}

std::int32_t LiveCameraHost::NearClip() { return VS::Render::nearClip; }

std::int32_t LiveCameraHost::ProjectionDistance() {
  return VS::Render::projectionDistance;
}

void LiveCameraHost::SetNearClip(std::int32_t near_clip) {
  Escape([near_clip] { Render::SetLiveCameraNearClip(near_clip); });
}

void LiveCameraHost::SetProjectionDistance(std::int32_t distance) {
  Escape([distance] { Render::SetLiveCameraProjectionDistance(distance); });
}

std::optional<FirstPersonTransition> LiveCameraHost::AllocateTransition() {
  auto* const record = static_cast<CameraTransitionRecord*>(
      Core::Memory::AllocateLiveFromHighEnd(sizeof(CameraTransitionRecord)));
  if (record == nullptr) return std::nullopt;
  cameraTransition = record;
  return TransitionOf(*record);
}

void LiveCameraHost::FreeTransition() {
  if (cameraTransition != nullptr) {
    Core::Memory::FreeLiveFromHighEnd(cameraTransition);
    cameraTransition = nullptr;
  }
}

void LiveUpdateCameraFacingState() {
  RunLive([](CameraHost&, FieldCameraState& state) {
    UpdateCameraFacingState(state);
  });
}

int LiveAddCameraStepWithFallback(int base, int step, int remaining) {
  return AddCameraStepWithFallback(base, step, remaining);
}

int LiveAddClampedCameraStep(int base, int step, int remaining) {
  return AddClampedCameraStep(base, step, remaining);
}

void LiveClampCameraLookAtToZone(const VECTOR* in_position,
                                 VECTOR* out_position) {
  if (in_position == nullptr || out_position == nullptr) {
    RefuseNull("ClampCameraLookAtToZone");
    return;
  }
  const CameraVector position = Math::VectorOf(*in_position);
  const CameraVector clamped =
      RunLive([&position](CameraHost& host, FieldCameraState& state) {
        return ClampCameraLookAtToZone(host, state, position);
      });
  Math::StoreVector(*out_position, clamped);
}

int LiveComputeCameraTrackingStep(const SVECTOR* target_position,
                                  VECTOR* out_step, VECTOR* out_displacement,
                                  int clamp_to_zone, int max_speed) {
  if (target_position == nullptr || out_step == nullptr ||
      out_displacement == nullptr) {
    RefuseNull("ComputeCameraTrackingStep");
    return 0;
  }
  const Actors::MotionVector target = MotionOf(*target_position);
  const CameraTrackingStep step =
      RunLive([&target, clamp_to_zone, max_speed](CameraHost& host,
                                                  FieldCameraState& state) {
        return ComputeCameraTrackingStep(host, state, target,
                                         clamp_to_zone != 0, max_speed);
      });
  Math::StoreVector(*out_displacement, step.displacement);
  Math::StoreVector(*out_step, step.step);
  return step.not_centered ? 1 : 0;
}

int LiveStepCameraLookAtTowardTarget(const SVECTOR* target_position,
                                     int clamp_to_zone, int max_speed) {
  if (target_position == nullptr) {
    RefuseNull("StepCameraLookAtTowardTarget");
    return 0;
  }
  const Actors::MotionVector target = MotionOf(*target_position);
  return RunLive([&target, clamp_to_zone, max_speed](CameraHost& host,
                                                     FieldCameraState& state) {
    return StepCameraLookAtTowardTarget(host, state, target, clamp_to_zone != 0,
                                        max_speed);
  });
}

void LiveTrackCameraLookAtWithinDeadZone(const VECTOR* target_position) {
  if (target_position == nullptr) {
    RefuseNull("TrackCameraLookAtWithinDeadZone");
    return;
  }
  const CameraVector target = Math::VectorOf(*target_position);
  RunLive([&target](CameraHost& host, FieldCameraState& state) {
    TrackCameraLookAtWithinDeadZone(host, state, target);
  });
}

CameraControls& LiveCameraControls() { return playerCamera; }
void ResetModernZoom() { playerZoom.reset(); }

void ApplyLiveActionProjection(int distance) {
  // Action and recovery advance on the original projection ramp. A custom
  // orbit keeps its field of view without shortening either sequence.
  if (playerZoom) {
    Render::projectionDistance = distance;
  } else {
    Render::SetLiveCameraProjectionDistance(distance);
  }
}

std::optional<Render::CameraPose> LiveOrbitView() {
  if (!playerZoom || cameraTransition) return std::nullopt;
  // Action tracking owns the look-at point, not the player's lens distance.
  // Committed actions carry the selected distance without accepting input.
  const auto mode = static_cast<FieldControlMode>(controlMode);
  if (mode == FieldControlMode::kNone || mode == FieldControlMode::kCutscene ||
      mode == FieldControlMode::kFirstPersonView) {
    return std::nullopt;
  }
  const auto camera = ViewCameraOf(Scratch().camera);
  auto target = camera.look_at;
  auto angles = sphericalCamera.values;
  angles.distance = *playerZoom;
  // Translate the rendered rig, not the saved orbit or action target.
  constexpr int kBlendStart = 1056, kSide = 72, kHeight = 153, kFixed = 4096;
  constexpr int kBlendRange = kBlendStart - kShoulderDistance;
  static_assert(kBlendRange > 0);
  // Chest and trap focus wait for the tracked point to reach screen centre.
  // Anchoring the view to Ashley would hide all movement of that point.
  if (angles.distance < kBlendStart &&
      mode != FieldControlMode::kChestInteraction &&
      mode != FieldControlMode::kTrapInteraction) {
    const int t = (kBlendStart - angles.distance) * kFixed / kBlendRange;
    const int weight = (t * t / kFixed) * (3 * kFixed - 2 * t) / kFixed;
    // The original zone clamp can put Ashley outside a close framing.
    if (const auto actor = Actors::LiveActorPlacementView(0)) {
      const auto blend = [weight](int from, int to) {
        return static_cast<int>((std::int64_t{from} * (kFixed - weight) +
                                 std::int64_t{to} * weight) /
                                kFixed);
      };
      const auto& p = actor->position;
      target.x =
          blend(target.x, p.x * kFixed - Math::Cosine(angles.yaw) * kSide);
      target.z = blend(target.z, p.z * kFixed + Math::Sine(angles.yaw) * kSide);
      target.y = blend(target.y, (p.y - kHeight) * kFixed);
    }
  }
  return Render::CameraPose{ComputeSphericalCameraPosition(target, angles),
                            target, camera.angles.z, camera.far_clip};
}

OrbitInput LiveOrbitInput() {
  auto axes = StickOrbitInput();
  const auto buttons = Input::LivePadButtons();
  constexpr int kFullTurn = 64;
  const int shoulders = static_cast<int>((buttons & Input::R1) != 0) -
                        static_cast<int>((buttons & Input::L1) != 0);
  axes.horizontal += shoulders * kFullTurn;
  return axes;
}

void LiveUpdateCameraOrbitInput() {
  RunLive([](CameraHost& host, FieldCameraState& state) {
    const auto mouse = Input::LiveMouse();
    const bool pointer = mouse.context == Input::MouseContext::kField &&
                         (mouse.yaw || mouse.pitch || mouse.zoom);
    if (ModernOrbitActive() && (playerCamera.modern || pointer) &&
        !host.TargetPagesUseShoulders()) {
      auto axes = playerCamera.modern ? LiveOrbitInput() : OrbitInput{};
      if (pointer) {
        constexpr int kMouseGain = 3, kWheelSteps = 4;
        axes.horizontal += mouse.yaw * kMouseGain;
        axes.vertical += mouse.pitch * kMouseGain;
        axes.zoom += mouse.zoom * kWheelSteps;
      }
      auto controls = playerCamera;
      controls.modern = true;
      UpdateModernOrbit(state.spherical, playerZoom, controls, axes);
      if ((host.PressedButtons() & kPadSelect) == 0 &&
          state.spherical.motion.turn == kNoTurn &&
          (state.spherical.motion.zoom_mode == kNearZoom ||
           state.spherical.motion.zoom_mode == kFarZoom)) {
        return;
      }
    }
    if (ModernOrbitActive() && (host.PressedButtons() & kPadSelect) != 0) {
      ResetModernZoom();
    }
    UpdateCameraOrbitInput(host, state);
  });
}

void LiveTrackActionCameraTarget(int tracked_actor_index) {
  RunLive([tracked_actor_index](CameraHost& host, FieldCameraState& state) {
    if (playerCamera.modern && OrbitAvailable() && PlayerTargeting()) {
      // The action camera still owns Select and the L1/R1 target pages.
      UpdateModernOrbit(state.spherical, playerZoom, playerCamera,
                        StickOrbitInput());
      if ((host.PressedButtons() & kPadSelect) != 0) ResetModernZoom();
    }
    TrackActionCameraTarget(host, state, tracked_actor_index);
  });
}

int LiveUpdateAshleyFollowCamera() {
  RunLive([](CameraHost& host, FieldCameraState& state) {
    UpdateAshleyFollowCamera(host, state);
  });
  return 0;
}

void LiveUpdateFirstPersonCamera() {
  RunLive([](CameraHost& host, FieldCameraState& state) {
    const auto mouse = Input::LiveMouse();
    if (mouse.context == Input::MouseContext::kLook) {
      constexpr int kLookGain = 2;
      auto& values = state.spherical.values;
      values.yaw = Math::WrappingAdd(values.yaw, kLookGain * mouse.yaw);
      values.pitch = Math::WrappingAdd(values.pitch, kLookGain * mouse.pitch);
    }
    UpdateFirstPersonCamera(host, state, playerCamera);
  });
}

void LiveStorePreferredActionCameraDistance() {
  RunLive([](CameraHost& host, FieldCameraState& state) {
    StorePreferredActionCameraDistance(host, state);
  });
}

void LiveComputeFirstPersonCameraTransition(const VECTOR* target_position) {
  if (target_position == nullptr) {
    RefuseNull("ComputeFirstPersonCameraTransition");
    return;
  }
  const CameraVector target = Math::VectorOf(*target_position);
  RunLive([&target](CameraHost& host, FieldCameraState& state) {
    ComputeFirstPersonCameraTransition(host, state, target);
  });
}

int LiveStepFirstPersonCameraTransition() {
  return RunLive([](CameraHost& host, FieldCameraState& state) {
    return StepFirstPersonCameraTransition(host, state);
  })
             ? 1
             : 0;
}

void LiveBeginFirstPersonView() {
  RunLive([](CameraHost& host, FieldCameraState& state) {
    BeginFirstPersonView(host, state);
  });
}

void LiveEndFirstPersonView() {
  RunLive([](CameraHost& host, FieldCameraState& state) {
    EndFirstPersonView(host, state);
  });
}

void LiveUpdateFirstPersonViewEntry() {
  RunLive([](CameraHost& host, FieldCameraState& state) {
    UpdateFirstPersonViewEntry(host, state);
  });
}

void LiveCheckFirstPersonViewExit() {
  RunLive([](CameraHost& host, FieldCameraState& state) {
    CheckFirstPersonViewExit(host, state);
  });
}

void LiveUpdateFirstPersonViewExit() {
  RunLive([](CameraHost& host, FieldCameraState& state) {
    UpdateFirstPersonViewExit(host, state);
  });
}

void LiveUpdateCameraTileConstraint(int actor_index,
                                    const VS::Actors::TileTarget* actor_tile) {
  if (actor_tile == nullptr) {
    RefuseNull("UpdateCameraTileConstraint");
    return;
  }
  const Actors::PackedTile tile{
      .x = static_cast<std::uint8_t>(actor_tile->tile_x),
      .layer = static_cast<std::uint8_t>(actor_tile->tile_layer),
      .z = static_cast<std::uint8_t>(actor_tile->tile_z),
      .spare = static_cast<std::uint8_t>(actor_tile->facing)};
  RunLive([actor_index, &tile](CameraHost& host, FieldCameraState& state) {
    UpdateCameraTileConstraint(host, state, actor_index, tile);
  });
}

int LiveIsCameraLookAtOnAshley() {
  return RunLive([](CameraHost& host, FieldCameraState& state) {
    return IsCameraLookAtOnAshley(host, state);
  })
             ? 1
             : 0;
}

void LiveResetCameraToAshley() {
  RunLive([](CameraHost& host, FieldCameraState& state) {
    ResetCameraToAshley(host, state);
  });
}

int LiveSyncCameraAnglesFromPosition(SphericalCamera* output) {
  OrbitAngles angles{};
  if (output != nullptr) angles = output->values;
  const std::int32_t yaw =
      RunLive([output, &angles](CameraHost&, FieldCameraState& state) {
        return SyncCameraAnglesFromPosition(
            state, output != nullptr ? &angles : nullptr);
      });
  if (output != nullptr) output->values = angles;
  return yaw;
}

void LiveComputeSphericalCameraPosition(VECTOR* out_position,
                                        const VECTOR* base_position,
                                        const OrbitAngles* angles) {
  if (out_position == nullptr || base_position == nullptr ||
      angles == nullptr) {
    RefuseNull("ComputeSphericalCameraPosition");
    return;
  }
  const OrbitAngles orbit = *angles;
  CameraVector base = Math::VectorOf(*base_position);
  if (out_position == base_position) {
    // The original normalizes the direction into the output before adding
    // the base, so an aliased base is the unit direction itself.
    const OrbitAngles unit{.yaw = orbit.yaw,
                           .pitch = orbit.pitch,
                           .distance = 1,
                           .mode = orbit.mode};
    base = ComputeSphericalCameraPosition(CameraVector{}, unit);
  }
  Math::StoreVector(*out_position, ComputeSphericalCameraPosition(base, orbit));
}

void LiveSetCameraPositionFromAngles(const OrbitAngles* angles) {
  if (angles == nullptr) {
    RefuseNull("SetCameraPositionFromAngles");
    return;
  }
  const OrbitAngles orbit = *angles;
  RunLive([&orbit](CameraHost&, FieldCameraState& state) {
    SetCameraPositionFromAngles(state, orbit);
  });
}

void LiveSetCameraLookAtFromAngles(const OrbitAngles* angles) {
  if (angles == nullptr) {
    RefuseNull("SetCameraLookAtFromAngles");
    return;
  }
  const OrbitAngles orbit = *angles;
  RunLive([&orbit](CameraHost&, FieldCameraState& state) {
    SetCameraLookAtFromAngles(state, orbit);
  });
}

void LiveCameraPosition(VECTOR* out_position) {
  if (out_position == nullptr) {
    RefuseNull("CameraPosition");
    return;
  }
  Math::StoreVector(*out_position, CameraPosition(LoadLiveFieldCameraState()));
}

void LiveSetCameraPosition(const VECTOR* in_position) {
  if (in_position == nullptr) {
    RefuseNull("SetCameraPosition");
    return;
  }
  const CameraVector position = Math::VectorOf(*in_position);
  RunLive([&position](CameraHost&, FieldCameraState& state) {
    SetCameraPosition(state, position);
  });
}

void LiveCameraLookAt(VECTOR* out_look_at) {
  if (out_look_at == nullptr) {
    RefuseNull("CameraLookAt");
    return;
  }
  Math::StoreVector(*out_look_at, CameraLookAt(LoadLiveFieldCameraState()));
}

void LiveSetCameraLookAt(const VECTOR* in_look_at) {
  if (in_look_at == nullptr) {
    RefuseNull("SetCameraLookAt");
    return;
  }
  const CameraVector look_at = Math::VectorOf(*in_look_at);
  RunLive([&look_at](CameraHost&, FieldCameraState& state) {
    SetCameraLookAt(state, look_at);
  });
}

void LiveSetCameraRoll(int roll_angle) {
  RunLive([roll_angle](CameraHost&, FieldCameraState& state) {
    SetCameraRoll(state, roll_angle);
  });
}

int LiveCameraRoll() { return CameraRoll(LoadLiveFieldCameraState()); }

int LiveSetFirstPersonViewDisabled(int disabled) {
  return RunLive([disabled](CameraHost& host, FieldCameraState& state) {
    return SetFirstPersonViewDisabled(host, state, disabled);
  });
}

void LiveInitializeSphericalCamera(VECTOR* out_position, VECTOR* out_look_at,
                                   int facing, int mode) {
  if (out_position == nullptr || out_look_at == nullptr) {
    RefuseNull("InitializeSphericalCamera");
    return;
  }
  const bool look_at_is_view_camera = out_look_at == &Scratch().camera.look_at;
  const CameraPlacement placement =
      RunLive([facing, mode, look_at_is_view_camera](CameraHost& host,
                                                     FieldCameraState& state) {
        return InitializeSphericalCamera(host, state, facing, mode,
                                         look_at_is_view_camera);
      });
  Math::StoreVector(*out_look_at, placement.look_at);
  Math::StoreVector(*out_position, placement.position);
}

void LiveSetCameraPitchPreset(int requested_pitch) {
  RunLive([requested_pitch](CameraHost&, FieldCameraState& state) {
    SetCameraPitchPreset(state, requested_pitch);
  });
}
}  // namespace VS::Field
