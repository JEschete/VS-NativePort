// Hand-maintained (tools/port/owned.csv).
#include "Field/RoomEffectsLive.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "Audio/SoundEffectBank.hpp"
#include "Content/RoomEffects.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Field/CollisionMapLive.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/LoadedRoom.hpp"
#include "Field/Mpd.hpp"
#include "Field/Room.hpp"
#include "Field/RoomEffects.hpp"
#include "Field/RoomEffectsCore.hpp"
#include "Legacy/Psx.hpp"
#include "State/StateFlags.hpp"

using VS::Legacy::RECT;

// The polygon bytes the typed room effects rewrite in place, as the legacy
// views and renderer read them.
static_assert(sizeof(RECT) == sizeof(VS::Field::RoomImageRect));
static_assert(offsetof(RECT, x) == offsetof(VS::Field::RoomImageRect, x));
static_assert(offsetof(RECT, y) == offsetof(VS::Field::RoomImageRect, y));
static_assert(offsetof(RECT, w) == offsetof(VS::Field::RoomImageRect, w));
static_assert(offsetof(RECT, h) == offsetof(VS::Field::RoomImageRect, h));
static_assert(offsetof(VS::Field::MpdPolygonUvView, type) ==
              VS::Field::room_effects::kPolygonTypeOffset);
static_assert(offsetof(VS::Field::MpdPolygonUvView, u0) ==
              VS::Field::room_effects::kPolygonUOffsets[0]);
static_assert(offsetof(VS::Field::MpdPolygonUvView, u1) ==
              VS::Field::room_effects::kPolygonUOffsets[1]);
static_assert(offsetof(VS::Field::MpdPolygonUvView, u2) ==
              VS::Field::room_effects::kPolygonUOffsets[2]);
static_assert(offsetof(VS::Field::MpdPolygonUvView, u3) ==
              VS::Field::room_effects::kPolygonUOffsets.back());
static_assert(offsetof(VS::Field::MpdPolygonUvView, v0) ==
              VS::Field::room_effects::kPolygonVOffsets[0]);
static_assert(offsetof(VS::Field::MpdPolygonUvView, v1) ==
              VS::Field::room_effects::kPolygonVOffsets[1]);
static_assert(offsetof(VS::Field::MpdPolygonUvView, v2) ==
              VS::Field::room_effects::kPolygonVOffsets[2]);
static_assert(offsetof(VS::Field::MpdPolygonUvView, v3) ==
              VS::Field::room_effects::kPolygonVOffsets.back());
static_assert(sizeof(VS::Field::MpdPolygonUvView) ==
              VS::Field::room_effects::kQuadUvExtent);
static_assert(sizeof(VS::Field::MpdTriangleColorView) ==
              VS::Render::kRoomTriangleRecordBytes);
static_assert(sizeof(VS::Field::MpdQuadColorView) ==
              VS::Render::kRoomQuadRecordBytes);
static_assert(offsetof(VS::Field::MpdTriangleColorView, red1) ==
              VS::Field::room_effects::kPolygonRedOffsets[0]);
static_assert(offsetof(VS::Field::MpdTriangleColorView, green1) ==
              VS::Field::room_effects::kPolygonRedOffsets[0] + 1);
static_assert(offsetof(VS::Field::MpdTriangleColorView, red2) ==
              VS::Field::room_effects::kPolygonRedOffsets[1]);
static_assert(offsetof(VS::Field::MpdTriangleColorView, green2) ==
              VS::Field::room_effects::kPolygonRedOffsets[1] + 1);
static_assert(offsetof(VS::Field::MpdTriangleColorView, red3) ==
              VS::Field::room_effects::kPolygonRedOffsets[2]);
static_assert(offsetof(VS::Field::MpdTriangleColorView, green3) ==
              VS::Field::room_effects::kPolygonRedOffsets[2] + 1);
static_assert(offsetof(VS::Field::MpdQuadColorView, red1) ==
              VS::Field::room_effects::kPolygonRedOffsets[0]);
static_assert(offsetof(VS::Field::MpdQuadColorView, red2) ==
              VS::Field::room_effects::kPolygonRedOffsets[1]);
static_assert(offsetof(VS::Field::MpdQuadColorView, red3) ==
              VS::Field::room_effects::kPolygonRedOffsets[2]);
static_assert(offsetof(VS::Field::MpdQuadColorView, red4) ==
              VS::Field::room_effects::kPolygonRedOffsets.back());
static_assert(offsetof(VS::Field::MpdQuadColorView, green4) ==
              VS::Field::room_effects::kPolygonRedOffsets.back() + 1);

namespace VS::Field {
namespace {
// The sound group the room bank's sounds play in.
constexpr int kRoomSoundGroup = 0x200;

// The current room's sound bank; null when no room is loaded or it has none.
const Audio::SoundEffectBank* SoundBank() {
  const RoomInstance* const instance = CurrentRoomInstance();
  return instance == nullptr ? nullptr : instance->sound_bank.get();
}

// The geometry section the room loader filled: empty when it is missing or
// its length is not positive, as the original's (int)length > 0 tests.
std::span<std::byte> GeometrySection(void* data, std::uint32_t length) {
  if (data == nullptr || static_cast<std::int32_t>(length) <= 0) {
    return {};
  }
  return {static_cast<std::byte*>(data), length};
}

class LiveHost final : public RoomEffectHost {
 public:
  std::span<std::byte> Geometry() override {
    return GeometrySection(VS::Field::roomData.geometry,
                           VS::Field::roomData.header.geometry_length);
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
    RECT rect{source.x, source.y, source.w, source.h};
    VS::Legacy::MoveImage(&rect, x, y);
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

int* LiveFindRoomGeometryGroup(int group_index) {
  LiveHost host;
  const auto geometry = host.Geometry();
  const auto group = FindRoomGeometryGroup(geometry, group_index);
  if (!group) {
    return nullptr;
  }
  return reinterpret_cast<int*>(geometry.subspan(*group).data());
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
