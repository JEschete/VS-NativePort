#pragma once

#include "Content/ConvertedRooms.hpp"

// The room definition the current room loaded from (#198, ASSET_PIPELINE.md
// §6.3): immutable records the conversion loader made, which room consumers
// read in place of the room file's sections as they migrate off
// VS::Field::roomData (EC-04-T-MPD).
namespace VS::Field {
// The current room's records; null when no room is loaded or its sections
// came from bytes alone (tests' synthetic rooms, data without rooms).
[[nodiscard]] const Content::ConvertedRoom* CurrentRoomDefinition() noexcept;
// The room loader, as the room's sections store and free, and tests.
void SetCurrentRoomDefinition(Content::SharedRoom room) noexcept;
}  // namespace VS::Field
