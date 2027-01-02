// Hand-maintained (tools/port/owned.csv).
#include "Effects/EffectRuntime.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "Core/Math/ScalarMath.hpp"
#include "Effects/EffectInstances.hpp"
#include "Effects/PrimaryEffect.hpp"

namespace VS::Effects {
namespace {
struct EffectIdRange {
  std::uint16_t first;
  std::uint16_t last;
};

// The secondary effects whose instances emit from their target toward the
// request's source instead of from the source toward the target.
constexpr std::array<EffectIdRange, 4> kTowardSourceEffects{{
    {.first = 23, .last = 23},
    {.first = 25, .last = 25},
    {.first = 40, .last = 41},
    {.first = 44, .last = 53},
}};

// Every secondary instance marks busy bit 1, except effect 54's, which mark
// bit 2.
constexpr std::uint16_t kAlternateBusyEffect = 54;
constexpr std::uint8_t kAlternateBusyBits = 4;
constexpr std::uint8_t kDefaultBusyBits = 2;

constexpr std::uint16_t kSourceActorEffectId = 0x38;

void SetPhase(PrimaryEffectRuntime& runtime, PrimaryEffectPhase phase) {
  PrimaryEffectState state = runtime.Primary();
  SetPrimaryEffectPhase(state, phase);
  runtime.SetPrimary(state);
}

// The pending-track bits of a package with `count` tracks: the original set
// bit `track & 31` of each, so 32 or more tracks set every bit.
[[nodiscard]] std::uint32_t PendingMask(std::uint8_t count) {
  if (count >= kPrimaryEffectTracks) {
    return ~std::uint32_t{0};
  }
  return (std::uint32_t{1} << count) - 1U;
}

// The curve sampling and particle forces that open an instance's frame.
void BeginInstanceFrame(LiveEffectInstance& instance,
                        EffectInstancePlayback& playback) {
  if (playback.HasCurves()) {
    playback.SampleCurves(playback.Frame(instance));
  }
  playback.UpdateParticleForces();
}

void AdvanceFrame(LiveEffectInstance& instance,
                  EffectInstancePlayback& playback) {
  playback.SetFrame(instance,
                    static_cast<std::uint16_t>(playback.Frame(instance) + 1U));
}

// The phases whose loads are still in flight: their release abandons the
// loads instead of releasing a bound package.
[[nodiscard]] bool LoadsInFlight(PrimaryEffectPhase phase) {
  return phase == PrimaryEffectPhase::kLoadingPurgeOverlay ||
         phase == PrimaryEffectPhase::kLoadingTextures ||
         phase == PrimaryEffectPhase::kLoadingPlugins ||
         phase == PrimaryEffectPhase::kLoadingPackage;
}

// The phases after ConfigureResources took the particle pool, until the
// action's release returned it.
[[nodiscard]] bool HoldsParticlePool(PrimaryEffectPhase phase) {
  return phase != PrimaryEffectPhase::kIdle &&
         phase != PrimaryEffectPhase::kLoadingPurgeOverlay &&
         phase != PrimaryEffectPhase::kReloadingMenu;
}

// The phases in which the action's tracks may have run: a weapon trail its
// timeline started may still wait for the timeline's fade key.
[[nodiscard]] bool TracksMayHaveRun(PrimaryEffectPhase phase) {
  return phase == PrimaryEffectPhase::kPlayingTracks ||
         phase == PrimaryEffectPhase::kAwaitingTrack;
}

// Releases what an effect in `phase` holds, in the order the action's
// release did (5BF94.c:5258).
void ReleaseEffect(PrimaryEffectRuntime& runtime, PrimaryEffectPhase phase) {
  if (runtime.HasSfxBank()) {
    runtime.UnbindSfxBank();
  }
  if (runtime.HasCutsceneStream()) {
    runtime.UnbindCutsceneStream();
  }
  runtime.StopVibration();
  if (LoadsInFlight(phase)) {
    runtime.AbandonLoads();
  } else {
    runtime.ReleasePackageResources();
  }
  if (HoldsParticlePool(phase)) {
    runtime.ReleaseParticlePool();
  }
  runtime.ReleaseToken(runtime.PrimaryToken());
  PrimaryEffectState state = runtime.Primary();
  state.loaded = false;
  runtime.SetPrimary(state);
  runtime.SetPrimaryToken(0);
  if (runtime.PurgeOverlayHeld()) {
    runtime.ReleasePurgeOverlay();
  }
  runtime.ResetCameraMotion();
}

// Native: a load in `phase` that failed releases what the effect holds and
// ends it through the menu reload, which has no request (#61). The original
// treated a refused read as loaded and played whatever its buffer held.
void FailLoad(PrimaryEffectRuntime& runtime, PrimaryEffectPhase phase) {
  ReleaseEffect(runtime, phase);
  PrimaryEffectState state = runtime.Primary();
  state.pending_tracks = 0;
  state.track_count = 0;
  state.started_tracks = 0;
  SetPrimaryEffectPhase(state, PrimaryEffectPhase::kReloadingMenu);
  runtime.SetPrimary(state);
}

// True once the load polled in `phase` has finished; a failed load ends the
// effect.
[[nodiscard]] bool LoadFinished(PrimaryEffectRuntime& runtime,
                                LoadProgress progress,
                                PrimaryEffectPhase phase) {
  if (progress == LoadProgress::kFailed) {
    FailLoad(runtime, phase);
  }
  return progress == LoadProgress::kDone;
}

// Phase kLoadingPurgeOverlay (5BF94.c:5184).
void FinishPurgeOverlay(PrimaryEffectRuntime& runtime) {
  if (!LoadFinished(runtime, runtime.PollPurgeOverlay(),
                    PrimaryEffectPhase::kLoadingPurgeOverlay)) {
    return;
  }
  runtime.WaitForOverlay();
  runtime.ConfigureResources();
  PrimaryEffectState state = runtime.Primary();
  if (runtime.ActionHasEffect() && !runtime.PackageOnDisc()) {
    SetPrimaryEffectPhase(state, PrimaryEffectPhase::kPlayingTracks);
    state.track_count = 0;
    state.started_tracks = 0;
  } else {
    SetPrimaryEffectPhase(state, PrimaryEffectPhase::kLoadingTextures);
  }
  runtime.SetPrimary(state);
  if (runtime.PurgeOverlayHeld()) {
    runtime.ReleasePurgeOverlay();
  }
}

// Phase kLoadingPackage (5BF94.c:5217).
void FinishPackage(PrimaryEffectRuntime& runtime) {
  if (!LoadFinished(runtime, runtime.PollPackage(),
                    PrimaryEffectPhase::kLoadingPackage)) {
    return;
  }
  runtime.BindPackage();
  SetPhase(runtime, PrimaryEffectPhase::kAwaitingTrack);
  const std::uint8_t count = runtime.PackageTrackCount();
  PrimaryEffectState state = runtime.Primary();
  state.track_count = count;
  state.started_tracks = 0;
  state.pending_tracks |= PendingMask(count);
  state.loaded = true;
  runtime.SetPrimary(state);
  VS::Content::DiscQueueSlot* slot = runtime.RequestMenuReload();
  runtime.SetMenuReloadSlot(slot);
  // The original enqueued a refused (null) request too; it reads nothing and
  // the reload skips it, so it is only kept from the queue (#282).
  if (slot != nullptr) {
    runtime.EnqueueMenuReload(*slot);
  }
}

// The end of phase kPlayingTracks once every track has played
// (5BF94.c:5258).
void ReleaseAction(PrimaryEffectRuntime& runtime) {
  ReleaseEffect(runtime, PrimaryEffectPhase::kPlayingTracks);
  SetPhase(runtime, PrimaryEffectPhase::kReloadingMenu);
}

// Phase kPlayingTracks (5BF94.c:5236).
void PlayTracks(PrimaryEffectRuntime& runtime) {
  LiveEffectInstance* instance = runtime.FirstPrimary();
  while (instance != nullptr) {
    LiveEffectInstance* next = runtime.Next(*instance);
    runtime.SetCurrent(*instance);
    BeginInstanceFrame(*instance, runtime);
    if (runtime.RunScript(*instance)) {
      AdvanceFrame(*instance, runtime);
    } else {
      runtime.DestroyPrimary(*instance);
    }
    instance = next;
  }
  if (runtime.FirstPrimary() != nullptr) {
    return;
  }
  const PrimaryEffectState state = runtime.Primary();
  if (state.started_tracks < state.track_count) {
    SetPhase(runtime, PrimaryEffectPhase::kAwaitingTrack);
    return;
  }
  ReleaseAction(runtime);
}

// Phase kReloadingMenu (5BF94.c:5296): false once the reload completes.
[[nodiscard]] bool FinishMenuReload(PrimaryEffectRuntime& runtime) {
  VS::Content::DiscQueueSlot* slot = runtime.MenuReloadSlot();
  if (slot != nullptr) {
    if (!runtime.MenuReloadLoaded(*slot)) {
      return true;
    }
    runtime.ReleaseMenuReload(*slot);
    runtime.SetMenuReloadSlot(nullptr);
  }
  SetPhase(runtime, PrimaryEffectPhase::kIdle);
  return false;
}

// One frame of a secondary instance; returns its busy bits.
[[nodiscard]] std::uint8_t PlaySecondary(LiveEffectInstance& instance,
                                         SecondaryEffectRuntime& runtime) {
  const std::optional<SecondaryEffectPhase> phase =
      ToSecondaryEffectPhase(runtime.PhaseOf(instance));
  if (phase == SecondaryEffectPhase::kStarting) {
    runtime.AcquireParticlePool();
    runtime.SetPhase(instance, SecondaryEffectPhase::kPlaying);
  } else if (phase == SecondaryEffectPhase::kPlaying) {
    BeginInstanceFrame(instance, runtime);
    UpdateEffectRenderers(instance, runtime);
    if (!runtime.RunScript(instance)) {
      const std::uint8_t busy = runtime.BusyBits(instance);
      runtime.DestroySecondary(instance);
      runtime.ReleaseParticlePool();
      return busy;
    }
    AdvanceFrame(instance, runtime);
  }
  return runtime.BusyBits(instance);
}
}  // namespace

// decomp: func_800CE67C (src/BATTLE/BATTLE.PRG/5BF94.c:4619)
void ResetEffectInstances(EffectRuntimeRecords& records) {
  SetPrimaryEffectPhase(records.primary, PrimaryEffectPhase::kIdle);
  records.primary.started_tracks = 0;
  records.primary.track_count = 0;
  records.primary.loaded = false;
  records.primary_token = 0;
  records.secondary_instances = nullptr;
  records.current_instance = nullptr;
  records.unused_primary_word = 0;
  records.primary_instances = nullptr;
  records.first_curve_sample = 0;
  records.action_variant = 0;
  records.menu_reload_slot = nullptr;
  records.tokens = {};
}

// decomp: func_800CE64C (src/BATTLE/BATTLE.PRG/5BF94.c:4612)
void InitEffectRuntime(EffectRuntimeStartup& startup) {
  startup.ResetInstances();
  startup.InitializeResources();
  startup.ResetParticlePoolReferences();
}

// decomp: func_800CE9B0 (src/BATTLE/BATTLE.PRG/5BF94.c:4735)
bool UpdatePrimaryEffects(PrimaryEffectRuntime& runtime) {
  switch (runtime.Primary().phase) {
    case PrimaryEffectPhase::kIdle:
      return false;
    case PrimaryEffectPhase::kLoadingPurgeOverlay:
      FinishPurgeOverlay(runtime);
      return true;
    case PrimaryEffectPhase::kLoadingTextures:
      if (LoadFinished(runtime, runtime.PollTextures(),
                       PrimaryEffectPhase::kLoadingTextures)) {
        SetPhase(runtime, PrimaryEffectPhase::kLoadingPlugins);
      }
      return true;
    case PrimaryEffectPhase::kLoadingPlugins:
      if (LoadFinished(runtime, runtime.PollPlugins(),
                       PrimaryEffectPhase::kLoadingPlugins)) {
        SetPhase(runtime, PrimaryEffectPhase::kLoadingPackage);
        runtime.WaitForOverlay();
      }
      return true;
    case PrimaryEffectPhase::kLoadingPackage:
      FinishPackage(runtime);
      return true;
    case PrimaryEffectPhase::kPlayingTracks:
      PlayTracks(runtime);
      return true;
    case PrimaryEffectPhase::kReloadingMenu:
      return FinishMenuReload(runtime);
    case PrimaryEffectPhase::kAwaitingTrack:
      return true;
  }
  // A phase number the runtime never sets.
  return true;
}

// decomp: func_800CED60 (src/BATTLE/BATTLE.PRG/5BF94.c:4886)
std::uint8_t UpdateSecondaryEffects(SecondaryEffectRuntime& runtime) {
  std::uint8_t busy = 0;
  LiveEffectInstance* instance = runtime.FirstSecondary();
  while (instance != nullptr) {
    runtime.SetCurrent(*instance);
    LiveEffectInstance* next = runtime.Next(*instance);
    busy |= PlaySecondary(*instance, runtime);
    instance = next;
  }
  return busy;
}

// decomp: func_800CEF74 (src/BATTLE/BATTLE.PRG/5BF94.c:4964)
TrackStart StartEffectTrack(int track, PrimaryEffectRuntime& runtime) {
  runtime.SelectPackage(ActivePackage::kAction);
  if (!CanStartTrack(runtime.Primary())) {
    return TrackStart::kNotReady;
  }
  if (track < 0 || track >= kPrimaryEffectTracks) {
    return TrackStart::kRefused;
  }
  const std::uint32_t bit = std::uint32_t{1} << static_cast<unsigned>(track);
  if ((runtime.Primary().pending_tracks & bit) == 0) {
    return TrackStart::kNotPending;
  }
  if (!runtime.SpawnTrack(track, runtime.PrimaryToken())) {
    return TrackStart::kRefused;
  }
  SetPhase(runtime, PrimaryEffectPhase::kPlayingTracks);
  PrimaryEffectState state = runtime.Primary();
  state.started_tracks = Core::Math::WrappingAdd(state.started_tracks, 1);
  state.pending_tracks &= ~bit;
  runtime.SetPrimary(state);
  return TrackStart::kStarted;
}

// decomp: func_800CF060 (src/BATTLE/BATTLE.PRG/5BF94.c:4992)
std::uint8_t UpdateEffectRuntime(EffectRuntimeFrame& frame) {
  frame.SetBufferIndex(static_cast<std::uint8_t>(1U - frame.BufferIndex()));
  frame.SelectPackage(ActivePackage::kAction);
  const bool primary_busy = frame.UpdatePrimary();
  frame.SelectPackage(ActivePackage::kSecondary);
  const std::uint8_t secondary_busy = frame.UpdateSecondary();
  frame.SelectPackage(ActivePackage::kAction);
  if (frame.PrimaryPhase() == PrimaryEffectPhase::kPlayingTracks) {
    frame.UpdateCameraMotion();
  }
  return static_cast<std::uint8_t>((primary_busy ? 1U : 0U) | secondary_busy);
}

// decomp: func_800CF0E8 (src/BATTLE/BATTLE.PRG/5BF94.c:5009)
std::uint8_t BeginActionEffect(const ActionEffectStart& start,
                               PrimaryEffectRuntime& runtime) {
  AbandonActionEffect(runtime);
  runtime.StoreActionRequest();
  if (start.variant != 0 && start.source_type == kActorBoneEndpoint) {
    // The original also stored the third argument's low byte at the
    // write-only D_800F54A9 (BATTLE.PRG 0x800CF15C).
    runtime.SetActionVariant(static_cast<std::uint8_t>(start.variant));
  }
  runtime.SetPrimaryToken(runtime.AllocateToken());
  runtime.SelectPackage(ActivePackage::kAction);
  runtime.CaptureSavedCamera();
  runtime.CaptureEffectCamera();
  SetPhase(runtime, PrimaryEffectPhase::kLoadingPurgeOverlay);
  return runtime.PrimaryToken();
}

// decomp: func_800CF1A8 (src/BATTLE/BATTLE.PRG/5BF94.c:5027)
void ClearPrimaryEffects(PrimaryEffectRuntime& runtime) {
  LiveEffectInstance* instance = runtime.FirstPrimary();
  runtime.StopVibration();
  while (instance != nullptr) {
    LiveEffectInstance* next = runtime.Next(*instance);
    if (runtime.HasTimeline(*instance)) {
      runtime.FreeTimeline(*instance);
    }
    runtime.DestroyPrimary(*instance);
    instance = next;
  }
}

void AbandonActionEffect(PrimaryEffectRuntime& runtime) {
  const PrimaryEffectPhase phase = runtime.Primary().phase;
  if (phase == PrimaryEffectPhase::kIdle) {
    return;
  }
  runtime.SelectPackage(ActivePackage::kAction);
  if (phase != PrimaryEffectPhase::kReloadingMenu) {
    ClearPrimaryEffects(runtime);
    // Native: the cleared timelines' fade keys never run, so the weapon
    // trails they started end now (#626).
    if (TracksMayHaveRun(phase)) {
      runtime.EndBoneTrails();
    }
    ReleaseEffect(runtime, phase);
  }
  if (VS::Content::DiscQueueSlot* slot = runtime.MenuReloadSlot();
      slot != nullptr) {
    if (!runtime.MenuReloadLoaded(*slot)) {
      runtime.CancelMenuReload(*slot);
    }
    runtime.ReleaseMenuReload(*slot);
    runtime.SetMenuReloadSlot(nullptr);
  }
  PrimaryEffectState state = runtime.Primary();
  SetPrimaryEffectPhase(state, PrimaryEffectPhase::kIdle);
  state.pending_tracks = 0;
  state.track_count = 0;
  state.started_tracks = 0;
  state.loaded = false;
  runtime.SetPrimary(state);
}

bool EmitsTowardSource(std::uint16_t effect_id) {
  return std::ranges::any_of(
      kTowardSourceEffects, [effect_id](const EffectIdRange& range) {
        return effect_id >= range.first && effect_id <= range.last;
      });
}

std::uint8_t SecondaryBusyBits(std::uint16_t effect_id) {
  return effect_id == kAlternateBusyEffect ? kAlternateBusyBits
                                           : kDefaultBusyBits;
}

// decomp: func_800CF218 (src/BATTLE/BATTLE.PRG/5BF94.c:5044)
std::uint8_t SpawnSecondaryEffects(const SecondaryEffectRequest& request,
                                   std::int32_t parameter,
                                   SecondaryEffectSpawner& spawner) {
  if (!spawner.HasPackage() || request.target_count == 0) {
    return 0;
  }
  const std::uint8_t token = spawner.AllocateToken();
  spawner.StoreRequest();
  const std::size_t targets =
      std::min<std::size_t>(request.target_count, kActionEffectTargets);
  bool started = false;
  for (std::size_t target = 0; target < targets; ++target) {
    LiveEffectInstance* instance = spawner.CreateSecondary(
        {.target = target,
         .toward_source = EmitsTowardSource(request.effect_id),
         .priority = spawner.TargetType(target),
         .script_index = request.effect_id,
         .token = token});
    if (instance == nullptr) {
      continue;
    }
    spawner.StartSecondary(*instance, parameter, request.effect_id,
                           SecondaryBusyBits(request.effect_id));
    spawner.SetPhase(*instance, SecondaryEffectPhase::kStarting);
    started = true;
  }
  if (!started) {
    if (token != 0) spawner.ReleaseToken(token);
    return 0;
  }
  return token;
}

// decomp: func_800CF3F8 (src/BATTLE/BATTLE.PRG/5BF94.c:5097)
std::uint8_t BeginSecondaryEffects(const SecondaryEffectRequest& request,
                                   std::int32_t parameter,
                                   SecondaryEffectSpawner& spawner) {
  spawner.SelectPackage(ActivePackage::kSecondary);
  spawner.CaptureSavedCamera();
  spawner.CaptureEffectCamera();
  return SpawnSecondaryEffects(request, parameter, spawner);
}

// decomp: func_800CF8BC (src/BATTLE/BATTLE.PRG/5BF94.c:5262)
SourceActorEffect MakeSourceActorEffect(std::uint8_t actor) {
  return {.effect_id = kSourceActorEffectId,
          .target_count = 1,
          .other_count = 0,
          .source_type = kActorBoneEndpoint,
          .actor = actor,
          .part = 0,
          .target_type = kPositionEndpoint,
          .target_x = 0,
          .target_y = 0,
          .target_z = 0};
}

// decomp: func_800CF920 (src/BATTLE/BATTLE.PRG/5BF94.c:5277)
void ClearActionEffectMode(std::uint8_t& action_variant) { action_variant = 0; }
}  // namespace VS::Effects
