#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <span>

#include "Field/DoorMatchList.hpp"
#include "Field/DoorMatches.hpp"
#include "Field/DoorRecord.hpp"

// Binding from the current room's doors (Field/LoadedRoom.hpp) to the typed
// door lookup.
namespace VS::Field {
// Lists, in VS::Field::matchingDoorRecords, the current room's doors at the
// tile, or every door on a platform layer, and returns them, kept until the
// next query. A room with doors first refreshes the door query random byte; no
// room, or a room without doors, draws nothing and matches nothing.
std::span<const DoorRecord> TransitionLiveDoorsAtTile(int x, int z, int layer);
}  // namespace VS::Field
