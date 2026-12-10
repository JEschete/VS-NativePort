#pragma once
// Hand-maintained (tools/port/owned.csv).
// Binds the typed map scene to generated callers: the ARM scene buffers, the
// current room instance's minimap records, explicit projection, the frame
// primitive buffer and door state flags.

#include <cstddef>
#include <optional>

#include "Core/Math/Projection.hpp"
#include "Field/MinimapScene.hpp"

namespace VS::Field {

// Resolves a loaded scene in place and returns its room-name table, which
// stays inside (and lives as long as) the caller's scene buffer. Throws
// std::runtime_error for a missing or malformed scene.
MapRoomName* ResolveLiveSceneRoomData(void* data, std::size_t size);

// Draws the current room's minimap records, as far as they are visited, into
// the current frame's ordering table through an independent view and
// projection. Throws std::runtime_error when no room
// is loaded, the room has no minimap, its records are malformed or the frame
// is full.
void DrawLiveMinimapScene(const Core::Math::Transform3& view,
                          const Core::Math::PerspectiveProjection& projection);

// The current room's minimap address; nothing when no room is loaded or the
// room has no minimap.
[[nodiscard]] std::optional<SceneRoomAddress> LiveCurrentSceneRoomAddress();

// The scene door id of a room door, and marking the entrance door on the
// current room's minimap; the original BATTLE.PRG entries.
int SceneDoorIdEntry(int door_index);
void MarkEntranceDoorOnSceneMapEntry(int door_index);

}  // namespace VS::Field
