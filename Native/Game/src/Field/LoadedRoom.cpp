#include "Field/LoadedRoom.hpp"

#include <optional>
#include <utility>

#include "Content/ConvertedRooms.hpp"
#include "Content/RoomDefinition.hpp"

namespace VS::Field {
namespace {
std::optional<RoomInstance> currentRoom;
}  // namespace

const Content::ConvertedRoom* CurrentRoomDefinition() noexcept {
  return currentRoom ? currentRoom->definition.get() : nullptr;
}

RoomInstance* CurrentRoomInstance() noexcept {
  return currentRoom ? &*currentRoom : nullptr;
}

void SetCurrentRoomDefinition(Content::SharedRoom room) {
  if (room == nullptr) {
    ClearCurrentRoom();
    return;
  }
  Content::RoomDefinition records = room->room;
  currentRoom.emplace(RoomInstance{.definition = std::move(room),
                                   .room = std::move(records),
                                   .weather_area = std::nullopt});
}

RoomInstance& InstallCurrentRoom(Content::RoomDefinition room) {
  return currentRoom.emplace(RoomInstance{.definition = nullptr,
                                          .room = std::move(room),
                                          .weather_area = std::nullopt});
}

void ClearCurrentRoom() noexcept { currentRoom.reset(); }
}  // namespace VS::Field
