// Hand-maintained (tools/port/owned.csv).
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <stdexcept>

#include "Actors/ActorSpawningLive.hpp"
#include "Actors/AppearanceLive.hpp"
#include "Actors/ModelRenderingLive.hpp"
#include "Audio/SoundBanksLive.hpp"
#include "Battle/AbilityState.hpp"
#include "Battle/Action.hpp"
#include "Battle/ActionFlow.hpp"
#include "Battle/ActionOutcomesLive.hpp"
#include "Battle/Ai/ActorCleanupLive.hpp"
#include "Battle/CombatActionLive.hpp"
#include "Battle/Damage.hpp"
#include "Boot/SessionLive.hpp"
#include "Content/NativeImage.hpp"
#include "Content/OverlayWorkspaceLive.hpp"
#include "Content/SystemImages.hpp"
#include "Content/SystemResourcesLive.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Core/Memory/WordCopyLive.hpp"
#include "Effects/EffectResourcesLive.hpp"
#include "Effects/EffectRuntimeLive.hpp"
#include "Effects/Runtime.hpp"
#include "Event/ScriptVmLive.hpp"
#include "Field/CameraLive.hpp"
#include "Field/CameraLiveState.hpp"
#include "Field/GameModeLiveState.hpp"
#include "Field/Interactions.hpp"
#include "Field/RoomLoadingLive.hpp"
#include "Field/RoomLoadingLiveState.hpp"
#include "Field/RoomRenderingLive.hpp"
#include "Field/RoomStateLive.hpp"
#include "Field/TransitionsLive.hpp"
#include "Field/TransitionsLiveState.hpp"
#include "Input/ControllerLive.hpp"
#include "Items/LootLiveState.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Render/Camera.hpp"
#include "Render/CameraViewLive.hpp"
#include "Render/DisplayControlLive.hpp"
#include "Render/FieldText.hpp"
#include "Render/Frame.hpp"
#include "Render/GimImagesLive.hpp"
#include "Render/PaletteAnimationLive.hpp"
#include "Render/Render.hpp"
#include "Render/ScreenOverlayLive.hpp"
#include "Render/TexturePagesLive.hpp"
#include "Render/UiPacketsLive.hpp"
#include "State/GameClockLive.hpp"
#include "State/Location.hpp"
#include "State/SceneTimerLive.hpp"
#include "State/Timers.hpp"

using VS::Core::Math::VECTOR;

using VS::Battle::ActionState;
using VS::Legacy::SetDrawStp;

namespace VS::Boot {
namespace {
constexpr std::uint32_t kInterfacePaletteRow = 15;

void UploadSystemImage(const Content::NativeImage& image,
                       std::uint32_t position) {
  auto pixels = Content::PackedWords(image);
  const auto width = image.width / Content::PixelsPerHalfword(image.depth);
  if (width == 0) throw std::runtime_error("empty battle image row");
  // Only the font pages own trailing palette rows. The other indexed PNGs
  // carry preview colors, not a second live copy of their palette owner.
  if (image.palettes.size() > 1) {
    const auto colors = Content::PaletteWords(image);
    pixels.insert(pixels.end(), colors.begin(), colors.end());
  }
  const auto size = Menu::Framework::PackXy(
      static_cast<int>(width), static_cast<int>(pixels.size() / width));
  Render::UploadLiveImageRectangle(static_cast<int>(position), pixels.data(),
                                   static_cast<int>(size));
}

class LiveGameplayOverlayHost final : public GameplayOverlayHost {
 public:
  void ResetAudioSlots() override { VS::Audio::LiveResetSoundSlots(); }
  void ResetGameHeap() override { ResetLiveSessionHeap(); }
  void InitializeOrderingTables(
      const GameplayOverlayDefaults& defaults) override {
    using VS::Render::FrameMemory;
    VS::Render::SetLegacyFrameMemory(FrameMemory::kPrimitives, 1, nullptr, 0);
    VS::Render::SetLegacyFrameMemory(FrameMemory::kPrimitives, 0, nullptr, 0);
    for (std::size_t i = 0; i < 2; ++i) {
      void* const table = VS::Core::Memory::AllocateLiveFromLowEnd(
          defaults.ordering_table_bytes);
      if (table == nullptr) {
        VS::Core::Errorf("boot",
                         "failed to allocate gameplay ordering table %u",
                         static_cast<unsigned>(i));
        std::abort();
      }
      VS::Render::SetLegacyFrameMemory(FrameMemory::kOrderingTable, i, table,
                                       defaults.ordering_table_bytes);
    }
    SetDrawStp(&VS::Render::legacyMaskBitOffPackets[0], 0);
    SetDrawStp(&VS::Render::legacyMaskBitOffPackets[1], 0);
    SetDrawStp(&VS::Render::legacyMaskBitOnPackets[0], 1);
    SetDrawStp(&VS::Render::legacyMaskBitOnPackets[1], 1);
  }
  void InitializePaletteAnimation() override {
    VS::Render::InitializeLiveClutAnimation();
  }
  void InitializeRoomTransitionPrimitives() override {
    VS::Field::LiveInitializeRoomTransitionPrimitives();
  }
  void InitializeFramebufferEffect() override {
    VS::Render::InitializeLiveFramebufferEffect();
  }
  void InitializeScriptOpcodeTable() override {
    if (!VS::Event::InitializeLiveScriptOpcodeTable()) {
      VS::Core::Errorf("boot", "Native event VM initialization refused");
      std::abort();
    }
  }
  void InitializeEffectRuntime() override {
    VS::Effects::LiveInitEffectRuntime();
  }
  void InitializeRoomRuntimeState() override {
    VS::Field::LiveInitializeRoomRuntimeState();
  }
  void InitializeActorModelResources() override {
    VS::Actors::InitializeLiveActorModelResources();
  }
  void InitializeTexturePages() override {
    // A Game Over reload can still own the previous scene's caption.
    VS::Render::ForgetLiveGimImages();
    VS::Render::InitializeLiveTexturePages();
  }
  void ResetOverlayWorkspaceOwner() override {
    VS::Content::overlayWorkspaceOwner = 0;
  }
  void LoadSystemResources() override {
    using enum Content::SystemImage;
    using Menu::Framework::PackXy;
    const auto images = Content::LoadLiveSystemResources();
    if (!images) throw std::runtime_error(images.error());
    if (!Effects::BindLiveSystemEffectImages(images->Get(kEffects),
                                             images->Get(kEffectPalette))) {
      throw std::runtime_error("battle effect image binding refused");
    }
    if (auto* text = Render::LiveFieldText()) {
      text->BindInterface(*images);
      text->BindFont(images->Get(kPrimaryFont), images->Get(kSecondaryFont));
    }
    // The old blocking load completed on one game clock update, before upload.
    State::UpdateLivePlayTimeAndLoading();
    UploadSystemImage(images->Get(kHud), PackXy(768, 0));
    UploadSystemImage(images->Get(kMenu), PackXy(448, 256));
    if (!Render::LoadLiveClutRow(kInterfacePaletteRow, 0,
                                 images->Get(kInterfacePalette).texels)) {
      throw std::runtime_error("battle interface palette upload refused");
    }
    UploadSystemImage(images->Get(kLeftGrid), PackXy(32, 256));
    UploadSystemImage(images->Get(kRightGrid), PackXy(160, 256));
    Menu::Framework::InitLiveGameInterface();
    UploadSystemImage(images->Get(kPrimaryFont), PackXy(832, 0));
    UploadSystemImage(images->Get(kSecondaryFont), PackXy(896, 0));
    UploadSystemImage(images->Get(kDebugFont), PackXy(960, 66));
  }
  void InitializeActorAiHook() override {
    VS::Battle::Ai::InitializeLiveActorAiExtensionHook();
  }
  void ResetVibrationPatterns() override {
    VS::Input::ResetLiveVibrationPatterns();
  }
  void ApplyLearnedActionUnlocks() override {
    VS::Battle::ApplyLearnedActionUnlocks();
  }
  void ApplyGameplayDefaults(const GameplayOverlayDefaults& defaults) override {
    VS::Field::zoneContext.scene_id = 0;
    VS::Field::zoneContext.reserved38 = 0;
    VS::Field::zoneContext.room_id = 0;
    VS::Field::zoneContext.zone_id = 0;
    VS::Field::LiveForgetFileReads();
    VS::Field::zoneContext.music_slot = 0;
    VS::Field::zoneContext.music_id = 0;
    VS::Field::zoneContext.music_fade_enabled =
        defaults.zone_music_fade_enabled ? 1 : 0;
    VS::Field::pendingDestinationDoor = VS::State::savedEntryDoor;
    VS::Field::screenTransitionEffect = defaults.transition_effect;
    VS::Field::screenTransitionStep = defaults.transition_step;
    VS::Field::screenTransitionSpeed = defaults.transition_speed;
    VS::Field::screenTransitionWipeAngle = defaults.transition_wipe_angle;
    VS::Field::isInteractionPaused = defaults.interaction_paused ? 1 : 0;
    VS::Items::lootListHead = nullptr;
    // The original also cleared the write-only D_800F1874 (18.c:570).
    VS::Field::controlMode = defaults.field_control_mode;
    VS::State::SetLiveTickSpeed(defaults.tick_speed);
    VS::Render::SetLiveCameraProjectionDistance(defaults.projection_distance);
    VS::Render::SetLiveCameraNearClip(defaults.near_clip);
    VS::State::sceneTimer.mode = VS::State::kSceneTimerStopped;
    VS::State::sceneTimer.time = {};
    VS::Field::zoneContext.scene_id =
        VS::State::savedEntryDoor.required_flag_id;
    VS::Field::cameraTransition = nullptr;
    VS::Field::LiveResetCameraToAshley();
    VS::Render::SetLiveCameraFarClip(defaults.far_clip, 1);
    VS::Field::sphericalCamera.motion.target_yaw = defaults.camera_pitch_delta;
    VS::Field::sphericalCamera.values.yaw = defaults.camera_yaw;
    VS::Field::sphericalCamera.values.pitch = defaults.camera_pitch;
    VS::Field::sphericalCamera.preferred_distance = defaults.camera_distance;
    VS::Field::sphericalCamera.values.distance = defaults.camera_distance;
    VS::Field::sphericalCamera.motion.turn = defaults.camera_yaw_delta;
    VS::Field::sphericalCamera.motion.turn_speed =
        defaults.camera_distance_delta;
    VS::Field::sphericalCamera.motion.zoom_mode = defaults.camera_delta_mode;
    VS::Field::sphericalCamera.zoom_velocity = defaults.camera_zoom_velocity;
  }
  void SetRoomActorScale(const VS::Core::Math::Vec3& scale) override {
    VECTOR legacy_scale{scale.x, scale.y, scale.z, 0};
    VS::Actors::SetLiveRoomActorScale(&legacy_scale);
  }
  void ClearActorSlots(std::size_t slot_count) override {
    constexpr std::size_t kActorCapacity = std::size(VS::Battle::actors);
    if (slot_count > kActorCapacity) {
      VS::Core::Errorf("boot",
                       "gameplay actor slot count %u exceeds capacity %u",
                       static_cast<unsigned>(slot_count),
                       static_cast<unsigned>(kActorCapacity));
      std::abort();
    }
    VS::Actors::ResetLiveActorHandles();
    for (std::size_t i = 0; i < slot_count; ++i) {
      VS::Battle::actors[i] = nullptr;
    }
  }
  void SpawnAshleyWithEquipment() override {
    VS::Actors::SpawnLiveAshleyWithEquipment();
  }
  void AllocateBattleActionState() override {
    VS::Battle::CreateLiveActionState();
  }
  void SetFieldRenderingEnabled(bool enabled) override {
    VS::Field::LiveSetFieldRenderingEnabled(enabled ? 1 : 0);
  }
  void ConfigureFieldDisplay(const GameplayOverlayDefaults& defaults) override {
    VS::Render::ConfigureLiveFieldDisplay(
        defaults.display_width, defaults.display_height,
        defaults.projection_distance, defaults.display_x, defaults.display_y,
        defaults.display_mode);
  }
};

LiveGameplayOverlayHost liveGameplayOverlayHost;
}  // namespace

void InitializeGameplayOverlayLive([[maybe_unused]] int start_state) {
  InitializeGameplayOverlay(liveGameplayOverlayHost);
}
}  // namespace VS::Boot
