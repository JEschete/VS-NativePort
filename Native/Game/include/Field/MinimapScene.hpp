#pragma once
// Hand-maintained (tools/port/owned.csv).
// The field minimap: the room's typed minimap records
// (Content::RoomMinimapRoom, #198), record 0 being the current room. The map
// terminal draws the typed area maps instead (Menu/AreaScene.hpp, #201).

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "Content/RoomGameplay.hpp"

namespace VS::Field {

inline constexpr std::size_t kMinimapMaximumVertices = 256;
inline constexpr std::size_t kMinimapTriangleCorners = 3;
inline constexpr std::size_t kMinimapQuadCorners = 4;

struct MinimapVertex {
  std::int16_t x = 0;
  std::int16_t y = 0;
  std::int16_t z = 0;

  friend bool operator==(const MinimapVertex&, const MinimapVertex&) = default;
};

struct MinimapScreenPoint {
  std::int16_t x = 0;
  std::int16_t y = 0;
  float dx = 0;
  float dy = 0;

  friend bool operator==(const MinimapScreenPoint&,
                         const MinimapScreenPoint&) = default;
};

using MinimapTriangle = std::array<MinimapScreenPoint, kMinimapTriangleCorners>;
using MinimapQuad = std::array<MinimapScreenPoint, kMinimapQuadCorners>;

struct MinimapColor {
  std::uint8_t red = 0;
  std::uint8_t green = 0;
  std::uint8_t blue = 0;

  friend bool operator==(const MinimapColor&, const MinimapColor&) = default;
};

// Primitive counts reserved before drawing: room 0's fills, dim lines and
// door markers plus every visited room's bright lines.
struct MinimapPrimitiveCounts {
  std::size_t triangles = 0;
  std::size_t quads = 0;
  std::size_t lines = 0;
  std::size_t doors = 0;

  friend bool operator==(const MinimapPrimitiveCounts&,
                         const MinimapPrimitiveCounts&) = default;
};

class MinimapRenderer {
 public:
  MinimapRenderer() = default;
  MinimapRenderer(const MinimapRenderer&) = delete;
  MinimapRenderer& operator=(const MinimapRenderer&) = delete;
  MinimapRenderer(MinimapRenderer&&) = delete;
  MinimapRenderer& operator=(MinimapRenderer&&) = delete;
  virtual ~MinimapRenderer() = default;

  // Throws when the frame cannot hold the primitives.
  virtual void Begin(const MinimapPrimitiveCounts& counts) = 0;
  [[nodiscard]] virtual MinimapScreenPoint Project(
      const MinimapVertex& vertex) = 0;
  [[nodiscard]] virtual bool IsDoorGateLocked(std::uint8_t gate) = 0;
  virtual void DrawTriangle(const MinimapTriangle& corners,
                            MinimapColor color) = 0;
  // Corners in strip order: the original's first, second, fourth and third.
  virtual void DrawQuad(const MinimapQuad& corners, MinimapColor color) = 0;
  virtual void DrawLine(MinimapScreenPoint from, MinimapScreenPoint to,
                        MinimapColor color) = 0;
  virtual void DrawLockedDoor(MinimapScreenPoint position) = 0;
  virtual void DrawDoorCross(MinimapScreenPoint position,
                             MinimapColor color) = 0;
  virtual void Finish() = 0;
};

struct SceneRoomAddress {
  std::int16_t zone_id = 0;
  std::int16_t map_id = 0;
  friend bool operator==(const SceneRoomAddress&,
                         const SceneRoomAddress&) = default;
};

// The current room's address: the first minimap record's zone and map number
// (its slot + 1); nothing for a room without a minimap.
[[nodiscard]] std::optional<SceneRoomAddress> CurrentSceneRoomAddress(
    std::span<const Content::RoomMinimapRoom> rooms);

// The link of the current room's minimap door `door_index`, 0xFF for a door
// without one; nothing for a door the current room lacks or a link a byte
// cannot hold.
[[nodiscard]] std::optional<std::uint8_t> SceneDoorId(
    std::span<const Content::RoomMinimapRoom> rooms, std::int32_t door_index);
// Sets the entered state on the current room's minimap door `door_index`;
// false when the current room lacks the door.
bool MarkEntranceDoorOnSceneMap(std::span<Content::RoomMinimapRoom> rooms,
                                std::int32_t door_index);

// Draws the visited rooms of a room's minimap, one visit mark per record:
// record 0's fills, lines and doors and the other records' bright lines.
// Throws std::runtime_error, before drawing, for no records, a visit mark
// count unlike the records', more than kMinimapMaximumVertices vertices, a
// coordinate outside 16 bits, an index past the vertices or a door gate past
// a byte.
void DrawMinimapScene(std::span<const Content::RoomMinimapRoom> rooms,
                      const std::vector<bool>& visited,
                      bool entry_door_pulse_visible, MinimapRenderer& renderer);

}  // namespace VS::Field
