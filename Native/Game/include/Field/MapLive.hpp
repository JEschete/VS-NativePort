#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstddef>
#include <span>
#include <vector>

#include "Content/RoomGameplay.hpp"

namespace VS::Core::Math {
struct MATRIX;
}  // namespace VS::Core::Math

// Binds the typed map progress rules (Map.hpp) to the minimap flag, the room
// visit progress and the location table, in the shapes the copied callers use.
namespace VS::Field {
// Stores the low byte of `visible` as the minimap flag and returns it.
int SetLiveMinimapVisible(int visible);

// Marks the visited rooms of the map menu's resolved `size`-byte ARM scene at
// `scene`; a missing or truncated scene is refused with a diagnostic and left
// unchanged.
void RestoreLiveSceneRoomVisits(void* scene, std::size_t size);

// Whether each of a room's minimap records names a room the visit progress
// marks visited, in order.
[[nodiscard]] std::vector<bool> LiveMinimapRoomVisits(
    std::span<const Content::RoomMinimapRoom> rooms);

// Writes the minimap rotation into `rotation`'s 3x3 part; the translation is
// left alone.
void BuildLiveMinimapRotation(VS::Core::Math::MATRIX* rotation, int yaw_angle);

// The map completion percent of the current visit progress.
int LiveMapCompletionPercent();
}  // namespace VS::Field
