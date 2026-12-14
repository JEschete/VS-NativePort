// Hand-maintained (tools/port/owned.csv).
#include "Field/Map.hpp"  // NOLINT(build/include): typed API

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "Content/AreaMap.hpp"
#include "Core/Math/ScalarMath.hpp"

namespace VS::Field {
namespace {
constexpr std::int32_t kVisitWordShift = 5;
constexpr std::uint32_t kVisitBitMask = 0x1F;
constexpr std::int32_t kMinimapTiltCosine = 2633;
constexpr std::int32_t kMinimapTiltSine = 3138;
constexpr std::int32_t kQ12One = 4096;
constexpr std::size_t kMarkedWord = 1;
constexpr std::uint32_t kMarkingVisit = 0x800000;
constexpr std::uint32_t kMarkedVisit = 0x400000;
constexpr std::size_t kBitsPerWord = 32;

static_assert(kRoomVisitFlagWords * kBitsPerWord ==
              static_cast<std::size_t>(kRoomLocationCount));

std::uint32_t VisitBit(std::int32_t location,
                       const RoomVisitFlags& room_flags) {
  if (location <= 0 || location >= kRoomLocationCount) return 0;
  const auto word = static_cast<std::size_t>(location >> kVisitWordShift);
  const auto bit = static_cast<std::uint32_t>(location) & kVisitBitMask;
  return room_flags.at(word) & (std::uint32_t{1} << bit);
}

std::int16_t Q12(std::int32_t value) {
  return static_cast<std::int16_t>(value / kQ12One);
}
}  // namespace

// decomp: BATTLE.PRG func_8008B4C8 (src/BATTLE/BATTLE.PRG/146C.c:15882)
std::uint8_t SetMinimapVisible(std::uint8_t& visibility, std::int32_t visible) {
  visibility = static_cast<std::uint8_t>(visible);
  return visibility;
}

// decomp: BATTLE.PRG vs_battle_setRoomsUnk0
// (src/BATTLE/BATTLE.PRG/146C.c:15884)
std::vector<std::uint32_t> RestoreSceneRoomVisits(
    std::span<const Content::AreaMapRoom> rooms,
    const RoomVisitFlags& room_flags, RoomLocationIndex& locations) {
  std::vector<std::uint32_t> visited;
  visited.reserve(rooms.size());
  for (const Content::AreaMapRoom& room : rooms) {
    const std::int32_t zone_id = static_cast<std::int16_t>(room.zone);
    const auto slot = static_cast<std::int32_t>(room.slot);
    visited.push_back(
        VisitBit(locations.LocationId(zone_id, slot), room_flags));
  }
  return visited;
}

std::vector<bool> MinimapRoomVisits(
    std::span<const Content::RoomMinimapRoom> rooms,
    const RoomVisitFlags& room_flags, RoomLocationIndex& locations) {
  std::vector<bool> visited;
  visited.reserve(rooms.size());
  for (const Content::RoomMinimapRoom& room : rooms) {
    const std::int32_t zone_id = static_cast<std::int16_t>(room.zone);
    const std::int32_t location = locations.LocationId(zone_id, room.slot);
    visited.push_back(VisitBit(location, room_flags) != 0);
  }
  return visited;
}

// decomp: BATTLE.PRG func_8008B590 (src/BATTLE/BATTLE.PRG/146C.c:15903)
MinimapRotation BuildMinimapRotation(std::int32_t yaw_angle) {
  const std::int32_t sine = Core::Math::Sine(yaw_angle);
  const std::int32_t cosine = Core::Math::Cosine(yaw_angle);
  const std::int32_t negative_sine = -sine;
  MinimapRotation rotation{};
  rotation[0] = {static_cast<std::int16_t>(cosine), 0,
                 static_cast<std::int16_t>(sine)};
  rotation[1] = {Q12(negative_sine * -kMinimapTiltSine),
                 static_cast<std::int16_t>(kMinimapTiltCosine),
                 Q12(-(cosine * kMinimapTiltSine))};
  rotation[2] = {Q12(negative_sine * kMinimapTiltCosine),
                 static_cast<std::int16_t>(kMinimapTiltSine),
                 Q12(cosine * kMinimapTiltCosine)};
  return rotation;
}

// decomp: BATTLE.PRG vs_battle_getMapCompletion
// (src/BATTLE/BATTLE.PRG/146C.c:17246)
std::int32_t MapCompletionPercent(RoomVisitFlags& room_flags,
                                  const Content::CountableRooms& countable) {
  if ((room_flags[kMarkedWord] & kMarkingVisit) != 0) {
    room_flags[kMarkedWord] |= kMarkedVisit;
  }
  return static_cast<std::int32_t>(
      countable.Percent(countable.CountVisited(room_flags)));
}
}  // namespace VS::Field
