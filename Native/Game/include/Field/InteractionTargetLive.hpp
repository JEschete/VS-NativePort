#pragma once

#include <optional>
#include <vector>

#include "Field/InteractionTarget.hpp"

namespace VS::Items {
struct TreasureChest;
}

namespace VS::Field {
struct FloorTrigger;
struct LockTrigger;
}  // namespace VS::Field
namespace VS::Core::Math {
struct SVECTOR;
}  // namespace VS::Core::Math

namespace VS::Field {

// The current room instance's floor triggers (RoomInstance::floor_triggers),
// chests and locked doors (RoomInstance::lock_triggers), addressed by targets
// that a room change invalidates.
std::vector<RoomTriggerInfo> LiveActiveRoomTriggerInfo();
std::optional<TrapTarget> FindLiveRoomTriggerAtTile(
    const RoomTriggerTile& tile);
bool SetLiveRoomTriggerEnabled(std::optional<TrapTarget> target,
                               std::int32_t activation);
bool DisableLiveTrapAtPosition(TrapWorldPosition position);

std::optional<TrapTarget> FindLiveTrapTarget(
    const VS::Field::FloorTrigger* record);
std::optional<ChestTarget> FindLiveChestTarget(
    const VS::Items::TreasureChest* record);
std::optional<RoomObjectTarget> FindLiveRoomObjectTarget(
    const VS::Field::LockTrigger* record);
VS::Field::FloorTrigger* ResolveLiveTrapTarget(TrapTarget target);
VS::Items::TreasureChest* ResolveLiveChestTarget(ChestTarget target);
VS::Field::LockTrigger* ResolveLiveRoomObjectTarget(RoomObjectTarget target);
InteractionTargetState& LiveInteractionTargetState();
InteractionTargetDomain LiveInteractionTargetDomain();
void InvalidateLiveInteractionTargets();

// The original BATTLE.PRG entries over the typed queries above.
VS::Field::FloorTrigger* RoomTriggerAtTileEntry(int x, int z, int layer);
void SetRoomTriggerEnabledEntry(VS::Field::FloorTrigger* selected,
                                int activation);
void DisableTrapAtPositionEntry(VS::Core::Math::SVECTOR* position);

}  // namespace VS::Field
