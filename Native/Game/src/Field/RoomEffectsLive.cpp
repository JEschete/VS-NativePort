// Hand-maintained (tools/port/owned.csv).
#include "Field/RoomEffectsLive.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "Audio/SoundEffectBank.hpp"
#include "Content/RoomEffects.hpp"
#include "Core/Log.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Field/CollisionMapLive.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/LoadedRoom.hpp"
#include "Field/RoomEffects.hpp"
#include "Field/RoomLoading.hpp"
#include "Field/RoomLoadingLive.hpp"
#include "Render/RoomTextures.hpp"
#include "State/StateFlags.hpp"

namespace VS::Field {
namespace {
// The sound group the room bank's sounds play in.
constexpr int kRoomSoundGroup = 0x200;

// The current room's sound bank; null when no room is loaded or it has none.
const Audio::SoundEffectBank* SoundBank() {
  const RoomInstance* const instance = CurrentRoomInstance();
  return instance == nullptr ? nullptr : instance->sound_bank.get();
}

class LiveHost final : public RoomEffectHost {
 public:
  RoomGeometryState Geometry() override {
    RoomInstance* const instance = CurrentRoomInstance();
    if (instance == nullptr) {
      return {};
    }
    return {.records = instance->room.geometry.groups,
            .groups = instance->group_states};
  }
  std::span<const Content::RoomZoneTexture> ZoneImages() const override {
    return LiveRoomTextures().Images();
  }
  std::span<const Content::RoomTextureEffect> TextureEffects() override {
    const RoomInstance* const instance = CurrentRoomInstance();
    if (instance == nullptr) {
      return {};
    }
    return instance->room.effects.texture_effects;
  }
  std::span<const Content::RoomEffectScript> EffectScripts() override {
    const RoomInstance* const instance = CurrentRoomInstance();
    if (instance == nullptr) {
      return {};
    }
    return instance->room.effects.effect_scripts;
  }

  bool HasSoundBank() override { return SoundBank() != nullptr; }
  void PlayCenteredSound(std::int32_t sound_index) override {
    if (const Audio::SoundEffectBank* const bank = SoundBank()) {
      bank->PlayCentered(kRoomSoundGroup, static_cast<unsigned>(sound_index));
    }
  }
  void PlaySound(std::int32_t sound_index, std::int32_t pan,
                 std::int32_t volume) override {
    if (const Audio::SoundEffectBank* const bank = SoundBank()) {
      bank->Play(kRoomSoundGroup, static_cast<unsigned>(sound_index),
                 {.pan = pan, .volume = volume});
    }
  }
  void StopSound(std::int32_t sound_index) override {
    if (const Audio::SoundEffectBank* const bank = SoundBank()) {
      bank->Stop(kRoomSoundGroup, sound_index);
    }
  }
  void FadeSound(std::int32_t sound_index, std::int32_t volume,
                 std::int32_t fade_ticks) override {
    if (const Audio::SoundEffectBank* const bank = SoundBank()) {
      bank->FadeVolume(kRoomSoundGroup, sound_index,
                       {.target = volume, .ticks = fade_ticks});
    }
  }

  void MoveImage(const RoomImageRect& source, std::int32_t x,
                 std::int32_t y) override {
    if (source.w == 0 || source.h == 0) return;
    if (source.x < 0 ||
        source.x >= kZonePaletteColumn - kZoneTextureColumnShift ||
        source.y < kZoneTextureLineShift || source.w < 0 || source.h < 0 ||
        x < 0 || x >= kZonePaletteColumn - kZoneTextureColumnShift ||
        y < kZoneTextureLineShift) {
      Core::LogError("field",
                     "Room image move has no valid zone source or destination");
      return;
    }
    auto copied = LiveRoomTextures().Copy(
        {static_cast<std::int16_t>(source.x + kZoneTextureColumnShift),
         static_cast<std::int16_t>(source.y - kZoneTextureLineShift),
         static_cast<std::uint16_t>(source.w),
         static_cast<std::uint16_t>(source.h)},
        x + kZoneTextureColumnShift, y - kZoneTextureLineShift);
    if (!copied) {
      Core::LogError("field", "Room image move refused: {}", copied.error());
    }
  }

  std::optional<RoomEffectStorageId> ReserveObjectStorage(
      std::size_t bytes) override {
    void* storage = Core::Memory::AllocateLiveFromLowEnd(bytes);
    if (storage == nullptr) {
      return std::nullopt;
    }
    // The id is the block's address: an opaque handle, not an enumerator.
    // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
    return static_cast<RoomEffectStorageId>(
        reinterpret_cast<std::uintptr_t>(storage));
  }
  void ReleaseObjectStorage(RoomEffectStorageId storage) override {
    Core::Memory::FreeLiveFromLowEnd(
        reinterpret_cast<const void*>(static_cast<std::uintptr_t>(storage)));
  }

  std::uint16_t FloorHeightCode(int world_x, int world_z) override {
    return static_cast<std::uint16_t>(LiveFloorHeightAt(world_x, world_z));
  }
  bool FastForwarding() override {
    return VS::State::stateFlags.room_script_fast_forward != 0;
  }
};

int Flag(bool value) { return value ? 1 : 0; }
}  // namespace

RoomEffectState& LiveRoomEffectState() {
  static RoomEffectState state;
  return state;
}

bool LiveFindRoomGeometryGroup(int group_index) {
  LiveHost host;
  return FindRoomGeometryGroup(host.Geometry(), group_index) != nullptr;
}

int LiveShowRoomGeometryGroup(int group_index) {
  LiveHost host;
  return Flag(ShowRoomGeometryGroup(host.Geometry(), group_index));
}

int LiveHideRoomGeometryGroup(int group_index) {
  LiveHost host;
  return Flag(HideRoomGeometryGroup(host.Geometry(), group_index));
}

bool LiveSetRoomGeometryGroupPosition(int group_index,
                                      const RoomEffectPosition& position) {
  LiveHost host;
  return SetRoomGeometryGroupPosition(host.Geometry(), group_index, position);
}

int LiveSwapRoomGeometryGroupFlags(int first_group_index,
                                   int second_group_index) {
  LiveHost host;
  return Flag(SwapRoomGeometryGroupFlags(host.Geometry(), first_group_index,
                                         second_group_index));
}

int LiveAddRoomGeometryDepthBias(int group_index, int depth_bias) {
  LiveHost host;
  return Flag(
      AddRoomGeometryDepthBias(host.Geometry(), group_index, depth_bias));
}

int LiveDisableRoomGeometryGroup(int group_index) {
  LiveHost host;
  return Flag(DisableRoomGeometryGroup(host.Geometry(), group_index));
}

void LiveSwapRoomGeometryRedGreen(int group_index) {
  LiveHost host;
  SwapRoomGeometryRedGreen(host.Geometry(), group_index);
}

void LiveUpdateRoomEffects() {
  LiveHost host;
  UpdateRoomEffects(LiveRoomEffectState(), host);
}

void LiveInitializeRoomEffects() {
  LiveHost host;
  InitializeRoomEffects(LiveRoomEffectState(), host);
}

int LiveStartRoomEffect(int effect_index) {
  LiveHost host;
  return Flag(StartRoomEffect(LiveRoomEffectState(), host, effect_index));
}

int LiveReleaseRoomEffects() {
  LiveHost host;
  return Flag(ReleaseRoomEffects(LiveRoomEffectState(), host));
}

int LiveToggleRoomEffectUpdates(int effect_index) {
  return Flag(ToggleRoomEffectUpdates(LiveRoomEffectState(), effect_index));
}

int LiveIsRoomEffectActive(int effect_index) {
  return IsRoomEffectActive(LiveRoomEffectState(), effect_index);
}

void LiveFinishRoomDoorRotation(int effect_index) {
  LiveHost host;
  FinishRoomDoorRotation(LiveRoomEffectState(), host, effect_index);
}

void LiveFinishRoomTiltRotation(int effect_index) {
  LiveHost host;
  FinishRoomTiltRotation(LiveRoomEffectState(), host, effect_index);
}

void LiveDuckRoomEffectSound(int duck_enabled) {
  LiveHost host;
  DuckRoomEffectSound(LiveRoomEffectState(), host, duck_enabled != 0);
}

void LiveRestoreRoomEffectSoundVolume() {
  LiveHost host;
  RestoreRoomEffectSoundVolume(LiveRoomEffectState(), host);
}

void LiveRestartRoomEffectSound() {
  LiveHost host;
  RestartRoomEffectSound(LiveRoomEffectState(), host);
}
}  // namespace VS::Field
