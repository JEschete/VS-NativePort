#pragma once

#include <memory>
#include <optional>
#include <vector>

#include "Audio/SoundEffectBank.hpp"
#include "Content/ConvertedRooms.hpp"
#include "Content/RoomDefinition.hpp"
#include "Field/WeatherArea.hpp"
#include "Items/ItemRecords.hpp"

// The loaded room (#198, ASSET_PIPELINE.md §6.3). Each load builds the game's
// own instance of the room from its converted records: a copy the room's
// consumers read, and change where the game changes the room (opened chests,
// docked platforms, map door marks, moving and hidden geometry), in place of
// the room file's sections (VS::Field::roomData, EC-04-T-MPD, retired as the
// consumers migrate). The definition the instance was built from never
// changes, so the next load starts from the authored records again, as the
// original started from a fresh read of the room file.
namespace VS::Field {

struct RoomInstance {
  // The records the instance was built from; null for a test's room.
  Content::SharedRoom definition;
  // The game's copy of the records.
  Content::RoomDefinition room;
  // The weather area in world units, once InitializeRoomBackgroundColors has
  // derived it from the environment's cells; the original wrote it over the
  // record.
  std::optional<WeatherArea> weather_area;
  // The sound bank built from the records' sound effects, which the room's
  // effect scripts play in place of the room file's sound section; null when
  // the room has none.
  std::unique_ptr<const Audio::SoundEffectBank> sound_bank;
  // The chests the records' containers place, one per container in order,
  // the first holding the records' loot (Items/ChestLoot.hpp) for its loot
  // menu, with the state the game keeps on them (open, the lid toggle), which
  // the original wrote over the room file's records.
  std::vector<Items::TreasureChest> chests;
};

// The current room's converted records; null when no room is loaded or its
// sections came from bytes alone (tests' synthetic rooms).
[[nodiscard]] const Content::ConvertedRoom* CurrentRoomDefinition() noexcept;
// The current room's instance; null when no room is loaded.
[[nodiscard]] RoomInstance* CurrentRoomInstance() noexcept;
// The room loader, as the room's sections store: builds the current room's
// instance from `room`. A null room frees the instance.
void SetCurrentRoomDefinition(Content::SharedRoom room);
// Makes `room` the current room's instance, with no definition (tests'
// synthetic rooms).
RoomInstance& InstallCurrentRoom(Content::RoomDefinition room);
// Frees the current room's instance, as the room's sections free.
void ClearCurrentRoom() noexcept;
}  // namespace VS::Field
