#include "Field/RoomSwitchesLive.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <span>
#include <utility>
#include <vector>

#include "Audio/SfxLive.hpp"
#include "Content/RoomNavigation.hpp"
#include "Field/ChestInteractionsLive.hpp"
#include "Field/CollisionMap.hpp"
#include "Field/CollisionMapLive.hpp"
#include "Field/Doors.hpp"
#include "Field/GimmickAnimationQueueLive.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/InteractionTargetLive.hpp"
#include "Field/LoadedRoom.hpp"
#include "Field/MinimapScene.hpp"
#include "Field/Mpd.hpp"
#include "Field/Room.hpp"
#include "Field/RoomEffectsLive.hpp"
#include "Field/RoomSwitches.hpp"
#include "Items/ItemRecords.hpp"
#include "State/StateFlags.hpp"

namespace {

constexpr int kSwitchSoundGroup = 0x7E;
constexpr unsigned kMarkerByteShift = 8;
// Original800E849C-800E84AB: seven groups and their terminating boundary.
constexpr std::size_t kSigilRangeWords = 8;
static_assert(std::size(VS::Field::lockedDoorIndexRanges) >= kSigilRangeWords);
enum SigilPairByte : std::size_t {
  kFirstZone,
  kFirstMap,
  kSecondZone,
  kSecondMap
};

// A door's placement: the activation byte only says whether it is enabled.
VS::Field::RoomDoorPlacement DoorPlacement(const VS::Field::LockTrigger& door) {
  const auto& record = door.record;
  return {.tile_x = record.tile.x,
          .tile_z = record.tile.z,
          .floor_layer = record.layer,
          .kind = VS::Field::DoorKind(record),
          .activation = static_cast<std::uint8_t>(record.enabled ? 1 : 0)};
}

class LiveDoorCollisionHost final : public VS::Field::RoomDoorCollisionHost {
 public:
  explicit LiveDoorCollisionHost(VS::Field::RoomObjectTarget target)
      : target_(target) {}
  std::optional<VS::Field::RoomDoorPlacement> State() const override {
    const auto* door = VS::Field::ResolveLiveRoomObjectTarget(target_);
    if (door == nullptr) return std::nullopt;
    return DoorPlacement(*door);
  }
  void ToggleCell(const VS::Field::RoomDoorTileQuery& query,
                  std::uint8_t xor_mask) override {
    auto* cell = VS::Field::LiveCollisionCellAt(query.tile_x, query.tile_z,
                                                query.floor_layer);
    if (cell != nullptr) {
      cell->passability = VS::Field::PassabilityField(
          std::to_underlying(cell->passability) ^ xor_mask);
    }
  }

 private:
  VS::Field::RoomObjectTarget target_;
};

class LiveDoorAnimationHost final : public VS::Field::RoomDoorAnimationHost {
 public:
  explicit LiveDoorAnimationHost(VS::Field::RoomObjectTarget target)
      : target_(target) {}
  std::optional<VS::Field::RoomDoorAnimationState> State(
      VS::Field::DoorMember member) const override {
    const auto* door = Door(member);
    if (door == nullptr) return std::nullopt;
    const auto& record = door->record;
    return VS::Field::RoomDoorAnimationState{
        .placement = DoorPlacement(*door),
        .key_or_sigil =
            static_cast<std::uint16_t>(static_cast<std::int16_t>(record.item)),
        .open_value = door->open,
        .linked_index = record.linked_lock
                            ? static_cast<std::int16_t>(*record.linked_lock)
                            : std::int16_t{-1},
        .effect = static_cast<std::uint8_t>(record.open_effect),
        .busy = door->busy,
        .delay = door->delay};
  }
  bool QueueAvailable() const override {
    return VS::Field::ResolveLiveRoomObjectTarget(target_) != nullptr &&
           std::ranges::any_of(
               VS::Field::gimmickAnimationQueue,
               [](const auto& job) { return job.job_kind == 0; });
  }
  void PlaySound(std::int32_t sound) override {
    VS::Audio::LivePlaySfxCentered(kSwitchSoundGroup, sound);
  }
  void StartEffect(std::uint8_t effect) override {
    VS::Field::LiveStartRoomEffect(effect);
  }
  bool EffectActive(std::uint8_t effect) const override {
    return VS::Field::LiveIsRoomEffectActive(effect);
  }
  bool ToggleCollision(VS::Field::DoorMember member) override {
    const auto target = Target(member);
    return target && VS::Field::ToggleLiveDoorCollision(*target);
  }
  bool StoreBusy(VS::Field::DoorMember member, std::uint8_t busy) override {
    auto* door = Door(member);
    if (door == nullptr) return false;
    door->busy = busy;
    return true;
  }
  bool StoreDelay(std::uint8_t delay) override {
    auto* door = VS::Field::ResolveLiveRoomObjectTarget(target_);
    if (door == nullptr) return false;
    door->delay = delay;
    return true;
  }
  bool StoreOpen(VS::Field::DoorMember member, std::int16_t value,
                 std::uint8_t busy) override {
    auto* door = Door(member);
    if (door == nullptr) return false;
    door->busy = busy;
    door->open = value;
    return true;
  }
  bool Queue(VS::Field::GimmickAnimationKind kind) override {
    return VS::Field::QueueLiveGimmickAnimation(static_cast<int>(kind),
                                                target_);
  }
  void MarkSigil(std::uint32_t sigil_index) override {
    static_cast<void>(VS::Field::MarkLiveSigilDoorUnlocked(sigil_index));
  }

 private:
  std::optional<VS::Field::RoomObjectTarget> Target(
      VS::Field::DoorMember member) const {
    const auto* primary = VS::Field::ResolveLiveRoomObjectTarget(target_);
    if (primary == nullptr) return std::nullopt;
    if (member == VS::Field::DoorMember::kPrimary) return target_;
    const auto& link = primary->record.linked_lock;
    if (!link) return std::nullopt;
    const VS::Field::RoomObjectTarget linked{*link, target_.generation};
    return VS::Field::ResolveLiveRoomObjectTarget(linked) != nullptr
               ? std::optional{linked}
               : std::nullopt;
  }
  VS::Field::LockTrigger* Door(VS::Field::DoorMember member) const {
    const auto target = Target(member);
    return target ? VS::Field::ResolveLiveRoomObjectTarget(*target) : nullptr;
  }
  VS::Field::RoomObjectTarget target_;
};

using RoomPair = VS::Field::SigilDoorRoomPair;
using SigilPairs = std::array<RoomPair, VS::Field::kLockedDoorPairCount>;

SigilPairs LiveSigilPairs() {
  SigilPairs pairs{};
  for (std::size_t index = 0; index < pairs.size(); ++index) {
    const auto& original = VS::Field::lockedDoorRoomPairs[index];
    pairs[index] = {
        .first = {std::bit_cast<std::uint8_t>(original[kFirstZone]),
                  std::bit_cast<std::uint8_t>(original[kFirstMap])},
        .second = {std::bit_cast<std::uint8_t>(original[kSecondZone]),
                   std::bit_cast<std::uint8_t>(original[kSecondMap])}};
  }
  return pairs;
}

class LiveChestSwitchHost final : public VS::Field::RoomSwitchHost,
                                  public VS::Field::RoomSwitchStartHost {
 public:
  explicit LiveChestSwitchHost(VS::Field::ChestTarget target)
      : target_(target) {}
  std::optional<VS::Field::RoomSwitchState> State() const override {
    const auto* chest = VS::Field::ResolveLiveChestTarget(target_);
    if (chest == nullptr) {
      return std::nullopt;
    }
    const auto bytes = static_cast<std::uint16_t>(chest->toggle_state);
    return VS::Field::RoomSwitchState{
        .switch_value = static_cast<std::uint16_t>(chest->is_open),
        .marker_fade = static_cast<std::uint8_t>(bytes >> kMarkerByteShift),
        .activation = static_cast<std::uint8_t>(bytes),
        .effect_kind = chest->lid_rotation_id,
        .tile_x = chest->tile_x,
        .tile_z = chest->tile_z,
        .floor_layer = chest->layer};
  }
  void PlaySound(std::int32_t sound) override {
    VS::Audio::LivePlaySfxCentered(kSwitchSoundGroup, sound);
  }
  void StartEffect(std::int32_t kind) override {
    VS::Field::LiveStartRoomEffect(kind);
  }
  void StoreSwitch(std::uint16_t value, std::uint8_t marker) override {
    auto* chest = VS::Field::ResolveLiveChestTarget(target_);
    if (chest == nullptr) {
      return;
    }
    chest->is_open = static_cast<std::int16_t>(value);
    const auto activation = static_cast<std::uint8_t>(chest->toggle_state);
    chest->toggle_state = static_cast<std::int16_t>(
        (static_cast<std::uint16_t>(marker) << kMarkerByteShift) | activation);
  }
  void SetCellPassability(const VS::Field::RoomSwitchState& state,
                          std::uint8_t passability) override {
    auto* cell = VS::Field::LiveCollisionCellAt(state.tile_x, state.tile_z,
                                                state.floor_layer);
    if (cell != nullptr) {
      cell->passability = VS::Field::PassabilityField(passability);
    }
  }
  bool StoreStartState(std::uint8_t marker, std::uint8_t activation) override {
    auto* chest = VS::Field::ResolveLiveChestTarget(target_);
    if (chest == nullptr) {
      return false;
    }
    chest->toggle_state = static_cast<std::int16_t>(
        (static_cast<std::uint16_t>(marker) << kMarkerByteShift) | activation);
    return true;
  }
  bool QueueToggle() override {
    return VS::Field::QueueLiveGimmickAnimation(2, target_);
  }
  bool ToggleImmediately() override {
    return VS::Field::ToggleRoomSwitch(*this);
  }

 private:
  VS::Field::ChestTarget target_;
};

}  // namespace

namespace VS::Field {
bool ToggleLiveDoorCollision(RoomObjectTarget target) {
  LiveDoorCollisionHost host(target);
  return ToggleDoorCollision(host);
}
bool BeginLiveDoorToggle(RoomObjectTarget target) {
  LiveDoorAnimationHost host(target);
  return BeginDoorToggle(host);
}
bool StartLiveDoorAnimation(RoomObjectTarget target) {
  LiveDoorAnimationHost host(target);
  return StartDoorAnimation(host);
}
bool FinishLiveDoorAnimation(RoomObjectTarget target) {
  LiveDoorAnimationHost host(target);
  return FinishDoorAnimation(host);
}

std::optional<RoomObjectTarget> FindLiveInteractiveDoorAtTile(
    const RoomDoorTileQuery& query) {
  const RoomInstance* const room = CurrentRoomInstance();
  if (room == nullptr) return std::nullopt;
  std::vector<RoomDoorPlacement> doors;
  doors.reserve(room->lock_triggers.size());
  for (const auto& door : room->lock_triggers) {
    doors.push_back(DoorPlacement(door));
  }
  const auto index = InteractiveDoorAtTile(doors, query);
  return index ? std::optional{RoomObjectTarget{
                     static_cast<std::uint32_t>(*index),
                     LiveInteractionTargetDomain().generation}}
               : std::nullopt;
}

bool MarkLiveSigilDoorUnlocked(std::uint32_t sigil_index) {
  if (VS::Field::roomData.minimap_scene == nullptr) return false;
  const auto* scene =
      reinterpret_cast<const std::byte*>(VS::Field::roomData.minimap_scene);
  const auto room = CurrentSceneRoomAddress(
      {scene, VS::Field::roomData.header.minimap_scene_length});
  if (!room) return false;
  const auto pairs = LiveSigilPairs();
  const SigilDoorTables tables{
      std::span(VS::Field::lockedDoorIndexRanges).first(kSigilRangeWords),
      pairs};
  return MarkSigilDoorUnlocked(
      tables,
      {.zone_id = room->zone_id,
       .map_id = room->map_id,
       .sigil_index = sigil_index},
      std::as_writable_bytes(
          std::span(VS::State::stateFlags.sigil_doors_unlocked)));
}

std::uint8_t LiveRoomSigilDoorUnlockByte(const SigilDoorRoomQuery& query) {
  const auto pairs = LiveSigilPairs();
  const SigilDoorTables tables{
      std::span(VS::Field::lockedDoorIndexRanges).first(kSigilRangeWords),
      pairs};
  return RoomSigilDoorUnlockByte(
      tables, query,
      std::as_bytes(std::span(VS::State::stateFlags.sigil_doors_unlocked)));
}

bool BeginLiveChestSwitch(ChestTarget target) {
  LiveChestSwitchHost host(target);
  return BeginSwitchToggle(host);
}
bool ToggleLiveChestSwitch(ChestTarget target) {
  LiveChestSwitchHost host(target);
  return ToggleRoomSwitch(host);
}
}  // namespace VS::Field

void VS::Field::ToggleDoorCollisionEntry(VS::Field::LockTrigger* door) {
  const auto target = VS::Field::FindLiveRoomObjectTarget(door);
  if (target) static_cast<void>(VS::Field::ToggleLiveDoorCollision(*target));
}
int VS::Field::BeginDoorToggleEntry(VS::Field::LockTrigger* door) {
  const auto target = VS::Field::FindLiveRoomObjectTarget(door);
  return target && VS::Field::BeginLiveDoorToggle(*target);
}
int VS::Field::StartDoorAnimationEntry(VS::Field::LockTrigger* door) {
  const auto target = VS::Field::FindLiveRoomObjectTarget(door);
  return target && VS::Field::StartLiveDoorAnimation(*target);
}
int VS::Field::FinishDoorAnimationEntry(VS::Field::LockTrigger* door) {
  const auto target = VS::Field::FindLiveRoomObjectTarget(door);
  return target && VS::Field::FinishLiveDoorAnimation(*target);
}

// decomp: BATTLE.PRG func_8008BC04 (src/BATTLE/BATTLE.PRG/146C.c:16086).
VS::Field::LockTrigger* VS::Field::InteractiveDoorAtTileEntry(int tile_x,
                                                              int tile_z,
                                                              int floor_layer) {
  const auto target = VS::Field::FindLiveInteractiveDoorAtTile(
      {.tile_x = tile_x, .tile_z = tile_z, .floor_layer = floor_layer});
  return target ? VS::Field::ResolveLiveRoomObjectTarget(*target) : nullptr;
}

// decomp: BATTLE.PRG func_8008E6DC (src/BATTLE/BATTLE.PRG/146C.c:17278).
void VS::Field::MarkSigilDoorUnlockedEntry(int sigil_index) {
  static_cast<void>(VS::Field::MarkLiveSigilDoorUnlocked(
      static_cast<std::uint32_t>(sigil_index)));
}

// decomp: BATTLE.PRG func_8008E7BC (src/BATTLE/BATTLE.PRG/146C.c:17298).
int VS::Field::IsRoomSigilDoorUnlockedEntry(int zone_id, int map_id,
                                            unsigned int sigil_index) {
  return VS::Field::LiveRoomSigilDoorUnlockByte(
      {.zone_id = zone_id, .map_id = map_id, .sigil_index = sigil_index});
}

// decomp: BATTLE.PRG func_8008D658 (src/BATTLE/BATTLE.PRG/146C.c:16757).
void VS::Field::ToggleRoomSwitchEntry(VS::Items::TreasureChest* chest) {
  const auto target = VS::Field::FindLiveChestTarget(chest);
  if (target) static_cast<void>(VS::Field::ToggleLiveChestSwitch(*target));
}

// decomp: BATTLE.PRG func_8008D5FC (src/BATTLE/BATTLE.PRG/146C.c:16744).
void VS::Field::BeginSwitchToggleEntry(VS::Items::TreasureChest* chest) {
  const auto target = VS::Field::FindLiveChestTarget(chest);
  if (target) static_cast<void>(VS::Field::BeginLiveChestSwitch(*target));
}
