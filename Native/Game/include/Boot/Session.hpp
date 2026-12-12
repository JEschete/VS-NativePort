#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>

#include "Core/Math/ScalarMath.hpp"

namespace VS::Game::Save {
struct Document;
}

// Native runtime modes and sessions. The original left the current call stack
// by restoring a stack pointer saved at boot and jumping to the title or the
// game loop (vs_overlay_jumpToTitle/jumpToBattle, SLUS_010.40 overlay.s:34-35).
// Natively a transition throws SessionTransfer to the session runner, so every
// frame it leaves unwinds and runs its destructors before the runner prepares
// and runs the destination mode. The policy below decides what may happen; the
// host performs it, so the core reaches no global state.
namespace VS::Boot {
// The runtime modes of a session (plan §6.8). Field, battle and the menus share
// one game loop, so they are one gameplay mode.
enum class Mode : std::uint8_t { kBoot, kTitle, kGameplay, kEnding };

[[nodiscard]] const char* ModeName(Mode mode) noexcept;

enum class SessionRefusal : std::uint8_t {
  // A transition requested with no session running.
  kNoSession,
};

// The committed clear and its immutable save inputs, retained through title.
struct ClearSaveOffer {
  int clear_count = 0;
  bool gameplay_active = false;
  std::shared_ptr<const Game::Save::Document> inputs = nullptr;
  bool operator==(const ClearSaveOffer&) const = default;
};

struct SoftResetState {
  bool enabled = false;
};

struct SessionState {
  bool active = false;
  // The running mode; meaningful only while active.
  Mode mode = Mode::kBoot;
  // decomp: vs_main_startState (vs_main_startState@SLUS_010.40)
  std::int32_t game_entry_mode = 0;
  // decomp: vs_main_titleScreenCount (vs_main_titleScreenCount@SLUS_010.40)
  int title_visits = 0;
  // decomp: _resetEnabled (_resetEnabled@SLUS_010.40)
  SoftResetState soft_reset{};
  // decomp: _inGame (_inGame@SLUS_010.40)
  bool gameplay_active = false;
  // Set by the ending once its clear is committed, taken by the next title
  // and discarded by platform initialization. It outlives the session that
  // set it, as the original's flag outlived the stack it jumped from.
  std::optional<ClearSaveOffer> clear_save;
};

// What a transition throws to the session runner. Deliberately not a
// std::exception, so only the runner handles it.
struct SessionTransfer {
  Mode destination;
};

class SessionHost {
 public:
  virtual ~SessionHost() = default;
  // Drops text-box and notification borrows of the scene heap.
  virtual void InvalidateSceneUi() = 0;
  virtual void ResetGameplayInspection() = 0;
  virtual void ResetNativeSession() = 0;
  // Clears bookkeeping of the work a transfer interrupted that no destructor
  // owns; runs after the frames unwound.
  virtual void AbandonInterruptedWork() = 0;
  // Reports the mode about to run.
  virtual void EnterMode(Mode mode) = 0;
  // Reports the refused transition and stops; never returns.
  [[noreturn]] virtual void Refuse(SessionRefusal refusal) = 0;
};

// One runtime mode (formerly an overlay's entry). Run() returns the next mode,
// or nullopt to end the session; it can also be left by a transition.
class ModeModule {
 public:
  ModeModule() = default;
  virtual ~ModeModule() = default;
  ModeModule(const ModeModule&) = delete;
  ModeModule& operator=(const ModeModule&) = delete;
  ModeModule(ModeModule&&) = delete;
  ModeModule& operator=(ModeModule&&) = delete;
  [[nodiscard]] virtual std::optional<Mode> Run() = 0;
};

class ModeModules {
 public:
  ModeModules() = default;
  virtual ~ModeModules() = default;
  ModeModules(const ModeModules&) = delete;
  ModeModules& operator=(const ModeModules&) = delete;
  ModeModules(ModeModules&&) = delete;
  ModeModules& operator=(ModeModules&&) = delete;
  [[nodiscard]] virtual ModeModule& For(Mode mode) = 0;
};

// Runs a session from `first` until a mode ends it. False, with nothing run,
// if a session is already running. The session ends on every exit, including
// an exception or a fiber cancellation passing through.
[[nodiscard]] bool RunSession(SessionState& state, SessionHost& host,
                              ModeModules& modules, Mode first);

// SLUS_010.40 vs_overlay_jumpToTitle (overlay.s:34): leaves the running mode
// for the title, which resets the native save session.
[[noreturn]] void JumpToTitle(const SessionState& state, SessionHost& host);
// SLUS_010.40 vs_overlay_jumpToBattle (overlay.s:35): leaves the running mode
// for the game loop.
[[noreturn]] void JumpToGameLoop(const SessionState& state, SessionHost& host);
// Leaves the game loop for the ending. The original called the ending on top
// of the game loop's frames (vs_main_showEndingAndReturnToTitle, main.c:1005)
// and abandoned them only when it jumped to the title.
[[noreturn]] void JumpToEnding(const SessionState& state, SessionHost& host);

class BootHost {
 public:
  virtual ~BootHost() = default;
  virtual void InitializePlatformServices() = 0;
};

// SLUS_010.40 vs_main_exec (main.c:1220): initializes the platform once, then
// the session continues with the title.
[[nodiscard]] Mode RunBootMode(BootHost& host);

class TitleSessionHost {
 public:
  virtual ~TitleSessionHost() = default;
  virtual void InitializeTitleSession() = 0;
  // Runs the title module with the clear save it offers, if any; returns the
  // game entry mode it chose.
  virtual int RunTitle(std::optional<ClearSaveOffer> clear_save) = 0;
  virtual void SetGameEntryMode(int mode) = 0;
  virtual void ShowLoadingScreen() = 0;
  virtual void LoadBattleOverlays() = 0;
};

// SLUS_010.40 vs_main_execTitle (main.c:1198), up to its call of the game
// loop: the title, then the battle overlays the game loop runs from. The
// title takes the session's clear-save offer, so it is offered once. The
// title is native code over converted assets, so no TITLE.PRG image is loaded
// (#62).
[[nodiscard]] Mode RunTitleMode(SessionState& state, TitleSessionHost& host);

// SLUS_010.40 vs_overlay_wait (overlay.c:23): the original spins 4096 NOPs
// for the instruction cache after an overlay load; native code needs none.
void DelayAfterOverlayLoad();
// SLUS_010.40 vs_main_wait (main.c:8369): delegates to the overlay wait.
void WaitForOverlayReady();

enum class OverlayProgram : std::uint8_t {
  kBattle,
  kBattleInitialization,
};

class OverlayLoadHost {
 public:
  virtual ~OverlayLoadHost() = default;
  // Loads one module image and releases its read and bytes before returning.
  virtual void Load(OverlayProgram program) = 0;
  // The original's BATTLE.PRG read wrote its file bytes over the module's
  // state; this returns the native owners of that state to them (#615).
  virtual void RestoreBattleProgramState() = 0;
};

// SLUS_010.40 _loadBattlePrg (main.c:8002).
void LoadBattleOverlays(OverlayLoadHost& host);

void SetSoftResetEnabled(SoftResetState& state, bool enabled) noexcept;

class TransitionHost {
 public:
  virtual ~TransitionHost() = default;
  virtual void ResetNativeSession() = 0;
  virtual void HideDisplay() = 0;
  virtual void StopControllerMotors() = 0;
  virtual void RefreshControllers() = 0;
  virtual void ShutdownAudio() = 0;
  virtual void WaitTicks(int count) = 0;
  virtual void StopAllMusic() = 0;
  virtual void StopSceneSoundEffects() = 0;
  virtual void InvalidateSavedMusicId() = 0;
  virtual void ClearMusicBankIds() = 0;
  virtual void ShowLoadingScreen() = 0;
  virtual void SetGameEntryMode(int mode) = 0;
  virtual void SetGameplayActive(bool active) = 0;
  virtual void CaptureAshleySnapshot() = 0;
  // The staff roll and clear results; the clear save to offer once the clear
  // is committed, nothing when it was refused.
  [[nodiscard]] virtual std::optional<ClearSaveOffer> RunStaffRoll() = 0;
  virtual void JumpToTitle() = 0;
  virtual void JumpToGameLoop() = 0;
  virtual void JumpToEnding() = 0;
};

// SLUS_010.40 vs_main_resetGame (main.c:972) and vs_main_jumpToBattle
// (main.c:988).
void ResetToTitle(TransitionHost& host);
void EnterBattle(TransitionHost& host, OverlayLoadHost& overlays);
// SLUS_010.40 vs_main_showEndingAndReturnToTitle (main.c:1005), split at its
// call of the ending: this half leaves the game loop for the ending mode, and
// RunEndingMode runs the ending and returns to the title.
void RunEndingAndReturnToTitle(TransitionHost& host);
// Offers the clear save only after the ending returns, so a reset during the
// ending reaches the title with no offer. The staff roll and results read
// converted assets, so no ENDING.PRG image is loaded (#62).
void RunEndingMode(SessionState& state, TransitionHost& host);

class PlatformServicesHost {
 public:
  virtual ~PlatformServicesHost() = default;
  virtual void HideDisplay() = 0;
  virtual void InitializeMemoryCard() = 0;
  virtual void StartMemoryCard() = 0;
  virtual void InitializeControllers() = 0;
  virtual void StartControllerCommunication() = 0;
  virtual void UnlockAnalogModeSwitch() = 0;
  virtual void ResetVibrationPatterns() = 0;
  virtual void SetReverbEnabled(bool enabled) = 0;
  virtual void InitializeDiscDrive() = 0;
  virtual void InitializeRandomShuffleTable() = 0;
  virtual void StoreSoftResetEnabled(bool enabled) = 0;
};

// SLUS_010.40 _sysInit (main.c:8286); discards any clear-save offer.
void InitializePlatformServices(SessionState& session,
                                SoftResetState& reset_state,
                                PlatformServicesHost& host);

class TitleSessionInitHost {
 public:
  virtual ~TitleSessionInitHost() = default;
  virtual void ResetNativeSession() = 0;
  virtual void ClearFramebuffer() = 0;
  virtual void ShowLoadingScreen() = 0;
  virtual void EnableReverb() = 0;
  virtual void ResetGameHeap() = 0;
  virtual void InvalidateAiBindings() = 0;
  virtual void InitializeDiscQueue() = 0;
  virtual void ResetDiscDrive() = 0;
  virtual void InitializeMenuSoundBanks() = 0;
  virtual void ResetVibrationPatterns() = 0;
  virtual void SetGameplayActive(bool active) = 0;
  virtual void UnlockAnalogModeSwitch() = 0;
  virtual void ResetButtonHeldFrames() = 0;
  virtual void ResetPlayTime() = 0;
  virtual void ClearAshleySnapshotPending() = 0;
};

// SLUS_010.40 _sysReinit (main.c:8309).
void InitializeTitleSession(TitleSessionInitHost& host);

// The values func_800FA35C (INITBTL.PRG/18.c:502) starts gameplay with.
inline constexpr std::size_t kGameplayOrderingTableBytes = 0x2088;
inline constexpr std::size_t kGameplayActorSlots = 16;
inline constexpr int kGameplayProjectionDistance = 0x200;
inline constexpr int kGameplayNearClip = 0x40;
inline constexpr int kGameplayFarClip = 0x1000;
inline constexpr std::uint32_t kGameplayTransitionStep = 4;
inline constexpr int kGameplayTransitionSpeed = 8;
inline constexpr int kGameplayTransitionWipeAngle = 0xC00;
inline constexpr int kGameplayCameraPitchDelta = 0x800;
inline constexpr int kGameplayCameraYaw = 0x800;
inline constexpr int kGameplayCameraPitch = -0x180;
inline constexpr int kGameplayCameraDistance = 0x600;
inline constexpr int kGameplayDisplayWidth = 320;
inline constexpr int kGameplayDisplayHeight = 240;
// The room actors' scale on every axis, in 4.12 fixed point.
inline constexpr std::int32_t kGameplayRoomActorScale = 0x71C;

struct GameplayOverlayDefaults {
  std::size_t ordering_table_bytes = kGameplayOrderingTableBytes;
  std::size_t actor_slot_count = kGameplayActorSlots;
  std::uint32_t field_control_mode = 0;
  int tick_speed = 2;
  int projection_distance = kGameplayProjectionDistance;
  int near_clip = kGameplayNearClip;
  int far_clip = kGameplayFarClip;
  int transition_effect = 0;
  std::uint32_t transition_step = kGameplayTransitionStep;
  int transition_speed = kGameplayTransitionSpeed;
  int transition_wipe_angle = kGameplayTransitionWipeAngle;
  int camera_pitch_delta = kGameplayCameraPitchDelta;
  int camera_yaw = kGameplayCameraYaw;
  int camera_pitch = kGameplayCameraPitch;
  int camera_distance = kGameplayCameraDistance;
  int camera_delta_mode = 1;
  int camera_yaw_delta = 0;
  int camera_distance_delta = 0;
  int camera_zoom_velocity = 0;
  int display_width = kGameplayDisplayWidth;
  int display_height = kGameplayDisplayHeight;
  int display_x = 0;
  int display_y = 0;
  int display_mode = 0;
  bool interaction_paused = false;
  bool zone_music_fade_enabled = true;
  bool field_rendering_enabled = true;
  Core::Math::Vec3 room_actor_scale{.x = kGameplayRoomActorScale,
                                    .y = kGameplayRoomActorScale,
                                    .z = kGameplayRoomActorScale};

  friend bool operator==(const GameplayOverlayDefaults&,
                         const GameplayOverlayDefaults&) = default;
};

class GameplayOverlayHost {
 public:
  virtual ~GameplayOverlayHost() = default;
  virtual void ResetAudioSlots() = 0;
  virtual void ResetGameHeap() = 0;
  virtual void InitializeOrderingTables(
      const GameplayOverlayDefaults& defaults) = 0;
  virtual void InitializePaletteAnimation() = 0;
  virtual void InitializeRoomTransitionPrimitives() = 0;
  virtual void InitializeFramebufferEffect() = 0;
  virtual void InitializeScriptOpcodeTable() = 0;
  virtual void InitializeEffectRuntime() = 0;
  virtual void InitializeRoomRuntimeState() = 0;
  virtual void InitializeActorModelResources() = 0;
  virtual void InitializeTexturePages() = 0;
  virtual void ResetOverlayWorkspaceOwner() = 0;
  virtual void LoadSystemResources() = 0;
  virtual void InitializeActorAiHook() = 0;
  virtual void ResetVibrationPatterns() = 0;
  virtual void ApplyLearnedActionUnlocks() = 0;
  virtual void ApplyGameplayDefaults(
      const GameplayOverlayDefaults& defaults) = 0;
  virtual void SetRoomActorScale(const Core::Math::Vec3& scale) = 0;
  virtual void ClearActorSlots(std::size_t slot_count) = 0;
  virtual void SpawnAshleyWithEquipment() = 0;
  virtual void AllocateBattleActionState() = 0;
  virtual void SetFieldRenderingEnabled(bool enabled) = 0;
  virtual void ConfigureFieldDisplay(
      const GameplayOverlayDefaults& defaults) = 0;
};

// SLUS_010.40 func_800FA35C (INITBTL.PRG/18.c:502).
void InitializeGameplayOverlay(GameplayOverlayHost& host);
}  // namespace VS::Boot
