#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <optional>

#include "Battle/Ai/RoomAiMap.hpp"

// Binding from the battle runtime's room AI storage to the typed room AI
// lifecycle (RoomAiMap.cpp).
namespace VS::Battle::Ai {
// Initializes the current room's AI navigation (func_800E6158). The battle
// module's pointer table stores this binding (0x800E6158). Aborts on a room
// BuildRoomAiMap refuses.
void InitializeLiveRoomNavigation();

// The published room's navigation tables, owned by the battle runtime: set
// when a room AI map with an AI record is published and reset when the map is
// released or the session bindings are invalidated. Route gate availability
// rewrites the route words in place.
[[nodiscard]] std::optional<RoomAiTables>& LiveRoomAiTables() noexcept;
}  // namespace VS::Battle::Ai
