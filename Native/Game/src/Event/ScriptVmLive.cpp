#include "Event/ScriptVmLive.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

#include "Actors/ActorMotionLive.hpp"
#include "Actors/ActorSpawningLive.hpp"
#include "Actors/ActorStateLive.hpp"
#include "Actors/AnimationControlLive.hpp"
#include "Audio/MusicLive.hpp"
#include "Audio/SfxLive.hpp"
#include "Battle/AbilitiesLive.hpp"
#include "Battle/RewardFlowLive.hpp"
#include "Boot/SessionLive.hpp"
#include "Content/AssetCatalog.hpp"
#include "Content/DataStore.hpp"
#include "Content/EventScript.hpp"
#include "Content/EventScriptLoading.hpp"
#include "Content/SplashImages.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/Log.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Core/Runtime.hpp"
#include "Diagnostics/SceneTrace.hpp"
#include "Effects/ScreenDistortion/ScreenOverlaysLive.hpp"
#include "Event/Actors.hpp"
#include "Event/EventCameraControlLive.hpp"
#include "Event/EventCameraFrameLive.hpp"
#include "Event/EventCameraOwnershipLive.hpp"
#include "Event/EventCameraTrackLive.hpp"
#include "Event/EventScreenTweensLive.hpp"
#include "Event/ScriptActorCommands.hpp"
#include "Event/ScriptActorCommandsLive.hpp"
#include "Event/ScriptActors.hpp"
#include "Event/ScriptAudio.hpp"
#include "Event/ScriptCamera.hpp"
#include "Event/ScriptControlOpcodes.hpp"
#include "Event/ScriptEffectCommandsLive.hpp"
#include "Event/ScriptEffects.hpp"
#include "Event/ScriptField.hpp"
#include "Event/ScriptRoomCommands.hpp"
#include "Event/ScriptScreen.hpp"
#include "Event/ScriptScreenCommands.hpp"
#include "Event/ScriptSplashCommands.hpp"
#include "Event/ScriptVmLiveState.hpp"
#include "Field/BackgroundLive.hpp"
#include "Field/CameraLive.hpp"
#include "Field/CameraLiveState.hpp"
#include "Field/CollisionMapLive.hpp"
#include "Field/EnvironmentLive.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/PlatformPlacementLive.hpp"
#include "Field/RoomEffectsLive.hpp"
#include "Field/RoomLoadingLive.hpp"
#include "Field/RoomRenderingLive.hpp"
#include "Field/RoomStateLive.hpp"
#include "Field/TransitionsLive.hpp"
#include "Input/Actions.hpp"
#include "Input/ControllerLive.hpp"
#include "Input/ControllerLiveState.hpp"
#include "Items/InventoryLive.hpp"
#include "Menu/TextBoxStateLive.hpp"
#include "Render/DisplayControlLive.hpp"
#include "Render/GimImagesLive.hpp"
#include "Render/PaletteAnimationLive.hpp"
#include "Render/RoomDrawLive.hpp"
#include "Render/UiPacketsLive.hpp"
#include "State/SceneTimerLive.hpp"
#include "State/ScriptFlagsLive.hpp"

namespace VS::Event {
namespace {

// The typed program of event `id` (an event file or the subroutine), or null
// after logging why it cannot run.
ScriptProgramLease LoadEventProgram(std::string_view id) {
  const Content::DataStore* store = Content::DataStore::Get();
  if (store == nullptr) {
    VS::Core::LogError("event", "{}: no data is open", id);
    return {};
  }
  auto script = Content::LoadEventScript(*store, id);
  if (!script) {
    VS::Core::LogError("event", "{}", script.error());
    return {};
  }
  auto program = MakeScriptProgram(**script, id);
  if (!program) {
    VS::Core::LogError("event", "{}", program.error());
    return {};
  }
  return std::move(*program);
}

// The timer modes (counting up, counting down) and the reset scopes the
// timer opcode 0x5A selects.
// decomp: battleTimerModes (D_800E9BF4, file offset 0x813F4) and
// battleTimerLifetimes (D_800E9BF8, 0x813F8; src/BATTLE/BATTLE.PRG/4DEA8.c:311,
// used at :2390)
constexpr std::array<std::int16_t, 2> kSceneTimerModes{1, 2};
constexpr std::array<std::int16_t, 4> kSceneTimerResetScopes{0, 1, 2, 3};
// The camera pitches special operation 10 selects.
// decomp: D_800E9C00 (file offset 0x81400; src/BATTLE/BATTLE.PRG/4DEA8.c:313,
// used at :3352)
constexpr std::array<std::int16_t, 4> kCameraPitchPresets{0, -128, -768, 0x66};

// 4A0A8.c / 573B8.c. Only scalar compatibility state remains in the module;
// source ownership, file destinations, cursors, return positions and the
// execution state (ScriptExecution) do not.
class LiveVmHost final : public ScriptVmHost {
 public:
  LiveVmHost() noexcept = default;
  mutable ScriptSourceMounts sources;
  RoomEventLease room;
  std::array<ScriptLocation, kScriptThreadCount> cursors{};
  ScriptLocation return_to;
  ScriptExecution execution;
  // The program whose dialog, frame styles and vibrations the event uses.
  ScriptProgramLease data;
  // The converted BATTLE.PRG subroutine, loaded with the first event.
  ScriptProgramLease subroutine;
  std::array<EasingCurve, kCustomEasingCurveCount> curves{};
  std::array<ScriptOpcodeTable, 2> opcodes{
      RegisteredScriptOpcodes(ScriptDispatch::kNormal),
      RegisteredScriptOpcodes(ScriptDispatch::kSkip)};

  void Refuse(ScriptVmRefusal reason, int value) override {
    VS::Core::Warnf("event", "Script VM refused: reason=%d value=%d",
                    static_cast<int>(reason), value);
  }
  void NoteInvalidOpcode(const ScriptInstruction& instruction) override {
    VS::Core::Warnf(
        "event", "Unknown opcode: thread=%d region=%d index=%u opcode=%d",
        instruction.thread, static_cast<int>(instruction.location.region),
        instruction.location.index,
        static_cast<int>(instruction.command.opcode));
  }
  void NoteUndefinedSpecialOperation(int operation) override {
    VS::Core::Warnf("event", "Undefined special operation: %d", operation);
  }
  void NoteCutsceneSkip(int thread) override {
    VS::Core::Debugf("event", "Skip event=%d thread=%d", eventId, thread);
  }
  const ScriptProgram* Program(ScriptRegion region) const override {
    const auto program = sources.Borrow(region);
    if (!program) {
      VS::Core::Warnf(
          "event", "Script source borrow refused: region=%d reason=%d",
          static_cast<int>(region), static_cast<int>(program.error()));
      return nullptr;
    }
    return *program;
  }
  std::uint64_t RegionGeneration(ScriptRegion region) const override {
    const auto source = sources.Lease(region);
    if (!source) {
      VS::Core::Warnf(
          "event", "Script source lease refused: region=%d reason=%d",
          static_cast<int>(region), static_cast<int>(source.error()));
      return 0;
    }
    return source->Generation();
  }
  ScriptFlow RunOpcode(ScriptLocation location, int thread) override;
  std::span<const std::int16_t> SceneTimerModes() const override {
    return kSceneTimerModes;
  }
  std::span<const std::int16_t> SceneTimerScopes() const override {
    return kSceneTimerResetScopes;
  }
  std::span<const std::int16_t> CameraPitchPresets() const override {
    return kCameraPitchPresets;
  }
  PlaybackPhase Phase() const override {
    return static_cast<PlaybackPhase>(playbackPhase);
  }
  void SetPhase(PlaybackPhase phase) override {
    playbackPhase = static_cast<std::uint8_t>(phase);
  }
  bool StartConfirmed() const override { return isStartConfirmed != 0; }
  void SetStartConfirmed(bool value) override {
    isStartConfirmed = static_cast<std::uint8_t>(value);
  }
  EventSource Source() const override {
    return static_cast<EventSource>(eventSource);
  }
  void SetSource(EventSource source) override {
    eventSource = static_cast<std::uint16_t>(source);
  }
  std::int16_t EventId() const override { return eventId; }
  void SetEventId(std::int16_t id) override { eventId = id; }
  bool MainThreadFinished() const override {
    return execution.main_thread_finished;
  }
  void SetMainThreadFinished(bool value) override {
    execution.main_thread_finished = value;
  }
  bool ChainedEventLoaded() const override { return isChainedEventLoaded != 0; }
  void SetChainedEventLoaded(bool value) override {
    isChainedEventLoaded = value;
  }
  std::int16_t RoomChangeState() const override { return roomChangeState; }
  void SetRoomChangeState(std::int16_t state) override {
    roomChangeState = state;
  }
  bool FieldCameraRestoreScripted() const override {
    return isFieldCameraRestoreScripted != 0;
  }
  void SetFieldCameraRestoreScripted(bool value) override {
    isFieldCameraRestoreScripted = value;
  }
  bool ScanlineOverlayEnabled() const override {
    return isScanlineOverlayEnabled != 0;
  }
  void SetScanlineOverlayEnabled(bool value) override {
    isScanlineOverlayEnabled = static_cast<std::uint8_t>(value);
  }
  // The original stores the spread sign bit of opcode 0x61's operand: 0xFF
  // while a scripted texture LOD depth is kept.
  void SetScriptBackdropEnabled(bool value) override {
    constexpr std::uint8_t kLodDepthKept = 0xFF;
    isScriptBackdropEnabled = value ? kLodDepthKept : std::uint8_t{0};
  }
  bool MenuTransitionActive() const override {
    return isMenuTransitionActive != 0;
  }
  void SetMenuTransitionActive(bool value) override {
    isMenuTransitionActive = static_cast<std::uint8_t>(value);
  }
  void SetAmbientSoundSuspended(bool value) override {
    isAmbientSoundSuspended = static_cast<char>(value);
  }
  ScriptLocation ThreadCursor(int thread) const override {
    return cursors.at(static_cast<std::size_t>(thread));
  }
  void SetThreadCursor(int thread, ScriptLocation cursor) override {
    cursors.at(static_cast<std::size_t>(thread)) = cursor;
  }
  std::int16_t WaitFrames(int thread) const override {
    return execution.wait_frames.at(static_cast<std::size_t>(thread));
  }
  void SetWaitFrames(int thread, std::int16_t frames_left) override {
    execution.wait_frames.at(static_cast<std::size_t>(thread)) = frames_left;
  }
  ScriptLocation SubroutineReturn() const override { return return_to; }
  void SetSubroutineReturn(ScriptLocation location) override {
    return_to = location;
  }
  std::uint8_t LoopCounter(int counter) const override {
    return execution.loop_counters.at(static_cast<std::size_t>(counter));
  }
  void SetLoopCounter(int counter, std::uint8_t value) override {
    execution.loop_counters.at(static_cast<std::size_t>(counter)) = value;
  }
  std::int8_t CachedFlag() const override { return execution.cached_flag; }
  void SetCachedFlag(std::int8_t value) override {
    execution.cached_flag = value;
  }
  CutsceneSkip SkipState() const override { return execution.skip; }
  void SetSkipState(CutsceneSkip state) override { execution.skip = state; }
  bool SkipForced() const override { return execution.skip_forced; }
  void SetSkipForced(bool value) override { execution.skip_forced = value; }
  bool StopsMusicOnSkip() const override {
    return execution.stops_music_on_skip;
  }
  void SetStopsMusicOnSkip(bool value) override {
    execution.stops_music_on_skip = value;
  }
  void SetScriptData(ScriptLocation location) override {
    data.reset();
    if (!location.Present()) {
      return;
    }
    auto source = sources.Lease(location.region);
    if (!source || source->View(location) == nullptr) {
      Refuse(ScriptVmRefusal::kStaleScriptRegion,
             static_cast<int>(location.region));
      return;
    }
    data = source->SharedProgram();
  }
  EasingCurve CustomEasingCurve(int curve) const override {
    return curves.at(static_cast<std::size_t>(curve));
  }
  void SetCustomEasingCurve(int curve, EasingCurve value) override {
    curves.at(static_cast<std::size_t>(curve)) = value;
  }
  void SetTextBoxAwaitingClose(int box, bool value) override {
    isTextBoxAwaitingClose[box] = static_cast<std::uint8_t>(value);
  }
  void SetWeaponTransitionPending(bool value) override {
    weaponTransitionPending = static_cast<std::uint8_t>(value);
  }
  void SetTextSelectionActive(bool value) override {
    isTextSelectionActive = static_cast<std::uint8_t>(value);
  }
  void SetEffectWaitPending(bool value) override {
    isEffectWaitPending = value;
  }
  void CancelImageTweens() override {
    weatherTween.duration_frames = 0;
    for (auto& tween : std::span{splashTweens}.first<kImageTweenCount>()) {
      tween.duration_frames = 0;
    }
  }
  void CaptureEventMusicSlot() override {
    musicSlot = static_cast<char>(Audio::LiveCurrentMusicSlot());
  }
  bool ScriptControlledActor(int actor) const override {
    return scriptControlledActors[actor] != 0;
  }
  void ClearScriptControlledActors() override {
    std::fill_n(scriptControlledActors, kScriptControlledActorCount, 0);
  }
  bool BindRoomDoorSource(std::size_t entry) override {
    const auto mounted = sources.MountRoomDoor(room, entry);
    if (!mounted) {
      VS::Core::Warnf("event",
                      "Door source binding refused: entry=%zu reason=%d", entry,
                      static_cast<int>(mounted.error()));
    }
    return mounted.has_value();
  }
  EventFileStatus EventFile() const override;
  bool QueueEventFileLoad(int id, EventBuffer destination) override;
  void ReleaseEventFile() override;
  void CancelEventFile() override;
  void ClearEventFile() override;
  bool AllocateChainedEventBuffer() override;
  bool AdoptChainedEvent() override;
  void DiscardChainedEventBuffer() override;
  bool AllocateEventBuffers() override;
  std::uint8_t Flag(int flag) const override {
    return State::LiveScriptFlag(flag);
  }
  void SetFlag(int flag, std::uint8_t value) override {
    State::SetLiveScriptFlag(flag, value);
  }
  std::uint32_t HeldButtons() const override {
    return VS::Input::LiveButtons().pressed;
  }
  void ClearHeldButtons() override { VS::Input::buttonsPressed = 0; }
  bool StartPressed() const override {
    return VS::Input::LiveActions().pressed.Contains(VS::Input::Action::kStart);
  }
  std::uint8_t PressedButtonsLowByte() const override {
    return VS::Input::LowButtonByte(VS::Input::LiveButtons().pressed);
  }
  int PreviousButtons() const override {
    return static_cast<int>(VS::Input::LiveButtons().previous);
  }
  int CountInventoryItem(int item) override {
    return Items::CountLiveInventoryItem(item);
  }
  void StartSceneTimer(int mode, int scope, int duration) override {
    State::StartLiveSceneTimer(mode, scope, duration);
  }
  void ResetSceneTimer() override { State::ResetLiveSceneTimer(); }
  void SetTickSpeed(int speed) override { State::SetLiveTickSpeed(speed); }
  bool DismissTextBox(int box) override {
    return VS::Menu::DismissLiveTextBox(box) != 0;
  }
  bool UpdateRewardSequence() override {
    return Battle::UpdateLiveRewardSequence() != 0;
  }
  void BeginEventRewardResults() override {
    Battle::BeginLiveEventRewardResults();
  }
  void RunEndingAndReturnToTitle() override {
    Boot::RunEndingAndReturnToTitleLive();
  }
  bool IsActionUnlocked(int action) override {
    return Battle::LiveIsActionUnlocked(action) != 0;
  }
  void UnlockAction(int action) override { Battle::LiveUnlockAction(action); }
  int CountActorsByDisposition(int disposition) override {
    return Actors::CountLiveActorsByDisposition(disposition);
  }
  int FindActorByModelId(int model) override {
    return Actors::FindLiveActorByModelId(model);
  }
  void ApplySpecialOperation(SpecialOperation operation, int argument) override;
  void InitializeEventCamera() override { InitializeEventCameraEntry(); }
  // F01215 (func_800BBDDC) only forwarded to the high-end free; retired.
  void FreeEventCamera() override {
    Core::Memory::FreeLiveFromHighEnd(cameraWorkspace);
  }
  void UpdateEventCameraOrigin() override { UpdateEventCameraOriginEntry(); }
  void RestoreEventFieldCamera() override {
    RestoreEventFieldCameraEntry(-1, -1);
  }
  void UpdateEventCameraTracks() override { UpdateEventCameraTracksEntry(); }
  void UpdateEventScreenTransforms() override {
    UpdateEventScreenTransformsEntry();
  }
  void ApplyEventCameraState() override { ApplyEventCameraStateEntry(); }
  std::uint8_t EventCameraCompletionMask() override {
    return static_cast<std::uint8_t>(EventCameraCompletionMaskEntry());
  }
  void UpdateImageTweens() override { UpdateLiveImageTweens(); }
  void UpdateWeatherTween() override { UpdateLiveWeatherTween(); }
  void DrawScanlineOverlay() override { DrawLiveScanlineOverlay(); }
  void TransformPalettes(const ScriptCommand& command) override {
    static_cast<void>(
        ScriptTransformPalettes(ScriptInstruction{.command = command}, *this));
  }
  void MoveTextureRectangle(const TextureMove& move) override {
    const Render::ScreenRect source{move.x, move.y, move.width, move.height};
    Render::QueueLiveTextureRectangleMove(source, move.destination_x,
                                          move.destination_y);
  }
  void BeginSkipFadeOut() override {
    constexpr int kFadeOpacity = 0xFF;
    Field::LiveBeginScreenFadeOut(0, kFadeOpacity, 0);
  }
  void DisableDisplay() override { Render::DisableLiveDisplay(); }
  void ReturnAllActorsToIdle() override { Actors::ReturnAllLiveActorsToIdle(); }
  void ResetActorMovement(int actor) override {
    Actors::ResetLiveActorMovement(actor);
  }
  bool ActorPresent(int actor) override {
    return Actors::LiveActorAtSlot(actor) != nullptr;
  }
  void PlayActorIdleAnimation(int actor) override {
    Actors::PlayLiveActorAnimation(actor, 1, 0, 0);
  }
  void StopEventMusic() override { Audio::LiveStopMusicSlotPlayback(0); }
  void StopAllSfx() override { Audio::LiveStopAllSfxPlayback(); }
  void StopScriptVibration() override {
    constexpr int kEventOwner = 2;
    Input::StopLiveVibrationPatterns(0, kEventOwner);
  }
  void RestartRoomEffectSound() override {
    Field::LiveRestartRoomEffectSound();
  }
  void SetMovingPlatformVisibility(int platform, int visibility) override {
    static_cast<void>(
        Field::SetLiveMovingPlatformVisibility(platform, visibility));
  }
  void SetRoomTextureLodDepth(int depth) override {
    Render::SetRoomTextureLodDepth(Render::LiveRoomClipState(), depth);
  }
  void SetRoomGeometryDrawMode(int mode) override {
    VS::Field::roomGeometryDrawMode = mode;
  }
  void ShowRoomGeometryGroup(int group) override {
    static_cast<void>(Field::LiveShowRoomGeometryGroup(group));
  }
  void HideRoomGeometryGroup(int group) override {
    static_cast<void>(Field::LiveHideRoomGeometryGroup(group));
  }
  void SwapRoomGeometryGroupFlags(int first_group, int second_group) override {
    static_cast<void>(
        Field::LiveSwapRoomGeometryGroupFlags(first_group, second_group));
  }
  void SetCollisionCellBlocked(const CollisionCellChange& change) override {
    static_cast<void>(Field::SetLiveCollisionCellBlocked(
        change.tile_x, change.tile_z, change.layer, change.blocked));
  }
  void AddRoomGeometryDepthBias(int group, int depth_bias) override {
    static_cast<void>(Field::LiveAddRoomGeometryDepthBias(group, depth_bias));
  }
  void SetTiledBackgroundEnabled(int enabled) override {
    Field::LiveSetTiledBackgroundEnabled(enabled);
  }
  void QueueTiledBackgroundLoad(int texture_page) override {
    static_cast<void>(Field::LiveQueueTiledBackgroundLoad(texture_page));
  }
  bool FinishTiledBackgroundLoad() override {
    return Field::LiveFinishTiledBackgroundLoad() != 0;
  }
  void ReleaseTiledBackground() override {
    static_cast<void>(Field::LiveReleaseTiledBackground());
  }
  void SetRoomBackgroundOffset(int offset_x, int offset_y) override {
    Field::LiveSetRoomBackgroundOffset(offset_x, offset_y);
  }
  void SetBackgroundParallaxScale(int parallax_x, int parallax_y) override {
    Field::LiveSetBackgroundParallaxScale(parallax_x, parallax_y);
  }
  void SetFirstPersonViewDisabled(bool disabled) override {
    static_cast<void>(Field::LiveSetFirstPersonViewDisabled(disabled ? 1 : 0));
  }
  int ScreenTransitionPhase() override {
    return Field::LiveScreenTransitionPhase();
  }
  void BeginScreenFadeOut(const ScreenTransitionRequest& request) override {
    Field::LiveBeginScreenFadeOut(request.effect, request.speed,
                                  request.wipe_angle);
  }
  void BeginScreenFadeIn(const ScreenTransitionRequest& request) override {
    Field::LiveBeginScreenFadeIn(request.effect, request.speed,
                                 request.wipe_angle);
  }
  void SetTransitionWipeAngle(int wipe_angle) override {
    Field::LiveSetTransitionWipeAngle(wipe_angle);
  }
  void ConfigureScreenTransition(
      const ScreenTransitionRequest& request) override {
    Field::LiveConfigureScreenTransition(request.effect, request.speed,
                                         request.wipe_angle);
  }
  void EnableDisplay() override { Render::EnableLiveDisplay(); }
  void ShowPrimaryRoomGeometry() override {
    Field::LiveShowPrimaryRoomGeometry();
  }
  void HidePrimaryRoomGeometry() override {
    Field::LiveHidePrimaryRoomGeometry();
  }
  void EnableAllActorModels() override { Actors::EnableAllLiveActorModels(); }
  void DisableAllActorModels() override { Actors::DisableAllLiveActorModels(); }
  // func_8007B0FC and func_8007B104 (146C.c:8237-8239) are both empty.
  void RunPaletteHook(PaletteHook /*hook*/) override { Core::NoOperation(); }
  void BeginScriptActorSelection(std::uint16_t selector) override {
    BuildLiveScriptActorSelection(selector, actor_selection_);
  }
  std::uint16_t NextScriptSelectedActor() override {
    return NextLiveScriptSelectedActor(actor_selection_);
  }
  void TransformActorColors(const PaletteTransform& transform,
                            int actor) override {
    Render::TransformLiveActorColors(
        transform.mode, transform.duration, actor, transform.red_offset,
        transform.green_offset, transform.blue_offset);
  }
  void TransformSceneColors(const PaletteTransform& transform) override {
    Render::TransformLiveSceneColors(
        transform.mode, transform.duration, transform.red_offset,
        transform.green_offset, transform.blue_offset);
  }
  void TransformBackgroundColors(const PaletteTransform& transform) override {
    Render::TransformLiveBackgroundColors(
        transform.mode, transform.duration, transform.red_offset,
        transform.green_offset, transform.blue_offset);
  }
  bool SplashImageLoading() override {
    return Render::LiveGimImageLoading() != 0;
  }
  bool SplashImagesPresent() const override {
    return Render::LiveGimImagesPresent();
  }
  void QueueSplashImage(int image_id, int first_page) override {
    if (image_id < 0) {
      Core::Errorf("event", "GIM image index %d is out of range", image_id);
      return;
    }
    const std::size_t index = static_cast<std::size_t>(image_id);
    if (index >= Content::kSplashImagePaths.size()) {
      Core::Errorf("event", "GIM image index %d is out of range", image_id);
      return;
    }
    const auto asset_id =
        Content::AssetIdForDiscPath(Content::kSplashImagePaths.at(index));
    if (!asset_id) {
      Core::Errorf("event", "GIM image index %d has no stable asset ID",
                   image_id);
      return;
    }
    Render::QueueLiveGimImage(*asset_id, first_page);
  }
  void ReleaseSplashImages() override { Render::ReleaseLiveGimImages(); }
  void ConfigureSplashLayer(int layer, int routine,
                            const ImageLayerPlacement& placement) override {
    Render::ConfigureLiveGimLayer(layer, routine, placement.x, placement.y,
                                  placement.scale, placement.brightness);
  }
  std::optional<ImageLayerPlacement> SplashLayerPlacement(int layer) override {
    const auto placement = Render::LiveGimLayerPlacement(layer);
    if (!placement.has_value()) {
      return std::nullopt;
    }
    return ImageLayerPlacement{.x = placement->offset_x,
                               .y = placement->offset_y,
                               .scale = placement->scale_and_order,
                               .brightness = placement->brightness};
  }
  SplashTween SplashImageTween(int layer) const override {
    return LiveSplashTween(layer);
  }
  void SetSplashImageTween(int layer, const SplashTween& tween) override {
    SetLiveSplashTween(layer, tween);
  }
  void SetRoomWeather(int kind) override { Field::LiveSetRoomWeather(kind); }
  void SetWeatherIntensity(int intensity) override {
    Field::LiveSetWeatherIntensity(intensity);
  }
  void SetWeatherWindAngles(int direction, int strength) override {
    Field::LiveSetWeatherWindAngles(direction, strength);
  }
  void SetWeatherVariationEnabled(int enabled) override {
    Field::LiveSetWeatherVariationEnabled(enabled);
  }
  WeatherTween EventWeatherTween() const override { return LiveWeatherTween(); }
  void SetEventWeatherTween(const WeatherTween& tween) override {
    StoreLiveWeatherTween(tween);
  }
  bool AmbientSoundSuspended() const override {
    return isAmbientSoundSuspended != 0;
  }
  std::int16_t SuspendedAmbientSound() const override {
    return suspendedAmbientSoundId;
  }
  void SetSuspendedAmbientSound(std::int16_t sound) override {
    suspendedAmbientSoundId = sound;
  }
  bool RoomAmbientSequenceAbsent() override {
    return Field::LiveIsRoomAudioSequenceAbsent() != 0;
  }
  int ExchangeWeatherAmbientSound(int sound) override {
    return Field::LiveSetWeatherAmbientSound(sound);
  }
  bool RoomEffectActive(int effect) override {
    return Field::LiveIsRoomEffectActive(effect) != 0;
  }
  void FinishRoomDoorRotation(int effect) override {
    Field::LiveFinishRoomDoorRotation(effect);
  }
  void StartRoomEffect(int effect) override {
    static_cast<void>(Field::LiveStartRoomEffect(effect));
  }
  void ToggleRoomEffectUpdates(int effect) override {
    static_cast<void>(Field::LiveToggleRoomEffectUpdates(effect));
  }

 private:
  // Opcode 0x70's actor selection (func_800B9C58's sp18), rebuilt by each
  // BeginScriptActorSelection.
  ActorSelection actor_selection_{};

  void PublishPrepared(PreparedScriptSource&& prepared);
  // An event file is loaded when queued: its program waits here, with the
  // script region's prepared mount, until the VM releases it.
  ScriptProgramLease pending_program_;
  EventBuffer pending_destination_ = EventBuffer::kScript;
  PreparedScriptSource pending_publication_;
  // The chained event (opcode 0xE1) from its allocation to its adoption.
  bool chained_allocated_ = false;
  bool chained_ready_ = false;
  ScriptProgramLease chained_program_;
};

LiveVmHost liveHost;

EventFileStatus LiveVmHost::EventFile() const {
  return pending_program_ ? EventFileStatus::kReady : EventFileStatus::kNone;
}

void LiveVmHost::PublishPrepared(PreparedScriptSource&& prepared) {
  const auto published = sources.Publish(std::move(prepared));
  if (!published) {
    VS::Core::Errorf("event",
                     "Prepared publication invariant failed: reason=%d",
                     static_cast<int>(published.error()));
    std::abort();
  }
}

// 573B8.c:223 func_800C00E8. The event's typed program loads at once; the VM
// still releases it on its next playback frame.
bool LiveVmHost::QueueEventFileLoad(int id, EventBuffer destination) {
  const bool chained = destination == EventBuffer::kChained;
  if (id < 0 || pending_program_ ||
      (chained ? !chained_allocated_ || chained_ready_
               : destination != EventBuffer::kScript)) {
    Refuse(ScriptVmRefusal::kEventFileQueue, id);
    return false;
  }
  try {
    auto program =
        LoadEventProgram(Content::EventId(static_cast<std::uint32_t>(id)));
    if (!program) {
      Refuse(ScriptVmRefusal::kEventFileRead, id);
      return false;
    }
    if (!chained) {
      auto prepared =
          sources.PrepareProgram(ScriptRegion::kEventScript, program);
      if (!prepared) {
        VS::Core::Warnf("event", "File source preparation refused: reason=%d",
                        static_cast<int>(prepared.error()));
        return false;
      }
      pending_publication_ = std::move(*prepared);
    }
    pending_program_ = std::move(program);
  } catch (const std::bad_alloc&) {
    Refuse(ScriptVmRefusal::kEventBufferAllocation, id);
    CancelEventFile();
    return false;
  }
  pending_destination_ = destination;
  return true;
}

void LiveVmHost::CancelEventFile() {
  pending_publication_ = {};
  pending_program_.reset();
}

void LiveVmHost::ReleaseEventFile() {
  if (!pending_program_) {
    CancelEventFile();
    return;
  }
  if (pending_destination_ == EventBuffer::kScript) {
    PublishPrepared(std::move(pending_publication_));
  } else {
    chained_program_ = std::move(pending_program_);
    chained_ready_ = true;
  }
  pending_program_.reset();
}

void LiveVmHost::ClearEventFile() { CancelEventFile(); }

bool LiveVmHost::AllocateChainedEventBuffer() {
  if (chained_allocated_) {
    Refuse(ScriptVmRefusal::kEventFileBusy, EventId());
    return false;
  }
  chained_allocated_ = true;
  chained_ready_ = false;
  chained_program_.reset();
  return true;
}

bool LiveVmHost::AdoptChainedEvent() {
  if (!chained_allocated_ || !chained_ready_ || !chained_program_) {
    Refuse(ScriptVmRefusal::kChainedEventAdoption, EventId());
    return false;
  }
  auto prepared =
      sources.PrepareProgram(ScriptRegion::kEventScript, chained_program_);
  if (!prepared) {
    VS::Core::Warnf("event", "Chained source preparation refused: reason=%d",
                    static_cast<int>(prepared.error()));
    return false;
  }
  PublishPrepared(std::move(*prepared));
  DiscardChainedEventBuffer();
  return true;
}

void LiveVmHost::DiscardChainedEventBuffer() {
  if (pending_program_ && pending_destination_ == EventBuffer::kChained) {
    CancelEventFile();
  }
  chained_allocated_ = false;
  chained_ready_ = false;
  chained_program_.reset();
}

// The event script region starts empty until an event or room script mounts;
// the subroutine is the converted BATTLE.PRG script.
bool LiveVmHost::AllocateEventBuffers() {
  try {
    if (!subroutine) {
      subroutine = LoadEventProgram(Content::kEventSubroutineId);
    }
    // Without its data the subroutine region stays empty, and a call into it
    // is refused as outside the script.
    auto main_source = sources.PrepareProgram(
        ScriptRegion::kEventScript, std::make_shared<const ScriptProgram>());
    auto sub_source = sources.PrepareProgram(
        ScriptRegion::kSubroutine,
        subroutine ? subroutine : std::make_shared<const ScriptProgram>());
    if (!main_source || !sub_source) {
      Refuse(ScriptVmRefusal::kEventBufferAllocation, EventId());
      return false;
    }
    PublishPrepared(std::move(*main_source));
    PublishPrepared(std::move(*sub_source));
    return true;
  } catch (const std::bad_alloc&) {
    Refuse(ScriptVmRefusal::kEventBufferAllocation, EventId());
    return false;
  }
}

void LiveVmHost::ApplySpecialOperation(SpecialOperation operation,
                                       int argument) {
  switch (operation) {
    case SpecialOperation::kQueueAshleyModel:
      Actors::QueueLiveAshleyModelLoad(argument);
      break;
    case SpecialOperation::kSetEventActorActivity:
      SetLiveEventActorActivity(static_cast<std::int16_t>(argument));
      break;
    case SpecialOperation::kFreeChainedEvent:
      DiscardChainedEventBuffer();
      break;
    case SpecialOperation::kSetFieldCameraOverride:
      SetEventFieldCameraOverrideEntry(argument);
      break;
    case SpecialOperation::kPauseSceneTimer:
      State::SetLiveSceneTimerPaused(argument);
      break;
    case SpecialOperation::kStartCameraOrbitReturn:
      StartEventCameraOrbitReturnEntry(static_cast<char>(argument));
      break;
    case SpecialOperation::kSetCameraPitchPreset:
      Field::LiveSetCameraPitchPreset(static_cast<std::int16_t>(argument));
      break;
    case SpecialOperation::kScaleCameraDuration:
      ScaleEventCameraDurationEntry(static_cast<std::int16_t>(argument));
      break;
    case SpecialOperation::kFreezeMovingPlatforms:
      VS::Field::FreezeMovingPlatformsEntry(argument);
      break;
    case SpecialOperation::kClearGeometryOcclusion:
      Field::LiveClearGeometryOcclusion();
      break;
    case SpecialOperation::kPauseMovingPlatforms:
      VS::Field::SetMovingPlatformsPausedEntry(argument);
      break;
    case SpecialOperation::kSetVignette:
      VS::Effects::ScreenDistortion::SetLiveVignetteEnabled(argument);
      break;
    case SpecialOperation::kCancelRoomVisit:
      Field::LiveCancelPendingRoomVisit();
      break;
    default:
      NoteUndefinedSpecialOperation(static_cast<int>(operation));
      break;
  }
}

ScriptFlow LiveVmHost::RunOpcode(ScriptLocation location, int thread) {
  if (location.generation != RegionGeneration(location.region)) {
    Refuse(ScriptVmRefusal::kStaleScriptRegion,
           static_cast<int>(location.region));
    return ScriptFlow::Of(ScriptFlowKind::kStop);
  }
  const ScriptProgram* program = Program(location.region);
  if (program == nullptr || location.index >= program->commands.size()) {
    Refuse(ScriptVmRefusal::kCursorOutsideScript,
           static_cast<int>(location.index));
    return ScriptFlow::Of(ScriptFlowKind::kStop);
  }
  const ScriptInstruction instruction{program->commands[location.index],
                                      location, thread};
  const auto trace_command =
      Game::RecordSceneCommand(EventId(), Source(), instruction, SkipState());
  const auto complete = [trace_command](ScriptFlow result) {
    Game::RecordSceneResult(trace_command, result);
    return result;
  };
  const ScriptDispatch dispatch = SkipState() == CutsceneSkip::kSkipping
                                      ? ScriptDispatch::kSkip
                                      : ScriptDispatch::kNormal;
  const ScriptOpcode handler = opcodes.at(static_cast<std::size_t>(dispatch))
                                   .at(instruction.command.opcode);
  if (handler == nullptr) {
    NoteInvalidOpcode(instruction);
    return complete(ScriptFlow::Of(ScriptFlowKind::kStop));
  }
  return complete(handler(instruction, *this));
}

template <typename Operation>
auto WithSourceUse(Operation operation) -> decltype(operation()) {
  static_assert(std::is_trivially_destructible_v<Operation>);
  const auto begun = liveHost.sources.BeginUse();
  if (!begun) {
    VS::Core::Warnf("event", "Script source use refused: reason=%d",
                    static_cast<int>(begun.error()));
    return {};
  }
  const auto result = operation();
  if (!liveHost.sources.EndUse()) {
    VS::Core::Errorf("event",
                     "Script source use ended without a matching begin");
    std::abort();
  }
  return result;
}

}  // namespace

ScriptVmHost& LiveScriptVm() { return liveHost; }

ScriptExecution& LiveScriptExecution() { return liveHost.execution; }

bool LiveCutsceneSkipping() {
  return liveHost.execution.skip == CutsceneSkip::kSkipping;
}

ScriptOpcodeTable& LiveScriptOpcodes(ScriptDispatch dispatch) {
  return liveHost.opcodes.at(static_cast<std::size_t>(dispatch));
}

void RestoreLiveScriptOpcodes() {
  for (const ScriptDispatch dispatch :
       {ScriptDispatch::kNormal, ScriptDispatch::kSkip}) {
    LiveScriptOpcodes(dispatch) = RegisteredScriptOpcodes(dispatch);
  }
}

std::expected<ScriptSource, ScriptSourceError> LeaseLiveScriptSource(
    ScriptRegion region) {
  return liveHost.sources.Lease(region);
}

std::expected<std::shared_ptr<const ScriptProgram>, ScriptSourceError>
LeaseLiveScriptData() {
  if (!liveHost.data) {
    return std::unexpected(ScriptSourceError::kMissingOwner);
  }
  return liveHost.data;
}

std::expected<void, ScriptSourceError> MountLiveScriptSource(
    ScriptRegion region, std::shared_ptr<const ScriptProgram> program) {
  return liveHost.sources.MountProgram(region, std::move(program));
}

std::expected<PreparedScriptSource, ScriptSourceError>
PrepareLiveRoomEntrySource(RoomEventLease room) {
  return liveHost.sources.PrepareRoomEntry(std::move(room));
}

std::expected<void, ScriptSourceError> PublishLiveScriptSource(
    PreparedScriptSource&& prepared) {
  return liveHost.sources.Publish(std::move(prepared));
}

RoomEventLease LiveRoomScriptSections() { return liveHost.room; }

void PublishLiveRoomScriptSections(RoomEventLease room) {
  liveHost.room = std::move(room);
}

bool InitializeLiveEventScriptData(ScriptLocation source) {
  return WithSourceUse(
      [source] { return InitializeEventScriptData(source, liveHost); });
}

bool InitializeLiveScriptOpcodeTable() {
  return WithSourceUse([] { return InitializeScriptOpcodeTable(liveHost); });
}

int UpdateLiveEventPlayback() {
  return WithSourceUse([] { return UpdateEventPlayback(liveHost); });
}

bool ExecuteLiveScriptThread(int thread) {
  return WithSourceUse([thread] {
    return ExecuteScriptThread(static_cast<ScriptThreadId>(thread), liveHost);
  });
}

void ReleaseLiveScriptActorControl() { ReleaseScriptActorControl(liveHost); }

void CancelLiveScriptExecution() {
  liveHost.CancelEventFile();
  liveHost.DiscardChainedEventBuffer();
  liveHost.cursors = {};
  liveHost.return_to = {};
  liveHost.execution = {};
  liveHost.SetPhase(PlaybackPhase::kIdle);
  liveHost.SetStartConfirmed(false);
  liveHost.SetChainedEventLoaded(false);
}

void ResetLiveScriptRuntime() {
  CancelLiveScriptExecution();
  liveHost.sources.Reset();
  liveHost.room.reset();
  liveHost.data.reset();
  liveHost.subroutine.reset();
  liveHost.curves = {};
}

void AbandonLiveScriptUses() { liveHost.sources.AbandonUses(); }

// decomp: BATTLE.PRG resolveActorId (src/BATTLE/BATTLE.PRG/573B8.c:110; was
// func_800BFE50).
int ResolveLiveScriptActorReference(std::uint16_t reference) {
  return ResolveScriptActorReference(reference, liveHost);
}

}  // namespace VS::Event
