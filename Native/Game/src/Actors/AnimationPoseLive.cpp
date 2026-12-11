// Hand-maintained (tools/port/owned.csv).
// Live binding for the typed animation pose (AnimationPose.cpp) and event
// script (AnimationEvents.cpp): actor records and their poses, the SEQ banks
// they bind, the module tables the events read, and the model workspace.
#include "Actors/AnimationPoseLive.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <type_traits>
#include <variant>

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
constexpr const char* kLookOperation = "UpdateMotionAndLookAt";
constexpr const char* kCompanionOperation = "FinishCompanionAction";

// Ids 220..253 play from the selected shared bank; 254 and 255 are the
// special clips of shared slot 3.
constexpr int kFirstSharedAnimation = 220;
constexpr int kFirstSpecialAnimation = 254;
// The shared slots a displayed clip can be bound from.
constexpr std::size_t kBoundSharedSlots = 3;
// Finished steps, falls and reactions store this to reinitialize the next
// clip. The old pose stays bound, so it must still unwind (#252).
constexpr std::uint8_t kReinitializeSet = 0xFF;

// The opcodes of the event length table (D_800E9298) and the sequence models
// of the drawn weapon sounds (D_800E92DC).
constexpr std::size_t kAnimationEventOpcodes = 68;
constexpr std::size_t kDrawnWeaponSounds = 12;
static_assert(std::size(VS::Actors::animationEventLengths) >=
              kAnimationEventOpcodes);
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

std::intptr_t BankHandle(const void* bank) {
  return reinterpret_cast<std::intptr_t>(bank);
}

bool MatchesBoundSet(int clip, std::uint8_t bound_set) {
  return bound_set == kReinitializeSet || clip == bound_set;
}

void SetLastResolvedClip(int clip) {
  VS::Actors::lastResolvedSequenceIndex =
      std::bit_cast<char>(static_cast<std::uint8_t>(clip));
}

// The actor's banks by entry, remembering the address of the last one asked
// for: the record holds them as writable addresses, which the event script
// cursor keeps.
class LiveAnimationBanks final : public AnimationBankSource {
 public:
  explicit LiveAnimationBanks(const VS::Actors::ActorRecord& actor)
      : actor_(actor) {}

  [[nodiscard]] AnimationBankView Bank(const AnimationEntry& entry) override {
    address_ = static_cast<std::uint8_t*>(Address(entry));
    return {.loaded = address_ != nullptr,
            .bytes = SequenceBankBytes(address_)};
  }
  [[nodiscard]] std::uint8_t* LastAddress() const { return address_; }

 private:
  [[nodiscard]] void* Address(const AnimationEntry& entry) const {
    switch (entry.bank) {
      case AnimationBank::kOwned:
        return actor_.owned_sequence;
      case AnimationBank::kCommon:
        return actor_.common_sequence;
      case AnimationBank::kBattle:
        return actor_.battle_sequence;
      case AnimationBank::kShared:
        return SharedBank(entry.shared_slot);
      case AnimationBank::kWork:
        return VS::Actors::sequenceWorkBuffer;
    }
    return nullptr;
  }
  [[nodiscard]] void* SharedBank(int slot) const {
    if (slot < 0 ||
        static_cast<std::size_t>(slot) >= std::size(actor_.shared_sequences)) {
      VS::Core::Errorf(kChannel, "actor=%u shared SEQ slot %d refused",
                       static_cast<unsigned>(actor_.instance.slot), slot);
      return nullptr;
    }
    return actor_.shared_sequences[slot];
  }

  const VS::Actors::ActorRecord& actor_;
  std::uint8_t* address_ = nullptr;
};

struct LiveHeader {
  AnimationHeader header;
  // The bank's writable address, when an entry selected one.
  std::uint8_t* address = nullptr;
};

// decomp: BATTLE.PRG func_800AD494 (src/BATTLE/BATTLE.PRG/40564.c:2138)
LiveHeader FindLiveHeader(const VS::Actors::ActorRecord& actor,
                          int animation_id) {
  LiveAnimationBanks banks(actor);
  LiveHeader found{.header = FindActorAnimationHeader(
                       LiveAnimationBankLimits(actor), banks, animation_id),
                   .address = banks.LastAddress()};
  ReportLiveAnimationHeader(found.address, animation_id, found.header.status);
  switch (found.header.status) {
    case AnimationHeaderStatus::kFound:
    case AnimationHeaderStatus::kNoClip:
    case AnimationHeaderStatus::kHeaderOutsideBank:
      SetLastResolvedClip(found.header.clip);
      break;
    case AnimationHeaderStatus::kNoEntry:
    case AnimationHeaderStatus::kNoBank:
    case AnimationHeaderStatus::kUnregisteredBank:
    case AnimationHeaderStatus::kMapOutsideBank:
      break;
  }
  return found;
}

struct LiveBoundClip {
  AnimationClipRef clip;
  std::uint8_t* address = nullptr;
};

void ReportBoundLookup(const void* bank, int animation,
                       const ClipLookup& lookup, bool registered) {
  if (!registered) {
    ReportLiveAnimationHeader(bank, animation,
                              AnimationHeaderStatus::kUnregisteredBank);
    return;
  }
  switch (lookup.status) {
    case ClipLookupStatus::kMapOutsideBank:
      ReportLiveAnimationHeader(bank, animation,
                                AnimationHeaderStatus::kMapOutsideBank);
      return;
    case ClipLookupStatus::kHeaderOutsideBank:
      ReportLiveAnimationHeader(bank, animation,
                                AnimationHeaderStatus::kHeaderOutsideBank);
      return;
    case ClipLookupStatus::kFound:
    case ClipLookupStatus::kNoClip:
      return;
  }
}

// The shared bank (slots 0..2) the record's animation header names.
std::uint8_t* BoundSharedBank(const VS::Actors::ActorRecord& actor) {
  if (actor.animation_header == 0) {
    return nullptr;
  }
  for (std::size_t slot = 0; slot < kBoundSharedSlots; ++slot) {
    if (BankHandle(actor.shared_sequences[slot]) == actor.animation_header) {
      return static_cast<std::uint8_t*>(actor.shared_sequences[slot]);
    }
  }
  return nullptr;
}

// F00998/44F14.c:610 and F00279/146C.c:9008 must undo the bound old pose.
// The selector used for new clips can change before either consumer runs, so
// a shared clip is looked up in the bank the record bound, not the selected
// shared slot.
std::optional<LiveBoundClip> FindLiveBoundClip(
    const VS::Actors::ActorRecord& actor) {
  const int animation = actor.animation_id;
  const int bones = actor.instance.bone_count;
  if (animation < kFirstSharedAnimation ||
      animation >= kFirstSpecialAnimation) {
    const LiveHeader found = FindLiveHeader(actor, animation);
    if (found.header.status != AnimationHeaderStatus::kFound ||
        BankHandle(found.address) != actor.animation_header ||
        !MatchesBoundSet(found.header.clip, actor.animation_set)) {
      return std::nullopt;
    }
    return LiveBoundClip{.clip = {.bank = found.header.bank,
                                  .header_offset = found.header.header_offset,
                                  .bones = bones},
                         .address = found.address};
  }
  std::uint8_t* bound = BoundSharedBank(actor);
  if (bound == nullptr) {
    return std::nullopt;
  }
  const std::span<const std::uint8_t> bank = SequenceBankBytes(bound);
  const ClipLookup lookup =
      LookupAnimationClip(bank, animation - kFirstSharedAnimation, bones);
  ReportBoundLookup(bound, animation, lookup, !bank.empty());
  if (lookup.status != ClipLookupStatus::kFound ||
      !MatchesBoundSet(lookup.clip, actor.animation_set)) {
    return std::nullopt;
  }
  SetLastResolvedClip(lookup.clip);
  return LiveBoundClip{.clip = {.bank = bank,
                                .header_offset = lookup.header_offset,
                                .bones = bones},
                       .address = bound};
}

const char* Describe(AnimationEventStatus status) {
  switch (status) {
    case AnimationEventStatus::kDone:
      return "done";
    case AnimationEventStatus::kNoScript:
      return "has a script in no registered bank";
    case AnimationEventStatus::kScriptOverrun:
      return "runs past its bank";
    case AnimationEventStatus::kReloadLimit:
      return "reloaded past the reload limit";
    case AnimationEventStatus::kDispatchLimit:
      return "dispatched past the event limit";
    case AnimationEventStatus::kTableOutOfRange:
      return "has an opcode past the length table";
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

// The module tables the events read: the lengths and weapon sounds in place,
// the event points copied out of their halfword rows.
class LiveEventTables {
 public:
  LiveEventTables() {
    for (std::size_t row = 0; row < kAnimationEventPointCount; ++row) {
      std::ranges::copy(VS::Actors::animationEventPoints[row],
                        points_[row].begin());
    }
  }

  [[nodiscard]] AnimationEventTables View() const {
    return {.lengths =
                std::span<const std::uint8_t>(VS::Actors::animationEventLengths)
                    .first(kAnimationEventOpcodes),
            .weapon_sounds =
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

// The record and pose an event run acts on. The script cursor is kept as an
// address into its bank: the pose's own bank, or the bound bank a restart
// starts it in.
class LiveEventHost final : public AnimationEventHost {
 public:
  LiveEventHost(VS::Actors::ActorRecord& actor, VS::Actors::AnimationPose& pose,
                std::uint8_t* bound_bank,
                std::optional<std::uint16_t> bound_length = std::nullopt)
      : actor_(actor),
        pose_(pose),
        bound_bank_(bound_bank),
        bound_length_(bound_length),
        id_(static_cast<int>(actor.instance.slot)) {}

  [[nodiscard]] std::optional<EventScript> Script() const override {
    if (const auto* native = LiveNativePose(actor_, pose_);
        native != nullptr && native->bank) {
      return native->events ? std::optional<EventScript>(*native->events)
                            : std::nullopt;
    }
    const auto location = LocateInSequenceBank(pose_.event_script);
    if (!location) {
      return std::nullopt;
    }
    return EventScriptPosition{.bank = location->bank,
                               .offset = location->offset};
  }
  void StoreCursor(const EventScript& script, std::uint16_t frame) override {
    if (const auto* cursor = std::get_if<NativeEventCursor>(&script)) {
      auto* native = LiveNativePose(actor_, pose_);
      if (native == nullptr) {
        ReportEventProblem(AnimationEventStatus::kNoScript, 0);
        return;
      }
      native->events = *cursor;
      pose_.event_script = nullptr;
      pose_.next_event_frame = frame;
      return;
    }
    const auto* position = std::get_if<EventScriptPosition>(&script);
    if (position == nullptr) {
      ReportEventProblem(AnimationEventStatus::kNoScript, 0);
      return;
    }
    std::uint8_t* bank = WritableBank(position->bank);
    if (bank == nullptr) {
      ReportEventProblem(AnimationEventStatus::kNoScript, 0);
      return;
    }
    pose_.event_script = bank + position->offset;
    pose_.next_event_frame = frame;
    if (auto* native = LiveNativePose(actor_, pose_)) native->events.reset();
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
    return VS::Effects::LiveQueueActionImpactEffects(id_) != 0;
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

  // The writable address of `bank`: the bound bank, or the bank the pose's
  // script lies in.
  [[nodiscard]] std::uint8_t* WritableBank(
      std::span<const std::uint8_t> bank) const {
    if (bound_bank_ != nullptr && bound_bank_ == bank.data()) {
      return bound_bank_;
    }
    const auto location = LocateInSequenceBank(pose_.event_script);
    if (location && location->bank.data() == bank.data()) {
      return pose_.event_script - location->offset;
    }
    return nullptr;
  }

  VS::Actors::ActorRecord& actor_;
  VS::Actors::AnimationPose& pose_;
  std::uint8_t* bound_bank_;
  std::optional<std::uint16_t> bound_length_;
  int id_;
};

AnimationPoseState LoadPoseState(const VS::Actors::AnimationPose& pose) {
  return {.pose = LoadLiveSkeletalPose(pose),
          .frame = pose.frame,
          .next_event_frame = pose.next_event_frame,
          .event_offset = std::nullopt,
          .event_wait = pose.event_wait,
          .holding_last_frame = pose.holding_last_frame != 0,
          .animation_id = pose.animation_id};
}

void StorePoseState(const AnimationPoseState& state, std::uint8_t* bank,
                    VS::Actors::AnimationPose& pose) {
  StoreLiveSkeletalPose(state.pose, pose);
  pose.frame = state.frame;
  pose.next_event_frame = state.next_event_frame;
  pose.event_wait = state.event_wait;
  pose.holding_last_frame = state.holding_last_frame ? -1 : 0;
  pose.animation_id = state.animation_id;
  if (state.event_offset && bank != nullptr) {
    pose.event_script = bank + *state.event_offset;
  }
}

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

AnimationHeader FindLiveAnimationHeader(const VS::Actors::ActorRecord& actor,
                                        int animation_id) {
  return FindLiveHeader(actor, animation_id).header;
}

std::optional<AnimationClipRef> BoundLiveAnimationClip(
    const VS::Actors::ActorRecord& actor) {
  const auto bound = FindLiveBoundClip(actor);
  if (!bound) {
    return std::nullopt;
  }
  return bound->clip;
}

// decomp: BATTLE.PRG func_800AD714 (src/BATTLE/BATTLE.PRG/44F14.c:168)
int RunLiveAnimationEvents(VS::Actors::ActorRecord& actor,
                           VS::Actors::AnimationPose& pose, int mode) {
  if (mode < 0 || mode > static_cast<int>(AnimationEventMode::kFindImpact)) {
    VS::Core::Errorf(kChannel, "actor=%u animation event mode %d refused",
                     static_cast<unsigned>(actor.instance.slot), mode);
    return 0;
  }
  LiveEventHost host(actor, pose, nullptr);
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
    LiveEventHost host(actor, actor.blend_pose, nullptr,
                       native->pose.bank->clips[native->pose.clip].length);
    host.StoreCursor(*events, events->events->events.front().frame);
    const LiveEventTables tables;
    RunAnimationEvents(host, tables.View(), AnimationEventMode::kUnwind);
    return 0;
  }
  const std::optional<LiveBoundClip> bound = FindLiveBoundClip(actor);
  LiveEventHost host(actor, actor.blend_pose, bound ? bound->address : nullptr);
  const LiveEventTables tables;
  const std::optional<AnimationClipRef> clip =
      bound ? std::optional(bound->clip) : std::nullopt;
  if (RestartActorAnimationEvents(host, tables.View(), clip,
                                  actor.vertices_displaced != 0) ==
      EventRestart::kUnavailable) {
    VS::Core::Errorf(kChannel,
                     "cannot unwind actor=%u animation=%u: unavailable events",
                     static_cast<unsigned>(actor.instance.slot),
                     static_cast<unsigned>(actor.animation_id));
    return -1;
  }
  return 0;
}

// decomp: BATTLE.PRG func_800AD494 (src/BATTLE/BATTLE.PRG/40564.c:2138)
// A bank without a registered extent, or a map entry or header outside it,
// is reported and refused instead of returned.
std::intptr_t FindLiveActorAnimationHeader(void* actor, int animation_id,
                                           std::uint16_t** header_out) {
  if (header_out == nullptr) {
    VS::Core::Errorf(kChannel,
                     "Animation header lookup requires a header output");
    return 0;
  }
  *header_out = nullptr;
  if (actor == nullptr) {
    VS::Core::Errorf(kChannel, "Animation header lookup requires an actor");
    return 0;
  }
  const LiveHeader found = FindLiveHeader(
      *static_cast<const VS::Actors::ActorRecord*>(actor), animation_id);
  switch (found.header.status) {
    case AnimationHeaderStatus::kFound:
      *header_out = reinterpret_cast<std::uint16_t*>(
          found.address + found.header.header_offset);
      return BankHandle(found.address);
    case AnimationHeaderStatus::kNoClip:
      return BankHandle(found.address);
    case AnimationHeaderStatus::kNoEntry:
    case AnimationHeaderStatus::kNoBank:
    case AnimationHeaderStatus::kUnregisteredBank:
    case AnimationHeaderStatus::kMapOutsideBank:
    case AnimationHeaderStatus::kHeaderOutsideBank:
      return 0;
  }
  return 0;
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
  if (auto* native = LiveNativePose(*actor, *pose)) *native = {};
  const LiveHeader found = FindLiveHeader(*actor, actor->animation_id);
  std::optional<AnimationClipRef> clip;
  if (found.header.status == AnimationHeaderStatus::kFound) {
    clip = AnimationClipRef{.bank = found.header.bank,
                            .header_offset = found.header.header_offset,
                            .bones = actor->instance.bone_count};
  }
  AnimationPoseState state = LoadPoseState(*pose);
  const PoseStart start =
      InitializeActorAnimationPose(clip, actor->animation_id, state);
  StorePoseState(state, found.address, *pose);
  if (start == PoseStart::kOutOfBank) {
    VS::Core::Errorf(kChannel,
                     "actor=%u animation=%u has a clip start outside its bank",
                     static_cast<unsigned>(actor->instance.slot),
                     static_cast<unsigned>(actor->animation_id));
  }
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
