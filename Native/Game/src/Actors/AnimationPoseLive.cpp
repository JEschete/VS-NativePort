// Hand-maintained (tools/port/owned.csv).
// Live binding for the typed animation pose (AnimationPose.cpp) and event
// script (AnimationEvents.cpp): actor records and their poses, the native SEQ
// banks they bind, the module tables the events read, and the model
// workspace.
#include "Actors/AnimationPoseLive.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>

#include "Actors/ActorMotionLive.hpp"
#include "Actors/ActorRecord.hpp"
#include "Actors/ActorTableLive.hpp"
#include "Actors/Animation.hpp"
#include "Actors/AnimationControlLive.hpp"
#include "Actors/AnimationEvents.hpp"
#include "Actors/ModelInstance.hpp"
#include "Actors/ModelRenderingLive.hpp"
#include "Actors/MotionRequestsLive.hpp"
#include "Actors/Movement.hpp"
#include "Actors/NativeAnimationLive.hpp"
#include "Actors/SequencePlaybackLive.hpp"
#include "Actors/SkeletonLiveState.hpp"
#include "Actors/TextureAnimationLive.hpp"
#include "Actors/WeaponModel.hpp"
#include "Audio/ActorSoundLive.hpp"
#include "Audio/SfxLive.hpp"
#include "Battle/ActionAnimation.hpp"
#include "Content/ActorAssetResources.hpp"
#include "Content/SeqFile.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/Log.hpp"
#include "Core/Math/MatrixLive.hpp"
#include "Effects/BoneTrailLive.hpp"
#include "Effects/EffectRuntimeLive.hpp"
#include "Effects/Runtime.hpp"
#include "Effects/SecondaryEffectRequestsLive.hpp"
#include "Event/ScriptVmLive.hpp"
#include "Field/CollisionMapLive.hpp"
#include "Field/GimmickPlacementLive.hpp"
#include "Field/Gimmicks.hpp"
#include "Render/ModelDraw.hpp"
#include "Render/ModelGeometryLive.hpp"
#include "Render/ModelWorkspace.hpp"

using VS::Core::Math::MATRIX;
using VS::Core::Math::SVECTOR;

namespace VS::Actors {
namespace {
using Core::Math::Transform3;
using Core::Math::Vec3;

constexpr const char* kChannel = "actors.sequence";
// Animation-event triggers, for replay timing checks.
constexpr std::string_view kEventChannel = "actors.events";
constexpr const char* kLookOperation = "UpdateMotionAndLookAt";
constexpr const char* kCompanionOperation = "FinishCompanionAction";

// Finished steps, falls and reactions store this to reinitialize the next
// clip. The old pose stays bound, so it must still unwind (#252).
constexpr std::uint8_t kReinitializeSet = 0xFF;

// The sequence models of the drawn weapon sounds (D_800E92DC).
constexpr std::size_t kDrawnWeaponSounds = 12;
static_assert(std::size(VS::Actors::drawnWeaponSoundIds) >= kDrawnWeaponSounds);
static_assert(std::size(VS::Actors::animationEventPoints) >=
              kAnimationEventPointCount);
static_assert(std::tuple_size_v<ShadowPointWords> ==
              std::size(VS::Actors::animationEventPoints[0]));

// The event playback phase in which the events and head look always run.
constexpr std::int16_t kEventPlaybackRunning = 4;
// VS::Effects::effectBusyFlags while an action's effects play.
constexpr int kEffectsBusy = 1;
// Event 29's palette fade: from 0 over 0x20 steps.
constexpr std::uint8_t kPaletteFadeSteps = 0x20;
// The preview model faces its first bone forward.
constexpr std::int16_t kPreviewFacing = 2048;
constexpr int kLockedBoneMatrices = 2;

std::uint8_t Bit(bool value) { return value ? 1 : 0; }

const char* Describe(AnimationEventStatus status) {
  switch (status) {
    case AnimationEventStatus::kDone:
      return "done";
    case AnimationEventStatus::kNoScript:
      return "has no native event script";
    case AnimationEventStatus::kScriptOverrun:
      return "runs past its event records";
    case AnimationEventStatus::kReloadLimit:
      return "reloaded past the reload limit";
    case AnimationEventStatus::kDispatchLimit:
      return "dispatched past the event limit";
    case AnimationEventStatus::kPointOutOfRange:
      return "names a point past the point table";
    case AnimationEventStatus::kVertexOutOfRange:
      return "moves a vertex outside the model";
    case AnimationEventStatus::kSoundOutOfRange:
      return "names a weapon sound past its table";
    case AnimationEventStatus::kNoSoundTarget:
      return "has no record to place a sound at";
    case AnimationEventStatus::kNoCompanion:
      return "names a companion without a record";
  }
  return "is invalid";
}

struct EventProblem {
  unsigned actor = 0;
  unsigned animation = 0;
  AnimationEventStatus status = AnimationEventStatus::kDone;
  std::uint8_t op = 0;

  friend bool operator==(const EventProblem&, const EventProblem&) = default;
};

// Reports each problem once until a different one occurs.
void ReportEventProblemOnce(const EventProblem& problem) {
  static std::optional<EventProblem> last;
  if (last == problem) {
    return;
  }
  last = problem;
  VS::Core::Errorf(kChannel,
                   "actor=%u animation=%u event %u %s; stopped or skipped",
                   problem.actor, problem.animation,
                   static_cast<unsigned>(problem.op), Describe(problem.status));
}

// The module tables the events read: the weapon sounds in place, the event
// points copied out of their halfword rows.
class LiveEventTables {
 public:
  LiveEventTables() {
    for (std::size_t row = 0; row < kAnimationEventPointCount; ++row) {
      std::ranges::copy(VS::Actors::animationEventPoints[row],
                        points_[row].begin());
    }
  }

  [[nodiscard]] AnimationEventTables View() const {
    return {.weapon_sounds =
                std::span<const std::uint8_t>(VS::Actors::drawnWeaponSoundIds)
                    .first(kDrawnWeaponSounds),
            .points = points_};
  }

 private:
  std::array<ShadowPointWords, kAnimationEventPointCount> points_{};
};

bool EventPlaybackRunning() {
  return static_cast<std::int16_t>(VS::Event::EventPlaybackState(
             VS::Event::LiveScriptVm())) == kEventPlaybackRunning;
}

// The record and pose an event run acts on. The script cursor is the pose's
// native event cursor (#205).
class LiveEventHost final : public AnimationEventHost {
 public:
  LiveEventHost(VS::Actors::ActorRecord& actor, VS::Actors::AnimationPose& pose,
                std::optional<std::uint16_t> bound_length = std::nullopt)
      : actor_(actor),
        pose_(pose),
        bound_length_(bound_length),
        id_(static_cast<int>(actor.instance.slot)) {}

  [[nodiscard]] std::optional<NativeEventCursor> Script() const override {
    const auto* native = LiveNativePose(actor_, pose_);
    if (native == nullptr || !native->bank || !native->events) {
      return std::nullopt;
    }
    return *native->events;
  }
  void StoreCursor(const NativeEventCursor& cursor,
                   std::uint16_t frame) override {
    auto* native = LiveNativePose(actor_, pose_);
    if (native == nullptr) {
      ReportEventProblem(AnimationEventStatus::kNoScript, 0);
      return;
    }
    native->events = cursor;
    pose_.next_event_frame = frame;
  }
  [[nodiscard]] std::uint16_t NextEventFrame() const override {
    return pose_.next_event_frame;
  }
  void SetNextEventFrame(std::uint16_t frame) override {
    pose_.next_event_frame = frame;
  }
  [[nodiscard]] std::int16_t Frame() const override { return pose_.frame; }
  void SetFrame(std::int16_t frame) override { pose_.frame = frame; }
  [[nodiscard]] std::uint8_t EventWait() const override {
    return pose_.event_wait;
  }
  void SetEventWait(std::uint8_t wait) override { pose_.event_wait = wait; }

  [[nodiscard]] int AnimationId() const override { return actor_.animation_id; }
  [[nodiscard]] std::uint16_t AnimationLength() const override {
    return bound_length_.value_or(
        static_cast<std::uint16_t>(actor_.animation_length));
  }
  [[nodiscard]] bool EventFlag() const override {
    return actor_.animation_event_flag != 0;
  }
  void SetEventFlag(bool flag) override {
    actor_.animation_event_flag = Bit(flag);
  }
  [[nodiscard]] bool AdvanceRequested() const override {
    return actor_.advance_requested != 0;
  }
  void ClearAdvanceRequest() override { actor_.advance_requested = 0; }
  [[nodiscard]] bool WeaponDrawn() const override {
    return actor_.instance.weapon_drawn != 0;
  }
  [[nodiscard]] std::uint8_t SequenceModelId() const override {
    return actor_.sequence_model_id;
  }
  [[nodiscard]] bool EventPlaybackActive() const override {
    return EventPlaybackRunning();
  }
  [[nodiscard]] bool EffectsBusy() const override {
    return VS::Effects::effectBusyFlags == kEffectsBusy;
  }
  [[nodiscard]] ActorMotion LoadMotion() const override {
    return LoadLiveActorMotion(actor_);
  }
  void StoreMotion(const ActorMotion& motion) override {
    StoreLiveActorMotion(motion, actor_);
  }
  [[nodiscard]] std::uint8_t CompanionSlot() const override {
    return actor_.companion_slot;
  }
  bool FinishCompanionAction(std::uint8_t slot) override {
    VS::Actors::ActorRecord* companion =
        LiveActorRecord(slot, kCompanionOperation);
    if (companion == nullptr) {
      return false;
    }
    ActorMotion motion = LoadLiveActorMotion(*companion);
    motion.action_animation_state = kFinishedActionState;
    StoreLiveActorMotion(motion, *companion);
    return true;
  }
  void SetFastAnimation(bool fast) override {
    actor_.fast_animation = Bit(fast);
  }

  bool QueueImpactEffects() override {
    const bool queued = VS::Effects::LiveQueueActionImpactEffects(id_) != 0;
    TraceTrigger("impact", queued ? 1 : 0);
    return queued;
  }
  void PlayAnimation(int animation, int blend_frames) override {
    static_cast<void>(PlayLiveActorAnimation(id_, animation, 0, blend_frames));
  }
  void InitializePose() override {
    InitializeLiveActorAnimationPose(&actor_, &pose_);
  }

  [[nodiscard]] std::optional<Audio::SfxMix> SoundMix() override {
    return Audio::LiveActorSoundMix(id_);
  }
  void PlaySfx(std::int32_t group, int effect,
               const Audio::SfxMix& mix) override {
    Audio::LivePlaySfx(group, effect, mix.pan, mix.volume);
  }
  void StopSfx(std::int32_t group, int effect) override {
    Audio::LiveStopSfx(group, effect);
  }
  void PlaySoundPair(int sound) override {
    Audio::LivePlayActorSoundPair(&actor_, sound, 0);
  }
  void PlayModelSound(int sound) override {
    Audio::LivePlayActorModelSound(&actor_.instance, sound);
  }
  void PlaySurfaceContactSound(int contact) override {
    Audio::LivePlayActorSurfaceContactSound(id_, &actor_, contact);
  }

  void FadeAttachedWeapons(const WeaponFade& fade, bool show) override {
    for (VS::Actors::WeaponModel* weapon : weaponModels) {
      if (weapon == nullptr || weapon->bone_count == 0 ||
          !weapon->attachment_bone || *weapon->attachment_bone == 0 ||
          weapon->actor_id != id_) {
        continue;
      }
      if (show) {
        weapon->shown = 1;
      }
      weapon->blend_level = fade.scale;
      weapon->blend_target = fade.target;
      weapon->blend_frames = fade.frames;
    }
  }
  void SetTextureCellSheet(int channel,
                           const TextureCellSheet& sheet) override {
    if (channel < 0 || static_cast<std::size_t>(channel) >=
                           std::size(actor_.texture_animation_frames)) {
      return;
    }
    VS::Actors::TextureAnimationFrame& frame =
        actor_.texture_animation_frames[channel];
    frame.overlay_index = sheet.overlay;
    frame.source_x = sheet.source_x;
    frame.source_y = sheet.source_y;
    frame.columns = sheet.columns;
  }
  void SetTextureAnimation(int channel, int timeline,
                           TextureAnimationCommand command) override {
    static_cast<void>(SetLiveActorTextureAnimation(id_, channel, timeline,
                                                   static_cast<int>(command)));
  }
  void UploadTextureOverlay(const TextureOverlayCopy& copy) override {
    UploadLiveActorTextureOverlay(id_, copy);
  }
  void StartPaletteFade() override {
    actor_.is_swaying = 1;
    actor_.sway_angles[0] = 0;
    actor_.sway_returning = 0;
    actor_.sway_angles[1] = kPaletteFadeSteps;
  }
  bool MoveModelVertex(std::size_t vertex,
                       const Render::ModelVertex& delta) override {
    return Render::MoveLiveActorModelVertex(actor_, vertex, delta);
  }
  void MarkPoseOverridden() override { actor_.vertices_displaced = 1; }
  [[nodiscard]] ShadowBlend LoadShadow() const override {
    return LoadLiveShadowBlend(actor_.shadow_blend);
  }
  void StoreShadow(const ShadowBlend& shadow) override {
    StoreLiveShadowBlend(shadow, actor_.shadow_blend);
  }
  void LockBonePose(int bone, bool locked) override {
    SetLiveActorBonePoseLock(&actor_, bone, locked ? 1 : 0);
  }

  void StartWeaponTrail(int trail) override {
    Effects::LiveStartWeaponTrail(id_, trail);
  }
  void FadeWeaponTrails(int /*frames*/) override {
    Effects::LiveFadeWeaponTrails();
  }
  void StartEffectTrack(int track) override {
    static_cast<void>(VS::Effects::LiveStartEffectTrack(track));
  }
  void SpawnSourceEffect() override { Effects::LiveSpawnSourceActorEffect(); }
  void ApplyGimmickInteraction(int command) override {
    TraceTrigger("gimmick", command);
    static_cast<void>(
        VS::Field::ApplyLiveGimmickInteractionCommand(&actor_, command));
  }

  void ReportEventProblem(AnimationEventStatus status,
                          std::uint8_t op) override {
    ReportEventProblemOnce({.actor = static_cast<unsigned>(id_),
                            .animation = actor_.animation_id,
                            .status = status,
                            .op = op});
  }

 private:
  // The event 58 action state of a finished companion.
  static constexpr std::uint8_t kFinishedActionState = 2;

  // Records a gameplay trigger with the clip frame its event names and the
  // pose frame it fired on, so replays can check trigger timing (#205).
  void TraceTrigger(std::string_view trigger, int value) const {
    if (!Core::IsLogEnabled(Core::LogLevel::Debug, kEventChannel)) return;
    const auto* native = LiveNativePose(actor_, pose_);
    const auto cursor = Script();
    const Content::SeqEvent* event =
        cursor && cursor->events &&
                cursor->event < cursor->events->events.size()
            ? &cursor->events->events[cursor->event]
            : nullptr;
    Core::LogDebug(
        kEventChannel,
        "{} actor={} animation={} clip={} event={} op={} "
        "authored_frame={} frame={} value={}",
        trigger, id_, actor_.animation_id,
        native != nullptr ? static_cast<std::int64_t>(native->clip)
                          : std::int64_t{-1},
        cursor ? static_cast<std::int64_t>(cursor->event) : std::int64_t{-1},
        event != nullptr ? int{event->op} : -1,
        event != nullptr ? int{event->frame} : -1, pose_.frame, value);
  }

  VS::Actors::ActorRecord& actor_;
  VS::Actors::AnimationPose& pose_;
  std::optional<std::uint16_t> bound_length_;
  int id_;
};

class LiveMotionLookHost final : public MotionLookHost {
 public:
  LiveMotionLookHost(VS::Actors::ActorRecord& actor,
                     VS::Render::ModelScratchpad& workspace)
      : actor_(actor), workspace_(workspace) {}

  [[nodiscard]] ActorMotion LoadMotion() const override {
    return LoadLiveActorMotion(actor_);
  }
  void StoreMotion(const ActorMotion& motion) override {
    StoreLiveActorMotion(motion, actor_);
  }
  [[nodiscard]] Vec3 RootKey() const override {
    const SVECTOR& root = actor_.blend_pose.bone_keys[kRootPoseKey];
    return {root.vx, root.vy, root.vz};
  }
  [[nodiscard]] std::int32_t ActorScale() const override {
    return actor_.scale;
  }
  void SetRootOffset(Vec3 offset) override {
    workspace_.root_offset.vx = static_cast<std::int16_t>(offset.x);
    workspace_.root_offset.vy = static_cast<std::int16_t>(offset.y);
    workspace_.root_offset.vz = static_cast<std::int16_t>(offset.z);
  }
  [[nodiscard]] bool PreviewPose() const override {
    return actor_.root_key_pinned != 0;
  }
  void CenterPreviewPose() override {
    actor_.blend_pose.bone_keys[0].vx = kPreviewFacing;
    actor_.pose.bone_keys[0].vx = kPreviewFacing;
  }
  void FinishLocomotion() override { actor_.animation_set = kReinitializeSet; }
  void SettleOnTile(int tile_x, int tile_z) override {
    actor_.support_gimmick =
        Field::LiveGimmickSupport(tile_x, tile_z).gimmick_index;
  }
  void TransformRootOffset() override { TransformLiveActorRootOffset(&actor_); }
  void SaveGroundedTransform() override {
    SaveLiveActorGroundedTransform(&actor_);
  }
  [[nodiscard]] HeadLook LoadHeadLook() const override {
    return {.target = actor_.head_track_target,
            .tracking = LiveMotionVector(actor_.head_tracking),
            .yaw = static_cast<std::int16_t>(actor_.instance.look_yaw),
            .pitch = static_cast<std::int16_t>(actor_.instance.look_pitch)};
  }
  void StoreHeadLook(const HeadLook& look) override {
    actor_.head_track_target = look.target;
    actor_.head_tracking = LiveSvector(look.tracking);
    actor_.instance.look_yaw = static_cast<std::uint16_t>(look.yaw);
    actor_.instance.look_pitch = static_cast<std::uint16_t>(look.pitch);
  }
  [[nodiscard]] HeadLookContext LookContext(const HeadLook& look) override {
    const VS::Actors::ModelInstance& instance = actor_.instance;
    HeadLookContext context{.event_playback_active = EventPlaybackRunning(),
                            .was_drawn = instance.was_drawn != 0,
                            .animation_id = actor_.animation_id,
                            .is_jumping = instance.is_jumping != 0,
                            .motion_locked = instance.motion_locked != 0,
                            .position = LiveMotionVector(instance.position),
                            .rotation_x = instance.rotation_x,
                            .facing = instance.facing,
                            .target_position = std::nullopt};
    if (look.target >= 0) {
      if (const VS::Actors::ActorRecord* target =
              LiveActorRecord(look.target, kLookOperation)) {
        context.target_position = LiveMotionVector(target->instance.position);
      }
    }
    return context;
  }
  void SetLookAngles(LookAngles angles) override {
    workspace_.angle_x = static_cast<std::uint16_t>(angles.yaw);
    workspace_.angle_y = static_cast<std::uint16_t>(angles.pitch);
  }

 private:
  VS::Actors::ActorRecord& actor_;
  VS::Render::ModelScratchpad& workspace_;
};

void UpdateLiveMotion(VS::Actors::ActorRecord& actor, bool skip_tweens) {
  VS::Render::ModelScratchpad* workspace = VS::Render::ModelWorkspace();
  if (workspace == nullptr) {
    VS::Core::Errorf(kChannel, "Motion update has no model workspace");
    return;
  }
  LiveMotionLookHost host(actor, *workspace);
  UpdateMotionAndLookAt(host, skip_tweens);
}

class LiveBlendHost final : public AnimationBlendHost {
 public:
  explicit LiveBlendHost(VS::Actors::ActorRecord& actor) : actor_(actor) {}

  void AdvanceAnimation() override { AdvanceLiveSkeletalAnimation(actor_, 0); }
  [[nodiscard]] BlendClock Clock() const override {
    return {.frame = static_cast<std::int8_t>(actor_.blend_frame),
            .frames = static_cast<std::int8_t>(actor_.blend_frames)};
  }
  void SetClock(BlendClock clock) override {
    actor_.blend_frame = static_cast<char>(clock.frame);
    actor_.blend_frames = static_cast<char>(clock.frames);
  }
  [[nodiscard]] int FramesPerStep() const override {
    return actor_.frames_per_step;
  }
  void AlignBlendRotations() override {
    PoseKeys keys = LoadLivePoseKeys(actor_.blend_pose);
    AlignPoseRotationBranches(keys.rotations,
                              LoadLivePoseKeys(actor_.pose).rotations,
                              actor_.instance.bone_count);
    StoreLivePoseKeys(keys, actor_.blend_pose);
  }
  void BlendTowardPose(BlendClock clock) override {
    BlendLiveActorPose(actor_.blend_pose, actor_.pose,
                       actor_.instance.bone_count, clock.frame, clock.frames,
                       &actor_);
    actor_.blend_pose.holding_last_frame = actor_.pose.holding_last_frame;
    actor_.blend_pose.reached_end = actor_.pose.reached_end;
  }
  void CopyPoseToBlend() override {
    CopyLiveActorPose(actor_, actor_.blend_pose, actor_.pose);
  }
  void UpdateMotion() override { UpdateLiveMotion(actor_, false); }

 private:
  VS::Actors::ActorRecord& actor_;
};
}  // namespace

AnimationBankLimits LiveAnimationBankLimits(
    const VS::Actors::ActorRecord& actor) {
  AnimationBankLimits limits{
      .bones = actor.instance.bone_count,
      .slot = actor.instance.slot,
      .model_id = actor.model_id,
      .sequence_model_id = actor.sequence_model_id,
      .common_entries = actor.common_entry_count,
      .battle_entries = actor.common_animation_count,
      .special_entries = actor.battle_animation_count,
      .special_pitch =
          std::bit_cast<std::uint8_t>(VS::Battle::specialActionPitch),
      .shared_slot = VS::Actors::sharedSequenceBankIndex};
  if (const auto* native = LiveNativeAnimation(actor)) {
    const auto count = [&](Content::ActorSequenceKind kind,
                           std::size_t fallback) {
      const auto& bank = native->banks.at(static_cast<std::size_t>(kind));
      return bank ? bank->map.size() : fallback;
    };
    limits.common_entries =
        count(Content::ActorSequenceKind::kCommon, limits.common_entries);
    limits.battle_entries =
        count(Content::ActorSequenceKind::kBattle, limits.battle_entries);
    limits.special_entries =
        count(Content::ActorSequenceKind::kSpecial, limits.special_entries);
  }
  return limits;
}

// decomp: BATTLE.PRG func_800AD714 (src/BATTLE/BATTLE.PRG/44F14.c:168)
int RunLiveAnimationEvents(VS::Actors::ActorRecord& actor,
                           VS::Actors::AnimationPose& pose, int mode) {
  if (mode < 0 || mode > static_cast<int>(AnimationEventMode::kFindImpact)) {
    VS::Core::Errorf(kChannel, "actor=%u animation event mode %d refused",
                     static_cast<unsigned>(actor.instance.slot), mode);
    return 0;
  }
  LiveEventHost host(actor, pose);
  const LiveEventTables tables;
  return RunAnimationEvents(host, tables.View(),
                            static_cast<AnimationEventMode>(mode))
      .value;
}

// decomp: BATTLE.PRG func_800AE47C (src/BATTLE/BATTLE.PRG/44F14.c:610)
int RestartLiveAnimationEvents(VS::Actors::ActorRecord& actor) {
  if (auto* native = LiveNativeAnimation(actor);
      native != nullptr && native->pose.bank) {
    const auto events = NativePoseEvents(native->pose);
    if (!events) {
      if (actor.vertices_displaced == 0) return 0;
      VS::Core::Errorf(kChannel, "native pose cannot unwind without events");
      return -1;
    }
    native->blend_pose = native->pose;
    LiveEventHost host(actor, actor.blend_pose,
                       native->pose.bank->clips[native->pose.clip].length);
    const LiveEventTables tables;
    RestartNativeAnimationEvents(host, tables.View(), *events);
    return 0;
  }
  // Without a native pose bank there are no events to revert (#205).
  VS::Core::Errorf(kChannel,
                   "cannot unwind actor=%u animation=%u: unavailable events",
                   static_cast<unsigned>(actor.instance.slot),
                   static_cast<unsigned>(actor.animation_id));
  return -1;
}

// decomp: BATTLE.PRG func_800AD008 (src/BATTLE/BATTLE.PRG/40564.c:2027)
void InitializeLiveActorAnimationPose(VS::Actors::ActorRecord* actor,
                                      VS::Actors::AnimationPose* pose) {
  if (actor == nullptr || pose == nullptr) {
    VS::Core::Errorf(kChannel, "Pose start requires an actor and a pose");
    return;
  }
  if (actor->vertices_displaced != 0 &&
      RestartLiveAnimationEvents(*actor) < 0) {
    return;
  }
  actor->vertices_displaced = 0;
  if (InitializeLiveNativePose(*actor, *pose)) return;
  // No native clip: the pose restarts at frame 0 without root motion and
  // its keys are left as they were (#205).
  if (auto* native = LiveNativePose(*actor, *pose)) *native = {};
  pose->frame = 0;
  pose->event_wait = 0;
  pose->scale_keys[kRootPoseKey] = {};
  pose->scale_deltas[kRootPoseKey].pad = 0;
}

// decomp: BATTLE.PRG func_800AF6E8 (src/BATTLE/BATTLE.PRG/44F14.c:1071)
void UpdateLiveActorAnimationBlend(VS::Actors::ActorRecord* actor) {
  if (actor == nullptr) {
    VS::Core::Errorf(kChannel, "Animation blend requires an actor");
    return;
  }
  LiveBlendHost host(*actor);
  UpdateActorAnimationBlend(host);
}

// decomp: BATTLE.PRG func_800B002C (src/BATTLE/BATTLE.PRG/44F14.c:1486)
void UpdateLiveMotionAndLookAt(VS::Actors::ActorRecord* actor,
                               int skip_tweens) {
  if (actor == nullptr) {
    VS::Core::Errorf(kChannel, "Motion update requires an actor");
    return;
  }
  UpdateLiveMotion(*actor, skip_tweens != 0);
}

// decomp: BATTLE.PRG func_800B26B8 (src/BATTLE/BATTLE.PRG/49EB8.c:23)
void ApplyLiveLockedBoneTransform(VS::Actors::ActorRecord* actor,
                                  const MATRIX* parent, int bone, int saved) {
  if (actor == nullptr || parent == nullptr || bone < 0 ||
      static_cast<std::size_t>(bone) >= std::size(actor->bone_matrices) ||
      saved < 1 || saved > kLockedBoneMatrices) {
    VS::Core::Errorf(kChannel, "Locked bone %d with saved matrix %d refused",
                     bone, saved);
    return;
  }
  // The saved matrix's padding carries over, as the original copied it whole.
  MATRIX locked = actor->locked_bone_matrices[saved - 1];
  const Transform3 transform = ApplyLockedBoneTransform(
      Core::Math::TransformOf(*parent), Core::Math::TransformOf(locked));
  Core::Math::StoreTransform(locked, transform);
  skeletonPose.bone_matrices[bone] = locked;
  actor->bone_matrices[bone] = locked;
}
}  // namespace VS::Actors
