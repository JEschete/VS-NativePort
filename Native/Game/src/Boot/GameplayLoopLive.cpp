// Hand-maintained (tools/port/owned.csv).
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <span>
#include <stdexcept>

#include "Actors/ActorCommandsLive.hpp"
#include "Actors/ActorMovementLive.hpp"
#include "Actors/ActorRecord.hpp"
#include "Actors/ActorSpawningLive.hpp"
#include "Actors/ActorStateLive.hpp"
#include "Actors/Animation.hpp"
#include "Actors/AnimationControlLive.hpp"
#include "Actors/Location.hpp"
#include "Actors/ModelRenderingLive.hpp"
#include "Actors/MovementCommand.hpp"
#include "Audio/SfxLive.hpp"
#include "Battle/AbilitiesLive.hpp"
#include "Battle/AbilityState.hpp"
#include "Battle/Action.hpp"
#include "Battle/ActionCameraSelectionLive.hpp"
#include "Battle/ActionFlow.hpp"
#include "Battle/ActionPhasesLive.hpp"
#include "Battle/ActionPresentationLive.hpp"
#include "Battle/ActionSequenceLive.hpp"
#include "Battle/Actor.hpp"
#include "Battle/ActorVitalsLive.hpp"
#include "Battle/Ai/FrameUpdateLive.hpp"
#include "Battle/Ai/NavigationPrimitivesLive.hpp"
#include "Battle/Ai/PlanningWorkspaceLive.hpp"
#include "Battle/Damage.hpp"
#include "Battle/EncounterHooks.hpp"
#include "Battle/Feedback.hpp"
#include "Battle/FloatingLabelPlacementLive.hpp"
#include "Battle/FloatingLabelRenderingLive.hpp"
#include "Battle/Hud.hpp"
#include "Battle/HudLayout.hpp"
#include "Battle/HudOrchestrationLive.hpp"
#include "Battle/HudStateLive.hpp"
#include "Battle/RewardFlowLive.hpp"
#include "Battle/Sphere.hpp"
#include "Battle/SphereDrawLive.hpp"
#include "Battle/StatusEffects.hpp"
#include "Battle/StatusHelpersLive.hpp"
#include "Battle/TargetingLive.hpp"
#include "Battle/TargetingState.hpp"
#include "Boot/GameplayLoop.hpp"
#include "Boot/SessionLive.hpp"
#include "Content/ActorAssetsLive.hpp"
#include "Core/FrameTiming.hpp"
#include "Core/Log.hpp"
#include "Effects/ActionEffectCallbacksLive.hpp"
#include "Effects/EffectRuntimeLive.hpp"
#include "Effects/PrimaryEffectLive.hpp"
#include "Effects/Runtime.hpp"
#include "Event/CutsceneLifecycleLive.hpp"
#include "Event/EventCameraOwnershipLive.hpp"
#include "Event/RoomTriggerEntryLive.hpp"
#include "Event/ScriptVmLive.hpp"
#include "Event/Triggers.hpp"
#include "Event/TriggersLive.hpp"
#include "Field/BackgroundLive.hpp"
#include "Field/BackgroundLiveState.hpp"
#include "Field/CameraLive.hpp"
#include "Field/CameraLiveState.hpp"
#include "Field/ChestInteractionsLive.hpp"
#include "Field/Doors.hpp"
#include "Field/GameModeLive.hpp"
#include "Field/GimmickPlacementLive.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/Input.hpp"
#include "Field/InteractionTargetLive.hpp"
#include "Field/Interactions.hpp"
#include "Field/InteractionsLive.hpp"
#include "Field/Mpd.hpp"
#include "Field/PlatformPlacementLive.hpp"
#include "Field/RoomLoadingLive.hpp"
#include "Field/RoomLoadingLiveState.hpp"
#include "Field/RoomRenderingLive.hpp"
#include "Field/TransitionsLiveState.hpp"
#include "Input/ControllerLive.hpp"
#include "Items/GearShortcuts.hpp"
#include "Items/ItemRecords.hpp"
#include "Items/LootLive.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/SceneNotificationsLive.hpp"
#include "Menu/Sounds.hpp"
#include "Menu/TextBox.hpp"
#include "Menu/TextBoxUpdateLive.hpp"
#include "Platform/Enhancements.hpp"
#include "Render/CameraViewLive.hpp"
#include "Render/DisplayControlLive.hpp"
#include "Render/DrawList.hpp"
#include "Render/FieldText.hpp"
#include "Render/FrameProjection.hpp"
#include "Render/GimImagesLive.hpp"
#include "Render/InterfaceArt.hpp"
#include "Render/PaletteAnimationLive.hpp"
#include "Render/Render.hpp"
#include "Render/ScreenOverlayLive.hpp"
#include "Render/UiPrimitives.hpp"
#include "Save/NativeMenu.hpp"
#include "State/Timers.hpp"

namespace VS::Boot {
namespace {
constexpr std::int32_t kGeometryOffsetX = 160;
constexpr std::int32_t kGeometryOffsetY = 112;
constexpr int kControllerSkippedFrame = -1;

void DrawQuickPrompt(Menu::Framework::Context& ctx) {
  using Menu::Framework::PackXy;
  const auto prompt = Game::Save::CurrentQuickPrompt();
  constexpr int kCenter = 160, kHeading = 90, kWarning = 106, kChoices = 124;
  constexpr std::uint32_t kWhite = 0xFFFFFF, kBlue = 0x502008;
  constexpr Menu::Framework::Layer kBackground{.slot = 3};
  constexpr Render::ScreenRect kPanel{32, 80, 256, 64};
  ctx.host.DrawGeometry(kBackground,
                        std::array{Render::SolidRectangle(kPanel, kBlue)});
  ctx.host.DrawCompactText({}, prompt.message, PackXy(kCenter, kHeading),
                           kWhite);
  if (prompt.load) {
    ctx.host.DrawCompactText({}, "$UNSAVED PROGRESS WILL BE LOST",
                             PackXy(kCenter, kWarning), kWhite);
  }
  const auto choices = !prompt.confirming ? "$OK"
                       : prompt.yes       ? "$NO    > YES"
                                          : "$> NO    YES";
  ctx.host.DrawCompactText({}, choices, PackXy(kCenter, kChoices), kWhite);
}

class LiveGameplayLoopHost final : public GameplayLoopHost {
 public:
  void InitializeGameplayOverlay() override {
    InitializeGameplayOverlayLive(LiveSessionState().game_entry_mode);
  }
  void FinishPendingZoneLoad() override {
    VS::Field::LiveFinishZoneLoad(
        VS::Field::pendingDestinationDoor.destination_zone_id);
  }
  bool FinishPendingRoomLoad() override {
    return VS::Field::LiveFinishRoomLoad(
        VS::Field::pendingDestinationDoor.destination_room_id);
  }
  void UnloadCurrentRoom() override { VS::Field::LiveUnloadCurrentRoom(); }
  void ReleaseZoneData() override { VS::Field::LiveReleaseZoneData(); }
  void ResetToTitle() override { ResetToTitleLive(); }

  [[nodiscard]] int GameEntryMode() const override {
    return LiveSessionState().game_entry_mode;
  }
  [[nodiscard]] FieldControlMode ControlMode() const override {
    return static_cast<FieldControlMode>(VS::Field::controlMode);
  }
  void SetControlMode(FieldControlMode mode) override {
    VS::Field::controlMode = static_cast<std::uint32_t>(mode);
  }
  [[nodiscard]] std::int32_t ActionFlowMode() const override {
    return static_cast<std::int32_t>(VS::Battle::actionFlowMode);
  }
  [[nodiscard]] ScreenTransitionStep TransitionStep() const override {
    return static_cast<ScreenTransitionStep>(VS::Field::screenTransitionStep);
  }
  [[nodiscard]] int TransitionAlpha() const override {
    return VS::Field::screenTransitionAlpha;
  }
  [[nodiscard]] bool IsMenuRequestQueued() const override {
    return VS::Field::isMenuRequestQueued != 0;
  }
  void SetMenuRequestQueued(bool queued) override {
    VS::Field::isMenuRequestQueued = queued ? 1 : 0;
  }
  [[nodiscard]] std::uint32_t ButtonsPressed() const override {
    const auto buttons = VS::Input::LiveButtons().pressed;
    return Field::LiveCameraControls().modern
               ? buttons & ~Field::kPadRightStickButton
               : buttons;
  }
  [[nodiscard]] std::uint32_t PreviousButtons() const override {
    return VS::Input::LiveButtons().previous;
  }
  [[nodiscard]] std::uint32_t ActorStateFlags(int slot) override {
    return VS::Actors::LiveActorStateFlags(slot);
  }
  [[nodiscard]] bool HasBattleActor(int slot) const override {
    return BattleActor(slot) != nullptr;
  }
  [[nodiscard]] std::int32_t ActorInteractionFlags(int slot) const override {
    const VS::Battle::Actor* actor = BattleActor(slot);
    return actor != nullptr ? actor->interaction_flags : 0;
  }
  [[nodiscard]] std::uint32_t AshleyActionRecoveryTimer() const override {
    return VS::Battle::characterState->stats->action_recovery_timer;
  }
  [[nodiscard]] std::uint32_t AshleyStatuses() const override {
    return static_cast<std::uint32_t>(
        VS::Battle::characterState->stats->statuses);
  }
  [[nodiscard]] bool IsAshleyWeaponDrawn() const override {
    return (VS::Battle::characterState->weapon_drawn & 1) != 0;
  }
  [[nodiscard]] int CameraYawDelta() const override {
    return VS::Field::sphericalCamera.motion.turn;
  }
  [[nodiscard]] int CameraDeltaMode() const override {
    return VS::Field::sphericalCamera.motion.zoom_mode;
  }
  [[nodiscard]] std::uint32_t EffectBusyFlags() const override {
    return static_cast<std::uint32_t>(VS::Effects::effectBusyFlags);
  }
  [[nodiscard]] bool IsFieldRenderingEnabled() const override {
    return VS::Field::LiveRoomRenderState().field_rendering_enabled;
  }
  [[nodiscard]] int TickSpeed() const override { return VS::State::tickSpeed; }

  bool PollControllers() override {
    if (VS::Input::UpdateLiveControllers() == kControllerSkippedFrame) {
      return false;
    }
    if (ControlMode() != FieldControlMode::kShortcutMenu ||
        TransitionStep() != ScreenTransitionStep::kIdle) {
      Game::Save::CancelQuickFile();
    }
    auto& gear = Items::LiveGear();
    gear.directions = 0;
    if (gear.enabled || gear.armor) {
      const auto mode = ControlMode();
      if (mode != FieldControlMode::kActionMenu) gear.rename_requested = false;
      if (TransitionStep() != ScreenTransitionStep::kIdle ||
          (mode != FieldControlMode::kExploration &&
           mode != FieldControlMode::kWeaponToggle &&
           !(mode == FieldControlMode::kShortcutMenu && gear.picking))) {
        gear.CancelSelection();
        gear.sheathing = gear.picking = false;
      }
    }
    return true;
  }
  void PollEncounterStop() override { EncounterPollStop(); }
  void BeginFrame() override {
    if (!VS::Render::GameFrameDrawList().OpenField()) {
      throw std::logic_error("cannot open gameplay frame");
    }
    VS::Render::GameFrameTextureCopies().Open();
    SelectFieldView();
  }
  void UpdateMovingPlatforms() override {
    static_cast<void>(VS::Field::UpdateLiveMovingPlatforms());
  }
  void CaptureAshleyPlacement() override {
    // Left unchanged when Ashley has no record, as the original's stack slot.
    static_cast<void>(
        VS::Actors::LiveActorPlacement(kAshleySlot, &ashley_placement_));
  }

  std::int32_t EvaluateRoomEventTriggers(std::int32_t request) override {
    return VS::Event::EvaluateRoomEventTriggersEntry(request, 0, nullptr, 0);
  }
  bool EvaluateActorRoomEventTrigger(int slot) override {
    return VS::Event::EvaluateLiveActorRoomEventTrigger(slot);
  }
  bool CheckAshleyTileTriggers() override {
    return VS::Field::CheckAshleyTileTriggersLive(kAshleySlot,
                                                  ashley_placement_.location);
  }
  bool TryTriggerFacingTileEvent(int slot) override {
    return VS::Field::TryTriggerFacingTileEventEntry(slot) != 0;
  }
  void BeginQueuedCutscene() override { Event::BeginLiveQueuedCutscene(); }
  void StartPreparedCutscene() override { Event::StartLivePreparedCutscene(); }
  void EndFieldCutscene() override { Event::EndLiveFieldCutscene(); }
  void UpdateEventPlayback() override {
    static_cast<void>(Event::UpdateLiveEventPlayback());
  }

  void UpdateAshleyMovementInput() override {
    VS::Actors::UpdateLiveAshleyMovementInput();
  }
  bool UpdateGearShortcuts(bool ready) override {
    auto& gear = Items::LiveGear();
    if (!gear.enabled && !gear.armor) return false;
    const auto& menu = Menu::Framework::SessionState();
    const auto* input = menu.controls ? menu.controls->input : nullptr;
    if (!menu.enhanced || !input ||
        menu.control.current_menu != Menu::Framework::kMenuClosed ||
        TransitionStep() != ScreenTransitionStep::kIdle) {
      return false;
    }
    switch (Items::UpdateLiveGear(*input, ready, IsAshleyWeaponDrawn(),
                                  TickSpeed())) {
      case Items::GearCommand::kOpenSets:
        BeginShortcutMenu();
        return true;
      case Items::GearCommand::kSheathe:
        BeginAshleyWeaponToggle();
        return true;
      case Items::GearCommand::kConsumed:
        return true;
      case Items::GearCommand::kNone:
        return false;
    }
    return false;
  }
  bool UpdateQuickFiles() override {
    namespace save = Game::Save;
    const auto& state = Menu::Framework::SessionState();
    if (!state.enhanced || !state.controls ||
        state.controls->settings.IsBase("quick-files")) {
      save::CancelQuickFile();
      return false;
    }
    if (!save::CurrentQuickPrompt().message.empty()) {
      switch (save::UpdateQuickFile(CanUseSaveShortcuts())) {
        case save::QuickResult::kClosed:
          EndShortcutMenu();
          break;
        case save::QuickResult::kResume:
          EnterBattleLive();
          break;
        case save::QuickResult::kWaiting:
          break;
      }
      return true;
    }
    const auto pressed = ButtonsPressed();
    if ((PreviousButtons() & Input::L2) == 0 ||
        (pressed != Input::L1 && pressed != Input::R1)) {
      return false;
    }
    if (CanUseSaveShortcuts()) {
      save::BeginQuickFile(pressed == Input::L1);
    } else {
      Menu::PlayInvalidSound();
    }
    return true;
  }
  bool UpdateArmorPicker() override {
    auto& gear = Items::LiveGear();
    if (!gear.picking) return false;
    if (!Items::UpdateLiveArmorPicker()) {
      EndShortcutMenu();
      if (gear.rename_requested) {
        constexpr int kRenameMenu = 8, kEventMode = 2;
        if (Menu::Framework::OpenLiveGameMenu(kRenameMenu, kEventMode)) {
          BeginBattleActionMenu();
        } else {
          gear.rename_requested = false;
          Menu::PlayInvalidSound();
        }
      }
    }
    return true;
  }
  RoomActorOutcome ExecuteQueuedActorCommands() override {
    return static_cast<RoomActorOutcome>(
        VS::Actors::ExecuteLiveQueuedActorCommands());
  }
  RoomActorOutcome UpdateRoomActorVitals() override {
    return static_cast<RoomActorOutcome>(Battle::UpdateLiveRoomActorVitals());
  }
  void SetRecoveryRewardMode(int recovery_reward_mode) override {
    VS::Battle::recoveryRewardMode = recovery_reward_mode;
  }
  void OpenPendingEnemyLoot() override {
    VS::Items::OpenLivePendingEnemyLoot();
  }
  void EnterFieldExplorationMode() override {
    VS::Field::LiveEnterFieldExplorationMode();
  }
  int FindInteractableGimmickAhead(int slot) override {
    const auto result = VS::Field::FindLiveInteractableGimmickAhead(slot);
    return result ? static_cast<int>(*result) : -1;
  }
  void BeginGimmickInteraction(int slot) override {
    static_cast<void>(VS::Field::BeginLiveGimmickInteraction(slot));
  }
  [[nodiscard]] bool AreGimmicksMoving() override {
    return VS::Field::AreLiveGimmicksMoving();
  }
  int FindNearestActorAhead(int slot, int horizontal_reach,
                            int vertical_reach) override {
    return VS::Actors::FindLiveNearestActorAhead(slot, horizontal_reach,
                                                 vertical_reach);
  }
  bool FindFacingRoomObject(int slot) override {
    facing_room_object_ = VS::Field::FindLiveFacingRoomObject(slot);
    return facing_room_object_.has_value();
  }
  bool InteractWithFacingRoomObject() override {
    return !facing_room_object_ ||
           VS::Field::InteractLiveRoomObject(*facing_room_object_) !=
               VS::Field::RoomObjectInteractionResult::kWait;
  }
  bool FindFacingUnlootedChest(int slot) override {
    facing_chest_ = VS::Field::FindLiveFacingUnlootedChest(slot);
    return facing_chest_.has_value();
  }
  void BeginFacingChestInteraction(int slot) override {
    if (!facing_chest_) {
      return;
    }
    static_cast<void>(
        VS::Field::BeginLiveChestInteraction(*facing_chest_, slot));
  }
  void BeginObjectInteractionWait() override {
    VS::Field::BeginObjectInteractionWaitEntry();
  }
  void EndObjectInteractionWait() override {
    VS::Field::EndObjectInteractionWaitEntry();
  }
  [[nodiscard]] bool IsSceneNotificationPending() override {
    return VS::Menu::IsLiveSceneNotificationPending() != 0;
  }
  void ReleaseSceneNotification() override {
    VS::Menu::ReleaseLiveSceneNotification();
  }
  void PlayCenteredSound(int channel_group, int sound) override {
    VS::Audio::LivePlaySfxCentered(channel_group, sound);
  }

  void BeginShortcutMenu() override {
    Items::LiveGear().CancelSelection();
    VS::Field::LiveBeginShortcutMenu();
  }
  void EndShortcutMenu() override { VS::Field::LiveEndShortcutMenu(); }
  void ShowShortcutHud() override { VS::Battle::ShowLiveShortcutHud(); }
  bool OpenShortcutMenu(int shortcut) override {
    return VS::Menu::Framework::OpenLiveShortcutMenu(shortcut) != 0;
  }
  bool OpenDataShortcut() override {
    namespace menu = Menu::Framework;
    const auto& state = menu::SessionState();
    if (!state.enhanced || !state.controls ||
        state.controls->settings.IsBase("data-shortcut")) {
      return false;
    }
    if (!CanUseSaveShortcuts()) {
      Menu::PlayInvalidSound();
      return false;
    }
    constexpr int kData = static_cast<int>(menu::Submenu::kData) + 1;
    return menu::OpenLiveGameMenu(kData, 0) != 0;
  }
  bool OpenGameMenu() override {
    return VS::Menu::Framework::OpenLiveGameMenu(0, 0) != 0;
  }
  void BeginBattleActionMenu() override {
    VS::Field::LiveBeginBattleActionMenu(0, 0);
  }
  void UpdateMenuOverlay() override {
    VS::Menu::Framework::UpdateLiveMenuOverlay();
  }
  int SelectActionMenu() override {
    action_menu_ = VS::Menu::Framework::LiveActionSelectionState();
    VS::Battle::actionSelection = action_menu_;
    return action_menu_->menu_status;
  }
  void DispatchActionMenuResult() override {
    VS::Field::LiveDispatchBattleActionMenuResult(action_menu_);
  }

  void TrackActionCameraTarget(int slot) override {
    VS::Field::LiveTrackActionCameraTarget(slot);
  }
  void UpdateCameraOrbitInput() override {
    VS::Field::LiveUpdateCameraOrbitInput();
  }
  void UpdateRoomActorMovement() override {
    VS::Actors::UpdateLiveRoomActorMovement();
  }
  void SetCameraPositionFromAngles() override {
    VS::Field::LiveSetCameraPositionFromAngles(
        &VS::Field::sphericalCamera.values);
  }
  void UpdateAshleyFollowCamera() override {
    static_cast<void>(VS::Field::LiveUpdateAshleyFollowCamera());
  }
  void BuildCameraView() override {
    SelectFieldView();
    namespace menu = Menu::Framework;
    const auto& state = menu::SessionState();
    const int screen = state.control.current_menu & menu::kMenuClosed;
    auto view = Battle::HudView::kField;
    if (state.enhanced && screen > 0 && screen < menu::kMenuClosing) {
      view = screen == static_cast<int>(menu::Submenu::kOptions) + 1
                 ? Battle::HudView::kOptions
                 : Battle::HudView::kMenu;
    }
    Battle::LiveHudEditor().BeginFrame(Render::LiveFieldSide(), view);
    VS::Field::LiveUpdateCameraFacingState();
    VS::Render::BuildLiveCameraViewMatrix(Field::LiveOrbitView());
  }
  void BeginFirstPersonView() override {
    VS::Field::LiveBeginFirstPersonView();
  }
  void UpdateFirstPersonViewEntry() override {
    VS::Field::LiveUpdateFirstPersonViewEntry();
  }
  void CheckFirstPersonViewExit() override {
    VS::Field::LiveCheckFirstPersonViewExit();
  }
  void UpdateFirstPersonCamera() override {
    VS::Field::LiveUpdateFirstPersonCamera();
  }
  void UpdateFirstPersonViewExit() override {
    VS::Field::LiveUpdateFirstPersonViewExit();
  }
  bool TrackInteractionCameraToAshley() override {
    return VS::Field::TrackInteractionCameraToAshleyEntry() != 0;
  }
  [[nodiscard]] bool IsCameraLookAtOnAshley() override {
    return VS::Field::LiveIsCameraLookAtOnAshley() != 0;
  }

  bool StepTrapCameraFocus() override {
    return VS::Field::StepTrapCameraFocusEntry() != 0;
  }
  bool WaitForChestCameraFocus() override {
    return VS::Field::WaitForChestCameraFocusEntry() != 0;
  }
  void DispatchTrapOrChestInteraction() override {
    VS::Field::DispatchTrapOrChestInteractionEntry();
  }
  [[nodiscard]] bool IsActionEffectBusy() override {
    return VS::Effects::LiveActionEffectBusyFlags() != 0;
  }
  void FinishTrapInteraction() override {
    VS::Field::FinishTrapInteractionEntry();
  }
  [[nodiscard]] bool IsChestAnimationReady() override {
    return VS::Field::IsChestAnimationReadyEntry() != 0;
  }
  void OpenChestContents() override { VS::Field::OpenChestContentsEntry(); }
  bool UpdateChestContentsSelection() override {
    return VS::Field::UpdateChestContentsSelectionEntry() != 0;
  }
  void FinishChestInteraction() override {
    VS::Field::FinishChestInteractionEntry();
  }
  void RebuildActorActionPlans() override {
    static_cast<void>(VS::Battle::Ai::RebuildLiveActorActionPlans(
        &VS::Battle::actionState->queue[0]));
  }
  void BeginPostActionRecovery(int recovery_reward_mode) override {
    VS::Battle::BeginLivePostActionRecovery(recovery_reward_mode);
  }

  [[nodiscard]] bool CanStartEffectTrack() override {
    return VS::Effects::LiveCanStartEffectTrack() != 0;
  }
  void StartEffectTrack() override {
    static_cast<void>(VS::Effects::LiveStartEffectTrack(0));
  }
  void EndAshleyStandaloneEffect() override {
    VS::Effects::LiveEndAshleyStandaloneEffect();
  }
  void BeginActorActionSelection(int slot, int action) override {
    VS::Battle::LiveBeginActorActionSelection(slot, action);
  }
  void BeginAshleyWeaponToggle() override {
    VS::Battle::BeginLiveAshleyWeaponToggle();
  }
  void StopAshleyDirectMovement() override {
    VS::Actors::SetDirectMovement(VS::Actors::ActorRecordMovementRequests(),
                                  kAshleySlot, 0, 0);
  }
  [[nodiscard]] bool IsAshleyActionAnimationBusy() override {
    return VS::Actors::IsLiveActorActionAnimationBusy(kAshleySlot) != 0;
  }
  void EndAshleyWeaponToggle() override {
    if (Items::FinishLiveGearSheathe()) {
      BeginAshleyWeaponToggle();
      return;
    }
    VS::Field::LiveEnterFieldExplorationMode();
  }
  void UpdateGimImages() override { VS::Render::UpdateLiveGimImages(); }

  void UpdateTargetingRiskPenalty() override {
    VS::Battle::UpdateLiveTargetingRiskPenalty();
  }
  void RunBattleActionFlow(BattleActionFlow flow) override {
    switch (flow) {
      case BattleActionFlow::kInitialTargetSelection:
        Battle::LiveUpdateInitialTargetSelection();
        break;
      case BattleActionFlow::kAreaSelection:
        Battle::LiveUpdateActionAreaSelection();
        break;
      case BattleActionFlow::kFinalTargetSelection:
        Battle::LiveUpdateFinalTargetSelection();
        break;
      case BattleActionFlow::kCameraZoom:
        Battle::LiveUpdateActionCameraZoom();
        break;
      case BattleActionFlow::kWaitEffectReady:
        Battle::WaitForLiveActionEffectReady();
        break;
      case BattleActionFlow::kStartReadyAnimation:
        Battle::StartLiveReadyActionAnimation();
        break;
      case BattleActionFlow::kAbilityTiming:
        VS::Battle::LiveUpdateBattleAbilityTiming();
        break;
      case BattleActionFlow::kFollowupEffects:
        VS::Battle::StartLiveActionPresentation();
        break;
      case BattleActionFlow::kWaitResolution:
        Battle::WaitForLiveActionResolution();
        break;
      case BattleActionFlow::kWaitTargetRecovery:
        Battle::WaitForLiveTargetRecovery();
        break;
      case BattleActionFlow::kFinishSequence:
        Battle::FinishLiveActionSequence();
        break;
      case BattleActionFlow::kLootResults:
        Battle::UpdateLiveLootResults();
        break;
      case BattleActionFlow::kAbilityUnlockDelay:
        Battle::UpdateLiveAbilityUnlockDelay();
        break;
      case BattleActionFlow::kAbilityUnlockResults:
        Battle::UpdateLiveAbilityUnlockResults();
        break;
      case BattleActionFlow::kIdle:
        break;
    }
  }
  void DrawSphere() override { Battle::LiveDrawSphere(); }

  void DrawRoomScenery() override {
    VS::Field::LiveDrawRoomBackground(nullptr);
    VS::Field::LiveDrawRoomScene();
    VS::Field::LiveAdvanceRoomAnimationClock();
    VS::Render::LiveFrameProjection().SetScreenOffset(kGeometryOffsetX,
                                                      kGeometryOffsetY);
  }
  void DrawRoomActors() override {
    VS::Actors::UpdateAndDrawLiveRoomActors(
        &VS::Render::FrameScratchpad().view_matrix);
    static_cast<void>(VS::Content::UpdateLiveActorAssetQueue());
    VS::Actors::SettleLiveActorLoads();
    Battle::LiveUpdateAndDrawFloatingLabels();
  }
  void UpdateEffectRuntime() override {
    VS::Effects::effectBusyFlags = VS::Effects::LiveUpdateEffectRuntime();
  }
  void DrawBattleHud() override {
    VS::Battle::DrawLiveBattleHud();
    if (!Game::Save::CurrentQuickPrompt().message.empty()) {
      Menu::Framework::WithLiveContext(DrawQuickPrompt);
      return;
    }
    auto& gear = Items::LiveGear();
    if (gear.picking) {
      Menu::Framework::WithLiveContext(Menu::Framework::DrawGearOverlay);
    } else if (!gear.notice.text.empty()) {
      auto& notice = gear.notice;
      Battle::DrawLiveGearNotice(notice.frame, notice.name, notice.text);
      notice.frame += TickSpeed() / 2;
      if (notice.frame >= Battle::kChainEndFrame) notice = {};
    }
  }
  void UpdateTextBoxes() override { VS::Menu::UpdateLiveTextBoxes(); }
  void UpdateTickTransitions() override {
    VS::Input::UpdateLiveVibrationPatterns();
    VS::Render::UpdateLiveBackgroundGradientTransition();
    VS::Render::UpdateLiveModelTintTransitions();
    VS::Render::UpdateLiveClutTransitions();
  }
  void DrawScreenOverlays() override {
    VS::Render::DrawLiveScreenTransition();
    VS::Render::DrawLiveFramebufferEffect();
  }
  void RunActorAiUpdateStages() override {
    VS::Battle::Ai::RunLiveActorAiUpdateStages();
  }
  void UpdateActorNavigationOverrides() override {
    VS::Battle::Ai::UpdateLiveActorNavigationOverrides();
  }
  void PresentFrame() override {
    namespace menu = VS::Menu::Framework;
    if (auto* field = Render::LiveFieldText()) {
      if (TransitionStep() == ScreenTransitionStep::kIdle &&
          menu::SessionState().control.current_menu == menu::kMenuClosed &&
          IsFieldRenderingEnabled()) {
        field->TrackScene(Field::zoneContext.zone_id,
                          Field::zoneContext.room_id,
                          static_cast<int>(ControlMode()), TickSpeed());
      } else {
        field->DiscardMotion();
      }
    }
    static_cast<void>(VS::Core::ElapsedFrameCounterTicks());
    VS::Render::PresentLiveFieldFrame();
    static_cast<void>(VS::Render::GameFrameDrawList().Close());
    static_cast<void>(VS::Render::GameFrameTextureCopies().Close());
  }
  MenuExit TakeMenuExit() override {
    namespace menu = VS::Menu::Framework;
    using Page = menu::CommandPage;
    auto& state = menu::SessionState();
    auto& panel = state.main_menu.panel;
    const bool title = panel.page == Page::kLeaveForTitle;
    if (!title && panel.page != Page::kLeaveForDesktop) return MenuExit::kNone;
    if (!state.enhanced || state.control.current_menu != 0 ||
        state.control.loading || menu::MenuOverlayRequest() ||
        menu::LiveFileScreenActive() ||
        ControlMode() != FieldControlMode::kActionMenu ||
        ActionFlowMode() != kActionMenuOpenFlow ||
        TransitionStep() != ScreenTransitionStep::kIdle) {
      Core::LogWarn("menu", "Exit cancelled: menu or transition busy");
      VS::Menu::PlayInvalidSound();
      panel = {.page = title ? Page::kConfirmTitle : Page::kConfirmDesktop};
      return MenuExit::kNone;
    }
    panel = {};
    Core::LogInfo("menu", "Confirmed exit to {}", title ? "title" : "desktop");
    Input::LiveControllerState().buttons = {};
    LiveSessionState().return_to_title_menu = title;
    return title ? MenuExit::kTitle : MenuExit::kDesktop;
  }

 private:
  bool CanUseSaveShortcuts() {
    namespace menu = Menu::Framework;
    constexpr auto kDataBit = 1U << static_cast<unsigned>(menu::Submenu::kData);
    return ControlMode() == FieldControlMode::kShortcutMenu &&
           LiveSessionState().gameplay_active && !IsMenuRequestQueued() &&
           TransitionStep() == ScreenTransitionStep::kIdle &&
           Event::LiveScriptVm().Phase() == Event::PlaybackPhase::kIdle &&
           menu::SessionState().control.current_menu == menu::kMenuClosed &&
           (Input::LiveSettings().menu_flags & kDataBit) != 0 &&
           !IsAshleyWeaponDrawn() &&
           (ActorStateFlags(kAshleySlot) & actor_state_flag::kLockedOrPosed) ==
               0 &&
           Game::Save::EnabledSavePoint();
  }

  void SelectFieldView() const {
    auto* field = Render::LiveFieldText();
    if (!field) return;
    namespace menu = VS::Menu::Framework;
    const auto& state = menu::SessionState();
    const auto mode = ControlMode();
    if (Field::isTiledBackgroundEnabled ||
        (mode == FieldControlMode::kCutscene && Render::LiveGimLayerActive())) {
      field->FrameFixedArt();
      return;
    }
    // Room entry and loot scripts can own the controls without taking the
    // camera.
    const bool authored =
        mode == FieldControlMode::kCutscene && Event::UsesAuthoredCamera() &&
        (!state.controls || state.controls->settings.IsBase("wide-scenes"));
    field->FrameScene(true, authored);
  }

  [[nodiscard]] static VS::Battle::Actor* BattleActor(int slot) {
    if (slot < 0 ||
        static_cast<std::size_t>(slot) >= std::size(VS::Battle::actors)) {
      return nullptr;
    }
    return VS::Battle::actors[slot];
  }

  VS::Actors::ActorLocationQuery ashley_placement_{};
  std::optional<VS::Field::RoomObjectTarget> facing_room_object_;
  std::optional<VS::Field::ChestTarget> facing_chest_;
  VS::Menu::Framework::ActionSelection* action_menu_ = nullptr;
};
}  // namespace

Input::MouseContext LiveMouseContext() {
  using Mouse = Input::MouseContext;
  if (Battle::LiveHudEditor().Editing()) return Mouse::kOff;
  if (!LiveSessionState().gameplay_active) return Mouse::kMenu;
  if (Field::screenTransitionStep != 0) return Mouse::kOff;
  if (Menu::Framework::SessionState().control.current_menu !=
      Menu::Framework::kMenuClosed) {
    return Mouse::kMenu;
  }
  switch (static_cast<FieldControlMode>(Field::controlMode)) {
    case FieldControlMode::kExploration:
      return Mouse::kField;
    case FieldControlMode::kFirstPersonView:
      return Mouse::kLook;
    case FieldControlMode::kActionMenu:
    case FieldControlMode::kCutscene:
      return Mouse::kMenu;
    case FieldControlMode::kBattleAction:
      return Battle::actionFlowMode >=
                         static_cast<int>(Field::kFlowChooseDirectTarget) &&
                     Battle::actionFlowMode <=
                         static_cast<int>(Field::kFlowChooseAreaTarget)
                 ? Mouse::kMenu
                 : Mouse::kOff;
    default:
      return Mouse::kOff;
  }
}

// decomp: BATTLE.PRG vs_battle_exec (src/BATTLE/BATTLE.PRG/146C.c:7558).
// Session transitions leave it by a nonlocal jump, so the loop state is
// trivially destructible and fresh on each entry.
void RunGameplayLoopLive() {
  static LiveGameplayLoopHost host;
  GameplayLoopState state;
  RunGameplayLoop(state, host);
}
}  // namespace VS::Boot
