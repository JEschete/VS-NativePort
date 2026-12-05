#pragma once

#include <optional>
#include <vector>

#include "Content/RoomGameplay.hpp"

namespace VS::Boot {

// Optional encounter configuration stays inactive in normal sessions.
// The diagnostic readiness hooks also observe normal-game lifetimes.
// The placements a configured encounter puts in the loading room in place of
// the room's own; nothing keeps the room's.
[[nodiscard]] std::optional<std::vector<Content::RoomPlacement>>
EncounterRoomPlacements();
int EncounterUsesRoomEvents();
void EncounterPollStop();
// Diagnostic readiness only; never alters gameplay/event state.
void ResetGameplayInspection();

}  // namespace VS::Boot
