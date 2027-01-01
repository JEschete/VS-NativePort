// Hand-maintained (tools/port/owned.csv).
// Live binding for the session policy (Session.cpp).
#include "Boot/SessionLive.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <stdexcept>

#include "Actors/ActorSpawningLive.hpp"
#include "Audio/MusicLive.hpp"
#include "Audio/SampleBanksLive.hpp"
#include "Audio/SoundBanksLive.hpp"
#include "Audio/SoundControlLive.hpp"
#include "Audio/SoundPlaybackLive.hpp"
#include "Audio/VoiceOutputLive.hpp"
#include "Battle/ActionFlow.hpp"
#include "Battle/Ai/RoomState.hpp"
#include "Battle/CombatActionLive.hpp"
#include "Battle/EncounterHooks.hpp"
#include "Battle/HudLayout.hpp"
#include "Battle/SphereGeometryLive.hpp"
#include "Battle/TargetingState.hpp"
#include "Content/ActorAssetsLive.hpp"
#include "Content/CdDriveLive.hpp"
#include "Content/DiscImage.hpp"
#include "Content/DiscLayout.hpp"
#include "Content/DiscQueue.hpp"
#include "Content/DiscReaderLive.hpp"
#include "Content/ModuleData.hpp"
#include "Content/SystemImages.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/Log.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Core/RandomLive.hpp"
#include "Effects/EffectRuntimeLive.hpp"
#include "Effects/Particles.hpp"
#include "Ending/EndingLive.hpp"
#include "Event/EventCameraLensLive.hpp"
#include "Event/ScriptDialogCommandsLive.hpp"
#include "Event/ScriptEffectCommandsLive.hpp"
#include "Event/ScriptVmLive.hpp"
#include "Event/ScriptVmLiveState.hpp"
#include "Field/BackgroundLive.hpp"
#include "Field/CameraLive.hpp"
#include "Field/DoorMatchList.hpp"
#include "Field/EnvironmentLive.hpp"
#include "Field/GimmickResourcesLive.hpp"
#include "Field/RoomLoadingLive.hpp"
#include "Input/ControllerLive.hpp"
#include "Items/GearShortcuts.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Framework/ActorPreviewLive.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/OwnedScreensLive.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/Inventory/InventoryTerminalLive.hpp"
#include "Menu/Loot/LootTerminalLive.hpp"
#include "Menu/MagicCostsLive.hpp"
#include "Menu/MagicMenusLive.hpp"
#include "Menu/MapTerminalLive.hpp"
#include "Menu/SceneNotificationsLive.hpp"
#include "Menu/TextBox.hpp"
#include "Menu/TextBoxTextLive.hpp"
#include "Platform/LogicalTicks.hpp"
#include "Render/Display.hpp"
#include "Render/DisplayControlLive.hpp"
#include "Render/GameFontLive.hpp"
#include "Render/ScreenOverlayLive.hpp"
#include "Save/MemoryCard/GameFilesLive.hpp"
#include "Save/NativeResume.hpp"
#include "Save/RuntimeSnapshot.hpp"
#include "Save/SnapshotLive.hpp"
#include "State/Ashley.hpp"
#include "State/GameClockLive.hpp"
#include "State/PlayTime.hpp"
#include "Title/TitleMenuLive.hpp"

using VS::Content::disc::Locate;

using VS::Legacy::InitCARD;
using VS::Legacy::StartCARD;

namespace VS::Boot {
namespace {
SessionState liveState;

// libpad port IDs (ControllerLive.hpp).
constexpr int kFirstPadPortId = 0x00;
constexpr int kSecondPadPortId = 0x10;
void ShowLoadingArt() {
  const auto image =
      Content::LoadLiveSystemImage(Content::SystemImage::kLoading);
  if (!image) throw std::runtime_error(image.error());
  if (!Render::ShowLiveLoadingScreen(
          {.width = static_cast<std::int32_t>(image->width),
           .height = static_cast<std::int32_t>(image->height),
           .pixels = image->texels})) {
    throw std::runtime_error("invalid Now Loading image");
  }
}

void ReleaseGameplayOwners() {
  Effects::LiveAbandonActionEffect();
  Battle::ResetLiveActionState();
  Actors::ResetLiveActorHandles();
  if (!Render::AbandonLiveFrameBeforeHeapReset()) {
    VS::Core::Errorf("boot", "frame cleanup refused before session reset");
    std::abort();
  }
  Content::ResetLiveActorAssetResources();
  Field::ResetLiveGimmickResources();
  Field::LiveForgetFileReads();
}

void CleanupMenuOwners() {
  VS::Save::MemoryCard::CancelLiveIntroSnapshot();
  Menu::Framework::DrainLiveMapScreen();
  if (!Menu::map::ResetMapTerminalColdState()) {
    VS::Core::Errorf("boot", "map cleanup refused before session reset");
    std::abort();
  }
  if (!Menu::CleanupLiveSceneNotificationOwnedState()) {
    VS::Core::Errorf("boot",
                     "scene-notification cleanup refused before session reset");
    std::abort();
  }
  Menu::ClearLiveInformationItem();
  Menu::ClearLivePageText();
  if (!Menu::Framework::CleanupLiveActorPreviewOwnedState()) {
    VS::Core::Errorf("boot",
                     "actor-preview cleanup refused before session reset");
    std::abort();
  }
  // The next score screen reloads MENU9.PRG, which would end this state; the
  // enemy preview's checked cleanup aborts when it refuses.
  Menu::Framework::EndProgramState(Menu::Framework::MenuProgram::kMenu9);
  if (!Menu::Framework::CleanupLiveResultsScreen()) {
    VS::Core::Errorf("boot", "results cleanup refused before session reset");
    std::abort();
  }
}

class LiveSessionHost final : public SessionHost {
 public:
  // Native sessions can interrupt original event text. Drop UI borrows before
  // title/battle initialization replaces the game heap (SLUS main.c:8119,
  // 8344).
  void InvalidateSceneUi() override {
    CleanupMenuOwners();
    Event::ReleaseLiveScriptDialogText();
    std::ranges::fill(VS::Menu::textBoxes, VS::Menu::TextBoxState{});
    std::memset(&VS::Menu::textBoxSelector, 0,
                sizeof VS::Menu::textBoxSelector);
    std::memset(&VS::Battle::stringContext, 0,
                sizeof VS::Battle::stringContext);
    std::memset(VS::Event::isTextBoxAwaitingClose, 0,
                sizeof VS::Event::isTextBoxAwaitingClose);
    VS::Menu::sceneNotificationBuffer = nullptr;
    VS::Menu::sceneNotificationTimer = 0;
    VS::Menu::sceneNotificationTimed = 0;
    Menu::Loot::ResetLootTerminalSession();
    Menu::Inventory::ResetInventoryTerminalSession();
    Menu::Framework::DestroyLiveMenuScreens();
    // The next status screen reloads MENU4.PRG, which would end this state.
    Menu::Framework::EndProgramState(Menu::Framework::MenuProgram::kMenu4);
    Event::ResetLiveScriptRuntime();
  }
  void ResetGameplayInspection() override {
    VS::Boot::ResetGameplayInspection();
  }
  void ResetNativeSession() override { ResetLiveSessionState(); }

  // The script VM's current invocation and source uses are bookkeeping, not
  // scopes, so the frames a transfer unwound leave them behind.
  void AbandonInterruptedWork() override { Event::AbandonLiveScriptUses(); }
  void EnterMode(Mode mode) override {
    VS::Core::Debugf("boot", "session mode: %s", ModeName(mode));
  }

  [[noreturn]] void Refuse(SessionRefusal refusal) override {
    VS::Core::Errorf("boot", "native session transition refused: %s",
                     refusal == SessionRefusal::kNoSession
                         ? "no session is running"
                         : "unknown refusal");
    std::abort();
  }
};

LiveSessionHost liveHost;

class LiveLifecycleHost final : public OverlayLoadHost,
                                public TransitionHost,
                                public PlatformServicesHost,
                                public TitleSessionInitHost {
 public:
  void Load(OverlayProgram program) override {
    VS::Content::DiscFileExtent file{};
    switch (program) {
      case OverlayProgram::kBattle:
        file.sector = Locate("BATTLE/BATTLE.PRG").lba;
        file.bytes = Locate("BATTLE/BATTLE.PRG").size;
        break;
      case OverlayProgram::kBattleInitialization:
        file.sector = Locate("BATTLE/INITBTL.PRG").lba;
        file.bytes = Locate("BATTLE/INITBTL.PRG").size;
        break;
      default:
        VS::Core::Errorf("boot", "unsupported overlay program: %d",
                         static_cast<int>(program));
        std::abort();
    }

    VS::Content::DiscImage image;
    auto* slot = image.Allocate(file);
    if (slot != nullptr) {
      if (!image.Enqueue(slot, true)) {
        throw std::runtime_error("boot module image enqueue failed");
      }
    } else {
      slot = image.CompleteRefused();
    }
    if (slot == nullptr) {
      throw std::runtime_error("boot module image allocation failed");
    }
    for (;;) {
      const auto state = image.Status(slot);
      if (state == VS::Content::DiscRequestState::kLoaded) return;
      if (state == VS::Content::DiscRequestState::kError) {
        throw std::runtime_error("boot module image read failed");
      }
      VS::State::UpdateLivePlayTimeAndLoading();
    }
  }

  void RestoreBattleProgramState() override {
    // Continue can reload BATTLE before the outgoing gameplay stack unwinds.
    // Cancellation must still see the installed actors and texture leases.
    if (liveState.gameplay_active) ReleaseGameplayOwners();
    // The door list owns its records; it is emptied by type.
    static constexpr std::array<const void*, 1> kTypedState{
        &Field::matchingDoorRecords};
    const std::size_t restored =
        Content::RestoreModuleImageState("BATTLE/BATTLE.PRG", kTypedState);
    Field::matchingDoorRecords.doors.clear();
    // Image state the symbol map does not hold.
    Event::ResetLiveEventImageTweens();
    Field::ResetLiveRoomWeatherImage();
    Menu::Framework::ResetLiveBattleProgramState();
    Render::LiveFontStyle() = {};
    Core::LogDebug("boot", "BATTLE.PRG load restored {} image globals",
                   restored);
  }

  void ResetNativeSession() override { ResetLiveSessionState(); }
  void HideDisplay() override { Render::HideLiveDisplay(); }
  void StopControllerMotors() override {
    VS::Input::SetLiveMotorCommand(0, 0, 0);
    VS::Input::SetLiveMotorCommand(0, 1, 0);
  }
  void RefreshControllers() override {
    VS::Input::UpdateLiveControllerConnection(kFirstPadPortId);
    VS::Input::UpdateLiveControllerConnection(kSecondPadPortId);
  }
  void ShutdownAudio() override { VS::Audio::Playback::LiveShutdown(); }
  void WaitTicks(int count) override { VS::Platform::WaitTicks(count); }
  void StopAllMusic() override { Audio::Control::LiveStopAllMusic(); }
  void StopSceneSoundEffects() override {
    Audio::Control::LiveStopSceneSoundEffects();
  }
  void InvalidateSavedMusicId() override {
    VS::Audio::Playback::LiveInvalidateSavedMusicId();
  }
  void ClearMusicBankIds() override {
    VS::Audio::Samples::LiveClearMusicBankIds();
  }
  void ShowLoadingScreen() override { ShowLoadingArt(); }
  void SetGameEntryMode(int mode) override { liveState.game_entry_mode = mode; }
  void SetGameplayActive(bool active) override {
    liveState.gameplay_active = active;
  }
  void CaptureAshleySnapshot() override {
    VS::Save::CaptureLiveAshleySnapshot();
  }
  std::optional<ClearSaveOffer> RunStaffRoll() override {
    const std::optional<VS::Ending::ClearResults> results =
        VS::Ending::LiveRunStaffRoll();
    if (!results) return std::nullopt;
    const auto offer = Game::Save::PrepareClearSaveOffer(results->clear_count);
    if (!offer) {
      Core::Warnf("boot", "clear-save offer refused: %s",
                  offer.error().c_str());
      return std::nullopt;
    }
    return *offer;
  }
  void JumpToTitle() override { JumpToLiveTitle(); }
  void JumpToGameLoop() override { JumpToLiveGameLoop(); }
  void JumpToEnding() override { VS::Boot::JumpToEnding(liveState, liveHost); }

  void InitializeMemoryCard() override { InitCARD(0); }
  void StartMemoryCard() override { StartCARD(); }
  void InitializeControllers() override {
    VS::Input::ResetLivePadLinks();
    VS::Input::ConfigureLiveControllerActuators(kFirstPadPortId);
    VS::Input::ConfigureLiveControllerActuators(kSecondPadPortId);
  }
  // libpad began polling the ports here; the host loop submits them each
  // logical tick instead (VS::Input::SubmitLivePad).
  void StartControllerCommunication() override {}
  void UnlockAnalogModeSwitch() override {
    VS::Input::UnlockLiveAnalogModeSwitch();
  }
  void ResetVibrationPatterns() override {
    VS::Input::ResetLiveVibrationPatterns();
  }
  void SetReverbEnabled(bool enabled) override {
    VS::Audio::Driver::EnableOutputReverb(enabled);
  }
  void InitializeDiscDrive() override { VS::Legacy::DsInit(); }
  void InitializeRandomShuffleTable() override {
    VS::Core::InitializeLiveRandomShuffleTable();
  }
  void StoreSoftResetEnabled(bool enabled) override {
    liveState.soft_reset.enabled = enabled;
  }

  void ClearFramebuffer() override { Render::ClearLiveDisplay(); }
  void EnableReverb() override { VS::Audio::Driver::EnableOutputReverb(true); }
  void ResetGameHeap() override { ResetLiveSessionHeap(); }
  void InvalidateAiBindings() override {
    VS::Battle::Ai::InvalidateSessionBindings();
  }
  void InitializeDiscQueue() override {
    VS::Content::InitializeLiveDiscQueue();
  }
  void ResetDiscDrive() override { VS::Content::ResetLiveDiscDrive(); }
  void InitializeMenuSoundBanks() override {
    VS::Audio::LiveInitializeMenuSoundBanks();
  }
  void ResetButtonHeldFrames() override {
    Input::LiveControllerState().buttons.held_ticks.fill(0);
  }
  void ResetPlayTime() override { VS::State::playTime = {}; }
  void ClearAshleySnapshotPending() override {
    VS::Save::ClearLiveAshleySnapshotPending();
  }
};

LiveLifecycleHost liveLifecycleHost;

// The rest of vs_main_execTitle (main.c:1198): the game loop, then the
// teardown once it returns.
void RunLoadedGame() {
  VS::Boot::ResetGameplayInspection();
  liveState.gameplay_active = true;
  RunGameplayLoopLive();
  VS::Boot::ResetGameplayInspection();
  Render::HideLiveDisplay();
  liveLifecycleHost.StopControllerMotors();
  VS::Audio::LiveStopAndFreeCurrentMusic();
  liveLifecycleHost.ShutdownAudio();
}

class LiveBootHost final : public BootHost {
 public:
  void InitializePlatformServices() override {
    InitializePlatformServicesLive();
  }
};

class LiveTitleSessionHost final : public TitleSessionHost {
 public:
  void InitializeTitleSession() override {
    VS::Core::Debugf("boot", "title session initialization begin");
    InitializeTitleSessionLive();
    VS::Core::Debugf("boot", "title session initialization complete");
  }
  int RunTitle(std::optional<ClearSaveOffer> clear_save) override {
    return VS::Title::RunLive(clear_save);
  }
  void SetGameEntryMode(int mode) override { liveState.game_entry_mode = mode; }
  void ShowLoadingScreen() override { ShowLoadingArt(); }
  void LoadBattleOverlays() override { LoadBattleOverlaysLive(); }
};

class BootModule final : public ModeModule {
 public:
  std::optional<Mode> Run() override {
    LiveBootHost host;
    return RunBootMode(host);
  }
};

class TitleModule final : public ModeModule {
 public:
  std::optional<Mode> Run() override {
    LiveTitleSessionHost host;
    return RunTitleMode(liveState, host);
  }
};

class GameplayModule final : public ModeModule {
 public:
  std::optional<Mode> Run() override {
    RunLoadedGame();
    return std::nullopt;
  }
};

class EndingModule final : public ModeModule {
 public:
  std::optional<Mode> Run() override {
    RunEndingMode(liveState, liveLifecycleHost);
    // Not reached: the ending leaves by its jump to the title.
    return std::nullopt;
  }
};

class ProductionModules final : public ModeModules {
 public:
  ModeModule& For(Mode mode) override {
    switch (mode) {
      case Mode::kBoot:
        return boot_;
      case Mode::kTitle:
        return title_;
      case Mode::kGameplay:
        return gameplay_;
      case Mode::kEnding:
        return ending_;
    }
    VS::Core::Errorf("boot", "unknown session mode: %d",
                     static_cast<int>(mode));
    std::abort();
  }

 private:
  BootModule boot_;
  TitleModule title_;
  GameplayModule gameplay_;
  EndingModule ending_;
};

// A mode that runs one entry function and ends the session with its value.
class EntryModule final : public ModeModule {
 public:
  EntryModule(SessionEntry entry, int& result)
      : entry_(entry), result_(result) {}
  std::optional<Mode> Run() override {
    result_ = entry_();
    return std::nullopt;
  }

 private:
  SessionEntry entry_;
  int& result_;
};

// The production modes with the title and the game loop replaced by entry
// functions.
class EntryModules final : public ModeModules {
 public:
  EntryModules(SessionEntry title, SessionEntry battle)
      : title_(title, result_), gameplay_(battle, result_) {}
  ModeModule& For(Mode mode) override {
    if (mode == Mode::kTitle) return title_;
    if (mode == Mode::kGameplay) return gameplay_;
    return production_.For(mode);
  }
  int Result() const { return result_; }

 private:
  int result_ = 0;
  EntryModule title_;
  EntryModule gameplay_;
  ProductionModules production_;
};
}  // namespace

// The workspaces below replace the PS1 scratchpad (#45), which outlived a soft
// reset only because nothing cleared it; the title overlay overwrote it anyway,
// so a new session matches the first boot instead of inheriting its values.
void ResetLiveSessionState() {
  Items::LiveGear().Reset();
  Battle::LiveHudEditor().Cancel();
  Field::ResetModernZoom();
  VS::Save::MemoryCard::CancelLiveIntroSnapshot();
  Field::LiveReleaseTiledBackground();
  VS::Game::Save::ResetSession();
  Event::ResetLiveEventCameraScratch();
  Effects::ResetEmitterWorkspace();
  Battle::ResetLiveSphereWorkspace();
}

void ResetLiveSessionHeap() {
  CleanupMenuOwners();
  ReleaseGameplayOwners();
  Core::Memory::ResetLiveGameHeap();
}

void RunLiveGame() {
  ProductionModules modules;
  if (!RunSession(liveState, liveHost, modules, Mode::kBoot)) {
    VS::Core::Errorf("boot", "a native session is already running");
    return;
  }
  ResetLiveSessionHeap();
}

int RunLiveSessionLoop(SessionEntry title, SessionEntry battle) {
  if (title == nullptr || battle == nullptr) return -1;
  EntryModules modules(title, battle);
  if (!RunSession(liveState, liveHost, modules, Mode::kTitle)) return -1;
  return modules.Result();
}

SessionState& LiveSessionState() noexcept { return liveState; }

void SetLiveEnhancedMenu(bool enabled,
                         Platform::EnhancementControls* controls) {
  auto& menu = Menu::Framework::SessionState();
  menu.enhanced = enabled;
  menu.controls = enabled ? controls : nullptr;
  menu.main_menu.panel = {};
}

std::optional<Mode> LiveSessionMode() {
  if (!liveState.active) return std::nullopt;
  return liveState.mode;
}

std::optional<ClearSaveOffer> LiveClearSaveOffer() {
  return liveState.clear_save;
}

void LoadBattleOverlaysLive() { LoadBattleOverlays(liveLifecycleHost); }

void WaitForOverlayReadyLive() { WaitForOverlayReady(); }

void ResetToTitleLive() { ResetToTitle(liveLifecycleHost); }

void EnterBattleLive() { EnterBattle(liveLifecycleHost, liveLifecycleHost); }

void RunEndingAndReturnToTitleLive() {
  RunEndingAndReturnToTitle(liveLifecycleHost);
}

void InitializePlatformServicesLive() {
  InitializePlatformServices(liveState, liveState.soft_reset,
                             liveLifecycleHost);
}

void InitializeTitleSessionLive() { InitializeTitleSession(liveLifecycleHost); }

void SetSoftResetEnabledLive(int enabled) {
  SetSoftResetEnabled(liveState.soft_reset, enabled != 0);
}

void JumpToLiveTitle() { JumpToTitle(liveState, liveHost); }

void JumpToLiveGameLoop() { JumpToGameLoop(liveState, liveHost); }
}  // namespace VS::Boot
