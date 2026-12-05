// Hand-maintained (tools/port/owned.csv).
#include "Field/DoorMatchesLive.hpp"

#include <cstddef>
#include <span>
#include <vector>

#include "Content/RoomGameplay.hpp"
#include "Core/RandomLive.hpp"
#include "Field/DoorMatches.hpp"
#include "Field/DoorRecord.hpp"
#include "Field/LoadedRoom.hpp"
#include "State/StateFlags.hpp"

namespace {
constexpr int kDoorQueryRandomByteIndex = 7;
std::vector<VS::Field::DoorRecord> doors;
std::vector<VS::Field::DoorTile> tiles;
std::vector<std::size_t> indices;
}  // namespace

// D_800F1D08, BATTLE/BATTLE.PRG: the matched doors, as values.
VS::Field::DoorMatchList VS::Field::matchingDoorRecords{};

namespace VS::Field {
// decomp: BATTLE.PRG func_8008BAC8 (src/BATTLE/BATTLE.PRG/146C.c:16057).
std::span<const DoorRecord> TransitionLiveDoorsAtTile(int x, int z, int layer) {
  matchingDoorRecords.doors.clear();
  const std::span<const Content::RoomDoor> records = CurrentRoomDoors();
  if (records.empty()) return {};
  VS::State::stateFlags.opaque_ac[kDoorQueryRandomByteIndex] =
      static_cast<char>(VS::Core::NextBiosRand());
  doors.clear();
  tiles.clear();
  doors.reserve(records.size());
  tiles.reserve(records.size());
  for (const Content::RoomDoor& record : records) {
    const DoorRecord& door = doors.emplace_back(RoomDoorRecord(record));
    tiles.push_back(
        {.x = door.tile_x, .z = door.tile_z, .layer = door.floor_layer});
  }
  TransitionDoorsAtTile(tiles, x, z, layer, indices);
  matchingDoorRecords.doors.reserve(indices.size());
  for (const std::size_t index : indices) {
    matchingDoorRecords.doors.push_back(doors.at(index));
  }
  return matchingDoorRecords.doors;
}
}  // namespace VS::Field
