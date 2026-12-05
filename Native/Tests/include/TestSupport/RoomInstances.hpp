#pragma once

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "Content/RoomDefinition.hpp"
#include "Field/LoadedRoom.hpp"
#include "Items/ItemRecords.hpp"

// A synthetic room as the current room's instance for one test's scope
// (Field/LoadedRoom.hpp, #198): the records the room's consumers read in
// place of the room file's sections.
namespace VS::test_support {

// A room of `count` default containers: closed, unlocked chests on tile 0, 0.
[[nodiscard]] inline Content::RoomDefinition ContainerRoom(std::size_t count) {
  Content::RoomDefinition room;
  room.gameplay.containers.resize(count);
  return room;
}

// A room of `count` enabled, unlocked doors with no companion, each on tile
// (index, 0) of layer 0; a test sets the records' locks and links.
[[nodiscard]] inline Content::RoomDefinition DoorRoom(std::size_t count) {
  Content::RoomDefinition room;
  room.navigation.lock_triggers.resize(count);
  for (std::size_t index = 0; index < count; ++index) {
    auto& door = room.navigation.lock_triggers[index];
    door.tile.x = static_cast<std::int32_t>(index);
  }
  return room;
}

class ScopedRoomInstance {
 public:
  explicit ScopedRoomInstance(Content::RoomDefinition room = {})
      : instance_(&Field::InstallCurrentRoom(std::move(room))) {}
  ~ScopedRoomInstance() { Field::ClearCurrentRoom(); }
  ScopedRoomInstance(const ScopedRoomInstance&) = delete;
  ScopedRoomInstance& operator=(const ScopedRoomInstance&) = delete;
  ScopedRoomInstance(ScopedRoomInstance&&) = delete;
  ScopedRoomInstance& operator=(ScopedRoomInstance&&) = delete;

  [[nodiscard]] Content::RoomDefinition& Room() const noexcept {
    return instance_->room;
  }
  [[nodiscard]] Field::RoomInstance& Instance() const noexcept {
    return *instance_;
  }
  // The chests the instance built from the room's containers.
  [[nodiscard]] std::vector<Items::TreasureChest>& Chests() const noexcept {
    return instance_->chests;
  }
  // The floor triggers the instance built from the room's records.
  [[nodiscard]] std::vector<Field::FloorTrigger>& FloorTriggers()
      const noexcept {
    return instance_->floor_triggers;
  }
  // The locked doors the instance built from the room's records.
  [[nodiscard]] std::vector<Field::LockTrigger>& LockTriggers() const noexcept {
    return instance_->lock_triggers;
  }

 private:
  Field::RoomInstance* instance_;
};

}  // namespace VS::test_support
