#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <initializer_list>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Core/Math/ScalarMath.hpp"
#include "Event/ScriptDialogCommands.hpp"
#include "Event/ScriptRoomCommands.hpp"
#include "Event/ScriptScreenCommands.hpp"
#include "Event/ScriptSources.hpp"
#include "Event/ScriptSplashCommands.hpp"
#include "Event/ScriptVm.hpp"
#include "TestSupport/RoomEvents.hpp"

namespace {
namespace event = VS::Event;
namespace test_support = VS::test_support;
using Bytes = std::vector<std::uint8_t>;
using Location = event::ScriptLocation;
using Region = event::ScriptRegion;
using Flow = event::ScriptFlow;
using Kind = event::ScriptFlowKind;
using Refusal = event::ScriptVmRefusal;
using Handler = Flow (*)(const event::ScriptInstruction&, event::ScriptVmHost&);

class RecordingHost final : public event::ScriptVmHost {
 public:
  std::array<Bytes, 4> regions;
  std::array<std::uint64_t, 4> generations{};
  mutable std::vector<event::ScriptRegion> region_reads;
  std::array<std::uint8_t, 256> sizes{};
  std::size_t size_table_extent = sizes.size();
  std::function<Flow(Location, int)> dispatch;
  std::vector<std::pair<Refusal, int>> refusals;
  std::vector<std::string> calls;
  // The room systems' calls in order, each with its arguments.
  std::vector<std::string> room_calls;
  // Whether FinishTiledBackgroundLoad reports the load's last step.
  bool background_loaded = false;
  // The screen systems' calls in order, each with its arguments.
  std::vector<std::string> screen_calls;
  int transition_phase = 0;
  int phase_reads = 0;
  // The ids the actor selection returns, ending with the sentinel 1.
  std::vector<std::uint16_t> selected_actors{1};
  std::size_t selection_cursor = 0;
  // The splash image set: its loading bit, its layers (absent past the set)
  // and the tween records, with the image calls in order.
  bool splash_loading = false;
  bool splash_present = false;
  std::array<std::optional<event::ImageLayerPlacement>, 4> splash_layers{};
  std::array<event::SplashTween, 4> splash_tweens{};
  std::vector<std::string> splash_calls;
  // The weather tween, the weather ambience and the room effects.
  event::WeatherTween tween;
  std::int16_t suspended_sound = 0;
  bool ambient_absent = false;
  int ambient_sound = 0;
  bool effect_active = false;
  std::vector<std::pair<Location, int>> instructions;
  Bytes palette_command = Bytes(8);
  Bytes sound_marker{0x82, 0x05, 0, 0};
  std::array<std::int16_t, 2> timer_modes{11, 22};
  std::array<std::int16_t, 4> timer_scopes{33, 44, 55, 66};
  std::array<std::int16_t, 4> pitches{0, -100, 200, -300};
  event::PlaybackPhase phase = event::PlaybackPhase::kIdle;
  event::EventSource source = event::EventSource::kEventFile;
  event::CutsceneSkip skip = event::CutsceneSkip::kNone;
  event::EventFileStatus file = event::EventFileStatus::kNone;
  event::EventBuffer queued_buffer = event::EventBuffer::kScript;
  bool queue_succeeds = true;
  bool buffers_allocate = true;
  bool chained_allocates = true;
  bool adoption_succeeds = true;
  bool owns_chained = false;
  bool door_binding_succeeds = true;
  int door_bindings = 0;
  std::size_t door_entry = 0;
  event::ScriptSourceMounts* source_mounts = nullptr;
  event::RoomEventLease current_room;
  std::int16_t event_id = 0;
  std::int16_t room_change = 0;
  bool confirmed = false;
  bool main_finished = false;
  bool chained = false;
  bool camera_restore = false;
  bool scanline = false;
  bool backdrop = false;
  bool menu_transition = false;
  bool ambient_suspended = false;
  bool forced = false;
  bool stop_music = false;
  bool weapon_pending = false;
  bool selection_pending = false;
  bool effect_pending = false;
  std::array<Location, event::kScriptThreadCount> cursors{};
  std::array<std::int16_t, event::kScriptThreadCount> waits{};
  std::array<std::uint8_t, event::kLoopCounterCount> loops{};
  std::array<event::EasingCurve, event::kCustomEasingCurveCount> curves{};
  std::array<Location, event::kTextBoxFrameStyleCount> styles{};
  std::array<Location, event::kVibrationPatternSlots> patterns{};
  std::array<bool, event::kTextBoxCount> text_waits{};
  std::array<bool, event::kTextBoxCount> text_open{};
  std::array<bool, event::kScriptControlledActorCount> controlled{};
  std::array<bool, event::kScriptControlledActorCount> actors{};
  std::array<std::uint8_t, 1024> flags{};
  mutable std::vector<int> flag_reads;
  std::vector<std::pair<int, std::uint8_t>> flag_writes;
  Location return_to;
  Location strings;
  std::int8_t cached = 0;
  std::uint32_t buttons = 0;
  bool start = false;
  std::uint8_t pressed = 0;
  int previous = 0;
  int inventory_count = 0;
  int inventory_item = 0;
  std::tuple<int, int, int> timer{};
  int tick_speed = 0;
  bool rewards_pending = false;
  bool action_unlocked = false;
  int unlocked_action = -1;
  int disposition_count = 0;
  int model_result = 1;
  int requested_model = -1;
  std::vector<std::pair<event::SpecialOperation, int>> special;
  std::uint8_t camera_completion = 0;
  std::vector<Bytes> palette_passes;
  std::vector<event::TextureMove> moves;
  std::vector<int> reset_actors;
  std::vector<int> cleanup_order;
  std::vector<int> idle_actors;
  std::vector<int> skipped_threads;

  RecordingHost() { sizes.fill(1); }

  void Refuse(Refusal refusal, int value) override {
    refusals.emplace_back(refusal, value);
  }
  void NoteInvalidOpcode(const event::ScriptInstruction&) override {
    calls.emplace_back("InvalidOpcode");
  }
  void NoteUndefinedSpecialOperation(int) override {
    calls.emplace_back("UndefinedSpecial");
  }
  void NoteCutsceneSkip(int thread) override {
    skipped_threads.push_back(thread);
  }
  std::span<const std::uint8_t> Region(
      event::ScriptRegion region) const override {
    region_reads.push_back(region);
    if (source_mounts != nullptr) {
      return source_mounts->Borrow(region).value();
    }
    return regions.at(static_cast<std::size_t>(region));
  }
  std::uint64_t RegionGeneration(event::ScriptRegion region) const override {
    if (source_mounts != nullptr) {
      return source_mounts->Lease(region).value().Generation();
    }
    return generations.at(static_cast<std::size_t>(region));
  }
  std::span<const std::uint8_t> OpcodeSizes() const override {
    return std::span{sizes}.first(size_table_extent);
  }
  Flow RunOpcode(Location location, int thread) override {
    instructions.emplace_back(location, thread);
    return dispatch(location, thread);
  }
  std::span<const std::uint8_t> PaletteResetCommand() const override {
    return palette_command;
  }
  std::span<const std::uint8_t> SoundRestoreMarker() const override {
    return sound_marker;
  }
  std::span<const std::int16_t> SceneTimerModes() const override {
    return timer_modes;
  }
  std::span<const std::int16_t> SceneTimerScopes() const override {
    return timer_scopes;
  }
  std::span<const std::int16_t> CameraPitchPresets() const override {
    return pitches;
  }
  event::PlaybackPhase Phase() const override { return phase; }
  void SetPhase(event::PlaybackPhase value) override { phase = value; }
  bool StartConfirmed() const override { return confirmed; }
  void SetStartConfirmed(bool value) override { confirmed = value; }
  event::EventSource Source() const override { return source; }
  void SetSource(event::EventSource value) override { source = value; }
  std::int16_t EventId() const override { return event_id; }
  void SetEventId(std::int16_t value) override { event_id = value; }
  bool MainThreadFinished() const override { return main_finished; }
  void SetMainThreadFinished(bool value) override { main_finished = value; }
  bool ChainedEventLoaded() const override { return chained; }
  void SetChainedEventLoaded(bool value) override { chained = value; }
  std::int16_t RoomChangeState() const override { return room_change; }
  void SetRoomChangeState(std::int16_t value) override { room_change = value; }
  bool FieldCameraRestoreScripted() const override { return camera_restore; }
  void SetFieldCameraRestoreScripted(bool value) override {
    camera_restore = value;
  }
  bool ScanlineOverlayEnabled() const override { return scanline; }
  void SetScanlineOverlayEnabled(bool value) override { scanline = value; }
  void SetScriptBackdropEnabled(bool value) override {
    backdrop = value;
    room_calls.emplace_back(value ? "Backdrop on" : "Backdrop off");
  }
  bool MenuTransitionActive() const override { return menu_transition; }
  void SetMenuTransitionActive(bool value) override { menu_transition = value; }
  void SetAmbientSoundSuspended(bool value) override {
    ambient_suspended = value;
  }
  Location ThreadCursor(int thread) const override {
    return cursors.at(static_cast<std::size_t>(thread));
  }
  void SetThreadCursor(int thread, Location value) override {
    cursors.at(static_cast<std::size_t>(thread)) = value;
  }
  std::int16_t WaitFrames(int thread) const override {
    return waits.at(static_cast<std::size_t>(thread));
  }
  void SetWaitFrames(int thread, std::int16_t value) override {
    waits.at(static_cast<std::size_t>(thread)) = value;
  }
  Location SubroutineReturn() const override { return return_to; }
  void SetSubroutineReturn(Location value) override { return_to = value; }
  std::uint8_t LoopCounter(int counter) const override {
    return loops.at(static_cast<std::size_t>(counter));
  }
  void SetLoopCounter(int counter, std::uint8_t value) override {
    loops.at(static_cast<std::size_t>(counter)) = value;
  }
  std::int8_t CachedFlag() const override { return cached; }
  void SetCachedFlag(std::int8_t value) override { cached = value; }
  event::CutsceneSkip SkipState() const override { return skip; }
  void SetSkipState(event::CutsceneSkip value) override { skip = value; }
  bool SkipForced() const override { return forced; }
  void SetSkipForced(bool value) override { forced = value; }
  bool StopsMusicOnSkip() const override { return stop_music; }
  void SetStopsMusicOnSkip(bool value) override { stop_music = value; }
  void SetDialogStrings(Location value) override { strings = value; }
  void SetTextBoxFrameStyle(int style, Location value) override {
    styles.at(static_cast<std::size_t>(style)) = value;
  }
  void SetVibrationPattern(int pattern, Location value) override {
    patterns.at(static_cast<std::size_t>(pattern)) = value;
  }
  event::EasingCurve CustomEasingCurve(int curve) const override {
    return curves.at(static_cast<std::size_t>(curve));
  }
  void SetCustomEasingCurve(int curve, event::EasingCurve value) override {
    curves.at(static_cast<std::size_t>(curve)) = value;
  }
  void SetTextBoxAwaitingClose(int box, bool value) override {
    text_waits.at(static_cast<std::size_t>(box)) = value;
  }
  void SetWeaponTransitionPending(bool value) override {
    weapon_pending = value;
  }
  void SetTextSelectionActive(bool value) override {
    selection_pending = value;
  }
  void SetEffectWaitPending(bool value) override { effect_pending = value; }
  void CancelImageTweens() override { calls.emplace_back("CancelTweens"); }
  void CaptureEventMusicSlot() override { calls.emplace_back("CaptureMusic"); }
  bool ScriptControlledActor(int actor) const override {
    return controlled.at(static_cast<std::size_t>(actor));
  }
  void ClearScriptControlledActors() override { controlled.fill(false); }
  bool BindRoomDoorSource(std::size_t entry) override {
    ++door_bindings;
    door_entry = entry;
    if (!door_binding_succeeds) {
      return false;
    }
    return source_mounts == nullptr ||
           source_mounts->MountRoomDoor(current_room, entry).has_value();
  }
  event::EventFileStatus EventFile() const override { return file; }
  bool QueueEventFileLoad(int id, event::EventBuffer destination) override {
    CHECK(id == event_id);
    calls.emplace_back("QueueFile");
    if (!queue_succeeds) {
      return false;
    }
    queued_buffer = destination;
    file = event::EventFileStatus::kLoading;
    return true;
  }
  void ReleaseEventFile() override {
    REQUIRE(file != event::EventFileStatus::kLoading);
    file = event::EventFileStatus::kNone;
    calls.emplace_back("ReleaseFile");
  }
  void ClearEventFile() override {
    file = event::EventFileStatus::kNone;
    calls.emplace_back("ClearFile");
  }
  void CancelEventFile() override {
    file = event::EventFileStatus::kNone;
    calls.emplace_back("CancelFile");
  }
  bool AllocateChainedEventBuffer() override {
    calls.emplace_back("AllocateChained");
    if (chained_allocates) {
      owns_chained = true;
    }
    return chained_allocates;
  }
  bool AdoptChainedEvent() override {
    calls.emplace_back("AdoptChained");
    if (adoption_succeeds) {
      owns_chained = false;
    }
    return adoption_succeeds;
  }
  void DiscardChainedEventBuffer() override {
    REQUIRE(file != event::EventFileStatus::kLoading);
    owns_chained = false;
    calls.emplace_back("DiscardChained");
  }
  bool AllocateEventBuffers() override {
    calls.emplace_back("AllocateBuffers");
    return buffers_allocate;
  }
  std::uint8_t Flag(int flag) const override {
    flag_reads.push_back(flag);
    return flags.at(static_cast<std::size_t>(flag));
  }
  void SetFlag(int flag, std::uint8_t value) override {
    flags.at(static_cast<std::size_t>(flag)) = value;
    flag_writes.emplace_back(flag, value);
  }
  std::uint32_t HeldButtons() const override { return buttons; }
  void ClearHeldButtons() override { buttons = 0; }
  bool StartPressed() const override { return start; }
  std::uint8_t PressedButtonsLowByte() const override { return pressed; }
  int PreviousButtons() const override { return previous; }
  int CountInventoryItem(int item) override {
    inventory_item = item;
    return inventory_count;
  }
  void StartSceneTimer(int mode, int scope, int duration) override {
    timer = {mode, scope, duration};
    calls.emplace_back("StartTimer");
  }
  void ResetSceneTimer() override { calls.emplace_back("ResetTimer"); }
  void SetTickSpeed(int value) override { tick_speed = value; }
  bool DismissTextBox(int box) override {
    return text_open.at(static_cast<std::size_t>(box));
  }
  bool UpdateRewardSequence() override { return rewards_pending; }
  void BeginEventRewardResults() override {
    calls.emplace_back("BeginRewards");
  }
  void RunEndingAndReturnToTitle() override { calls.emplace_back("Ending"); }
  bool IsActionUnlocked(int) override { return action_unlocked; }
  void UnlockAction(int action) override {
    unlocked_action = action;
    action_unlocked = true;
  }
  int CountActorsByDisposition(int disposition) override {
    CHECK(disposition == 4);
    return disposition_count;
  }
  int FindActorByModelId(int model) override {
    requested_model = model;
    return model_result;
  }
  void ApplySpecialOperation(event::SpecialOperation operation,
                             int argument) override {
    special.emplace_back(operation, argument);
  }
  void InitializeEventCamera() override {
    calls.emplace_back("InitializeCamera");
  }
  void FreeEventCamera() override {
    cleanup_order.push_back(-1);
    calls.emplace_back("FreeCamera");
  }
  void UpdateEventCameraOrigin() override {
    calls.emplace_back("CameraOrigin");
  }
  void RestoreEventFieldCamera() override {
    calls.emplace_back("RestoreCamera");
  }
  void UpdateEventCameraTracks() override {
    calls.emplace_back("CameraTracks");
  }
  void UpdateEventScreenTransforms() override {
    calls.emplace_back("ScreenTransforms");
  }
  void ApplyEventCameraState() override { calls.emplace_back("ApplyCamera"); }
  std::uint8_t EventCameraCompletionMask() override {
    return camera_completion;
  }
  void UpdateImageTweens() override { calls.emplace_back("ImageTweens"); }
  void UpdateWeatherTween() override { calls.emplace_back("WeatherTween"); }
  void DrawScanlineOverlay() override { calls.emplace_back("Scanlines"); }
  void TransformPalettes(event::ScriptCommand command) override {
    palette_passes.emplace_back(command.begin(), command.end());
  }
  void MoveTextureRectangle(const event::TextureMove& move) override {
    moves.push_back(move);
  }
  void BeginSkipFadeOut() override { calls.emplace_back("Fade"); }
  void DisableDisplay() override {
    calls.emplace_back("DisableDisplay");
    NoteScreen("DisableDisplay", {});
  }
  void ReturnAllActorsToIdle() override { calls.emplace_back("ActorsIdle"); }
  void ResetActorMovement(int actor) override {
    cleanup_order.push_back(actor);
    reset_actors.push_back(actor);
  }
  bool ActorPresent(int actor) override {
    return actors.at(static_cast<std::size_t>(actor));
  }
  void PlayActorIdleAnimation(int actor) override {
    idle_actors.push_back(actor);
  }
  void StopEventMusic() override { calls.emplace_back("StopMusic"); }
  void StopAllSfx() override { calls.emplace_back("StopSfx"); }
  void StopScriptVibration() override { calls.emplace_back("StopVibration"); }
  void RestartRoomEffectSound() override { calls.emplace_back("RoomSound"); }
  void SetMovingPlatformVisibility(int platform, int visibility) override {
    NoteRoom("Platform", {platform, visibility});
  }
  void SetRoomTextureLodDepth(int depth) override {
    NoteRoom("LodDepth", {depth});
  }
  void SetRoomGeometryDrawMode(int mode) override {
    NoteRoom("DrawMode", {mode});
  }
  void ShowRoomGeometryGroup(int group) override { NoteRoom("Show", {group}); }
  void HideRoomGeometryGroup(int group) override { NoteRoom("Hide", {group}); }
  void SwapRoomGeometryGroupFlags(int first, int second) override {
    NoteRoom("Swap", {first, second});
  }
  void SetCollisionCellBlocked(
      const event::CollisionCellChange& change) override {
    NoteRoom("Collision",
             {change.tile_x, change.tile_z, change.layer, change.blocked});
  }
  void AddRoomGeometryDepthBias(int group, int depth_bias) override {
    NoteRoom("DepthBias", {group, depth_bias});
  }
  void SetTiledBackgroundEnabled(int enabled) override {
    NoteRoom("Background", {enabled});
  }
  void QueueTiledBackgroundLoad(int texture_page) override {
    NoteRoom("LoadBackground", {texture_page});
  }
  bool FinishTiledBackgroundLoad() override {
    NoteRoom("FinishBackground", {});
    return background_loaded;
  }
  void ReleaseTiledBackground() override { NoteRoom("FreeBackground", {}); }
  void SetRoomBackgroundOffset(int offset_x, int offset_y) override {
    NoteRoom("Offset", {offset_x, offset_y});
  }
  void SetBackgroundParallaxScale(int parallax_x, int parallax_y) override {
    NoteRoom("Parallax", {parallax_x, parallax_y});
  }
  void SetFirstPersonViewDisabled(bool disabled) override {
    NoteRoom("FirstPersonDisabled", {static_cast<int>(disabled)});
  }
  int ScreenTransitionPhase() override {
    ++phase_reads;
    return transition_phase;
  }
  void BeginScreenFadeOut(
      const event::ScreenTransitionRequest& request) override {
    NoteScreen("FadeOut", {request.effect, request.speed, request.wipe_angle});
  }
  void BeginScreenFadeIn(
      const event::ScreenTransitionRequest& request) override {
    NoteScreen("FadeIn", {request.effect, request.speed, request.wipe_angle});
  }
  void SetTransitionWipeAngle(int wipe_angle) override {
    NoteScreen("WipeAngle", {wipe_angle});
  }
  void ConfigureScreenTransition(
      const event::ScreenTransitionRequest& request) override {
    NoteScreen("Configure",
               {request.effect, request.speed, request.wipe_angle});
  }
  void EnableDisplay() override { NoteScreen("EnableDisplay", {}); }
  void ShowPrimaryRoomGeometry() override { NoteScreen("ShowRoom", {}); }
  void HidePrimaryRoomGeometry() override { NoteScreen("HideRoom", {}); }
  void EnableAllActorModels() override { NoteScreen("ShowActors", {}); }
  void DisableAllActorModels() override { NoteScreen("HideActors", {}); }
  void RunPaletteHook(event::PaletteHook hook) override {
    NoteScreen("Hook", {static_cast<int>(hook)});
  }
  void BeginScriptActorSelection(std::uint16_t selector) override {
    NoteScreen("Select", {selector});
    selection_cursor = 0;
  }
  std::uint16_t NextScriptSelectedActor() override {
    if (selection_cursor >= selected_actors.size()) {
      FAIL_CHECK("the selection was read past its end sentinel");
      return 1;
    }
    return selected_actors[selection_cursor++];
  }
  void TransformActorColors(const event::PaletteTransform& transform,
                            int actor) override {
    NoteScreen("ActorColors",
               {transform.mode, transform.duration, actor, transform.red_offset,
                transform.green_offset, transform.blue_offset});
  }
  void TransformSceneColors(const event::PaletteTransform& transform) override {
    NoteScreen("SceneColors",
               {transform.mode, transform.duration, transform.red_offset,
                transform.green_offset, transform.blue_offset});
  }
  void TransformBackgroundColors(
      const event::PaletteTransform& transform) override {
    NoteScreen("BackgroundColors",
               {transform.mode, transform.duration, transform.red_offset,
                transform.green_offset, transform.blue_offset});
  }
  bool SplashImageLoading() override { return splash_loading; }
  bool SplashImagesPresent() const override { return splash_present; }
  void QueueSplashImage(int image_id, int first_page) override {
    splash_calls.push_back("Queue " + std::to_string(image_id) + ' ' +
                           std::to_string(first_page));
  }
  void ReleaseSplashImages() override { splash_calls.emplace_back("Release"); }
  void ConfigureSplashLayer(
      int layer, int routine,
      const event::ImageLayerPlacement& placement) override {
    splash_calls.push_back(
        "Configure " + std::to_string(layer) + ' ' + std::to_string(routine) +
        ' ' + std::to_string(placement.x) + ' ' + std::to_string(placement.y) +
        ' ' + std::to_string(placement.scale) + ' ' +
        std::to_string(placement.brightness));
  }
  std::optional<event::ImageLayerPlacement> SplashLayerPlacement(
      int layer) override {
    return splash_layers.at(static_cast<std::size_t>(layer));
  }
  event::SplashTween SplashImageTween(int layer) const override {
    return splash_tweens.at(static_cast<std::size_t>(layer));
  }
  void SetSplashImageTween(int layer,
                           const event::SplashTween& tween) override {
    splash_calls.push_back("Tween " + std::to_string(layer));
    splash_tweens.at(static_cast<std::size_t>(layer)) = tween;
  }
  void SetRoomWeather(int kind) override { NoteRoom("Weather", {kind}); }
  void SetWeatherIntensity(int intensity) override {
    NoteRoom("Intensity", {intensity});
  }
  void SetWeatherWindAngles(int direction, int strength) override {
    NoteRoom("Wind", {direction, strength});
  }
  void SetWeatherVariationEnabled(int enabled) override {
    NoteRoom("Variation", {enabled});
  }
  event::WeatherTween EventWeatherTween() const override { return tween; }
  void SetEventWeatherTween(const event::WeatherTween& value) override {
    tween = value;
  }
  bool AmbientSoundSuspended() const override { return ambient_suspended; }
  std::int16_t SuspendedAmbientSound() const override {
    return suspended_sound;
  }
  void SetSuspendedAmbientSound(std::int16_t sound) override {
    suspended_sound = sound;
  }
  bool RoomAmbientSequenceAbsent() override {
    NoteRoom("AmbientAbsent", {});
    return ambient_absent;
  }
  int ExchangeWeatherAmbientSound(int sound) override {
    NoteRoom("Ambient", {sound});
    return std::exchange(ambient_sound, sound);
  }
  bool RoomEffectActive(int effect) override {
    NoteRoom("EffectActive", {effect});
    return effect_active;
  }
  void FinishRoomDoorRotation(int effect) override {
    NoteRoom("FinishRotation", {effect});
  }
  void StartRoomEffect(int effect) override {
    NoteRoom("StartEffect", {effect});
  }
  void ToggleRoomEffectUpdates(int effect) override {
    NoteRoom("ToggleEffect", {effect});
  }

 private:
  static std::string Note(const char* name, std::initializer_list<int> values) {
    std::string call = name;
    for (const int value : values) {
      call += ' ' + std::to_string(value);
    }
    return call;
  }
  void NoteRoom(const char* name, std::initializer_list<int> values) {
    room_calls.push_back(Note(name, values));
  }
  void NoteScreen(const char* name, std::initializer_list<int> values) {
    screen_calls.push_back(Note(name, values));
  }
};

Location At(std::uint32_t offset, Region region = Region::kEventScript,
            std::uint64_t generation = 0) {
  return {.region = region, .offset = offset, .generation = generation};
}

Flow Run(Handler handler, RecordingHost& host, const Bytes& bytes,
         int thread = 0, Location location = At(0)) {
  return handler({.bytes = bytes, .location = location, .thread = thread},
                 host);
}

void Half(Bytes& bytes, std::size_t at, std::uint16_t value) {
  bytes.at(at) = static_cast<std::uint8_t>(value);
  bytes.at(at + 1) = static_cast<std::uint8_t>(value >> 8);
}

Bytes FlagCommand(std::uint8_t operation, int first, int second) {
  return {0,
          static_cast<std::uint8_t>(operation | (first >> 6)),
          static_cast<std::uint8_t>(((first & 63) << 2) | (second >> 8)),
          static_cast<std::uint8_t>(second),
          6,
          0};
}

void Header(RecordingHost& host) {
  Bytes& bytes = host.regions[1];
  bytes.assign(128, 0);
  Half(bytes, 2, 80);
  Half(bytes, 4, 32);
  Half(bytes, 6, 48);
  Half(bytes, 34, 32);
  Half(bytes, 46, 36);
  Half(bytes, 48, 48);
  Half(bytes, 62, 52);
}
}  // namespace

TEST_CASE("VM instructions reject every truncated operand span", "[event-vm]") {
  const std::array commands{
      std::pair{event::ScriptBeginSkippableCutscene, 2},
      std::pair{event::ScriptEndCutsceneAndJump, 3},
      std::pair{event::ScriptWaitForButtonAndYield, 2},
      std::pair{event::ScriptBranchOnFlagImmediate, 6},
      std::pair{event::ScriptBranchOnFlagPair, 6},
      std::pair{event::ScriptJumpForward, 3},
      std::pair{event::ScriptCacheFlagValue, 3},
      std::pair{event::ScriptBranchOnCachedFlag, 4},
      std::pair{event::ScriptSetLoopCounter, 3},
      std::pair{event::ScriptLoopBackward, 4},
      std::pair{event::ScriptApplyImmediateFlagOperation, 4},
      std::pair{event::ScriptApplyFlagPairOperation, 4},
      std::pair{event::ScriptStoreInventoryItemPresence, 5},
      std::pair{event::ScriptStoreButtonState, 3},
      std::pair{event::ScriptConfigureTimer, 7},
      std::pair{event::ScriptWaitForButtonOrTimeout, 3},
      std::pair{event::ScriptConfigureEasingCurve, 2},
      std::pair{event::CommandSpecialOperation, 3},
      std::pair{event::CommandWaitFrames, 2},
      std::pair{event::CommandSetTickSpeed, 2},
      std::pair{event::CommandWaitScriptContext, 2},
      std::pair{event::CommandStartScriptContext, 4},
      std::pair{event::CommandLoadNextEvent, 3},
  };
  for (const auto& [handler, length] : commands) {
    for (int size = 0; size < length; ++size) {
      RecordingHost host;
      CHECK(Run(handler, host, Bytes(static_cast<std::size_t>(size))).kind ==
            Kind::kAdvance);
      REQUIRE(host.refusals.size() == 1);
      CHECK(host.refusals[0] == std::pair{Refusal::kShortInstruction, size});
      CHECK(host.calls.empty());
      CHECK(host.flag_writes.empty());
    }
  }
}

namespace {
using Calls = std::vector<std::string>;

// Runs one complete room opcode and returns the room calls it made.
Calls RoomCalls(Handler handler, const Bytes& bytes) {
  RecordingHost host;
  CHECK(Run(handler, host, bytes) == Flow::Of(Kind::kAdvance));
  CHECK(host.refusals.empty());
  return host.room_calls;
}

Calls DepthCueCalls(std::uint16_t operand) {
  Bytes bytes{0x61, 0, 0};
  Half(bytes, 1, operand);
  return RoomCalls(event::ScriptOverrideDepthCueDistance, bytes);
}
}  // namespace

TEST_CASE("Room opcodes refuse truncated operand spans",
          "[event][script][room-commands][event-vm]") {
  const std::array commands{
      std::pair{event::ScriptSetGimmickVisibility, 3},
      std::pair{event::ScriptOverrideDepthCueDistance, 3},
      std::pair{event::ScriptSetRoomLightingMode, 2},
      std::pair{event::ScriptShowGeometryGroup, 2},
      std::pair{event::ScriptHideGeometryGroup, 2},
      std::pair{event::ScriptSwapGeometryGroupFlags, 3},
      std::pair{event::ScriptSetCollisionTileMode, 5},
      std::pair{event::ScriptAdjustGeometryDepthBias, 3},
      std::pair{event::ScriptSetRoomBackgroundVisible, 2},
      std::pair{event::ScriptLoadRoomBackground, 2},
      std::pair{event::ScriptSetBackgroundOffset, 5},
      std::pair{event::ScriptSetFirstPersonView, 2},
      std::pair{event::ScriptSetBackgroundParallax, 4},
  };
  for (const auto& [handler, length] : commands) {
    for (int size = 0; size < length; ++size) {
      RecordingHost host;
      CHECK(Run(handler, host, Bytes(static_cast<std::size_t>(size))) ==
            Flow::Of(Kind::kAdvance));
      REQUIRE(host.refusals.size() == 1);
      CHECK(host.refusals[0] == std::pair{Refusal::kShortInstruction, size});
      CHECK(host.room_calls.empty());
    }
  }
}

TEST_CASE("Gimmick visibility passes its platform and visibility bytes",
          "[event][script][room-commands][event-vm]") {
  CHECK(RoomCalls(event::ScriptSetGimmickVisibility, {0x60, 0, 1}) ==
        Calls{"Platform 0 1"});
  CHECK(RoomCalls(event::ScriptSetGimmickVisibility, {0x60, 0x80, 0xFF}) ==
        Calls{"Platform 128 255"});
  CHECK(RoomCalls(event::ScriptSetGimmickVisibility, {0x60, 0x7F, 0x80, 9}) ==
        Calls{"Platform 127 128"});
}

TEST_CASE("Depth cue override keeps the masked depth only for a set sign bit",
          "[event][script][room-commands][event-vm]") {
  CHECK(DepthCueCalls(0x8000) == Calls{"Backdrop on", "LodDepth 0"});
  CHECK(DepthCueCalls(0x87FF) == Calls{"Backdrop on", "LodDepth 2047"});
  CHECK(DepthCueCalls(0x8800) == Calls{"Backdrop on", "LodDepth 0"});
  CHECK(DepthCueCalls(0xFFFF) == Calls{"Backdrop on", "LodDepth 2047"});
  CHECK(DepthCueCalls(0x7FFF) == Calls{"Backdrop off"});
  CHECK(DepthCueCalls(0x0000) == Calls{"Backdrop off"});
  CHECK(DepthCueCalls(0x00FF) == Calls{"Backdrop off"});
  // Little-endian: the second byte holds the sign bit.
  CHECK(RoomCalls(event::ScriptOverrideDepthCueDistance, {0x61, 0x34, 0x82}) ==
        Calls{"Backdrop on", "LodDepth 564"});
  CHECK(RoomCalls(event::ScriptOverrideDepthCueDistance, {0x61, 0x82, 0x34}) ==
        Calls{"Backdrop off"});
}

TEST_CASE("Room lighting mode passes the mode byte zero-extended",
          "[event][script][room-commands][event-vm]") {
  CHECK(RoomCalls(event::ScriptSetRoomLightingMode, {0x62, 0}) ==
        Calls{"DrawMode 0"});
  CHECK(RoomCalls(event::ScriptSetRoomLightingMode, {0x62, 1}) ==
        Calls{"DrawMode 1"});
  CHECK(RoomCalls(event::ScriptSetRoomLightingMode, {0x62, 0x80}) ==
        Calls{"DrawMode 128"});
  CHECK(RoomCalls(event::ScriptSetRoomLightingMode, {0x62, 0xFF, 0x12}) ==
        Calls{"DrawMode 255"});
}

TEST_CASE("Geometry group opcodes pass unsigned group bytes",
          "[event][script][room-commands][event-vm]") {
  CHECK(RoomCalls(event::ScriptShowGeometryGroup, {0x64, 0}) ==
        Calls{"Show 0"});
  CHECK(RoomCalls(event::ScriptShowGeometryGroup, {0x64, 0xFE}) ==
        Calls{"Show 254"});
  CHECK(RoomCalls(event::ScriptHideGeometryGroup, {0x65, 0x80}) ==
        Calls{"Hide 128"});
  CHECK(RoomCalls(event::ScriptHideGeometryGroup, {0x65, 0x7F}) ==
        Calls{"Hide 127"});
  CHECK(RoomCalls(event::ScriptSwapGeometryGroupFlags, {0x66, 0x81, 0x7F}) ==
        Calls{"Swap 129 127"});
  CHECK(RoomCalls(event::ScriptSwapGeometryGroupFlags, {0x66, 0xFF, 0}) ==
        Calls{"Swap 255 0"});
}

TEST_CASE("Collision tile mode reorders its tile operands",
          "[event][script][room-commands][event-vm]") {
  // The recorded order is x, z, layer, blocked.
  CHECK(RoomCalls(event::ScriptSetCollisionTileMode, {0x67, 1, 2, 3, 4}) ==
        Calls{"Collision 1 3 2 4"});
  CHECK(RoomCalls(event::ScriptSetCollisionTileMode,
                  {0x67, 0xFF, 0x80, 0x7F, 0}) ==
        Calls{"Collision 255 127 128 0"});
  CHECK(RoomCalls(event::ScriptSetCollisionTileMode,
                  {0x67, 0, 1, 0x80, 0xFF, 7}) ==
        Calls{"Collision 0 128 1 255"});
}

TEST_CASE("Geometry depth bias sign-extends its bias byte",
          "[event][script][room-commands][event-vm]") {
  CHECK(RoomCalls(event::ScriptAdjustGeometryDepthBias, {0x7D, 0x90, 0x80}) ==
        Calls{"DepthBias 144 -128"});
  CHECK(RoomCalls(event::ScriptAdjustGeometryDepthBias, {0x7D, 3, 0xFF}) ==
        Calls{"DepthBias 3 -1"});
  CHECK(RoomCalls(event::ScriptAdjustGeometryDepthBias, {0x7D, 0xFF, 0x7F}) ==
        Calls{"DepthBias 255 127"});
  CHECK(RoomCalls(event::ScriptAdjustGeometryDepthBias, {0x7D, 0, 0}) ==
        Calls{"DepthBias 0 0"});
}

TEST_CASE("Room background visibility and load pass unsigned operand bytes",
          "[event][script][room-commands][room-background][event-vm]") {
  CHECK(RoomCalls(event::ScriptSetRoomBackgroundVisible, {0x73, 0}) ==
        Calls{"Background 0"});
  CHECK(RoomCalls(event::ScriptSetRoomBackgroundVisible, {0x73, 1}) ==
        Calls{"Background 1"});
  // The byte is the background's enabled flag unchanged, not a boolean.
  CHECK(RoomCalls(event::ScriptSetRoomBackgroundVisible, {0x73, 0x80, 7}) ==
        Calls{"Background 128"});
  CHECK(RoomCalls(event::ScriptSetRoomBackgroundVisible, {0x73, 0xFF}) ==
        Calls{"Background 255"});
  CHECK(RoomCalls(event::ScriptLoadRoomBackground, {0x74, 0}) ==
        Calls{"LoadBackground 0"});
  CHECK(RoomCalls(event::ScriptLoadRoomBackground, {0x74, 0x1F}) ==
        Calls{"LoadBackground 31"});
  CHECK(RoomCalls(event::ScriptLoadRoomBackground, {0x74, 0xFF, 0x12}) ==
        Calls{"LoadBackground 255"});
}

TEST_CASE("Room background wait holds until the load reports its last step",
          "[event][script][room-commands][room-background][event-vm]") {
  for (const bool loaded : {false, true}) {
    // The opcode is one byte; even an empty span reads no operands.
    for (const Bytes& bytes : {Bytes{0x75}, Bytes{}}) {
      RecordingHost host;
      host.background_loaded = loaded;
      CHECK(Run(event::ScriptWaitForRoomBackground, host, bytes) ==
            Flow::Of(loaded ? Kind::kAdvance : Kind::kHold));
      CHECK(host.refusals.empty());
      CHECK(host.room_calls == Calls{"FinishBackground"});
    }
  }
}

TEST_CASE("Room background release yields only while a cutscene is skipped",
          "[event][script][room-commands][room-background][event-vm]") {
  const std::array cases{
      std::pair{event::CutsceneSkip::kNone, Kind::kAdvance},
      std::pair{event::CutsceneSkip::kSkippable, Kind::kAdvance},
      std::pair{event::CutsceneSkip::kSkipping, Kind::kAdvanceAndYield},
  };
  for (const auto& [skip, kind] : cases) {
    RecordingHost host;
    host.skip = skip;
    CHECK(Run(event::ScriptFreeRoomBackground, host, {0x76}) == Flow::Of(kind));
    CHECK(host.refusals.empty());
    CHECK(host.room_calls == Calls{"FreeBackground"});
    CHECK(host.skip == skip);
  }
}

TEST_CASE("Background offset sign-extends two little-endian halfwords",
          "[event][script][room-commands][room-background][event-vm]") {
  CHECK(RoomCalls(event::ScriptSetBackgroundOffset,
                  {0x7B, 0x34, 0x12, 0x78, 0x56}) ==
        Calls{"Offset 4660 22136"});
  CHECK(RoomCalls(event::ScriptSetBackgroundOffset,
                  {0x7B, 0x00, 0x80, 0xFF, 0xFF}) == Calls{"Offset -32768 -1"});
  CHECK(RoomCalls(event::ScriptSetBackgroundOffset,
                  {0x7B, 0xFF, 0x7F, 0x01, 0x00, 0x99}) ==
        Calls{"Offset 32767 1"});
  CHECK(RoomCalls(event::ScriptSetBackgroundOffset, {0x7B, 0, 0, 0, 0}) ==
        Calls{"Offset 0 0"});
}

TEST_CASE("First-person view reduces its operand to a disabled flag",
          "[event][script][room-commands][room-background][event-vm]") {
  CHECK(RoomCalls(event::ScriptSetFirstPersonView, {0x7C, 0}) ==
        Calls{"FirstPersonDisabled 0"});
  CHECK(RoomCalls(event::ScriptSetFirstPersonView, {0x7C, 1}) ==
        Calls{"FirstPersonDisabled 1"});
  CHECK(RoomCalls(event::ScriptSetFirstPersonView, {0x7C, 2}) ==
        Calls{"FirstPersonDisabled 1"});
  CHECK(RoomCalls(event::ScriptSetFirstPersonView, {0x7C, 0x80}) ==
        Calls{"FirstPersonDisabled 1"});
  CHECK(RoomCalls(event::ScriptSetFirstPersonView, {0x7C, 0xFF, 0}) ==
        Calls{"FirstPersonDisabled 1"});
  CHECK(RoomCalls(event::ScriptSetFirstPersonView, {0x7C, 0, 0xFF}) ==
        Calls{"FirstPersonDisabled 0"});
}

TEST_CASE("Background parallax widens signed bytes to the Q12 scale",
          "[event][script][room-commands][room-background][event-vm]") {
  CHECK(RoomCalls(event::ScriptSetBackgroundParallax, {0x7E, 0x20, 0xE0, 0}) ==
        Calls{"Parallax 4096 -4096"});
  CHECK(RoomCalls(event::ScriptSetBackgroundParallax, {0x7E, 0x80, 0x7F, 9}) ==
        Calls{"Parallax -16384 16256"});
  CHECK(RoomCalls(event::ScriptSetBackgroundParallax, {0x7E, 0xFF, 1, 0}) ==
        Calls{"Parallax -128 128"});
  CHECK(RoomCalls(event::ScriptSetBackgroundParallax,
                  {0x7E, 0, 0, 0xFF, 0x7F}) == Calls{"Parallax 0 0"});
}

TEST_CASE("Environment opcodes refuse truncated operand spans",
          "[event][script][environment-commands][event-vm]") {
  const std::array commands{
      std::pair{event::ScriptSetEnvironmentParticles, 5},
      std::pair{event::ScriptSetParticleVariationEnabled, 2},
      std::pair{event::ScriptControlRoomAnimation, 3},
      std::pair{event::ScriptMuteEnvironmentSound, 2},
  };
  for (const auto& [handler, length] : commands) {
    for (int size = 0; size < length; ++size) {
      RecordingHost host;
      host.ambient_suspended = true;
      host.tween.duration = 9;
      CHECK(Run(handler, host, Bytes(static_cast<std::size_t>(size))) ==
            Flow::Of(Kind::kAdvance));
      REQUIRE(host.refusals.size() == 1);
      CHECK(host.refusals[0] == std::pair{Refusal::kShortInstruction, size});
      CHECK(host.room_calls.empty());
      CHECK(host.ambient_suspended);
      CHECK(host.tween.duration == 9);
    }
  }
}

namespace {
// The tween's fields in memory order: elapsed and duration frames, then the
// wind direction, wind strength and intensity, each current, start and delta.
using TweenFields = std::array<int, 11>;

TweenFields Fields(const event::WeatherTween& tween) {
  return {tween.elapsed,
          tween.duration,
          tween.wind_direction,
          tween.start_wind_direction,
          tween.delta_wind_direction,
          tween.wind_strength,
          tween.start_wind_strength,
          tween.delta_wind_strength,
          tween.intensity,
          tween.start_intensity,
          tween.delta_intensity};
}

// Runs opcode 0x77 with `operands` over a tween at `tween`, checking its calls
// and returning the tween's fields after it.
TweenFields RunParticles(const event::WeatherTween& tween, Bytes operands,
                         const Calls& calls) {
  RecordingHost host;
  host.tween = tween;
  operands.insert(operands.begin(), 0x77);
  CHECK(Run(event::ScriptSetEnvironmentParticles, host, operands) ==
        Flow::Of(Kind::kAdvance));
  CHECK(host.room_calls == calls);
  return Fields(host.tween);
}
}  // namespace

TEST_CASE("Immediate weather sets intensity and wind but keeps a running tween",
          "[event][script][environment-commands][event-vm]") {
  const event::WeatherTween running{.elapsed = 3,
                                    .duration = 7,
                                    .start_wind_direction = 11,
                                    .delta_wind_direction = 12,
                                    .start_wind_strength = 13,
                                    .delta_wind_strength = 14,
                                    .start_intensity = 15,
                                    .delta_intensity = 16};
  CHECK(RunParticles(running, {0x35, 0x10, 0x20, 0, 0x99},
                     {"Weather 3", "Intensity 5", "Wind 256 640"}) ==
        TweenFields{3, 7, 256, 11, 12, 640, 13, 14, 5, 15, 16});
  CHECK(RunParticles({}, {0xFF, 0xFF, 0xFF, 0},
                     {"Weather 15", "Intensity 15", "Wind 4080 1532"}) ==
        TweenFields{0, 0, 4080, 0, 0, 1532, 0, 0, 15, 0, 0});
}

TEST_CASE("Weather tween starts from the current values the short way round",
          "[event][script][environment-commands][event-vm]") {
  // 3840 - 100 is past half a turn, so the wind turns back by 356.
  CHECK(RunParticles({.elapsed = 5,
                      .wind_direction = 100,
                      .wind_strength = 700,
                      .intensity = 9},
                     {0x23, 0xF0, 0x10, 30}, {"Weather 2"}) ==
        TweenFields{0, 30, 100, 100, -356, 700, 700, -124, 9, 9, -6});
  // Turning forwards past half a turn back; at exactly half a turn it stays.
  CHECK(RunParticles({.wind_direction = 3000}, {0, 0, 0, 1},
                     {"Weather 0"})[4] == 1096);
  CHECK(RunParticles({.wind_direction = 2048}, {0, 0, 0, 1},
                     {"Weather 0"})[4] == -2048);
}

TEST_CASE("Weather tween turns at most once then wraps its deltas to halfwords",
          "[event][script][environment-commands][event-vm]") {
  CHECK(RunParticles({.wind_direction = 32767,
                      .wind_strength = -32768,
                      .intensity = -32768},
                     {0x0F, 0, 0xFF, 0xFF}, {"Weather 0"}) ==
        TweenFields{0, 255, 32767, 32767, -28671, -32768, -32768, -31236,
                    -32768, -32768, -32753});
}

TEST_CASE("Particle variation inverts the low bit of its operand",
          "[event][script][environment-commands][event-vm]") {
  CHECK(RoomCalls(event::ScriptSetParticleVariationEnabled, {0x78, 0}) ==
        Calls{"Variation 1"});
  CHECK(RoomCalls(event::ScriptSetParticleVariationEnabled, {0x78, 1}) ==
        Calls{"Variation 0"});
  CHECK(RoomCalls(event::ScriptSetParticleVariationEnabled, {0x78, 2, 1}) ==
        Calls{"Variation 3"});
  CHECK(RoomCalls(event::ScriptSetParticleVariationEnabled, {0x78, 0xFF}) ==
        Calls{"Variation 254"});
}

TEST_CASE("Environment sound mute saves the ambience once",
          "[event][script][environment-commands][event-vm]") {
  RecordingHost host;
  host.ambient_absent = true;
  host.ambient_sound = 0x1234;
  CHECK(Run(event::ScriptMuteEnvironmentSound, host, {0x7A, 1}) ==
        Flow::Of(Kind::kAdvance));
  CHECK(host.room_calls == Calls{"AmbientAbsent", "Ambient -1"});
  CHECK(host.ambient_suspended);
  CHECK(host.suspended_sound == 0x1234);

  // A second mute keeps the first saved sound.
  host.room_calls.clear();
  CHECK(Run(event::ScriptMuteEnvironmentSound, host, {0x7A, 0x80}) ==
        Flow::Of(Kind::kAdvance));
  CHECK(host.room_calls.empty());
  CHECK(host.suspended_sound == 0x1234);
}

TEST_CASE("Environment sound restore plays the saved ambience once",
          "[event][script][environment-commands][event-vm]") {
  RecordingHost host;
  host.ambient_suspended = true;
  host.suspended_sound = 0x1234;
  host.ambient_sound = -1;
  CHECK(Run(event::ScriptMuteEnvironmentSound, host, {0x7A, 0}) ==
        Flow::Of(Kind::kAdvance));
  CHECK(host.room_calls == Calls{"Ambient 4660"});
  CHECK_FALSE(host.ambient_suspended);
  CHECK(host.ambient_sound == 0x1234);

  // Restoring again does nothing.
  host.room_calls.clear();
  CHECK(Run(event::ScriptMuteEnvironmentSound, host, {0x7A, 0}) ==
        Flow::Of(Kind::kAdvance));
  CHECK(host.room_calls.empty());
}

TEST_CASE("Environment sound stays on in a room with an ambient section",
          "[event][script][environment-commands][event-vm]") {
  RecordingHost host;
  host.suspended_sound = 77;
  CHECK(Run(event::ScriptMuteEnvironmentSound, host, {0x7A, 1}) ==
        Flow::Of(Kind::kAdvance));
  CHECK(host.room_calls == Calls{"AmbientAbsent"});
  CHECK_FALSE(host.ambient_suspended);
  CHECK(host.suspended_sound == 77);

  // The saved sound is a halfword.
  RecordingHost wide;
  wide.ambient_absent = true;
  wide.ambient_sound = 0x18000;
  CHECK(Run(event::ScriptMuteEnvironmentSound, wide, {0x7A, 1}) ==
        Flow::Of(Kind::kAdvance));
  CHECK(wide.suspended_sound == -32768);
  CHECK(Run(event::ScriptMuteEnvironmentSound, wide, {0x7A, 0}) ==
        Flow::Of(Kind::kAdvance));
  CHECK(wide.ambient_sound == -32768);
}

TEST_CASE("Room animation start finishes an active effect only while skipping",
          "[event][script][environment-commands][event-vm]") {
  const std::array skips{event::CutsceneSkip::kNone,
                         event::CutsceneSkip::kSkippable,
                         event::CutsceneSkip::kSkipping};
  for (const auto skip : skips) {
    for (const bool active : {false, true}) {
      CAPTURE(static_cast<int>(skip), active);
      RecordingHost host;
      host.skip = skip;
      host.effect_active = active;
      CHECK(Run(event::ScriptControlRoomAnimation, host, {0x79, 0, 0xFF}) ==
            Flow::Of(Kind::kAdvance));
      Calls expected;
      if (skip == event::CutsceneSkip::kSkipping) {
        expected.emplace_back("EffectActive 255");
        if (active) {
          expected.emplace_back("FinishRotation 255");
        }
      }
      expected.emplace_back("StartEffect 255");
      CHECK(host.room_calls == expected);
    }
  }
}

TEST_CASE("Room animation toggles updates and ignores other modes",
          "[event][script][environment-commands][event-vm]") {
  RecordingHost host;
  host.skip = event::CutsceneSkip::kSkipping;
  host.effect_active = true;
  CHECK(Run(event::ScriptControlRoomAnimation, host, {0x79, 1, 4}) ==
        Flow::Of(Kind::kAdvance));
  CHECK(host.room_calls == Calls{"ToggleEffect 4"});
  CHECK(RoomCalls(event::ScriptControlRoomAnimation, {0x79, 2, 4}).empty());
  CHECK(RoomCalls(event::ScriptControlRoomAnimation, {0x79, 0xFF, 4}).empty());
}

namespace {
// Runs one complete screen opcode at a transition phase, checks its flow and
// returns the screen calls it made.
Calls ScreenCalls(Handler handler, const Bytes& bytes,
                  Kind expected = Kind::kAdvance, int phase = 0) {
  RecordingHost host;
  host.transition_phase = phase;
  CHECK(Run(handler, host, bytes) == Flow::Of(expected));
  CHECK(host.refusals.empty());
  return host.screen_calls;
}

Calls PaletteCalls(const Bytes& bytes, std::vector<std::uint16_t> actors) {
  RecordingHost host;
  host.selected_actors = std::move(actors);
  CHECK(Run(event::ScriptTransformPalettes, host, bytes) ==
        Flow::Of(Kind::kAdvance));
  CHECK(host.refusals.empty());
  return host.screen_calls;
}

// Opcode 0x70 on the scene with the duration operand `shift`.
Calls SceneDuration(std::uint8_t shift) {
  return PaletteCalls({0x70, 0x10, 0, 0, shift, 0, 0, 0}, {1});
}
}  // namespace

TEST_CASE("Screen opcodes refuse truncated operand spans",
          "[event][script][screen-commands][event-vm]") {
  const std::array commands{
      std::pair{event::ScriptFadeOutAndWait, 4},
      std::pair{event::ScriptFadeIn, 4},
      std::pair{event::ScriptSetWipeAngle, 2},
      std::pair{event::ScriptConfigureScreenTransition, 4},
      std::pair{event::ScriptSetRoomDisplayFlags, 2},
      std::pair{event::ScriptTogglePaletteHook, 2},
      std::pair{event::ScriptTransformPalettes, 8},
  };
  for (const auto& [handler, length] : commands) {
    for (int size = 0; size < length; ++size) {
      RecordingHost host;
      CHECK(Run(handler, host, Bytes(static_cast<std::size_t>(size))) ==
            Flow::Of(Kind::kAdvance));
      REQUIRE(host.refusals.size() == 1);
      CHECK(host.refusals[0] == std::pair{Refusal::kShortInstruction, size});
      CHECK(host.screen_calls.empty());
      CHECK(host.phase_reads == 0);
    }
  }
}

TEST_CASE("Fade-out starts on an idle transition and waits for phase 5",
          "[event][script][screen-commands][event-vm]") {
  const Bytes command{0x69, 0x81, 0xFF, 0xFF};
  CHECK(ScreenCalls(event::ScriptFadeOutAndWait, command, Kind::kHold, 0) ==
        Calls{"FadeOut 129 255 4080"});
  CHECK(ScreenCalls(event::ScriptFadeOutAndWait, {0x69, 0, 1, 2}, Kind::kHold,
                    0) == Calls{"FadeOut 0 1 32"});
  CHECK(ScreenCalls(event::ScriptFadeOutAndWait, command, Kind::kAdvance, 5)
            .empty());
  for (const int phase : {1, 2, 3, 4, 6, 7, -1}) {
    CAPTURE(phase);
    CHECK(ScreenCalls(event::ScriptFadeOutAndWait, command, Kind::kHold, phase)
              .empty());
  }
}

TEST_CASE("Fade-out polls the phase once per run and starts the fade once",
          "[event][script][screen-commands][event-vm]") {
  RecordingHost host;
  const Bytes command{0x69, 2, 8, 0x10};
  CHECK(Run(event::ScriptFadeOutAndWait, host, command) ==
        Flow::Of(Kind::kHold));
  host.transition_phase = 4;
  CHECK(Run(event::ScriptFadeOutAndWait, host, command) ==
        Flow::Of(Kind::kHold));
  host.transition_phase = 5;
  CHECK(Run(event::ScriptFadeOutAndWait, host, command) ==
        Flow::Of(Kind::kAdvance));
  CHECK(host.phase_reads == 3);
  CHECK(host.screen_calls == Calls{"FadeOut 2 8 256"});
}

TEST_CASE("Fade-in passes effect speed and the scaled wipe angle",
          "[event][script][screen-commands][event-vm]") {
  RecordingHost host;
  host.transition_phase = 4;
  CHECK(Run(event::ScriptFadeIn, host, {0x6A, 0x80, 0x7F, 0x80, 9}) ==
        Flow::Of(Kind::kAdvance));
  CHECK(host.screen_calls == Calls{"FadeIn 128 127 2048"});
  CHECK(host.phase_reads == 0);
  CHECK(ScreenCalls(event::ScriptFadeIn, {0x6A, 0, 0, 0}) ==
        Calls{"FadeIn 0 0 0"});
}

TEST_CASE("Wipe angle scales its unsigned byte by sixteen",
          "[event][script][screen-commands][event-vm]") {
  CHECK(ScreenCalls(event::ScriptSetWipeAngle, {0x6B, 0}) ==
        Calls{"WipeAngle 0"});
  CHECK(ScreenCalls(event::ScriptSetWipeAngle, {0x6B, 0x80}) ==
        Calls{"WipeAngle 2048"});
  CHECK(ScreenCalls(event::ScriptSetWipeAngle, {0x6B, 0xFF, 0x12}) ==
        Calls{"WipeAngle 4080"});
}

TEST_CASE("Screen transition style passes unsigned operands",
          "[event][script][screen-commands][event-vm]") {
  CHECK(ScreenCalls(event::ScriptConfigureScreenTransition,
                    {0x6C, 0xFF, 0x80, 0x7F}) ==
        Calls{"Configure 255 128 2032"});
  CHECK(ScreenCalls(event::ScriptConfigureScreenTransition,
                    {0x6C, 1, 2, 3, 0xFF}) == Calls{"Configure 1 2 48"});
}

TEST_CASE("Room display flags switch display then room then actors",
          "[event][script][screen-commands][event-vm]") {
  const auto flags = [](std::uint8_t value) {
    return ScreenCalls(event::ScriptSetRoomDisplayFlags, {0x6D, value});
  };
  CHECK(flags(0x00) == Calls{"DisableDisplay", "HideRoom", "HideActors"});
  CHECK(flags(0x15) == Calls{"EnableDisplay", "ShowRoom", "ShowActors"});
  CHECK(flags(0x3F).empty());
  CHECK(flags(0xEA).empty());
  CHECK(flags(0xC4) == Calls{"DisableDisplay", "ShowRoom", "HideActors"});
  CHECK(flags(0x31) == Calls{"EnableDisplay", "HideRoom"});
  CHECK(flags(0x2E) == Calls{});
  CHECK(flags(0x19) == Calls{"EnableDisplay", "ShowActors"});
  CHECK(flags(0x03) == Calls{"HideRoom", "HideActors"});
}

TEST_CASE("Screen transition wait holds while any phase is active",
          "[event][script][screen-commands][event-vm]") {
  CHECK(ScreenCalls(event::ScriptWaitForScreenTransition, {0x6E},
                    Kind::kAdvance, 0)
            .empty());
  for (const int phase : {1, 4, 5, 6, -1}) {
    CAPTURE(phase);
    CHECK(ScreenCalls(event::ScriptWaitForScreenTransition, {0x6E}, Kind::kHold,
                      phase)
              .empty());
  }
  // It reads no operand, so even an empty span is not refused.
  RecordingHost host;
  CHECK(Run(event::ScriptWaitForScreenTransition, host, {}) ==
        Flow::Of(Kind::kAdvance));
  CHECK(host.refusals.empty());
  CHECK(host.phase_reads == 1);
}

TEST_CASE("Palette hook toggle selects the hook by a nonzero operand",
          "[event][script][screen-commands][event-vm]") {
  CHECK(ScreenCalls(event::ScriptTogglePaletteHook, {0x6F, 0}) ==
        Calls{"Hook 0"});
  CHECK(ScreenCalls(event::ScriptTogglePaletteHook, {0x6F, 1}) ==
        Calls{"Hook 1"});
  CHECK(ScreenCalls(event::ScriptTogglePaletteHook, {0x6F, 0x80}) ==
        Calls{"Hook 1"});
  CHECK(ScreenCalls(event::ScriptTogglePaletteHook, {0x6F, 0xFF}) ==
        Calls{"Hook 1"});
}

TEST_CASE("Actor palette transform runs until the selection sentinel",
          "[event][script][screen-commands][event-vm]") {
  const Bytes command{0x70, 0x0A, 0x34, 0x12, 2, 0x80, 0xFF, 0x7F};
  CHECK(PaletteCalls(command, {5, 0x8000, 0, 1, 7}) ==
        Calls{"Select 4660", "ActorColors 10 4 5 -128 -1 127",
              "ActorColors 10 4 32768 -128 -1 127",
              "ActorColors 10 4 0 -128 -1 127"});
  CHECK(PaletteCalls(command, {1}) == Calls{"Select 4660"});
  CHECK(PaletteCalls({0x70, 0x0F, 0xFF, 0xFF, 0, 1, 2, 3}, {0xFFFF, 1}) ==
        Calls{"Select 65535", "ActorColors 15 1 65535 1 2 3"});
}

TEST_CASE("Palette transform duration shifts modulo 32 into five bits",
          "[event][script][screen-commands][event-vm]") {
  const std::array cases{
      std::pair{0, 1},  std::pair{4, 16},    std::pair{5, 0},
      std::pair{31, 0}, std::pair{32, 1},    std::pair{36, 16},
      std::pair{37, 0}, std::pair{0xE4, 16}, std::pair{0xFF, 0}};
  for (const auto& [shift, duration] : cases) {
    CAPTURE(shift);
    CHECK(SceneDuration(static_cast<std::uint8_t>(shift)) ==
          Calls{"SceneColors 0 " + std::to_string(duration) + " 0 0 0"});
  }
}

TEST_CASE("Palette transform targets the scene or background or nothing",
          "[event][script][screen-commands][event-vm]") {
  CHECK(PaletteCalls({0x70, 0x13, 9, 9, 1, 0x81, 0x7E, 0}, {}) ==
        Calls{"SceneColors 3 2 -127 126 0"});
  CHECK(PaletteCalls({0x70, 0x2F, 9, 9, 3, 0xFF, 0, 0x80}, {}) ==
        Calls{"BackgroundColors 15 8 -1 0 -128"});
  for (const std::uint8_t selector : {0x30, 0x3F, 0x80, 0xF0, 0xFF}) {
    CAPTURE(selector);
    CHECK(PaletteCalls({0x70, selector, 0, 0, 1, 1, 1, 1}, {}).empty());
  }
}

namespace {
using Tween = event::SplashTween;
using Placement = event::ImageLayerPlacement;

// A tween partway through its frames.
Tween RunningTween() {
  return {.easing_mode = 3,
          .elapsed = 4,
          .duration = 9,
          .start_x = 11,
          .start_y = -12,
          .delta_x = 13,
          .delta_y = -14,
          .start_scale = 15,
          .delta_scale = -16,
          .start_brightness = 17,
          .delta_brightness = -18};
}

bool SameTween(const Tween& left, const Tween& right) {
  return std::tie(left.easing_mode, left.elapsed, left.duration, left.start_x,
                  left.start_y, left.delta_x, left.delta_y, left.start_scale,
                  left.delta_scale, left.start_brightness,
                  left.delta_brightness) ==
         std::tie(right.easing_mode, right.elapsed, right.duration,
                  right.start_x, right.start_y, right.delta_x, right.delta_y,
                  right.start_scale, right.delta_scale, right.start_brightness,
                  right.delta_brightness);
}

// Runs a complete splash opcode on `host` with an image set whose layers sit
// at `placement`.
void SplashRun(RecordingHost& host, Handler handler, const Bytes& bytes,
               Flow expected, Placement placement = {}) {
  host.splash_present = true;
  for (std::size_t layer = 0; layer < 3; ++layer) {
    host.splash_layers.at(layer) = placement;
  }
  CHECK(Run(handler, host, bytes) == expected);
  CHECK(host.refusals.empty());
}

// The image calls a complete splash opcode makes with a default image set.
Calls SplashCalls(Handler handler, const Bytes& bytes) {
  RecordingHost host;
  SplashRun(host, handler, bytes, Flow::Of(Kind::kAdvance));
  return host.splash_calls;
}
}  // namespace

TEST_CASE("Splash opcodes refuse truncated operand spans",
          "[event][script][splash][event-vm]") {
  const std::array commands{
      std::pair{event::ScriptLoadSplashImage, 4},
      std::pair{event::ScriptConfigureSplashLayer, 6},
      std::pair{event::ScriptTweenSplashLayer, 7},
  };
  for (const auto& [handler, length] : commands) {
    for (int size = 0; size < length; ++size) {
      RecordingHost host;
      host.splash_present = true;
      host.splash_layers.at(0) = Placement{};
      CHECK(Run(handler, host, Bytes(static_cast<std::size_t>(size))) ==
            Flow::Of(Kind::kAdvance));
      REQUIRE(host.refusals.size() == 1);
      CHECK(host.refusals[0] == std::pair{Refusal::kShortInstruction, size});
      CHECK(host.splash_calls.empty());
    }
  }
}

TEST_CASE("Splash file wait holds only while the image file loads",
          "[event][script][splash][event-vm]") {
  for (const bool loading : {false, true}) {
    RecordingHost host;
    host.splash_loading = loading;
    CHECK(Run(event::ScriptWaitForSplashFile, host, {0x0C}) ==
          Flow::Of(loading ? Kind::kHold : Kind::kAdvance));
    CHECK(host.splash_calls.empty());
    CHECK(host.refusals.empty());
  }
}

TEST_CASE("Splash image load passes a signed image id and its first page",
          "[event][script][splash][event-vm]") {
  CHECK(SplashCalls(event::ScriptLoadSplashImage, {0x16, 0x34, 0x12, 0x19}) ==
        Calls{"Queue 4660 25"});
  CHECK(SplashCalls(event::ScriptLoadSplashImage, {0x16, 0xFF, 0xFF, 0x80}) ==
        Calls{"Queue -1 128"});
  CHECK(SplashCalls(event::ScriptLoadSplashImage,
                    {0x16, 0x00, 0x80, 0xFF, 7}) == Calls{"Queue -32768 255"});
}

TEST_CASE("Splash layer configuration stops the tween and doubles offsets",
          "[event][script][splash][event-vm]") {
  RecordingHost host;
  host.splash_present = true;
  host.splash_tweens.fill(RunningTween());
  // Layer 1, routine 2, offsets -128 and 127, scale byte 0xFF.
  CHECK(Run(event::ScriptConfigureSplashLayer, host,
            {0x17, 0x42, 0x80, 0x7F, 0xFF, 0x90}) == Flow::Of(Kind::kAdvance));
  CHECK(host.splash_calls ==
        Calls{"Tween 1", "Configure 1 2 -256 254 32640 144"});
  Tween stopped = RunningTween();
  stopped.duration = 0;
  CHECK(SameTween(host.splash_tweens[1], stopped));
  CHECK(SameTween(host.splash_tweens[0], RunningTween()));
  CHECK(SameTween(host.splash_tweens[2], RunningTween()));
}

TEST_CASE("Splash layer configuration decodes every selector bit",
          "[event][script][splash][event-vm]") {
  // Bits 2-5 are ignored; routine bits 0-1.
  CHECK(SplashCalls(event::ScriptConfigureSplashLayer,
                    {0x17, 0x3C, 1, 0xFF, 0, 0}) ==
        Calls{"Tween 0", "Configure 0 0 2 -2 0 0"});
  // Selector 3 passes through; the host refuses its image layer.
  CHECK(SplashCalls(event::ScriptConfigureSplashLayer,
                    {0x17, 0xFF, 0x7F, 0x81, 1, 0xFF, 9}) ==
        Calls{"Tween 3", "Configure 3 3 254 -254 128 255"});
}

TEST_CASE("Splash layer configuration does nothing without an image set",
          "[event][script][splash][event-vm]") {
  RecordingHost host;
  host.splash_tweens.fill(RunningTween());
  CHECK(Run(event::ScriptConfigureSplashLayer, host,
            {0x17, 0x40, 1, 2, 3, 4}) == Flow::Of(Kind::kAdvance));
  CHECK(host.splash_calls.empty());
  CHECK(SameTween(host.splash_tweens[1], RunningTween()));
}

TEST_CASE("Splash layer tween starts from the layer placement",
          "[event][script][splash][event-vm]") {
  // Layer 2, easing 5 (bits 3-5 ignored), 30 frames.
  RecordingHost host;
  SplashRun(host, event::ScriptTweenSplashLayer,
            {0x18, 0x80, 0x7F, 0x20, 0xFF, 0x8D, 30}, Flow::Of(Kind::kAdvance),
            {.x = 10, .y = -20, .scale = 4096, .brightness = 128});
  CHECK(host.splash_calls == Calls{"Tween 2"});
  CHECK(SameTween(host.splash_tweens[2], Tween{.easing_mode = 5,
                                               .elapsed = 0,
                                               .duration = 30,
                                               .start_x = 10,
                                               .start_y = -20,
                                               .delta_x = -266,
                                               .delta_y = 274,
                                               .start_scale = 4096,
                                               .delta_scale = 0,
                                               .start_brightness = 128,
                                               .delta_brightness = 127}));
}

TEST_CASE("Splash layer tween wraps its deltas to 16 bits",
          "[event][script][splash][event-vm]") {
  RecordingHost host;
  SplashRun(host, event::ScriptTweenSplashLayer,
            {0x18, 0x7F, 0x80, 0xFF, 0, 0x00, 1}, Flow::Of(Kind::kAdvance),
            {.x = -32768, .y = 32767, .scale = -32768, .brightness = 0x1FF});
  const Tween& tween = host.splash_tweens[0];
  CHECK(tween.delta_x == -32514);
  CHECK(tween.delta_y == 32513);
  CHECK(tween.start_scale == -32768);
  CHECK(tween.delta_scale == -128);
  // The original read the brightness byte.
  CHECK(tween.start_brightness == 255);
  CHECK(tween.delta_brightness == -255);
  CHECK(tween.duration == 1);
}

TEST_CASE("Splash layer tween holds while the layer tween runs",
          "[event][script][splash][event-vm]") {
  RecordingHost host;
  host.splash_present = true;
  host.splash_layers.at(1) = Placement{.x = 1};
  host.splash_tweens[1] = RunningTween();
  CHECK(Run(event::ScriptTweenSplashLayer, host, {0x18, 1, 2, 3, 4, 0x47, 5}) ==
        Flow::Of(Kind::kHold));
  CHECK(host.splash_calls.empty());
  CHECK(SameTween(host.splash_tweens[1], RunningTween()));
}

TEST_CASE("Splash layer tween advances without an image layer",
          "[event][script][splash][event-vm]") {
  RecordingHost host;
  host.splash_tweens.fill(RunningTween());
  host.splash_tweens[3].duration = 0;
  // Selector 3 has no layer; layer 0 has no set.
  for (const std::uint8_t selector : {0xC0, 0x00}) {
    CHECK(Run(event::ScriptTweenSplashLayer, host,
              {0x18, 1, 2, 3, 4, selector, 5}) == Flow::Of(Kind::kAdvance));
  }
  CHECK(host.splash_calls.empty());
  CHECK(host.splash_tweens[3].duration == 0);
}

TEST_CASE("Splash image free releases the set and yields only while skipping",
          "[event][script][splash][event-vm]") {
  const std::array skips{
      std::pair{event::CutsceneSkip::kNone, Kind::kAdvance},
      std::pair{event::CutsceneSkip::kSkippable, Kind::kAdvance},
      std::pair{event::CutsceneSkip::kSkipping, Kind::kAdvanceAndYield},
  };
  for (const auto& [skip, kind] : skips) {
    RecordingHost host;
    host.skip = skip;
    CHECK(Run(event::ScriptFreeSplashImage, host, {0x19}) == Flow::Of(kind));
    CHECK(host.splash_calls == Calls{"Release"});
  }
}

TEST_CASE("Splash tween wait holds while any of the three layer tweens runs",
          "[event][script][splash][event-vm]") {
  RecordingHost idle;
  CHECK(Run(event::ScriptWaitForSplashTween, idle, {0x1A}) ==
        Flow::Of(Kind::kAdvance));
  for (std::size_t layer = 0; layer < 4; ++layer) {
    RecordingHost host;
    host.splash_tweens.at(layer).duration = 0x80;
    CHECK(Run(event::ScriptWaitForSplashTween, host, {0x1A}) ==
          Flow::Of(layer < 3 ? Kind::kHold : Kind::kAdvance));
    CHECK(host.splash_calls.empty());
  }
}

namespace {
void CheckFlagBranches(RecordingHost& host, int left, int right) {
  host.flags[1000] = static_cast<std::uint8_t>(left);
  host.flags[513] = static_cast<std::uint8_t>(right);
  const std::array matches{left <= right, left >= right, left == right,
                           left != right, left<right, left> right};
  for (std::size_t op = 0; op < matches.size(); ++op) {
    const auto operation = static_cast<std::uint8_t>(op << 4);
    const auto expected =
        matches[op] ? Flow::Of(Kind::kAdvance) : Flow::JumpBy(6);
    CHECK(Run(event::ScriptBranchOnFlagPair, host,
              FlagCommand(operation, 1000, 513)) == expected);
    CHECK(Run(event::ScriptBranchOnFlagImmediate, host,
              FlagCommand(operation, 1000, right)) == expected);
  }
}

void CheckImmediateArithmetic(RecordingHost& host, int initial, int operand) {
  const std::array operations{0x00, 0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70};
  const std::array expected{initial + operand,
                            initial - operand,
                            initial * operand,
                            operand == 0 ? -1 : initial / operand,
                            operand == 0 ? initial : initial % operand,
                            initial & operand,
                            initial | operand,
                            operand};
  for (std::size_t op = 0; op < operations.size(); ++op) {
    host.flags[777] = static_cast<std::uint8_t>(initial);
    CHECK(Run(event::ScriptApplyImmediateFlagOperation, host,
              FlagCommand(static_cast<std::uint8_t>(operations[op]), 777,
                          operand))
              .kind == Kind::kAdvance);
    CHECK(host.flags[777] == static_cast<std::uint8_t>(expected[op]));
  }
}  // namespace

TEST_CASE("VM flag branches preserve signed comparisons and branch direction",
          "[event-vm]") {
  RecordingHost host;
  const std::array values{0, 1, 127, 128, 255};
  for (int left : values) {
    for (int right : values) {
      CheckFlagBranches(host, left, right);
    }
  }
}

TEST_CASE("VM immediate flag arithmetic uses bytes and console zero division",
          "[event-vm]") {
  RecordingHost host;
  for (int initial : {0, 1, 127, 128, 255}) {
    for (int operand : {0, 1, 2, 127, 255}) {
      CheckImmediateArithmetic(host, initial, operand);
    }
  }
}
}  // namespace

TEST_CASE("VM paired flag arithmetic preserves aliasing and asymmetric writes",
          "[event-vm]") {
  RecordingHost host;
  for (int operation :
       {0x00, 0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70, 0x80, 0x90}) {
    host.flags[900] = 23;
    host.flags[513] = 7;
    const std::array expected{30, 16, 161, 3, 2, 7, 23, 7, 16, 7};
    Run(event::ScriptApplyFlagPairOperation, host,
        FlagCommand(static_cast<std::uint8_t>(operation), 900, 513));
    CHECK(host.flags[900] ==
          expected.at(static_cast<std::size_t>(operation >> 4)));
    CHECK(host.flags[513] == (operation == 0x90 ? 23 : 7));
    host.flags[900] = 23;
    Run(event::ScriptApplyFlagPairOperation, host,
        FlagCommand(static_cast<std::uint8_t>(operation), 900, 900));
    const std::array aliases{46, 0, 17, 1, 0, 23, 23, 23, 0, 23};
    CHECK(host.flags[900] ==
          aliases.at(static_cast<std::size_t>(operation >> 4)));
  }
  host.flag_reads.clear();
  Run(event::ScriptApplyImmediateFlagOperation, host,
      FlagCommand(0x70, 900, 45));
  CHECK(host.flag_reads.empty());
  Run(event::ScriptApplyFlagPairOperation, host, FlagCommand(0xF0, 900, 513));
  CHECK(host.flag_reads.empty());
}

TEST_CASE("VM loop counters reject invalid slots and retain byte wraparound",
          "[event-vm]") {
  RecordingHost host;
  for (int counter : {16, 63, 254}) {
    Run(event::ScriptSetLoopCounter, host,
        {0, static_cast<std::uint8_t>(counter), 9});
    CHECK(Run(event::ScriptLoopBackward, host,
              {0, static_cast<std::uint8_t>(counter), 7, 0})
              .kind == Kind::kAdvance);
  }
  CHECK(host.refusals.size() == 6);
  Run(event::ScriptSetLoopCounter, host, {0, 15, 2});
  CHECK(Run(event::ScriptLoopBackward, host, {0, 15, 7, 0}) ==
        Flow::JumpBy(-7));
  CHECK(Run(event::ScriptLoopBackward, host, {0, 15, 7, 0}).kind ==
        Kind::kAdvance);
  CHECK(host.loops[15] == 0);
  CHECK(Run(event::ScriptLoopBackward, host, {0, 15, 7, 0}) ==
        Flow::JumpBy(-7));
  CHECK(host.loops[15] == 255);
  Run(event::ScriptSetLoopCounter, host, {0, 255, 9});
  CHECK(Run(event::ScriptLoopBackward, host, {0, 255, 0xFE, 0xFF}) ==
        Flow::JumpBy(2));
  CHECK(host.refusals.size() == 6);
}

TEST_CASE("VM button waits initialize before consuming buttons", "[event-vm]") {
  RecordingHost host;
  host.buttons = 4;
  CHECK(Run(event::ScriptWaitForButtonOrTimeout, host, {0, 4, 3}, 2).kind ==
        Kind::kHold);
  CHECK(host.waits[2] == 3);
  CHECK(host.buttons == 4);
  CHECK(Run(event::ScriptWaitForButtonOrTimeout, host, {0, 4, 3}, 2).kind ==
        Kind::kAdvance);
  CHECK(host.waits[2] == 0);
  CHECK(host.buttons == 0);
}

TEST_CASE("VM frame waits expire precisely and reject invalid threads",
          "[event-vm]") {
  RecordingHost host;
  for (Kind expected : {Kind::kHold, Kind::kHold, Kind::kAdvance}) {
    CHECK(Run(event::CommandWaitFrames, host, {0, 2}, 1).kind == expected);
  }
  for (int thread : {-1, 4, 255}) {
    Run(event::CommandWaitFrames, host, {0, 2}, thread);
    CHECK(host.refusals.back() == std::pair{Refusal::kScriptThread, thread});
  }
  CHECK(Run(event::CommandWaitFrames, host, {0, 0}, 1).kind == Kind::kHold);
  CHECK(Run(event::CommandWaitFrames, host, {0, 0}, 1).kind == Kind::kHold);
}

TEST_CASE("VM timers use bounded mode and scope tables and packed durations",
          "[event-vm]") {
  RecordingHost host;
  Run(event::ScriptConfigureTimer, host, {0, 1, 3, 1, 0x81, 0x23, 0x45});
  CHECK(host.timer == std::tuple{22, 66, static_cast<int>(0x81234500U)});
  Run(event::ScriptConfigureTimer, host, {0, 1, 3, 2, 0, 0, 0});
  Run(event::ScriptConfigureTimer, host, {0, 1, 4, 1, 0, 0, 0});
  CHECK(host.refusals == std::vector{std::pair{Refusal::kTimerMode, 2},
                                     std::pair{Refusal::kTimerScope, 4}});
  Run(event::ScriptConfigureTimer, host, {0, 0, 255, 255, 0, 0, 0});
  CHECK(host.calls == std::vector<std::string>{"StartTimer", "ResetTimer"});
}

TEST_CASE("VM script headers bind table-relative entries", "[event-vm]") {
  RecordingHost host;
  Header(host);
  CHECK(event::InitializeEventScriptData(At(0), host));
  CHECK(host.cursors[0] == At(16));
  CHECK(host.strings == At(80));
  CHECK(host.styles[9] == At(64));
  CHECK(host.styles[15] == At(68));
  CHECK_FALSE(host.styles[10].Present());
  CHECK(host.patterns[0] == At(96));
  CHECK(host.patterns[7] == At(100));
  CHECK(host.refusals.empty());
}

TEST_CASE("VM short headers clear previously bound views", "[event-vm]") {
  RecordingHost host;
  Header(host);
  REQUIRE(event::InitializeEventScriptData(At(0), host));
  host.regions[1].resize(7);
  CHECK_FALSE(event::InitializeEventScriptData(At(0), host));
  CHECK_FALSE(host.cursors[0].Present());
  CHECK_FALSE(host.strings.Present());
  CHECK(std::ranges::none_of(host.styles, &Location::Present));
  CHECK(std::ranges::none_of(host.patterns, &Location::Present));
  REQUIRE(host.refusals.size() == 1);
  CHECK(host.refusals[0].first == Refusal::kScriptHeader);
}

TEST_CASE(
    "VM header bindings refuse offsets and partial tables past the region",
    "[event-vm]") {
  RecordingHost host;
  Header(host);
  Half(host.regions[1], 2, 128);
  Half(host.regions[1], 4, 127);
  Half(host.regions[1], 48, 255);
  CHECK_FALSE(event::InitializeEventScriptData(At(0), host));
  CHECK_FALSE(host.strings.Present());
  CHECK(std::ranges::none_of(host.styles, &Location::Present));
  CHECK_FALSE(host.patterns[0].Present());
  CHECK_FALSE(host.patterns[7].Present());
  CHECK_FALSE(host.cursors[0].Present());
  CHECK(host.refusals.size() == 9);
}

namespace {
void ResetDirtyEvent(RecordingHost& host) {
  Header(host);
  host.flags.fill(77);
  host.waits.fill(9);
  host.cursors.fill(At(7));
  host.curves.fill({.family = 3, .power = -4});
  host.text_waits.fill(true);
  host.loops.fill(11);
  host.forced = host.main_finished = host.scanline = host.camera_restore = true;
  host.menu_transition = host.weapon_pending = host.selection_pending = true;
  host.effect_pending = true;
  host.room_change = 3;
  host.skip = event::CutsceneSkip::kSkipping;
  REQUIRE(event::InitializeEventScriptData(At(0), host));
}
}  // namespace

TEST_CASE("VM event initialization resets local flags waits and curves",
          "[event-vm]") {
  RecordingHost host;
  ResetDirtyEvent(host);
  CHECK(host.flags[15] == 77);
  CHECK(host.flags[32] == 77);
  CHECK(host.flags[event::kSkipActiveFlag] == 0);
  CHECK(std::all_of(host.flags.begin() + 16, host.flags.begin() + 32,
                    [](auto flag) { return flag == 0; }));
  CHECK(host.waits == std::array<std::int16_t, 4>{});
  CHECK(host.curves == std::array<event::EasingCurve, 4>{});
  CHECK(host.text_waits == std::array<bool, 8>{});
  CHECK(host.loops[0] == 11);
}

TEST_CASE("VM event initialization clears transitions and per-event waits",
          "[event-vm]") {
  RecordingHost host;
  ResetDirtyEvent(host);
  CHECK_FALSE((host.forced || host.main_finished || host.scanline ||
               host.camera_restore));
  CHECK_FALSE((host.menu_transition || host.weapon_pending ||
               host.selection_pending || host.effect_pending));
  CHECK(host.room_change == 0);
  CHECK(host.skip == event::CutsceneSkip::kNone);
  CHECK(host.calls ==
        std::vector<std::string>{"CancelTweens", "CaptureMusic", "ClearFile"});
}

TEST_CASE("VM dispatch distinguishes hold yield stop finish and relative jumps",
          "[event-vm]") {
  for (Kind kind :
       {Kind::kHold, Kind::kAdvanceAndYield, Kind::kStop, Kind::kFinish}) {
    RecordingHost host;
    host.regions[1].resize(20);
    host.sizes[0] = 3;
    host.cursors[1] = At(5);
    host.dispatch = [kind](Location, int) { return Flow::Of(kind); };
    CHECK(event::ExecuteScriptThread(event::ScriptThreadId::kContext1, host) ==
          (kind == Kind::kFinish));
    const auto expected = kind == Kind::kAdvanceAndYield ? At(8)
                          : kind == Kind::kStop          ? Location{}
                                                         : At(5);
    CHECK(host.cursors[1] == expected);
    CHECK(host.instructions.size() == 1);
  }
  RecordingHost host;
  host.regions[1].resize(20);
  host.cursors[0] = At(5);
  host.dispatch = [](Location location, int) {
    return location.offset == 5 ? Flow::JumpBy(-3) : Flow::Of(Kind::kHold);
  };
  CHECK_FALSE(event::ExecuteScriptThread(event::ScriptThreadId::kMain, host));
  CHECK(host.cursors[0] == At(2));
  CHECK(host.instructions.size() == 2);
}

TEST_CASE("VM dispatch stops invalid jumps", "[event-vm]") {
  for (int displacement : {-6, 15, std::numeric_limits<int>::max()}) {
    RecordingHost host;
    host.regions[1].resize(20);
    host.cursors[0] = At(5);
    host.dispatch = [displacement](Location, int) {
      return Flow::JumpBy(displacement);
    };
    CHECK_FALSE(event::ExecuteScriptThread(event::ScriptThreadId::kMain, host));
    CHECK_FALSE(host.cursors[0].Present());
    REQUIRE(host.refusals.size() == 1);
    CHECK(host.refusals[0].first == Refusal::kJumpOutsideScript);
  }
}

TEST_CASE("VM dispatch stops before a truncated instruction", "[event-vm]") {
  RecordingHost host;
  host.regions[1].resize(3);
  host.cursors[0] = At(1);
  host.sizes[0] = 3;
  CHECK_FALSE(event::ExecuteScriptThread(event::ScriptThreadId::kMain, host));
  CHECK(host.instructions.empty());
  CHECK(host.refusals.back().first == Refusal::kCursorOutsideScript);
}

TEST_CASE("VM dispatch stops on a zero-sized advancing opcode", "[event-vm]") {
  RecordingHost host;
  host.regions[1].resize(3);
  host.cursors[0] = At(1);
  host.sizes[0] = 0;
  host.dispatch = [](Location, int) { return Flow::Of(Kind::kAdvance); };
  CHECK_FALSE(event::ExecuteScriptThread(event::ScriptThreadId::kMain, host));
  CHECK_FALSE(host.cursors[0].Present());
  CHECK(host.refusals.back().first == Refusal::kZeroLengthOpcode);
}

TEST_CASE("VM dispatch refuses an in-region self-jump at the exact budget",
          "[event-vm][event-vm-budget]") {
  RecordingHost host;
  host.regions[1].resize(1);
  host.cursors[0] = At(0);
  std::size_t steps = 0;
  host.dispatch = [&steps](Location, int) {
    if (++steps > event::kScriptDispatchBudget) {
      throw std::runtime_error("VM exceeded its dispatch budget");
    }
    return Flow::JumpBy(0);
  };
  CHECK_NOTHROW(event::ExecuteScriptThread(event::ScriptThreadId::kMain, host));
  CHECK(steps == event::kScriptDispatchBudget);
  CHECK_FALSE(host.cursors[0].Present());
  CHECK(host.refusals ==
        std::vector{std::pair{Refusal::kDispatchBudget,
                              static_cast<int>(event::kScriptDispatchBudget)}});
}

TEST_CASE("VM context continuation refuses offset wrap before publication",
          "[event-vm][event-vm-budget]") {
  RecordingHost host;
  host.cursors[1] = At(17);
  const Location source = At(std::numeric_limits<std::uint32_t>::max() - 3);
  CHECK(Run(event::CommandStartScriptContext, host, {0, 1, 0, 0}, 0, source)
            .kind == Kind::kStop);
  CHECK(host.cursors[1] == At(17));
  CHECK(host.refusals ==
        std::vector{std::pair{Refusal::kJumpOutsideScript, 4}});
}

TEST_CASE("VM subroutine continuation refuses offset wrap before saving",
          "[event-vm][event-vm-budget]") {
  RecordingHost host;
  host.return_to = At(17);
  const Location source = At(std::numeric_limits<std::uint32_t>::max() - 5);
  CHECK(
      Run(event::CommandSpecialOperation, host, {0, 16, 0, 0, 0, 0}, 0, source)
          .kind == Kind::kStop);
  CHECK(host.return_to == At(17));
  CHECK(host.refusals ==
        std::vector{std::pair{Refusal::kJumpOutsideScript, 6}});
}

TEST_CASE("VM permits all terminal flows on the last budgeted instruction",
          "[event-vm][event-vm-budget]") {
  for (Kind terminal :
       {Kind::kHold, Kind::kAdvanceAndYield, Kind::kStop, Kind::kFinish}) {
    RecordingHost host;
    host.regions[1].resize(2);
    host.cursors[0] = At(0);
    std::size_t steps = 0;
    host.dispatch = [&steps, terminal](Location, int) {
      return ++steps == event::kScriptDispatchBudget ? Flow::Of(terminal)
                                                     : Flow::JumpBy(0);
    };
    CHECK(event::ExecuteScriptThread(event::ScriptThreadId::kMain, host) ==
          (terminal == Kind::kFinish));
    CHECK(steps == event::kScriptDispatchBudget);
    const Location expected = terminal == Kind::kStop              ? Location{}
                              : terminal == Kind::kAdvanceAndYield ? At(1)
                                                                   : At(0);
    CHECK(host.cursors[0] == expected);
    CHECK(host.refusals.empty());
  }
}

TEST_CASE("VM dispatch budgets renew independently for each thread and frame",
          "[event-vm][event-vm-budget]") {
  RecordingHost host;
  host.regions[1].resize(1);
  host.cursors.fill(At(0));
  std::array<std::size_t, event::kScriptThreadCount> steps{};
  host.dispatch = [&steps](Location, int thread) {
    return ++steps.at(thread) % event::kScriptDispatchBudget == 0
               ? Flow::Of(Kind::kHold)
               : Flow::JumpBy(0);
  };
  for (std::size_t frame = 1; frame <= 2; ++frame) {
    for (int thread : {0, 3}) {
      CHECK_FALSE(event::ExecuteScriptThread(
          static_cast<event::ScriptThreadId>(thread), host));
      CHECK(steps.at(thread) == frame * event::kScriptDispatchBudget);
      CHECK(host.cursors.at(thread) == At(0));
    }
  }
  CHECK(host.refusals.empty());
}

TEST_CASE("VM cross-region jumps cannot renew a thread dispatch budget",
          "[event-vm][event-vm-budget]") {
  RecordingHost host;
  host.regions[1].resize(1);
  host.regions[2].resize(1);
  host.cursors[0] = At(0);
  std::size_t steps = 0;
  host.dispatch = [&steps](Location location, int) {
    if (++steps > event::kScriptDispatchBudget) {
      throw std::runtime_error("VM renewed its budget across a region jump");
    }
    return Flow::JumpTo(At(0, location.region == Region::kEventScript
                                  ? Region::kDoorEvents
                                  : Region::kEventScript));
  };
  CHECK_NOTHROW(event::ExecuteScriptThread(event::ScriptThreadId::kMain, host));
  CHECK(steps == event::kScriptDispatchBudget);
  CHECK_FALSE(host.cursors[0].Present());
  CHECK(host.refusals ==
        std::vector{std::pair{Refusal::kDispatchBudget,
                              static_cast<int>(event::kScriptDispatchBudget)}});
}

TEST_CASE("VM continuation arithmetic preserves the last representable offset",
          "[event-vm][event-vm-budget]") {
  RecordingHost host;
  constexpr auto kLastOffset = std::numeric_limits<std::uint32_t>::max();
  host.generations[1] = 9;
  host.generations[3] = 11;
  CHECK(Run(event::CommandStartScriptContext, host, {0, 1, 0, 0}, 0,
            At(kLastOffset - 4, Region::kEventScript, 9))
            .kind == Kind::kJumpBy);
  CHECK(host.cursors[1] == At(kLastOffset, Region::kEventScript, 9));
  CHECK(Run(event::CommandSpecialOperation, host, {0, 16, 0, 0, 0, 0}, 0,
            At(kLastOffset - 6, Region::kEventScript, 9)) ==
        Flow::JumpTo(At(0, Region::kSubroutine, 11)));
  CHECK(host.return_to == At(kLastOffset, Region::kEventScript, 9));
  CHECK(host.refusals.empty());
}

TEST_CASE("VM thread contexts start wait release and reject invalid indices",
          "[event-vm]") {
  RecordingHost host;
  CHECK(Run(event::CommandStartScriptContext, host, {0, 3, 12, 0}, 0, At(20)) ==
        Flow::JumpBy(12));
  CHECK(host.cursors[3] == At(24));
  CHECK(Run(event::CommandWaitScriptContext, host, {0, 3}).kind == Kind::kHold);
  CHECK(Run(event::CommandWaitScriptContext, host, {0, 0x83}).kind ==
        Kind::kAdvance);
  CHECK_FALSE(host.cursors[3].Present());
  CHECK(Run(event::CommandWaitScriptContext, host, {0, 3}).kind ==
        Kind::kAdvance);
  Run(event::CommandStartScriptContext, host, {0, 4, 12, 0});
  CHECK(host.refusals.back() == std::pair{Refusal::kScriptThread, 4});
}

TEST_CASE("VM subroutines share typed return locations", "[event-vm]") {
  RecordingHost host;
  CHECK(Run(event::CommandSpecialOperation, host, {0, 16, 0}, 0, At(7)) ==
        Flow::JumpTo(At(0, Region::kSubroutine)));
  CHECK(host.return_to == At(13));
  CHECK(Run(event::ScriptReturnToSavedAddress, host, {0}) ==
        Flow::JumpTo(At(13)));
}

TEST_CASE("VM opcode sizes preserve byte values and refuse absent entries",
          "[event-vm][event-opcode-size]") {
  RecordingHost host;
  for (std::size_t opcode = 0; opcode < host.sizes.size(); ++opcode) {
    host.sizes[opcode] = static_cast<std::uint8_t>(opcode);
  }
  for (const std::size_t extent : {0U, 1U, 17U, 255U, 256U}) {
    host.size_table_extent = extent;
    for (int opcode = 0; opcode < 256; ++opcode) {
      CHECK(event::OpcodeSize(static_cast<std::uint8_t>(opcode), host) ==
            (static_cast<std::size_t>(opcode) < extent ? opcode : 0));
    }
  }
}

TEST_CASE("VM texture restore preserves its exact fixed rectangle",
          "[event-vm][event-cleanup]") {
  RecordingHost host;
  event::RestoreScriptTextureRectangle(host);
  REQUIRE(host.moves.size() == 1);
  CHECK(host.moves[0] == event::TextureMove{470, 384, 18, 36, 16, 400});
  CHECK(host.calls.empty());
}

TEST_CASE("VM cutscene idle cleanup preserves every loaded actor slot",
          "[event-vm][event-cleanup]") {
  RecordingHost host;
  event::ResetCutsceneActorsToIdle(host);
  CHECK(host.idle_actors.empty());
  for (int actor = 0; actor < event::kScriptControlledActorCount; ++actor) {
    host.actors.fill(false);
    host.actors[static_cast<std::size_t>(actor)] = true;
    host.idle_actors.clear();
    event::ResetCutsceneActorsToIdle(host);
    CHECK(host.idle_actors == std::vector{actor});
  }
  host.actors.fill(true);
  host.idle_actors.clear();
  event::ResetCutsceneActorsToIdle(host);
  REQUIRE(host.idle_actors.size() == event::kScriptControlledActorCount);
  for (int actor = 0; actor < event::kScriptControlledActorCount; ++actor) {
    CHECK(host.idle_actors[static_cast<std::size_t>(actor)] == actor);
  }
}

TEST_CASE("VM skip completion restores the three palettes and texture",
          "[event-vm]") {
  RecordingHost host;
  host.regions[1] = {0, 0x82, 5, 0, 0, 0x0F};
  event::FinishSkippedCutscene(At(0), host);
  CHECK(host.calls.empty());
  REQUIRE(host.palette_passes.size() == 3);
  CHECK(host.palette_passes[0][1] == 0x08);
  CHECK(host.palette_passes[1][1] == 0x18);
  CHECK(host.palette_passes[2][1] == 0x28);
  REQUIRE(host.moves.size() == 1);
  CHECK(host.moves[0] == event::TextureMove{470, 384, 18, 36, 16, 400});
  CHECK(host.refusals.empty());
}

TEST_CASE("VM skip marker scans match only at opcode boundaries",
          "[event-vm]") {
  for (const bool aligned : {false, true}) {
    RecordingHost host;
    host.sizes[1] = 5;
    host.regions[1] =
        aligned ? std::vector<std::uint8_t>{1, 0, 0, 0, 0, 0x82, 5, 0, 0, 0x0F}
                : std::vector<std::uint8_t>{1, 0x82, 5, 0, 0, 0x0F};
    host.flags[0xA8] = 7;
    event::FinishSkippedCutscene(At(0), host);
    CHECK(host.calls == (aligned ? std::vector<std::string>{}
                                 : std::vector<std::string>{"RoomSound"}));
    CHECK(host.flags[0xA8] == 0);
    CHECK(host.refusals.empty());
  }
}

TEST_CASE("VM skip sound scans stop at the end opcode or invalid extent",
          "[event-vm]") {
  RecordingHost host;
  host.regions[1] = {0x0F};
  event::FinishSkippedCutscene(At(0), host);
  CHECK(host.calls == std::vector<std::string>{"RoomSound"});
  host.regions[1] = {0x82, 5};
  host.sizes[0x82] = 0;
  event::FinishSkippedCutscene(At(0), host);
  CHECK(host.refusals.back().first == Refusal::kUnboundedSkipScan);
}

namespace {
void SkipMainThread(RecordingHost& host) {
  host.regions[1].resize(4);
  host.cursors[0] = At(0);
  host.skip = event::CutsceneSkip::kSkippable;
  host.start = host.stop_music = host.forced = true;
  host.waits.fill(5);
  host.text_waits.fill(true);
  host.actors[0] = host.actors[16] = true;
  host.dispatch = [](Location, int) { return Flow::Of(Kind::kHold); };
  CHECK_FALSE(event::ExecuteScriptThread(event::ScriptThreadId::kMain, host));
}
}  // namespace

TEST_CASE("VM main-thread skip clears only the original waits", "[event-vm]") {
  RecordingHost host;
  SkipMainThread(host);
  CHECK(host.skip == event::CutsceneSkip::kSkipping);
  CHECK_FALSE(host.forced);
  CHECK(host.waits == std::array<std::int16_t, 4>{});
  CHECK(host.text_waits ==
        std::array{false, false, false, false, true, true, true, true});
  CHECK(host.flags[event::kSkipActiveFlag] == 1);
}

TEST_CASE("VM main-thread skip idles actors stops sound and fades the display",
          "[event-vm]") {
  RecordingHost host;
  SkipMainThread(host);
  CHECK(host.idle_actors == std::vector{0, 16});
  CHECK(host.calls == std::vector<std::string>{"StopMusic", "StopSfx",
                                               "StopVibration", "Fade",
                                               "DisableDisplay"});
  CHECK(host.skipped_threads == std::vector{0});
}

TEST_CASE(
    "VM playback requires confirmation before initializing camera and actors",
    "[event-vm]") {
  RecordingHost host;
  Header(host);
  CHECK(event::UpdateEventPlayback(host) == 0);
  CHECK(event::RequestEventStart(host) == 1);
  CHECK_FALSE(host.confirmed);
  host.phase = event::PlaybackPhase::kRequested;
  CHECK(event::UpdateEventPlayback(host) == 0);
  event::RequestEventStart(host);
  CHECK(event::UpdateEventPlayback(host) == 2);
  CHECK(host.phase == event::PlaybackPhase::kStarting);
  CHECK_FALSE(host.confirmed);
  CHECK(host.calls ==
        std::vector<std::string>{"InitializeCamera", "ActorsIdle"});
}

TEST_CASE("VM file playback waits for loading and adopts chained data",
          "[event-vm]") {
  RecordingHost host;
  Header(host);
  host.phase = event::PlaybackPhase::kStarting;
  CHECK(event::UpdateEventPlayback(host) == 2);
  CHECK(host.phase == event::PlaybackPhase::kLoading);
  CHECK(host.file == event::EventFileStatus::kLoading);
  CHECK(event::UpdateEventPlayback(host) == 2);
  host.file = event::EventFileStatus::kReady;
  host.chained = true;
  event::UpdateEventPlayback(host);
  CHECK(host.phase == event::PlaybackPhase::kRunning);
  CHECK(host.cursors[0] == At(16));
  CHECK_FALSE(host.chained);
  const auto released = std::ranges::find(host.calls, "ReleaseFile");
  const auto adopted = std::ranges::find(host.calls, "AdoptChained");
  CHECK(released < adopted);
}

TEST_CASE(
    "VM room and door playback validate header locations and missing files",
    "[event-vm]") {
  RecordingHost host;
  Header(host);
  host.source = event::EventSource::kRoomEntryScript;
  host.phase = event::PlaybackPhase::kStarting;
  event::UpdateEventPlayback(host);
  CHECK(host.cursors[0] == At(16));
  host.regions[2] = host.regions[1];
  host.source = event::EventSource::kDoorScript;
  host.phase = event::PlaybackPhase::kStarting;
  event::UpdateEventPlayback(host);
  CHECK(host.cursors[0] == At(16, Region::kDoorEvents));
  host.phase = event::PlaybackPhase::kLoading;
  host.file = event::EventFileStatus::kNone;
  event::UpdateEventPlayback(host);
  CHECK(host.refusals.back().first == Refusal::kMissingEventFile);
  CHECK(host.phase == event::PlaybackPhase::kIdle);
}

TEST_CASE(
    "VM door playback binds the selected entry and refuses a negative one",
    "[event-vm]") {
  RecordingHost host;
  Header(host);
  host.regions[2] = host.regions[1];
  host.source = event::EventSource::kDoorScript;
  // Any entry the selector names is bound as the door script; no table
  // limits it.
  for (const std::int16_t selector : {std::int16_t{64}, std::int16_t{32767}}) {
    host.event_id = selector;
    host.phase = event::PlaybackPhase::kStarting;
    event::UpdateEventPlayback(host);
    CHECK(host.door_entry == static_cast<std::size_t>(selector));
    CHECK(host.cursors[0] == At(16, Region::kDoorEvents));
  }
  host.event_id = -1;
  host.phase = event::PlaybackPhase::kStarting;
  event::UpdateEventPlayback(host);
  CHECK_FALSE(host.cursors[0].Present());
  CHECK(host.door_bindings == 2);
  CHECK(host.refusals ==
        std::vector<std::pair<Refusal, int>>{{Refusal::kDoorScript, -1}});
}

TEST_CASE("VM finished playback waits for the camera before releasing actors",
          "[event-vm]") {
  RecordingHost host;
  host.regions[1].resize(5);
  host.cursors[0] = At(0);
  host.cursors[1] = At(1);
  host.phase = event::PlaybackPhase::kRunning;
  host.controlled[0] = host.controlled[16] = true;
  host.scanline = true;
  host.dispatch = [](Location, int thread) {
    return Flow::Of(thread == 0 ? Kind::kFinish : Kind::kStop);
  };
  event::UpdateEventPlayback(host);
  CHECK(host.main_finished);
  CHECK(host.phase == event::PlaybackPhase::kRunning);
  CHECK(host.reset_actors.empty());
  CHECK_FALSE(host.cursors[1].Present());
  host.camera_completion = 255;
  event::UpdateEventPlayback(host);
  CHECK(host.phase == event::PlaybackPhase::kIdle);
  CHECK_FALSE(host.main_finished);
  CHECK(host.reset_actors == std::vector{0, 16});
  CHECK(host.calls.back() == "FreeCamera");
}

TEST_CASE("VM easing curves decode every packed mode and signed power",
          "[event-vm]") {
  RecordingHost host;
  for (unsigned operand = 0; operand < 256; ++operand) {
    Run(event::ScriptConfigureEasingCurve, host,
        {0, static_cast<std::uint8_t>(operand)});
    const auto curve = host.curves[operand >> 6];
    CHECK(curve.family == ((operand >> 4) & 3));
    const int power = static_cast<int>(operand & 15);
    CHECK(curve.power == (power >= 8 ? power - 16 : power));
  }
  for (int mode : {-1, 8, 32767}) {
    CHECK(event::EvaluateInterpolationCurve(static_cast<std::int16_t>(mode), 3,
                                            4, host) == 3072);
    CHECK(host.refusals.back() == std::pair{Refusal::kEasingMode, mode});
  }
  CHECK(event::EvaluateInterpolationCurve(0, 100, 0, host) == -1);
  CHECK(event::EvaluateInterpolationCurve(0, -1, 0, host) == 1);
  CHECK(event::EvaluateInterpolationCurve(0, 99, 4, host) == 4096);
}

TEST_CASE("VM easing families preserve original fixed-point samples",
          "[event-vm]") {
  RecordingHost host;
  const std::array<std::int16_t, 7> frames{-10, 0, 1, 7, 15, 30, 100};
  for (auto frame : frames) {
    const int position = std::min<int>(frame, 30);
    const std::array expected{
        position * 4096 / 30, VS::Core::Math::Sine(position * 1024 / 30),
        (VS::Core::Math::Cosine(position * 2048 / 30 + 2048) + 4096) >> 1,
        VS::Core::Math::Sine(position * 1024 / 30 - 1024) + 4096};
    for (std::int16_t mode = 0; mode < 4; ++mode) {
      CHECK(event::EvaluateInterpolationCurve(mode, frame, 30, host) ==
            expected[static_cast<std::size_t>(mode)]);
    }
  }
  host.curves[0] = {.family = 0, .power = 2};
  CHECK(event::EvaluateInterpolationCurve(4, 1, 2, host) == 256);
  host.curves[0].power = -2;
  CHECK(event::EvaluateInterpolationCurve(4, 1, 2, host) == 3840);
}

TEST_CASE(
    "VM actor references preserve every selector nibble without addresses",
    "[event-vm]") {
  RecordingHost host;
  host.model_result = 7;
  CHECK(event::ResolveScriptActorReference(0x0123, host) == 7);
  CHECK(host.requested_model == 0x123);
  CHECK(event::ResolveScriptActorReference(0x1025, host) == 5);
  for (unsigned nibble = 2; nibble < 16; ++nibble) {
    const auto reference = static_cast<std::uint16_t>((nibble << 12) | 0x123);
    CHECK(event::ResolveScriptActorReference(reference, host) == reference);
  }
}

TEST_CASE("VM actor reference resolution preserves every encoded halfword",
          "[event-vm][event-actor-reference]") {
  RecordingHost host;
  for (int reference = 0; reference < 65536; ++reference) {
    host.model_result = (reference & 15) - 1;
    host.requested_model = -1;
    const int kind = reference >> 12;
    const int expected = kind == 0   ? host.model_result
                         : kind == 1 ? reference & 31
                                     : reference;
    CHECK(event::ResolveScriptActorReference(
              static_cast<std::uint16_t>(reference), host) == expected);
    CHECK(host.requested_model == (kind == 0 ? reference : -1));
  }
}

TEST_CASE("VM special operations preserve reward phases", "[event-vm]") {
  RecordingHost host;
  CHECK(Run(event::CommandSpecialOperation, host, {0, 1, 0}).kind ==
        Kind::kHold);
  CHECK(host.flags[0xB6] == 3);
  CHECK(host.menu_transition);
  host.rewards_pending = true;
  CHECK(Run(event::CommandSpecialOperation, host, {0, 1, 0}).kind ==
        Kind::kHold);
  host.rewards_pending = false;
  CHECK(Run(event::CommandSpecialOperation, host, {0, 1, 0}).kind ==
        Kind::kAdvance);
  CHECK_FALSE(host.menu_transition);
  CHECK(host.flags[0xB6] == 0);
  CHECK(host.calls == std::vector<std::string>{"BeginRewards", "Ending"});
}

TEST_CASE("VM special operations reject pitch presets past their table",
          "[event-vm]") {
  RecordingHost host;
  Run(event::CommandSpecialOperation, host, {0, 10, 3});
  REQUIRE(host.special.size() == 1);
  CHECK(host.special[0] ==
        std::pair{event::SpecialOperation::kSetCameraPitchPreset, -300});
  Run(event::CommandSpecialOperation, host, {0, 10, 4});
  CHECK(host.special.size() == 1);
  CHECK(host.refusals.back() == std::pair{Refusal::kPitchPreset, 4});
}

TEST_CASE(
    "VM event chaining and finish retain allocation queue and dialog ordering",
    "[event-vm]") {
  RecordingHost host;
  Run(event::CommandLoadNextEvent, host, {0, 0x34, 0x12});
  CHECK(host.event_id == 0x1234);
  CHECK(host.chained);
  CHECK(host.queued_buffer == event::EventBuffer::kChained);
  CHECK(host.calls == std::vector<std::string>{"AllocateChained", "QueueFile"});
  host.text_open[7] = true;
  CHECK(Run(event::CommandFinishEvent, host, {0}).kind == Kind::kHold);
  CHECK(host.tick_speed == 0);
  host.text_open[7] = false;
  CHECK(Run(event::CommandFinishEvent, host, {0}).kind == Kind::kFinish);
  CHECK(host.tick_speed == 2);
}

TEST_CASE("VM table initialization clears every runnable thread and wait",
          "[event-vm]") {
  RecordingHost host;
  host.cursors.fill(At(7));
  host.waits.fill(13);
  host.phase = event::PlaybackPhase::kRunning;
  host.ambient_suspended = host.confirmed = host.main_finished = true;
  host.room_change = 3;
  CHECK(event::InitializeScriptOpcodeTable(host));
  CHECK(host.cursors == std::array<Location, 4>{});
  CHECK(host.waits == std::array<std::int16_t, 4>{});
  CHECK(host.phase == event::PlaybackPhase::kIdle);
  CHECK_FALSE((host.ambient_suspended || host.confirmed || host.main_finished));
  CHECK(host.room_change == 0);
  CHECK(host.calls ==
        std::vector<std::string>{"DiscardChained", "AllocateBuffers"});
}

TEST_CASE("VM simple opcodes retain their control results and diagnostics",
          "[event-vm]") {
  RecordingHost host;
  CHECK(Run(event::ScriptNoOperation, host, {0}).kind == Kind::kAdvance);
  CHECK(Run(event::ScriptYieldFrame, host, {0}).kind == Kind::kAdvanceAndYield);
  CHECK(Run(event::ScriptReportInvalidOpcode, host, {0}).kind ==
        Kind::kAdvance);
  CHECK(host.calls == std::vector<std::string>{"InvalidOpcode"});
  CHECK(Run(event::ScriptWaitForEventFile, host, {0}).kind == Kind::kAdvance);
  host.file = event::EventFileStatus::kLoading;
  CHECK(Run(event::ScriptWaitForEventFile, host, {0}).kind == Kind::kHold);
  host.file = event::EventFileStatus::kReady;
  CHECK(Run(event::ScriptWaitForEventFile, host, {0}).kind == Kind::kAdvance);
}

TEST_CASE("VM missing file startup terminates its loading wait",
          "[event-vm][event-vm-failure]") {
  RecordingHost host;
  host.phase = event::PlaybackPhase::kLoading;
  event::UpdateEventPlayback(host);
  CHECK(host.phase == event::PlaybackPhase::kIdle);
  CHECK(host.refusals == std::vector{std::pair{Refusal::kMissingEventFile, 0}});
}

TEST_CASE("VM refuses to run a truncated starting script",
          "[event-vm][event-vm-failure]") {
  RecordingHost host;
  host.phase = event::PlaybackPhase::kStarting;
  host.source = event::EventSource::kRoomEntryScript;
  host.regions[1].resize(7);
  event::UpdateEventPlayback(host);
  CHECK(host.phase == event::PlaybackPhase::kIdle);
  CHECK_FALSE(host.cursors[0].Present());
}

TEST_CASE("VM refuses to run a script with malformed header tables",
          "[event-vm][event-vm-failure]") {
  RecordingHost host;
  Header(host);
  Half(host.regions[1], 48, 255);
  host.phase = event::PlaybackPhase::kStarting;
  host.source = event::EventSource::kRoomEntryScript;
  event::UpdateEventPlayback(host);
  CHECK(host.phase == event::PlaybackPhase::kIdle);
  CHECK_FALSE(host.cursors[0].Present());
  CHECK_FALSE(host.strings.Present());
  CHECK(std::ranges::none_of(host.patterns, &Location::Present));
}

TEST_CASE("VM startup queue refusal clears borrowed views and every cursor",
          "[event-vm][event-vm-failure]") {
  RecordingHost host;
  Header(host);
  REQUIRE(event::InitializeEventScriptData(At(0), host));
  host.phase = event::PlaybackPhase::kStarting;
  host.queue_succeeds = false;
  host.return_to = At(20);
  host.waits.fill(9);
  CHECK(event::UpdateEventPlayback(host) == 2);
  CHECK(host.phase == event::PlaybackPhase::kIdle);
  CHECK(host.file == event::EventFileStatus::kNone);
  CHECK_FALSE(host.return_to.Present());
  CHECK_FALSE(host.strings.Present());
  CHECK(host.cursors == std::array<Location, 4>{});
  CHECK(host.waits == std::array<std::int16_t, 4>{});
  CHECK(host.refusals == std::vector{std::pair{Refusal::kEventFileQueue, 0}});
}

TEST_CASE("VM failed startup releases camera and actor control exactly once",
          "[event-vm][event-vm-failure]") {
  RecordingHost host;
  host.phase = event::PlaybackPhase::kStarting;
  host.queue_succeeds = false;
  host.controlled[0] = host.controlled[16] = true;
  event::UpdateEventPlayback(host);
  CHECK(host.reset_actors == std::vector{0, 16});
  CHECK(
      std::ranges::none_of(host.controlled, [](bool value) { return value; }));
  CHECK(std::ranges::count(host.calls, "FreeCamera") == 1);
  const auto calls = host.calls;
  CHECK(event::UpdateEventPlayback(host) == 0);
  CHECK(host.calls == calls);
}

TEST_CASE("VM failed file reads release the request before chained storage",
          "[event-vm][event-vm-failure]") {
  for (bool chained : {false, true}) {
    RecordingHost host;
    Header(host);
    host.phase = event::PlaybackPhase::kLoading;
    host.file = event::EventFileStatus::kFailed;
    host.chained = host.owns_chained = chained;
    event::UpdateEventPlayback(host);
    CHECK(host.phase == event::PlaybackPhase::kIdle);
    CHECK(host.file == event::EventFileStatus::kNone);
    CHECK_FALSE((host.chained || host.owns_chained));
    CHECK(std::ranges::find(host.calls, "ReleaseFile") <
          std::ranges::find(host.calls, "DiscardChained"));
    CHECK(std::ranges::count(host.calls, "AdoptChained") == 0);
    CHECK(host.region_reads.empty());
    CHECK(host.refusals == std::vector{std::pair{Refusal::kEventFileRead, 0}});
  }
}

TEST_CASE("VM pending reads retain their destination and all loading state",
          "[event-vm][event-vm-failure]") {
  RecordingHost host;
  host.phase = event::PlaybackPhase::kLoading;
  host.file = event::EventFileStatus::kLoading;
  host.chained = host.owns_chained = true;
  event::UpdateEventPlayback(host);
  CHECK(host.phase == event::PlaybackPhase::kLoading);
  CHECK(host.file == event::EventFileStatus::kLoading);
  CHECK((host.chained && host.owns_chained));
  CHECK(host.calls.empty());
  CHECK(host.refusals.empty());
}

TEST_CASE("VM adoption failure never starts or reads the previous main script",
          "[event-vm][event-vm-failure]") {
  RecordingHost host;
  Header(host);
  const auto previous = host.regions[1];
  host.phase = event::PlaybackPhase::kLoading;
  host.file = event::EventFileStatus::kReady;
  host.chained = host.owns_chained = true;
  host.adoption_succeeds = false;
  event::UpdateEventPlayback(host);
  CHECK(host.phase == event::PlaybackPhase::kIdle);
  CHECK(host.regions[1] == previous);
  CHECK(host.region_reads.empty());
  CHECK_FALSE((host.chained || host.owns_chained));
  CHECK(host.calls == std::vector<std::string>{"ReleaseFile", "AdoptChained",
                                               "DiscardChained", "FreeCamera"});
  CHECK(host.refusals ==
        std::vector{std::pair{Refusal::kChainedEventAdoption, 0}});
}

TEST_CASE("VM completed malformed file headers do not enter running playback",
          "[event-vm][event-vm-failure]") {
  RecordingHost host;
  host.phase = event::PlaybackPhase::kLoading;
  host.file = event::EventFileStatus::kReady;
  host.regions[1].resize(16);
  event::UpdateEventPlayback(host);
  CHECK(host.phase == event::PlaybackPhase::kIdle);
  CHECK(host.file == event::EventFileStatus::kNone);
  CHECK(host.cursors == std::array<Location, 4>{});
  CHECK(std::ranges::count(host.calls, "ReleaseFile") == 1);
  CHECK(host.refusals == std::vector{std::pair{Refusal::kScriptHeader, 0}});
}

TEST_CASE("VM chain allocation refusal preserves the selector and never queues",
          "[event-vm][event-vm-failure]") {
  RecordingHost host;
  host.event_id = 17;
  host.chained_allocates = false;
  CHECK(Run(event::CommandLoadNextEvent, host, {0, 0x34, 0x12}).kind ==
        Kind::kStop);
  CHECK(host.event_id == 17);
  CHECK_FALSE((host.chained || host.owns_chained));
  CHECK(host.file == event::EventFileStatus::kNone);
  CHECK(host.calls == std::vector<std::string>{"AllocateChained"});
  CHECK(host.refusals ==
        std::vector{std::pair{Refusal::kEventBufferAllocation, 0x1234}});
}

TEST_CASE("VM chain queue refusal discards prepared storage",
          "[event-vm][event-vm-failure]") {
  RecordingHost host;
  host.event_id = 17;
  host.queue_succeeds = false;
  CHECK(Run(event::CommandLoadNextEvent, host, {0, 0x34, 0x12}).kind ==
        Kind::kStop);
  CHECK(host.event_id == 17);
  CHECK_FALSE((host.chained || host.owns_chained));
  CHECK(host.file == event::EventFileStatus::kNone);
  CHECK(host.calls == std::vector<std::string>{"AllocateChained", "QueueFile",
                                               "DiscardChained"});
  CHECK(host.refusals ==
        std::vector{std::pair{Refusal::kEventFileQueue, 0x1234}});
}

TEST_CASE("VM chain queue refusal permits a successful retry",
          "[event-vm][event-vm-failure]") {
  RecordingHost host;
  host.queue_succeeds = false;
  REQUIRE(Run(event::CommandLoadNextEvent, host, {0, 0x34, 0x12}).kind ==
          Kind::kStop);
  host.queue_succeeds = true;
  CHECK(Run(event::CommandLoadNextEvent, host, {0, 0x34, 0x12}).kind ==
        Kind::kAdvance);
  CHECK(host.event_id == 0x1234);
  CHECK((host.chained && host.owns_chained));
  CHECK(host.file == event::EventFileStatus::kLoading);
}

TEST_CASE("VM repeated chain commands preserve the outstanding request",
          "[event-vm][event-vm-failure]") {
  for (auto status :
       {event::EventFileStatus::kLoading, event::EventFileStatus::kReady,
        event::EventFileStatus::kFailed}) {
    RecordingHost host;
    host.event_id = 17;
    host.file = status;
    host.chained = host.owns_chained = true;
    CHECK(Run(event::CommandLoadNextEvent, host, {0, 0x34, 0x12}).kind ==
          Kind::kStop);
    CHECK(host.event_id == 17);
    CHECK(host.file == status);
    CHECK((host.chained && host.owns_chained));
    CHECK(host.calls.empty());
    CHECK(host.refusals == std::vector{std::pair{Refusal::kEventFileBusy, 17}});
  }
}

TEST_CASE("VM file wait stops on a read failure without advancing",
          "[event-vm][event-vm-failure]") {
  RecordingHost host;
  host.file = event::EventFileStatus::kFailed;
  CHECK(Run(event::ScriptWaitForEventFile, host, {0}).kind == Kind::kStop);
  CHECK(host.refusals == std::vector{std::pair{Refusal::kEventFileRead, 0}});
  CHECK(host.calls.empty());
}

TEST_CASE("VM buffer initialization reports allocation refusal",
          "[event-vm][event-vm-failure]") {
  RecordingHost host;
  host.buffers_allocate = false;
  host.cursors.fill(At(7));
  host.waits.fill(12);
  host.phase = event::PlaybackPhase::kRunning;
  CHECK_FALSE(event::InitializeScriptOpcodeTable(host));
  CHECK(host.phase == event::PlaybackPhase::kIdle);
  CHECK(host.cursors == std::array<Location, 4>{});
  CHECK(host.waits == std::array<std::int16_t, 4>{});
  CHECK(host.refusals ==
        std::vector{std::pair{Refusal::kEventBufferAllocation,
                              static_cast<int>(event::kEventScriptBytes)}});
  host.buffers_allocate = true;
  CHECK(event::InitializeScriptOpcodeTable(host));
}

TEST_CASE("VM unknown event sources refuse rather than waiting forever",
          "[event-vm][event-vm-failure]") {
  RecordingHost host;
  // An imported fixed-underlying enum can contain an unnamed value.
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
  host.source = static_cast<event::EventSource>(3);
  host.phase = event::PlaybackPhase::kStarting;
  event::UpdateEventPlayback(host);
  CHECK(host.phase == event::PlaybackPhase::kIdle);
  CHECK(host.refusals == std::vector{std::pair{Refusal::kEventSource, 3}});
}

TEST_CASE("VM interrupted startup cancels writes before discarding their owner",
          "[event-vm][event-vm-failure]") {
  RecordingHost host;
  host.phase = event::PlaybackPhase::kStarting;
  host.file = event::EventFileStatus::kLoading;
  host.chained = host.owns_chained = true;
  event::UpdateEventPlayback(host);
  CHECK(host.phase == event::PlaybackPhase::kIdle);
  CHECK(host.file == event::EventFileStatus::kNone);
  CHECK_FALSE((host.chained || host.owns_chained));
  CHECK(host.calls ==
        std::vector<std::string>{"CancelFile", "DiscardChained", "FreeCamera"});
  CHECK(host.refusals == std::vector{std::pair{Refusal::kEventFileBusy, 0}});
}

TEST_CASE("VM direct load and header entry cannot discard a pending request",
          "[event-vm][event-vm-failure]") {
  RecordingHost host;
  Header(host);
  host.file = event::EventFileStatus::kLoading;
  host.cursors[0] = At(20);
  CHECK_FALSE(event::QueueEventScriptLoad(event::EventBuffer::kScript, host));
  CHECK_FALSE(event::InitializeEventScriptData(At(0), host));
  CHECK(host.file == event::EventFileStatus::kLoading);
  CHECK(host.cursors[0] == At(20));
  CHECK(host.region_reads.empty());
  CHECK(host.calls.empty());
  CHECK(host.refusals == std::vector(2, std::pair{Refusal::kEventFileBusy, 0}));
}

TEST_CASE("VM repeat initialization cancels writes before replacing buffers",
          "[event-vm][event-vm-failure]") {
  RecordingHost host;
  Header(host);
  REQUIRE(event::InitializeEventScriptData(At(0), host));
  host.calls.clear();
  host.file = event::EventFileStatus::kLoading;
  host.chained = host.owns_chained = true;
  host.return_to = At(20);
  REQUIRE(event::InitializeScriptOpcodeTable(host));
  CHECK(host.file == event::EventFileStatus::kNone);
  CHECK_FALSE((host.chained || host.owns_chained));
  CHECK_FALSE(host.return_to.Present());
  CHECK_FALSE(host.strings.Present());
  CHECK(std::ranges::none_of(host.patterns, &Location::Present));
  CHECK(host.calls == std::vector<std::string>{"CancelFile", "DiscardChained",
                                               "AllocateBuffers"});
}

TEST_CASE("VM cached flag equality preserves every unsigned byte value",
          "[event-vm]") {
  RecordingHost host;
  for (int value : {0, 127, 128, 255}) {
    host.flags[511] = static_cast<std::uint8_t>(value);
    Run(event::ScriptCacheFlagValue, host, {0, 0xFF, 1});
    CHECK(Run(event::ScriptBranchOnCachedFlag, host,
              {0, static_cast<std::uint8_t>(value), 0xF9, 0xFF}) ==
          Flow::JumpBy(-7));
    CHECK(Run(event::ScriptBranchOnCachedFlag, host,
              {0, static_cast<std::uint8_t>(value ^ 1), 0xF9, 0xFF}) ==
          Flow::Of(Kind::kAdvance));
  }
  CHECK(Run(event::ScriptJumpForward, host, {0, 0xF9, 0xFF}) ==
        Flow::JumpBy(-7));
}

TEST_CASE("VM button and inventory stores retain their encoded flag selectors",
          "[event-vm]") {
  RecordingHost host;
  host.inventory_count = 23;
  Run(event::ScriptStoreInventoryItemPresence, host, {0, 0x34, 0x12, 0xFF, 3});
  CHECK(host.inventory_item == 0x1234);
  CHECK(host.flags[1023] == 23);
  host.previous = 0x3456;
  host.pressed = 0xA5;
  Run(event::ScriptStoreButtonState, host, {0, 0xFF, 3});
  CHECK(host.flags[1023] == 0x56);
  Run(event::ScriptStoreButtonState, host, {0, 0xFE, 0x83});
  CHECK(host.flags[1022] == 0xA5);
  CHECK(Run(event::ScriptWaitForButtonAndYield, host, {0, 4}).kind ==
        Kind::kHold);
  host.buttons = 4;
  CHECK(Run(event::ScriptWaitForButtonAndYield, host, {0, 4}).kind ==
        Kind::kAdvanceAndYield);
}

namespace {
void CheckInventoryCountStore(int count, int item, int flag) {
  RecordingHost host;
  host.inventory_count = count;
  CHECK(Run(event::ScriptStoreInventoryItemPresence, host,
            {0, static_cast<std::uint8_t>(item),
             static_cast<std::uint8_t>(item >> 8),
             static_cast<std::uint8_t>(flag),
             static_cast<std::uint8_t>(flag >> 8)}) ==
        Flow::Of(Kind::kAdvance));
  CHECK(host.inventory_item ==
        static_cast<std::int16_t>(static_cast<std::uint16_t>(item)));
  CHECK(host.flags[static_cast<std::size_t>(flag)] ==
        static_cast<std::uint8_t>(count));
}
}  // namespace

TEST_CASE("VM inventory count stores retain signed ids and byte widths",
          "[event-vm]") {
  for (const int count : {0, 1, 255, 256, 511, -1}) {
    for (const int item : {0, 0x7FFF, 0x8000, 0xFFFF}) {
      for (const int flag : {0, 511, 1023}) {
        CheckInventoryCountStore(count, item, flag);
      }
    }
  }
}

TEST_CASE("VM end-cutscene opcodes retain branches unless finishing a skip",
          "[event-vm]") {
  RecordingHost host;
  Run(event::ScriptBeginSkippableCutscene, host, {0, 0});
  CHECK(host.skip == event::CutsceneSkip::kSkippable);
  CHECK(host.stop_music);
  CHECK(Run(event::ScriptEndCutsceneAndJump, host, {0, 7, 0}) ==
        Flow::JumpBy(7));
  CHECK(host.skip == event::CutsceneSkip::kNone);
  host.forced = true;
  CHECK(Run(event::ScriptBeginSkippableCutscene, host, {0, 1}).kind ==
        Kind::kAdvanceAndYield);
  CHECK_FALSE(host.stop_music);
  host.skip = event::CutsceneSkip::kSkipping;
  host.regions[1] = {0x0F};
  CHECK(Run(event::ScriptEndCutscene, host, {0}).kind ==
        Kind::kAdvanceAndYield);
}

TEST_CASE("VM special unlock and actor-count operations store their results",
          "[event-vm]") {
  RecordingHost host;
  Run(event::CommandSpecialOperation, host, {0, 3, 41});
  CHECK(host.unlocked_action == 41);
  CHECK(host.flags[0xB1] == 1);
  Run(event::CommandSpecialOperation, host, {0, 3, 41});
  CHECK(host.flags[0xB1] == 0);
  host.disposition_count = 12;
  Run(event::CommandSpecialOperation, host, {0, 4, 0});
  CHECK(host.flags[0xB1] == 12);
  Run(event::CommandSpecialOperation, host, {0, 2, 0});
  CHECK(host.forced);
  Run(event::CommandSpecialOperation, host, {0, 255, 0});
  CHECK(host.calls.back() == "UndefinedSpecial");
}

TEST_CASE(
    "VM forward-only special operations retain their operation and argument",
    "[event-vm]") {
  RecordingHost host;
  for (int operation : {0, 5, 6, 7, 8, 9, 11, 12, 13, 14, 15, 17}) {
    CHECK(Run(event::CommandSpecialOperation, host,
              {0, static_cast<std::uint8_t>(operation), 201})
              .kind == Kind::kAdvance);
    CHECK(host.special.back() ==
          std::pair{static_cast<event::SpecialOperation>(operation), 201});
  }
  host.source = event::EventSource::kDoorScript;
  host.event_id = 0x123;
  CHECK(event::PendingEventSelector(host) == 0x2123);
  CHECK(event::EventPlaybackState(host) == event::PlaybackPhase::kIdle);
  Run(event::CommandSetTickSpeed, host, {0, 17});
  CHECK(host.tick_speed == 17);
}

TEST_CASE("VM refuses a cursor after its region is replaced in place",
          "[event-vm][event-vm-lifetime]") {
  RecordingHost host;
  host.regions[1] = {0x22};
  host.cursors[0] = {Region::kEventScript, 0};
  const auto* original_address = host.regions[1].data();
  host.regions[1][0] = 0x23;
  ++host.generations[1];
  REQUIRE(host.regions[1].data() == original_address);
  host.dispatch = [](Location, int) { return Flow::Of(Kind::kStop); };
  CHECK_FALSE(event::ExecuteScriptThread(event::ScriptThreadId::kMain, host));
  CHECK(host.instructions.empty());
  CHECK(host.region_reads.empty());
  CHECK(host.refusals ==
        std::vector<std::pair<Refusal, int>>{{Refusal::kStaleScriptRegion, 1}});
  CHECK_FALSE(host.cursors[0].Present());
}

TEST_CASE("VM headers preserve their mounted generation in every bound view",
          "[event-vm][event-vm-lifetime]") {
  RecordingHost host;
  Header(host);
  host.generations[1] = 7;
  CHECK(event::InitializeEventScriptData(At(0, Region::kEventScript, 7), host));
  CHECK(host.cursors[0] == At(16, Region::kEventScript, 7));
  CHECK(host.strings == At(80, Region::kEventScript, 7));
  CHECK(host.styles[9] == At(64, Region::kEventScript, 7));
  CHECK(host.styles[15] == At(68, Region::kEventScript, 7));
  CHECK(host.patterns[0] == At(96, Region::kEventScript, 7));
  CHECK(host.patterns[7] == At(100, Region::kEventScript, 7));
  CHECK(host.refusals.empty());
}

TEST_CASE("VM stale headers clear views without reading the replacement",
          "[event-vm][event-vm-lifetime]") {
  RecordingHost host;
  Header(host);
  REQUIRE(event::InitializeEventScriptData(At(0), host));
  host.region_reads.clear();
  ++host.generations[1];
  CHECK_FALSE(event::InitializeEventScriptData(At(0), host));
  CHECK(host.region_reads.empty());
  CHECK_FALSE(host.cursors[0].Present());
  CHECK_FALSE(host.strings.Present());
  CHECK(std::ranges::none_of(host.styles, &Location::Present));
  CHECK(std::ranges::none_of(host.patterns, &Location::Present));
  CHECK(host.refusals ==
        std::vector<std::pair<Refusal, int>>{{Refusal::kStaleScriptRegion, 1}});
}

TEST_CASE("VM relative jumps and yields retain a full-width generation",
          "[event-vm][event-vm-lifetime]") {
  RecordingHost host;
  host.regions[1].resize(5);
  host.generations[1] = 0x100000001;
  host.cursors[0] = At(0, Region::kEventScript, 0x100000001);
  host.dispatch = [](Location location, int) {
    return location.offset == 0 ? Flow::JumpBy(2)
                                : Flow::Of(Kind::kAdvanceAndYield);
  };
  CHECK_FALSE(event::ExecuteScriptThread(event::ScriptThreadId::kMain, host));
  CHECK(host.cursors[0] == At(3, Region::kEventScript, 0x100000001));
  CHECK(host.instructions ==
        std::vector<std::pair<Location, int>>{
            {At(0, Region::kEventScript, 0x100000001), 0},
            {At(2, Region::kEventScript, 0x100000001), 0}});
  CHECK(host.refusals.empty());
}

TEST_CASE("VM generation checks do not discard the upper 32 bits",
          "[event-vm][event-vm-lifetime]") {
  RecordingHost host;
  host.regions[1].resize(5);
  host.generations[1] = 0x100000001;
  host.cursors[0] = At(0, Region::kEventScript, 1);
  host.dispatch = [](Location, int) { return Flow::Of(Kind::kStop); };
  CHECK_FALSE(event::ExecuteScriptThread(event::ScriptThreadId::kMain, host));
  CHECK(host.instructions.empty());
  CHECK(host.region_reads.empty());
  REQUIRE(host.refusals.size() == 1);
  CHECK(host.refusals.front().first == Refusal::kStaleScriptRegion);
}

TEST_CASE("VM explicit jumps refuse stale destination generations",
          "[event-vm][event-vm-lifetime]") {
  RecordingHost host;
  host.regions[1].resize(5);
  host.regions[2].resize(5);
  host.generations[2] = 2;
  host.cursors[0] = At(0);
  host.dispatch = [](Location, int) {
    return Flow::JumpTo(At(0, Region::kDoorEvents, 1));
  };
  CHECK_FALSE(event::ExecuteScriptThread(event::ScriptThreadId::kMain, host));
  REQUIRE(host.instructions.size() == 1);
  CHECK(host.region_reads == std::vector{Region::kEventScript});
  CHECK(host.refusals ==
        std::vector<std::pair<Refusal, int>>{{Refusal::kStaleScriptRegion, 2}});
}

TEST_CASE("VM subroutine calls and returns preserve source generations",
          "[event-vm][event-vm-lifetime]") {
  RecordingHost host;
  host.generations[1] = 7;
  host.generations[3] = 9;
  CHECK(Run(event::CommandSpecialOperation, host, {0, 16, 0}, 0,
            At(7, Region::kEventScript, 7)) ==
        Flow::JumpTo(At(0, Region::kSubroutine, 9)));
  CHECK(host.return_to == At(13, Region::kEventScript, 7));
  CHECK(Run(event::ScriptReturnToSavedAddress, host, {0}) ==
        Flow::JumpTo(At(13, Region::kEventScript, 7)));
  ++host.generations[1];
  CHECK(Run(event::ScriptReturnToSavedAddress, host, {0}).kind == Kind::kStop);
  REQUIRE(host.refusals.size() == 1);
  CHECK(host.refusals.front().first == Refusal::kStaleScriptRegion);
}

TEST_CASE("VM started contexts inherit the instruction source generation",
          "[event-vm][event-vm-lifetime]") {
  RecordingHost host;
  host.generations[1] = 7;
  CHECK(Run(event::CommandStartScriptContext, host, {0, 3, 12, 0}, 0,
            At(20, Region::kEventScript, 7)) == Flow::JumpBy(12));
  CHECK(host.cursors[3] == At(24, Region::kEventScript, 7));
  host.cursors[3] = {};
  ++host.generations[1];
  CHECK(Run(event::CommandStartScriptContext, host, {0, 3, 12, 0}, 0,
            At(20, Region::kEventScript, 7))
            .kind == Kind::kStop);
  CHECK_FALSE(host.cursors[3].Present());
}

TEST_CASE("VM skip scans refuse stale sources before reading replacement bytes",
          "[event-vm][event-vm-lifetime]") {
  RecordingHost host;
  host.regions[1] = {0x82, 5, 0, 0, 0x0F};
  host.generations[1] = 1;
  event::FinishSkippedCutscene(At(0), host);
  CHECK(host.region_reads.empty());
  CHECK(host.refusals ==
        std::vector<std::pair<Refusal, int>>{{Refusal::kStaleScriptRegion, 1}});
}

TEST_CASE("VM source replacement during dispatch cannot retain the old cursor",
          "[event-vm][event-vm-lifetime]") {
  RecordingHost host;
  host.regions[1] = {0};
  host.cursors[0] = At(0);
  host.dispatch = [&](Location, int) {
    ++host.generations[1];
    return Flow::Of(Kind::kHold);
  };
  CHECK_FALSE(event::ExecuteScriptThread(event::ScriptThreadId::kMain, host));
  REQUIRE(host.instructions.size() == 1);
  CHECK_FALSE(host.cursors[0].Present());
  CHECK(host.refusals ==
        std::vector<std::pair<Refusal, int>>{{Refusal::kStaleScriptRegion, 1}});
}

TEST_CASE("VM dispatch can explicitly jump to a freshly mounted source",
          "[event-vm][event-vm-lifetime]") {
  RecordingHost host;
  host.regions[1] = {0};
  host.cursors[0] = At(0);
  host.dispatch = [&](Location location, int) {
    if (location.generation == 0) {
      ++host.generations[1];
      return Flow::JumpTo(At(0, Region::kEventScript, 1));
    }
    return Flow::Of(Kind::kStop);
  };
  CHECK_FALSE(event::ExecuteScriptThread(event::ScriptThreadId::kMain, host));
  CHECK(host.instructions ==
        std::vector<std::pair<Location, int>>{
            {At(0), 0}, {At(0, Region::kEventScript, 1), 0}});
  CHECK(host.refusals.empty());
}

TEST_CASE("VM completion does not reuse a source released by its final opcode",
          "[event-vm][event-vm-lifetime]") {
  RecordingHost host;
  host.regions[1] = {0};
  host.cursors[0] = At(0);
  host.dispatch = [&](Location, int) {
    ++host.generations[1];
    return Flow::Of(Kind::kFinish);
  };
  CHECK(event::ExecuteScriptThread(event::ScriptThreadId::kMain, host));
  REQUIRE(host.instructions.size() == 1);
  CHECK(host.refusals.empty());
}

TEST_CASE("VM typed thread ids refuse invalid values before reading sources",
          "[event-vm]") {
  for (const int thread :
       {-1, event::kScriptThreadCount, std::numeric_limits<int>::min(),
        std::numeric_limits<int>::max()}) {
    RecordingHost host;
    CHECK(event::ExecuteScriptThread(static_cast<event::ScriptThreadId>(thread),
                                     host));
    CHECK(host.instructions.empty());
    CHECK(host.region_reads.empty());
    CHECK(host.refusals ==
          std::vector{std::pair{Refusal::kScriptThread, thread}});
  }
}

TEST_CASE(
    "VM actor control release resets every selected slot before camera free",
    "[event-vm]") {
  for (int selected = -2; selected < event::kScriptControlledActorCount;
       ++selected) {
    RecordingHost host;
    std::vector<int> expected;
    for (int actor = 0; actor < event::kScriptControlledActorCount; ++actor) {
      host.controlled[actor] = selected == -1 || selected == actor;
      if (host.controlled[actor]) {
        expected.push_back(actor);
      }
    }
    event::ReleaseScriptActorControl(host);
    CHECK(host.reset_actors == expected);
    expected.push_back(-1);
    CHECK(host.cleanup_order == expected);
    CHECK(host.calls == std::vector<std::string>{"FreeCamera"});
  }
}

TEST_CASE("VM playback starts each script from its mounted generation",
          "[event-vm][event-vm-lifetime]") {
  RecordingHost host;
  Header(host);
  host.generations[1] = 7;
  host.source = event::EventSource::kRoomEntryScript;
  host.phase = event::PlaybackPhase::kStarting;
  CHECK(event::UpdateEventPlayback(host) == 2);
  CHECK(host.cursors[0] == At(16, Region::kEventScript, 7));
  host.source = event::EventSource::kEventFile;
  host.phase = event::PlaybackPhase::kLoading;
  host.file = event::EventFileStatus::kReady;
  host.generations[1] = 8;
  CHECK(event::UpdateEventPlayback(host) == 2);
  CHECK(host.cursors[0] == At(16, Region::kEventScript, 8));
  host.regions[2] = host.regions[1];
  host.generations[2] = 9;
  host.source = event::EventSource::kDoorScript;
  host.event_id = 0;
  host.phase = event::PlaybackPhase::kStarting;
  CHECK(event::UpdateEventPlayback(host) == 2);
  CHECK(host.cursors[0] == At(16, Region::kDoorEvents, 9));
  CHECK(host.refusals.empty());
}

namespace {
void CheckDoorPlaybackStep(RecordingHost& host, event::PlaybackPhase phase,
                           int bindings) {
  CHECK(event::UpdateEventPlayback(host) == 2);
  CHECK(host.phase == phase);
  CHECK(host.door_bindings == bindings);
}

void CheckStoppedDoorStartup(const RecordingHost& host) {
  CHECK_FALSE(host.confirmed);
  CHECK_FALSE(host.return_to.Present());
  CHECK(std::ranges::all_of(host.cursors,
                            [](Location cursor) { return !cursor.Present(); }));
  CHECK(std::ranges::all_of(host.waits, [](int wait) { return wait == 0; }));
}

void RequireSourceChange(std::expected<void, event::ScriptSourceError> result) {
  REQUIRE(result.has_value());
}

// A door script's code follows its 16-byte header.
constexpr int kDoorCode = test_support::kScriptCodeAt;

void CheckDoorInstruction(RecordingHost& host, Location cursor,
                          std::uint64_t generation, std::uint8_t opcode) {
  CHECK(cursor == At(kDoorCode, Region::kDoorEvents, generation));
  CHECK(host.Region(Region::kDoorEvents)[cursor.offset] == opcode);
}
}  // namespace

TEST_CASE("VM door binding failure stops startup before reading the old source",
          "[event-vm][event-vm-lifetime]") {
  RecordingHost host;
  Header(host);
  host.regions[2] = host.regions[1];
  host.source = event::EventSource::kDoorScript;
  host.phase = event::PlaybackPhase::kStarting;
  host.door_binding_succeeds = false;
  host.cursors[0] = At(16, Region::kDoorEvents);
  host.return_to = At(16, Region::kDoorEvents);
  host.confirmed = true;
  host.waits.fill(4);
  CheckDoorPlaybackStep(host, event::PlaybackPhase::kIdle, 1);
  CHECK(host.region_reads.empty());
  CheckStoppedDoorStartup(host);
  CHECK(host.refusals ==
        std::vector<std::pair<Refusal, int>>{{Refusal::kDoorScript, 0}});
}

TEST_CASE("VM door source binding is not used for room entry or file startup",
          "[event-vm][event-vm-lifetime]") {
  RecordingHost host;
  Header(host);
  host.door_binding_succeeds = false;
  host.source = event::EventSource::kRoomEntryScript;
  host.phase = event::PlaybackPhase::kStarting;
  CheckDoorPlaybackStep(host, event::PlaybackPhase::kRunning, 0);
  host.source = event::EventSource::kEventFile;
  host.phase = event::PlaybackPhase::kStarting;
  CheckDoorPlaybackStep(host, event::PlaybackPhase::kLoading, 0);
  host.source = event::EventSource::kDoorScript;
  host.phase = event::PlaybackPhase::kStarting;
  CheckDoorPlaybackStep(host, event::PlaybackPhase::kIdle, 0);
  CHECK(host.refusals ==
        std::vector<std::pair<Refusal, int>>{{Refusal::kEventFileBusy, 0}});
}

TEST_CASE("VM keeps executing old room doors until a new door event starts",
          "[event-vm][event-vm-lifetime][script-sources]") {
  RecordingHost host;
  Header(host);
  const VS::Content::RoomDoorScripts old_doors{
      test_support::PlayableScript({0x22})};
  auto old_room =
      event::RoomEventSections::Copy({.door_scripts = old_doors}).value();
  const std::weak_ptr<const event::RoomEventSections> old_owner = old_room;
  event::ScriptSourceMounts mounts;
  RequireSourceChange(mounts.MountRoomDoor(old_room, 0));
  const auto old_generation =
      mounts.Lease(Region::kDoorEvents).value().Generation();
  old_room.reset();
  const VS::Content::RoomDoorScripts new_doors{
      test_support::PlayableScript({0x33})};
  host.current_room =
      event::RoomEventSections::Copy({.door_scripts = new_doors}).value();
  host.source_mounts = &mounts;
  host.source = event::EventSource::kDoorScript;
  host.phase = event::PlaybackPhase::kRunning;
  host.cursors[0] = At(kDoorCode, Region::kDoorEvents, old_generation);
  host.dispatch = [&](Location cursor, int) {
    CheckDoorInstruction(host, cursor, old_generation, 0x22);
    return Flow::Of(Kind::kHold);
  };
  RequireSourceChange(mounts.BeginUse());
  CheckDoorPlaybackStep(host, event::PlaybackPhase::kRunning, 0);
  CHECK_FALSE(old_owner.expired());
  host.phase = event::PlaybackPhase::kStarting;
  CheckDoorPlaybackStep(host, event::PlaybackPhase::kRunning, 1);
  CheckDoorInstruction(host, host.cursors[0], old_generation + 1, 0x33);
  CHECK_FALSE(old_owner.expired());
  RequireSourceChange(mounts.EndUse());
  CHECK(old_owner.expired());
  CHECK(host.refusals.empty());
}

TEST_CASE("VM refuses a door event whose entry has no script",
          "[event-vm][event-vm-lifetime][script-sources]") {
  const VS::Content::RoomDoorScripts doors{test_support::PlayableScript({0x22}),
                                           std::nullopt};
  const auto room =
      event::RoomEventSections::Copy({.door_scripts = doors}).value();
  // An absent entry the room names, and one past its scripts.
  for (const std::int16_t entry : {std::int16_t{1}, std::int16_t{15}}) {
    CAPTURE(entry);
    RecordingHost host;
    Header(host);
    host.current_room = room;
    event::ScriptSourceMounts mounts;
    host.source_mounts = &mounts;
    host.source = event::EventSource::kDoorScript;
    host.event_id = entry;
    host.phase = event::PlaybackPhase::kStarting;
    RequireSourceChange(mounts.BeginUse());
    CheckDoorPlaybackStep(host, event::PlaybackPhase::kIdle, 1);
    RequireSourceChange(mounts.EndUse());
    CheckStoppedDoorStartup(host);
    CHECK(host.refusals ==
          std::vector<std::pair<Refusal, int>>{{Refusal::kDoorScript, entry}});
  }
}
