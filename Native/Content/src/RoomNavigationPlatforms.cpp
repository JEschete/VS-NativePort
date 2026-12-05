#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Content/MpdFields.hpp"
#include "Content/RoomNavigation.hpp"
#include "Content/RoomNavigationCodec.hpp"

// moving_platforms (Field/Mpd.hpp MpdMovingPlatform, PlatformPlacement.cpp).
// The disc holds each platform's initial motion state; it is rebuilt from the
// waypoints, and the segment velocities from the travel ticks.
namespace VS::Content::room_navigation {
namespace {

constexpr std::size_t kPlatformBytes = 0xB8;
constexpr std::size_t kPlatformLimit = 4;
constexpr std::size_t kWaypointsAt = 8;
constexpr std::size_t kWaypointSlotLimit = 4;
constexpr std::size_t kSegmentsAt = 0x48;
constexpr std::size_t kSlotBytes = 16;
constexpr std::size_t kPositionAt = 0xA8;
constexpr std::size_t kDeckCellAt = 0xB4;
constexpr std::size_t kYAt = 4;
constexpr std::size_t kZAt = 8;
constexpr std::size_t kFourthAt = 12;

// Word 0.
constexpr std::uint32_t kGroupMask = 0xFF;
constexpr std::uint32_t kNoGroup = 0xFF;
constexpr unsigned kRiderBit = 8;
constexpr unsigned kHiddenBit = 9;
constexpr unsigned kEndShift = 10;
constexpr unsigned kSwapsShift = 12;
constexpr std::uint32_t kTwoBits = 3;
constexpr std::uint32_t kFreezeTintSwaps = 3;
// The disc's initial state from bit 14: start 0, reserved 127 and 7, moving
// forward, at waypoint 1, segment 0.
constexpr std::uint32_t kInitialState0 = 0x0FFF0000;
constexpr std::uint32_t kStateMask0 = 0xFFFFC000;
// Word 1: not waiting, rider 127, reserved 0, motion ticks 0 around the
// terminal waypoint (bits 8-9).
constexpr std::uint32_t kTerminalShift = 8;
constexpr std::uint32_t kInitialState1 = 0x000000FE;
constexpr std::uint32_t kStateMask1 = 0xFFFFFCFF;

// The deck cell's unread bits (as tile_cells) and the live docked bit.
constexpr std::uint32_t kDeckRefusedBits = 0x00608380 | 0x4000;

std::int32_t Coordinate(const RoomPlatformWaypoint& point, std::size_t axis) {
  constexpr std::size_t kX = 0;
  constexpr std::size_t kY = 1;
  if (axis == kX) return point.x;
  return axis == kY ? point.y : point.z;
}

std::int32_t Velocity(std::int32_t from, std::int32_t to, std::int32_t ticks) {
  if (ticks != 0) {
    return static_cast<std::int32_t>((static_cast<std::int64_t>(to) - from) /
                                     ticks);
  }
  return 0;
}

RoomPlatformWaypoint ReadSlot(Section record, std::size_t at) {
  return {.x = mpd::S32(record, at),
          .y = mpd::S32(record, at + kYAt),
          .z = mpd::S32(record, at + kZAt),
          .wait_ticks = mpd::S32(record, at + kFourthAt)};
}

void PutSlot(Bytes& record, std::size_t at, const RoomPlatformWaypoint& slot) {
  mpd::PutU32(record, at, static_cast<std::uint32_t>(slot.x));
  mpd::PutU32(record, at + kYAt, static_cast<std::uint32_t>(slot.y));
  mpd::PutU32(record, at + kZAt, static_cast<std::uint32_t>(slot.z));
  mpd::PutU32(record, at + kFourthAt,
              static_cast<std::uint32_t>(slot.wait_ticks));
}

// The segment as the room file's slot stores it; the codec calls it only for
// the platform's segments.
RoomPlatformWaypoint SegmentSlot(const RoomMovingPlatform& platform,
                                 std::size_t segment) {
  const RoomPlatformSegment slot =
      PlatformSegment(platform, segment).value_or(RoomPlatformSegment{});
  return {.x = slot.x, .y = slot.y, .z = slot.z, .wait_ticks = slot.ticks};
}

Status CheckInitialState(Section record, std::string_view where) {
  const std::uint32_t word0 = mpd::U32(record, 0);
  const std::uint32_t word1 = mpd::U32(record, mpd::kWordBytes);
  const RoomPlatformWaypoint first = ReadSlot(record, kWaypointsAt);
  if ((word0 & kStateMask0) != kInitialState0 ||
      (word1 & kStateMask1) != kInitialState1 ||
      mpd::S32(record, kPositionAt) != first.x ||
      mpd::S32(record, kPositionAt + kYAt) != first.y ||
      mpd::S32(record, kPositionAt + kZAt) != first.z) {
    return std::unexpected(std::format(
        "{}: the motion state (0x{:08x} 0x{:08x}) or position is not the "
        "initial state at waypoint 0",
        where, word0, word1));
  }
  return {};
}

std::expected<RoomMovingPlatform, std::string> DecodePlatform(
    Section record, std::size_t index, RoomNavigationImport& import) {
  const std::string where = std::format("moving_platforms record {}", index);
  if (auto state = CheckInitialState(record, where); !state) {
    return std::unexpected(state.error());
  }
  const std::uint32_t word0 = mpd::U32(record, 0);
  const std::size_t end = (word0 >> kEndShift) & kTwoBits;
  if (end == 0) {
    return std::unexpected(
        std::format("{}: the end waypoint is 0; a path needs 1 to 3", where));
  }
  const std::uint32_t deck_word = mpd::U32(record, kDeckCellAt);
  if ((deck_word & kDeckRefusedBits) != 0) {
    return std::unexpected(std::format(
        "{}: deck cell 0x{:08x} sets unread or docked bits", where, deck_word));
  }
  const auto deck = DecodeCell(deck_word, where);
  if (!deck) return std::unexpected(deck.error());
  const std::uint32_t swaps = (word0 >> kSwapsShift) & kTwoBits;
  RoomMovingPlatform platform;
  if ((word0 & kGroupMask) != kNoGroup) platform.group = word0 & kGroupMask;
  platform.needs_rider = ((word0 >> kRiderBit) & 1U) != 0;
  platform.hidden = ((word0 >> kHiddenBit) & 1U) != 0;
  platform.freeze_tint = swaps != 0;
  platform.dock_waypoint =
      (mpd::U32(record, mpd::kWordBytes) >> kTerminalShift) & kTwoBits;
  platform.deck_cell = deck->cell;
  for (std::size_t point = 0; point <= end; ++point) {
    platform.waypoints.push_back(
        ReadSlot(record, kWaypointsAt + (point * kSlotBytes)));
  }
  for (std::size_t segment = 0; segment < 2 * end; ++segment) {
    platform.travel_ticks.push_back(
        mpd::S32(record, kSegmentsAt + (segment * kSlotBytes) + kFourthAt));
    const RoomPlatformWaypoint stored =
        ReadSlot(record, kSegmentsAt + (segment * kSlotBytes));
    if (stored != SegmentSlot(platform, segment)) {
      return std::unexpected(std::format(
          "{}: segment {}'s velocity is not the waypoint delta over its {} "
          "ticks",
          where, segment, stored.wait_ticks));
    }
  }
  RoomNavigationPlatformImport kept{.record = static_cast<std::uint32_t>(index),
                                    .freeze_tint_value = std::nullopt,
                                    .unused_slots = {}};
  if (swaps != 0 && swaps != kFreezeTintSwaps) kept.freeze_tint_value = swaps;
  const auto unused = [&](std::size_t from, std::size_t to) {
    kept.unused_slots.insert(kept.unused_slots.end(),
                             record.begin() + static_cast<std::ptrdiff_t>(from),
                             record.begin() + static_cast<std::ptrdiff_t>(to));
  };
  unused(kWaypointsAt + ((end + 1) * kSlotBytes), kSegmentsAt);
  unused(kSegmentsAt + (2 * end * kSlotBytes), kPositionAt);
  if (std::ranges::all_of(kept.unused_slots, [](std::byte value) {
        return value == std::byte{};
      })) {
    kept.unused_slots.clear();
  }
  if (kept.freeze_tint_value || !kept.unused_slots.empty()) {
    import.platforms.push_back(std::move(kept));
  }
  return platform;
}

// The platform record the game builds: 2 to 4 waypoints with their forward and
// backward segments, a byte group and a 2-bit dock waypoint
// (Field/LoadedRoom.cpp InitialMovingPlatform).
Status CheckPlatform(const RoomMovingPlatform& platform,
                     std::string_view where) {
  const std::size_t points = platform.waypoints.size();
  if (points < 2 || points > kWaypointSlotLimit ||
      platform.travel_ticks.size() != 2 * (points - 1)) {
    return std::unexpected(std::format(
        "{}: {} waypoints and {} travel ticks; the runtime holds 2 to 4 "
        "waypoints and twice as many segments as waypoint gaps",
        where, points, platform.travel_ticks.size()));
  }
  if ((platform.group && *platform.group >= kNoGroup) ||
      platform.dock_waypoint > kTwoBits) {
    return std::unexpected(std::format(
        "{}: group {} or dock waypoint {} is outside 0 to 254 and 0 to 3",
        where, platform.group.value_or(0), platform.dock_waypoint));
  }
  const auto deck = EncodeCell(platform.deck_cell, where);
  if (!deck) return std::unexpected(deck.error());
  return {};
}

const RoomNavigationPlatformImport* ImportOf(const RoomNavigationImport* import,
                                             std::size_t index) {
  if (import == nullptr) return nullptr;
  for (const RoomNavigationPlatformImport& kept : import->platforms) {
    if (kept.record == index) return &kept;
  }
  return nullptr;
}

std::uint32_t PlatformWord0(const RoomMovingPlatform& platform,
                            const RoomNavigationPlatformImport* kept) {
  std::uint32_t swaps = platform.freeze_tint ? kFreezeTintSwaps : 0;
  if (platform.freeze_tint && kept != nullptr && kept->freeze_tint_value &&
      *kept->freeze_tint_value != 0) {
    swaps = *kept->freeze_tint_value & kTwoBits;
  }
  const auto end = static_cast<std::uint32_t>(platform.waypoints.size() - 1);
  return platform.group.value_or(kNoGroup) |
         ((platform.needs_rider ? 1U : 0U) << kRiderBit) |
         ((platform.hidden ? 1U : 0U) << kHiddenBit) | (end << kEndShift) |
         (swaps << kSwapsShift) | kInitialState0;
}

std::expected<Bytes, std::string> EncodePlatform(
    const RoomMovingPlatform& platform, std::size_t index,
    const RoomNavigationImport* import) {
  const std::string where = std::format("platforms record {}", index);
  if (auto checked = CheckPlatform(platform, where); !checked) {
    return std::unexpected(checked.error());
  }
  if (platform.deck_cell.door) {
    return std::unexpected(std::format(
        "{}: the deck cell's door bit is the live docked bit, not content",
        where));
  }
  const auto deck = EncodeCell(platform.deck_cell, where);
  if (!deck) return std::unexpected(deck.error());
  const RoomNavigationPlatformImport* kept = ImportOf(import, index);
  Bytes record(kPlatformBytes);
  mpd::PutU32(record, 0, PlatformWord0(platform, kept));
  mpd::PutU32(record, mpd::kWordBytes,
              kInitialState1 | (platform.dock_waypoint << kTerminalShift));
  for (std::size_t point = 0; point < platform.waypoints.size(); ++point) {
    PutSlot(record, kWaypointsAt + (point * kSlotBytes),
            platform.waypoints[point]);
  }
  for (std::size_t segment = 0; segment < platform.travel_ticks.size();
       ++segment) {
    PutSlot(record, kSegmentsAt + (segment * kSlotBytes),
            SegmentSlot(platform, segment));
  }
  const std::size_t unused_at =
      kWaypointsAt + (platform.waypoints.size() * kSlotBytes);
  const std::size_t segments_end =
      kSegmentsAt + (platform.travel_ticks.size() * kSlotBytes);
  const std::size_t unused_bytes =
      (kSegmentsAt - unused_at) + (kPositionAt - segments_end);
  if (kept != nullptr && kept->unused_slots.size() == unused_bytes) {
    const auto split = kept->unused_slots.begin() +
                       static_cast<std::ptrdiff_t>(kSegmentsAt - unused_at);
    std::copy(kept->unused_slots.begin(), split,
              record.begin() + static_cast<std::ptrdiff_t>(unused_at));
    std::copy(split, kept->unused_slots.end(),
              record.begin() + static_cast<std::ptrdiff_t>(segments_end));
  }
  const RoomPlatformWaypoint& first = platform.waypoints.front();
  mpd::PutU32(record, kPositionAt, static_cast<std::uint32_t>(first.x));
  mpd::PutU32(record, kPositionAt + kYAt, static_cast<std::uint32_t>(first.y));
  mpd::PutU32(record, kPositionAt + kZAt, static_cast<std::uint32_t>(first.z));
  mpd::PutU32(record, kDeckCellAt, *deck);
  return record;
}

}  // namespace

Status CheckPlatformDomains(const RoomNavigation& navigation) {
  if (navigation.platforms.size() > kPlatformLimit) {
    return std::unexpected(
        std::format("platforms: {} platforms; the runtime holds 4",
                    navigation.platforms.size()));
  }
  for (std::size_t index = 0; index < navigation.platforms.size(); ++index) {
    if (auto checked = CheckPlatform(navigation.platforms[index],
                                     std::format("platforms record {}", index));
        !checked) {
      return checked;
    }
  }
  return {};
}

Status DecodePlatforms(Section section, RoomNavigation& navigation,
                       RoomNavigationImport& import) {
  if (section.size() % kPlatformBytes != 0 ||
      section.size() > kPlatformLimit * kPlatformBytes) {
    return std::unexpected(std::format(
        "moving_platforms: {} bytes are not up to 4 whole 0xB8-byte records",
        section.size()));
  }
  for (std::size_t index = 0; index * kPlatformBytes < section.size();
       ++index) {
    auto platform = DecodePlatform(
        section.subspan(index * kPlatformBytes, kPlatformBytes), index, import);
    if (!platform) return std::unexpected(platform.error());
    navigation.platforms.push_back(std::move(*platform));
  }
  return {};
}

std::expected<Bytes, std::string> EncodePlatforms(
    const RoomNavigation& navigation, const RoomNavigationImport* import) {
  if (auto checked = CheckPlatformDomains(navigation); !checked) {
    return std::unexpected(checked.error());
  }
  Bytes bytes;
  for (std::size_t index = 0; index < navigation.platforms.size(); ++index) {
    auto record = EncodePlatform(navigation.platforms[index], index, import);
    if (!record) return std::unexpected(record.error());
    bytes.insert(bytes.end(), record->begin(), record->end());
  }
  return bytes;
}

}  // namespace VS::Content::room_navigation

namespace VS::Content {
std::optional<RoomPlatformSegment> PlatformSegment(
    const RoomMovingPlatform& platform, std::size_t segment) {
  const std::size_t points = platform.waypoints.size();
  if (points < 2 || segment >= 2 * (points - 1) ||
      segment >= platform.travel_ticks.size()) {
    return std::nullopt;
  }
  const std::size_t last = points - 1;
  const std::size_t from = segment < last ? segment : (2 * last) - segment;
  const std::size_t to = segment < last ? segment + 1 : from - 1;
  const std::int32_t ticks = platform.travel_ticks[segment];
  const auto axis = [&](std::size_t index) {
    return room_navigation::Velocity(
        room_navigation::Coordinate(platform.waypoints[from], index),
        room_navigation::Coordinate(platform.waypoints[to], index), ticks);
  };
  return RoomPlatformSegment{
      .x = axis(0), .y = axis(1), .z = axis(2), .ticks = ticks};
}
}  // namespace VS::Content
