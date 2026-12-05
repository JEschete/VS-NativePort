// Hand-maintained (tools/port/owned.csv).
#include "Field/MinimapScene.hpp"

#include <algorithm>
#include <climits>
#include <limits>
#include <stdexcept>
#include <vector>

#include "Core/Log.hpp"

namespace VS::Field {
namespace {

constexpr std::size_t kWordBytes = sizeof(std::uint32_t);
constexpr std::size_t kVertexBytes = 8;
constexpr unsigned kByteBits = CHAR_BIT;
constexpr std::uint32_t kByteMask = std::numeric_limits<std::uint8_t>::max();
enum Table : std::size_t {
  kTriangles,
  kQuads,
  kBrightLines,
  kDimLines,
  kDoors,
  kTableCount
};
using IndexCounts = std::array<std::size_t, kTableCount>;
constexpr std::size_t kTri = kMinimapTriangleCorners;
constexpr std::size_t kQuad = kMinimapQuadCorners;
constexpr IndexCounts kIndexCounts{kTri, kQuad, 2, 2, 1};
constexpr std::size_t kQuadLastCorner = kMinimapQuadCorners - 1;
constexpr std::int16_t kLockedDoorLeft = 3;
constexpr std::int16_t kLockedDoorTop = 4;
constexpr std::uint8_t kHalfIntensity = 127;
constexpr std::uint8_t kFullIntensity = 255;
constexpr MinimapColor kFillColor{0, kHalfIntensity, 63};
constexpr MinimapColor kBrightLineColor{0, kHalfIntensity, kFullIntensity};
constexpr MinimapColor kDimLineColor{0, 95, 47};
constexpr std::uint8_t kGrey = kHalfIntensity;
constexpr MinimapColor kPlainDoorColor{kGrey, kGrey, kGrey};
constexpr MinimapColor kEntryDoorColor{kFullIntensity, 0, kHalfIntensity};
constexpr MinimapColor kSpecialDoorColor{0, kHalfIntensity, kFullIntensity};
// The MPD door word's link byte for a door without one.
constexpr std::uint32_t kNoDoorLink = kByteMask;

using Bytes = std::span<const std::byte>;
using MinimapRooms = std::span<const Content::RoomMinimapRoom>;

std::uint32_t Word(Bytes bytes, std::size_t offset) {
  std::uint32_t value = 0;
  for (std::size_t index = 0; index < kWordBytes; ++index) {
    value |= std::to_integer<std::uint32_t>(bytes[offset + index])
             << (index * kByteBits);
  }
  return value;
}

bool Invalid(const char* reason, std::size_t offset) {
  VS::Core::LogError("minimap", "Invalid scene at byte {}: {}", offset, reason);
  return false;
}

struct Room {
  Bytes vertices;
  std::array<Bytes, kTableCount> tables;
};

bool ReadRoom(Bytes bytes, Room& room) {
  if (bytes.size() < kWordBytes) return Invalid("missing vertex count", 0);
  const std::size_t count = Word(bytes, 0);
  if (count > kMinimapMaximumVertices ||
      count > (bytes.size() - kWordBytes) / kVertexBytes) {
    return Invalid("vertex extent", 0);
  }
  room.vertices = bytes.subspan(kWordBytes, count * kVertexBytes);
  std::size_t cursor = kWordBytes + room.vertices.size();
  for (std::size_t table = 0; table < kTableCount; ++table) {
    if (bytes.size() - cursor < kWordBytes) {
      return Invalid("missing primitive count", cursor);
    }
    const std::size_t entries = Word(bytes, cursor);
    cursor += kWordBytes;
    if (entries > (bytes.size() - cursor) / kWordBytes) {
      return Invalid("primitive extent", cursor);
    }
    room.tables[table] = bytes.subspan(cursor, entries * kWordBytes);
    for (std::size_t item = 0; item < entries; ++item) {
      const std::uint32_t indices = Word(room.tables[table], item * kWordBytes);
      for (std::size_t corner = 0; corner < kIndexCounts[table]; ++corner) {
        if (((indices >> (corner * kByteBits)) & kByteMask) >= count) {
          return Invalid("vertex index", cursor + item * kWordBytes);
        }
      }
    }
    cursor += entries * kWordBytes;
  }
  return cursor == bytes.size() || Invalid("room payload length", cursor);
}

std::size_t RecordOffset(std::size_t index) {
  return kWordBytes + index * kMapSceneRoomRecordBytes;
}

bool ReadScene(Bytes bytes, std::vector<Room>& rooms, std::size_t& names) {
  if (bytes.size() < kWordBytes) return Invalid("missing room count", 0);
  const std::size_t count = Word(bytes, 0);
  if (count == 0 ||
      count > (bytes.size() - kWordBytes) / kMapSceneRoomRecordBytes) {
    return Invalid("room extent", 0);
  }
  std::size_t cursor = RecordOffset(count);
  rooms.resize(count);
  for (std::size_t index = 0; index < count; ++index) {
    const std::size_t record = RecordOffset(index);
    const std::size_t length = Word(bytes, record + kWordBytes);
    if (length > bytes.size() - cursor ||
        !ReadRoom(bytes.subspan(cursor, length), rooms[index])) {
      return Invalid("room payload", cursor);
    }
    cursor += length;
  }
  names = cursor;
  const std::size_t remaining = bytes.size() - cursor;
  if (remaining != 0 && count > remaining / kMapSceneRoomNameBytes) {
    return Invalid("room-name extent", cursor);
  }
  return true;
}

bool InvalidMinimapRoom(std::size_t room, const char* reason) {
  VS::Core::LogError("minimap", "Invalid minimap record {}: {}", room, reason);
  return false;
}

template <typename Entries>
bool IndicesFit(const Entries& entries, std::size_t vertices) {
  return std::ranges::all_of(entries, [vertices](const auto& entry) {
    return std::ranges::all_of(
        entry, [vertices](std::uint32_t index) { return index < vertices; });
  });
}

bool CoordinateFits(std::int32_t value) {
  return value >= std::numeric_limits<std::int16_t>::min() &&
         value <= std::numeric_limits<std::int16_t>::max();
}

bool ValidMinimapRoom(const Content::RoomMinimapRoom& room, std::size_t index) {
  const std::size_t vertices = room.vertices.size();
  if (vertices > kMinimapMaximumVertices) {
    return InvalidMinimapRoom(index, "vertex count");
  }
  if (!std::ranges::all_of(room.vertices, [](const auto& vertex) {
        return CoordinateFits(vertex.x) && CoordinateFits(vertex.y) &&
               CoordinateFits(vertex.z);
      })) {
    return InvalidMinimapRoom(index, "vertex coordinate");
  }
  if (!IndicesFit(room.triangles, vertices) ||
      !IndicesFit(room.quads, vertices) ||
      !IndicesFit(room.bright_lines, vertices) ||
      !IndicesFit(room.dim_lines, vertices)) {
    return InvalidMinimapRoom(index, "vertex index");
  }
  for (const Content::RoomMinimapDoor& door : room.doors) {
    if (door.vertex >= vertices) {
      return InvalidMinimapRoom(index, "door vertex index");
    }
    if (door.gate > kByteMask) return InvalidMinimapRoom(index, "door gate");
  }
  return true;
}

MinimapPrimitiveCounts CountPrimitives(MinimapRooms rooms,
                                       const std::vector<bool>& visited) {
  MinimapPrimitiveCounts counts;
  for (std::size_t index = 0; index < rooms.size(); ++index) {
    if (!visited[index]) continue;
    const Content::RoomMinimapRoom& room = rooms[index];
    if (index == 0) {
      counts.triangles += room.triangles.size();
      counts.quads += room.quads.size();
      counts.lines += room.dim_lines.size();
      counts.doors += room.doors.size();
    }
    counts.lines += room.bright_lines.size();
  }
  return counts;
}

void DrawDoor(const Content::RoomMinimapDoor& door, MinimapScreenPoint position,
              bool entry_door_pulse_visible, MinimapRenderer& renderer) {
  const auto gate = static_cast<std::uint8_t>(door.gate);
  if (gate != 0 && renderer.IsDoorGateLocked(gate)) {
    renderer.DrawLockedDoor(
        {static_cast<std::int16_t>(position.x - kLockedDoorLeft),
         static_cast<std::int16_t>(position.y - kLockedDoorTop)});
    return;
  }
  MinimapColor color = kPlainDoorColor;
  if ((door.state & Content::kMinimapDoorEntered) != 0) {
    if (!entry_door_pulse_visible) return;
    color = kEntryDoorColor;
  } else if ((door.state & Content::kMinimapDoorSpecial) != 0) {
    color = kSpecialDoorColor;
  } else if ((door.state & Content::kMinimapDoorStates) != 0) {
    return;
  }
  renderer.DrawDoorCross(position, color);
}

void DrawRoom(const Content::RoomMinimapRoom& room, bool current,
              bool entry_door_pulse_visible, MinimapRenderer& renderer) {
  std::array<MinimapScreenPoint, kMinimapMaximumVertices> points{};
  for (std::size_t vertex = 0; vertex < room.vertices.size(); ++vertex) {
    const Content::RoomMinimapVertex& at = room.vertices[vertex];
    points.at(vertex) = renderer.Project({static_cast<std::int16_t>(at.x),
                                          static_cast<std::int16_t>(at.y),
                                          static_cast<std::int16_t>(at.z)});
  }
  const auto point = [&points](std::uint32_t index) {
    return points.at(index);
  };
  if (current) {
    for (const auto& corners : room.triangles) {
      renderer.DrawTriangle(
          {point(corners[0]), point(corners[1]), point(corners[2])},
          kFillColor);
    }
    for (const auto& corners : room.quads) {
      renderer.DrawQuad({point(corners[0]), point(corners[1]),
                         point(corners[kQuadLastCorner]), point(corners[2])},
                        kFillColor);
    }
  }
  for (const auto& ends : room.bright_lines) {
    renderer.DrawLine(point(ends[0]), point(ends[1]), kBrightLineColor);
  }
  if (!current) return;
  for (const auto& ends : room.dim_lines) {
    renderer.DrawLine(point(ends[0]), point(ends[1]), kDimLineColor);
  }
  for (const Content::RoomMinimapDoor& door : room.doors) {
    DrawDoor(door, point(door.vertex), entry_door_pulse_visible, renderer);
  }
}

}  // namespace

bool IsValidMapScene(std::span<const std::byte> scene) {
  std::vector<Room> rooms;
  std::size_t names = 0;
  return ReadScene(scene, rooms, names);
}

// decomp: F00633 func_8008E6DC, CPU8008E700-8008E714 (146C.c:17399).
std::optional<SceneRoomAddress> CurrentSceneRoomAddress(
    std::span<const Content::RoomMinimapRoom> rooms) {
  if (rooms.empty()) return std::nullopt;
  const Content::RoomMinimapRoom& room = rooms.front();
  return SceneRoomAddress{static_cast<std::int16_t>(room.zone),
                          static_cast<std::int16_t>(room.slot + 1)};
}

// decomp: BATTLE.PRG getDoorId (src/BATTLE/BATTLE.PRG/146C.c:16828; was
// _getDoorId).
std::optional<std::uint8_t> SceneDoorId(
    std::span<const Content::RoomMinimapRoom> rooms, std::int32_t door_index) {
  if (door_index < 0 || rooms.empty()) return std::nullopt;
  const std::vector<Content::RoomMinimapDoor>& doors = rooms.front().doors;
  const auto index = static_cast<std::size_t>(door_index);
  if (index >= doors.size()) return std::nullopt;
  const std::uint32_t link = doors[index].links_to.value_or(kNoDoorLink);
  if (link > kByteMask) return std::nullopt;
  return static_cast<std::uint8_t>(link);
}

// decomp: BATTLE.PRG setDoorEntered2 (src/BATTLE/BATTLE.PRG/146C.c:16848; was
// vs_battle_setDoorEntered2).
bool MarkEntranceDoorOnSceneMap(std::span<Content::RoomMinimapRoom> rooms,
                                std::int32_t door_index) {
  if (door_index < 0 || rooms.empty()) return false;
  std::vector<Content::RoomMinimapDoor>& doors = rooms.front().doors;
  const auto index = static_cast<std::size_t>(door_index);
  if (index >= doors.size()) return false;
  doors[index].state |= Content::kMinimapDoorEntered;
  return true;
}

// decomp: BATTLE.PRG vs_battle_initSceneAndGetRoomNames
// (src/BATTLE/BATTLE.PRG/2EA3C.s:1974).
std::size_t ResolveSceneRoomData(std::span<std::byte> scene) {
  std::vector<Room> rooms;
  std::size_t names = 0;
  if (!ReadScene(scene, rooms, names)) {
    throw std::runtime_error("Invalid map scene");
  }
  const Bytes read_only = scene;
  for (std::size_t index = 0; index < rooms.size(); ++index) {
    const std::size_t record = RecordOffset(index);
    const auto payload = static_cast<std::size_t>(
        rooms[index].vertices.data() - kWordBytes - read_only.data());
    const auto offset = static_cast<std::uint32_t>(payload - record);
    for (std::size_t byte = 0; byte < kWordBytes; ++byte) {
      scene[record + kWordBytes + byte] =
          static_cast<std::byte>(offset >> (byte * kByteBits));
    }
  }
  return names;
}

// decomp: BATTLE.PRG func_80098F8C (src/BATTLE/BATTLE.PRG/2EA3C.s:1995).
void DrawMinimapScene(std::span<const Content::RoomMinimapRoom> rooms,
                      const std::vector<bool>& visited,
                      bool entry_door_pulse_visible,
                      MinimapRenderer& renderer) {
  if (rooms.empty() || visited.size() != rooms.size()) {
    VS::Core::LogError("minimap", "Minimap of {} records with {} visit marks",
                       rooms.size(), visited.size());
    throw std::runtime_error("Invalid minimap scene");
  }
  for (std::size_t index = 0; index < rooms.size(); ++index) {
    if (!ValidMinimapRoom(rooms[index], index)) {
      throw std::runtime_error("Invalid minimap scene");
    }
  }
  renderer.Begin(CountPrimitives(rooms, visited));
  for (std::size_t index = 0; index < rooms.size(); ++index) {
    if (!visited[index]) continue;
    DrawRoom(rooms[index], index == 0, entry_door_pulse_visible, renderer);
  }
  renderer.Finish();
}

}  // namespace VS::Field
