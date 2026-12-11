#include "Field/InteractionTargetLive.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "Battle/Ai/Navigation.hpp"
#include "Battle/Ai/NavigationPrimitivesLive.hpp"
#include "Content/RoomNavigation.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/Interactions.hpp"
#include "Field/LoadedRoom.hpp"
#include "Items/ItemRecords.hpp"
#include "State/StateFlags.hpp"

using VS::Core::Math::SVECTOR;

namespace VS::Field {
namespace {

InteractionTargetState targetState;
std::uint64_t roomGeneration = 1;

std::span<FloorTrigger> TrapRecords() {
  RoomInstance* const room = CurrentRoomInstance();
  if (room == nullptr) {
    return {};
  }
  return room->floor_triggers;
}

std::span<VS::Items::TreasureChest> ChestRecords() {
  RoomInstance* const room = CurrentRoomInstance();
  if (room == nullptr) {
    return {};
  }
  return room->chests;
}

std::span<LockTrigger> LockRecords() {
  RoomInstance* const room = CurrentRoomInstance();
  if (room == nullptr) {
    return {};
  }
  return room->lock_triggers;
}

// A converted room's tiles and layers fit 16 bits, as its validation
// (Content::ValidateRoom) checks before the room loads.
RoomTriggerInfo TriggerInfo(const FloorTrigger& trigger, std::size_t index) {
  const Content::RoomFloorTrigger& record = trigger.record;
  return {.target = {static_cast<std::uint32_t>(index), roomGeneration},
          .kind = TriggerKind(record),
          .tile_x = static_cast<std::int16_t>(record.tile.x),
          .tile_z = static_cast<std::int16_t>(record.tile.z),
          .floor_layer = static_cast<std::int16_t>(record.layer)};
}

template <class Record>
std::optional<std::uint32_t> RecordIndex(std::span<Record> records,
                                         const Record* record) {
  for (std::size_t index = 0; index < records.size(); ++index) {
    if (&records[index] == record) {
      return static_cast<std::uint32_t>(index);
    }
  }
  return std::nullopt;
}

class LiveRoomTriggerActivationHost final : public TrapDisableHost {
 public:
  InteractionTargetDomain Domain() override {
    return {generation_, records_.size(), 0};
  }
  bool StoreActivation(TrapTarget target, std::uint8_t activation) override {
    if (!Valid()) return false;
    const auto index = ResolveTrapTarget(target, Domain());
    if (!index) return false;
    records_[*index].activation = activation;
    return true;
  }
  std::optional<TrapTarget> Find(const RoomTriggerTile& tile) override {
    if (!Valid()) return std::nullopt;
    return FindLiveRoomTriggerAtTile(tile);
  }
  std::optional<RoomTriggerTile> Tile(TrapTarget target) override {
    if (!Valid()) return std::nullopt;
    const auto index = ResolveTrapTarget(target, Domain());
    if (!index) return std::nullopt;
    const Content::RoomFloorTrigger& record = records_[*index].record;
    return RoomTriggerTile{record.tile.x, record.tile.z, record.layer};
  }
  bool MarkObstacle(const RoomTriggerTile& tile) override {
    constexpr auto kGridSide = VS::Battle::Ai::kNavigationGridSide;
    if (!Valid() || (VS::Battle::Ai::tileFlagMap != nullptr &&
                     (tile.x < 0 || tile.z < 0 || tile.x >= kGridSide ||
                      tile.z >= kGridSide))) {
      return false;
    }
    VS::Battle::Ai::MarkLiveAiTileDynamicObstacle(tile.x, tile.z);
    return Valid();
  }

 private:
  // The room the host was made for is still the current one.
  bool Valid() const {
    const std::span<FloorTrigger> current = TrapRecords();
    return generation_ == roomGeneration && records_.data() == current.data() &&
           records_.size() == current.size();
  }
  std::span<FloorTrigger> records_ = TrapRecords();
  std::uint64_t generation_ = roomGeneration;
};

}  // namespace

std::vector<RoomTriggerInfo> LiveActiveRoomTriggerInfo() {
  if (VS::State::stateFlags.floor_traps_disabled_20 != 0 ||
      VS::State::stateFlags.floor_traps_disabled_40 != 0) {
    return {};
  }
  const auto records = TrapRecords();
  std::vector<RoomTriggerInfo> result;
  result.reserve(records.size());
  for (std::size_t index = 0; index < records.size(); ++index) {
    result.push_back(TriggerInfo(records[index], index));
  }
  return result;
}

std::optional<TrapTarget> FindLiveRoomTriggerAtTile(
    const RoomTriggerTile& tile) {
  const auto records = TrapRecords();
  std::vector<RoomTriggerInfo> values;
  values.reserve(records.size());
  for (std::size_t index = 0; index < records.size(); ++index) {
    values.push_back(TriggerInfo(records[index], index));
  }
  return FindRoomTriggerAtTile(
      values, tile,
      VS::State::stateFlags.floor_traps_disabled_20 != 0 ||
          VS::State::stateFlags.floor_traps_disabled_40 != 0);
}

bool SetLiveRoomTriggerEnabled(std::optional<TrapTarget> target,
                               std::int32_t activation) {
  LiveRoomTriggerActivationHost host;
  return SetRoomTriggerEnabled(target, activation, host);
}

bool DisableLiveTrapAtPosition(TrapWorldPosition position) {
  LiveRoomTriggerActivationHost host;
  return DisableTrapAtPosition(position, host);
}

std::optional<TrapTarget> FindLiveTrapTarget(const FloorTrigger* record) {
  const auto index = RecordIndex(TrapRecords(), record);
  return index ? std::optional{TrapTarget{*index, roomGeneration}}
               : std::nullopt;
}

std::optional<ChestTarget> FindLiveChestTarget(
    const VS::Items::TreasureChest* record) {
  const auto index = RecordIndex(ChestRecords(), record);
  return index ? std::optional{ChestTarget{*index, roomGeneration}}
               : std::nullopt;
}

std::optional<RoomObjectTarget> FindLiveRoomObjectTarget(
    const LockTrigger* record) {
  const auto index = RecordIndex(LockRecords(), record);
  return index ? std::optional{RoomObjectTarget{*index, roomGeneration}}
               : std::nullopt;
}

FloorTrigger* ResolveLiveTrapTarget(TrapTarget target) {
  const auto records = TrapRecords();
  const auto index = ResolveTrapTarget(target, LiveInteractionTargetDomain());
  return index ? &records[*index] : nullptr;
}

VS::Items::TreasureChest* ResolveLiveChestTarget(ChestTarget target) {
  const auto records = ChestRecords();
  const auto index = ResolveChestTarget(target, LiveInteractionTargetDomain());
  return index ? &records[*index] : nullptr;
}

LockTrigger* ResolveLiveRoomObjectTarget(RoomObjectTarget target) {
  const auto records = LockRecords();
  const auto index =
      ResolveRoomObjectTarget(target, LiveInteractionTargetDomain());
  return index ? &records[*index] : nullptr;
}

InteractionTargetState& LiveInteractionTargetState() { return targetState; }

InteractionTargetDomain LiveInteractionTargetDomain() {
  return {roomGeneration, TrapRecords().size(), ChestRecords().size(),
          LockRecords().size()};
}

void InvalidateLiveInteractionTargets() {
  targetState.Clear();
  interactionFocus.actor_query = {};
  if (++roomGeneration == 0) {
    ++roomGeneration;
  }
}

}  // namespace VS::Field

VS::Field::FloorTrigger* VS::Field::RoomTriggerAtTileEntry(int x, int z,
                                                           int layer) {
  const auto target = VS::Field::FindLiveRoomTriggerAtTile({x, z, layer});
  return target ? VS::Field::ResolveLiveTrapTarget(*target) : nullptr;
}

void VS::Field::SetRoomTriggerEnabledEntry(VS::Field::FloorTrigger* selected,
                                           int activation) {
  if (selected == nullptr) {
    static_cast<void>(
        VS::Field::SetLiveRoomTriggerEnabled(std::nullopt, activation));
    return;
  }
  const auto target = VS::Field::FindLiveTrapTarget(selected);
  if (target) {
    static_cast<void>(VS::Field::SetLiveRoomTriggerEnabled(target, activation));
  }
}

void VS::Field::DisableTrapAtPositionEntry(SVECTOR* position) {
  if (position == nullptr) return;
  static_cast<void>(
      VS::Field::DisableLiveTrapAtPosition({position->vx, position->vz}));
}
