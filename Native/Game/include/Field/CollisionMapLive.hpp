#pragma once
// Hand-maintained (tools/port/owned.csv).
#include <cstdint>
#include <optional>
#include <span>

#include "Content/RoomNavigation.hpp"
#include "Field/CollisionMap.hpp"
#include "Field/PlatformPlacement.hpp"

namespace VS::Core::Math {
struct SVECTOR;
}  // namespace VS::Core::Math

// Binds the typed room collision map rules (CollisionMap.hpp) to the current
// room instance (its tile cells and height samples, LoadedRoom.hpp) and the
// gimmick and actor tables. Cells come back as pointers into the instance's
// tile cells or platform decks so callers can change them; a missing cell is
// null.
namespace VS::Field {
[[nodiscard]] CollisionRoomInputs CaptureLiveCollisionRoomInputs();

// The room instance's tile cells; empty when no room is loaded.
std::span<Content::RoomTileCell> LiveRoomCollisionCells();
int LiveCollisionMapDimensions(int unused);
// The current room instance's camera bounds; nullopt when no room is loaded,
// the room has none, or they do not fit the zone context (logged).
std::optional<CameraBounds> LiveRoomCameraBounds();
Content::RoomTileCell* LiveCollisionCellAt(unsigned int tile_x,
                                           unsigned int tile_z, int layer);
// For the readers the original let dereference a missed lookup: never null,
// a missing cell reads as a shared kAbsentCellWord cell (#288).
const Content::RoomTileCell* LiveCollisionCellOrAbsent(unsigned int tile_x,
                                                       unsigned int tile_z,
                                                       int layer);
// Returns 1 when a cell was changed; a cell outside the tables is refused.
int SetLiveCollisionCellBlocked(int tile_x, int tile_z, int layer, int blocked);
Content::RoomTileCell* FindLiveCollisionCellAtPosition(
    const VS::Core::Math::SVECTOR* position, int layer);

std::int16_t LiveInterpolatedFloorHeight(int world_x, int world_z);
std::int16_t LiveFloorHeightAt(int world_x, int world_z);
std::int16_t LiveCeilingHeightAt(int world_x, int world_z);
// The floor in the low halfword and the ceiling in the high one.
int LiveFloorAndCeilingHeightsAt(int world_x, int world_z);
int LiveRoomCeilingHeight(int world_x, int world_z);

int LiveActorSupportHeight(int world_x, int world_z);
void SnapLiveRoomActorsToSupport();
int LiveGimmickSupportHeight(int tile_x, int tile_z);
int LiveGimmickSupportHeightBelow(int tile_x, int tile_z, int reference_height);

int LiveIsPointOnMovingPlatform(int platform_layer,
                                const VS::Core::Math::SVECTOR* position);
// The room's authored platforms; 0 when the section is absent or malformed.
int LiveMovingPlatformCount();

// Actor slots outside the table are refused with a diagnostic.
void SetLiveActorCollisionBypass(int actor_index, int flags);
int LiveActorCollisionBypass(int actor_index);

// Returns both height and support identity without publishing query state.
GimmickSupport LiveGimmickSupport(int tile_x, int tile_z);
}  // namespace VS::Field
