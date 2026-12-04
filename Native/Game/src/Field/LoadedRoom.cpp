#include "Field/LoadedRoom.hpp"

#include <utility>

#include "Content/ConvertedRooms.hpp"

namespace VS::Field {
namespace {
Content::SharedRoom currentRoom;
}  // namespace

const Content::ConvertedRoom* CurrentRoomDefinition() noexcept {
  return currentRoom.get();
}

void SetCurrentRoomDefinition(Content::SharedRoom room) noexcept {
  currentRoom = std::move(room);
}
}  // namespace VS::Field
