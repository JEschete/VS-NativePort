#pragma once

#include <vector>

#include "Field/DoorRecord.hpp"

namespace VS::Field {

// D_800F1D08_t, BATTLE/BATTLE.PRG/146C.c: the doors a tile or platform query
// matched, in the room's order, as values the query copies from the current
// room's door records (#198); kept until the next query.
struct DoorMatchList {
  std::vector<DoorRecord> doors;
};

// Filled by VS::Field::TransitionLiveDoorsAtTile (Field/DoorMatchesLive.hpp).
extern DoorMatchList matchingDoorRecords;

}  // namespace VS::Field
