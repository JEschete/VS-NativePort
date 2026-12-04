#pragma once
// Hand-maintained (tools/port/owned.csv).
#include <cstdint>
#include <optional>

#include "Field/CollisionMap.hpp"
#include "Field/PlatformPlacement.hpp"

namespace VS::Field {
struct MpdTileCell;
}  // namespace VS::Field
namespace VS::Core::Gte {
struct SVECTOR;
}  // namespace VS::Core::Gte

// Binds the typed room collision map rules (CollisionMap.hpp) to the loaded
// room and the gimmick and actor tables, in the
// shapes the copied callers use. Cells come back as pointers into the room's
// tables so callers can change them; a missing cell is null.
namespace VS::Field {
[[nodiscard]] CollisionRoomInputs CaptureLiveCollisionRoomInputs();

// The room's cell table; null when the room has none.
VS::Field::MpdTileCell* LiveRoomCollisionCells();
int LiveCollisionMapDimensions(int unused);
// The current room instance's camera bounds; nullopt when no room is loaded,
// the room has none, or they do not fit the zone context (logged).
std::optional<CameraBounds> LiveRoomCameraBounds();
VS::Field::MpdTileCell* LiveCollisionCellAt(unsigned int tile_x,
                                            unsigned int tile_z, int layer);
// For the readers the original let dereference a missed lookup: never null,
// a missing cell reads as a shared kAbsentCellWord cell (#288).
const VS::Field::MpdTileCell* LiveCollisionCellOrAbsent(unsigned int tile_x,
                                                        unsigned int tile_z,
                                                        int layer);
// Returns 1 when a cell was changed; a cell outside the tables is refused.
int SetLiveCollisionCellBlocked(int tile_x, int tile_z, int layer, int blocked);
VS::Field::MpdTileCell* FindLiveCollisionCellAtPosition(
    const VS::Core::Gte::SVECTOR* position, int layer);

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
                                const VS::Core::Gte::SVECTOR* position);
// The room's authored platforms; 0 when the section is absent or malformed.
int LiveMovingPlatformCount();

// Actor slots outside the table are refused with a diagnostic.
void SetLiveActorCollisionBypass(int actor_index, int flags);
int LiveActorCollisionBypass(int actor_index);

// Returns both height and support identity without publishing query state.
GimmickSupport LiveGimmickSupport(int tile_x, int tile_z);
}  // namespace VS::Field
