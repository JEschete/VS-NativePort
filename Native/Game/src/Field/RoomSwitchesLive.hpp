#pragma once

#include "Field/InteractionTarget.hpp"
#include "Field/RoomSwitches.hpp"

namespace VS::Field {
struct LockTrigger;
}  // namespace VS::Field
namespace VS::Items {
struct TreasureChest;
}  // namespace VS::Items

namespace VS::Field {
VS::Field::LockTrigger* InteractiveDoorAtTileEntry(int tile_x, int tile_z,
                                                   int floor_layer);
void MarkSigilDoorUnlockedEntry(int sigil_index);
void ToggleDoorCollisionEntry(VS::Field::LockTrigger* door);
int BeginDoorToggleEntry(VS::Field::LockTrigger* door);
int StartDoorAnimationEntry(VS::Field::LockTrigger* door);
int FinishDoorAnimationEntry(VS::Field::LockTrigger* door);
int IsRoomSigilDoorUnlockedEntry(int zone_id, int map_id,
                                 unsigned int sigil_index);
// The room "switches" are chest lids.
void ToggleRoomSwitchEntry(VS::Items::TreasureChest* chest);
void BeginSwitchToggleEntry(VS::Items::TreasureChest* chest);
std::optional<RoomObjectTarget> FindLiveInteractiveDoorAtTile(
    const RoomDoorTileQuery& query);
bool MarkLiveSigilDoorUnlocked(std::uint32_t sigil_index);
bool ToggleLiveDoorCollision(RoomObjectTarget target);
bool BeginLiveDoorToggle(RoomObjectTarget target);
bool StartLiveDoorAnimation(RoomObjectTarget target);
bool FinishLiveDoorAnimation(RoomObjectTarget target);
std::uint8_t LiveRoomSigilDoorUnlockByte(const SigilDoorRoomQuery& query);
bool BeginLiveChestSwitch(ChestTarget target);
bool ToggleLiveChestSwitch(ChestTarget target);
}  // namespace VS::Field
