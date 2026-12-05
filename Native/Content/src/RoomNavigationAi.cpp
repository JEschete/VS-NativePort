#include <algorithm>
#include <array>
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

// The ai_navigation section (Battle/Ai/RoomAiMap.cpp, AreaRoute.cpp,
// Navigation.hpp, Waypoints.hpp): a 0x498-byte header and one direction byte
// per tile.
namespace VS::Content::room_navigation {
namespace {

constexpr std::size_t kHeaderBytes = 0x498;
constexpr std::uint32_t kAreas = 16;
constexpr std::size_t kPatrolAt = 0x400;
constexpr std::size_t kPatrolRows = 4;
constexpr std::size_t kWaypointSlots = 8;
constexpr std::size_t kRoomWaypointsAt = 0x440;
constexpr std::size_t kSettingsAt = 0x450;
constexpr std::size_t kGateEndsAt = 0x454;
constexpr std::size_t kGateEnds = 16;
constexpr std::size_t kLinksPerPlatform = 2;
constexpr std::size_t kLinkedPlatforms = 4;
constexpr std::size_t kStaleAt = 0x474;
constexpr std::size_t kStaleBytes = 32;
constexpr std::size_t kBoundsAt = 0x494;
constexpr std::size_t kTailAlignment = 4;

// Route endpoint halves: z bits 0-4, x 5-9, platform gate 10, step kind
// 11-12, long step length - 1 or gate selector 13-14, closed 15 (runtime).
constexpr std::uint32_t kCoordinateMask = 0x1F;
constexpr unsigned kCoordinateBits = 5;
constexpr std::uint16_t kEndpointGate = 0x400;
constexpr std::uint16_t kEndpointClosed = 0x8000;
constexpr std::uint16_t kEndpointDefined = 0x1BE0;
constexpr unsigned kStepKindShift = 11;
constexpr unsigned kModifierShift = 13;
constexpr std::uint32_t kTwoBitMask = 3;
constexpr unsigned kHalfBits = 16;
constexpr std::uint32_t kHalfMask = 0xFFFF;

// Waypoint halves: x bits 0-4, z 5-9, active 15.
constexpr std::uint16_t kWaypointActive = 0x8000;
constexpr std::uint16_t kWaypointUnused = 0x7C00;

// Settings: bit 20 non-spell actions, 21-28 action delay, 29-31 engagement.
constexpr std::uint32_t kSettingsUnread = 0xFFFFF;
constexpr unsigned kNonSpellBit = 20;
constexpr unsigned kDelayShift = 21;
constexpr std::uint32_t kDelayMask = 0xFF;
constexpr unsigned kEngagementShift = 29;
constexpr std::uint32_t kEngagementMask = 7;

// Gate ends: x bits 0-4, z 5-9, unread 10-15.
constexpr unsigned kGateReservedShift = 10;
constexpr std::uint32_t kGateReservedMask = 0x3F;

// Bounds bytes: max x, max z, min x, min z.
constexpr std::size_t kBoundsMaxZ = 1;
constexpr std::size_t kBoundsMinX = 2;
constexpr std::size_t kBoundsMinZ = 3;
constexpr std::size_t kBoundBytes = 4;
constexpr std::int64_t kByteMax = 0xFF;

std::string RouteName(std::uint32_t from, std::uint32_t to) {
  return std::format("route {}->{}", from, to);
}

std::expected<RoomAiRouteEnd, std::string> DecodeEnd(std::uint16_t half,
                                                     std::string_view where) {
  if ((half & kEndpointClosed) != 0) {
    return std::unexpected(std::format(
        "ai_navigation {}: the endpoint is closed (runtime state)", where));
  }
  RoomAiRouteEnd end{
      .tile = {.x = static_cast<std::int32_t>((half >> kCoordinateBits) &
                                              kCoordinateMask),
               .z = static_cast<std::int32_t>(half & kCoordinateMask)},
      .step_kind = (half >> kStepKindShift) & kTwoBitMask,
      .step_length = 1,
      .platform_gate = std::nullopt};
  const std::uint32_t modifier = (half >> kModifierShift) & kTwoBitMask;
  if ((half & kEndpointGate) != 0) {
    end.platform_gate = modifier;
  } else {
    end.step_length = modifier + 1;
  }
  return end;
}

Status DecodeRoutes(Section section, RoomAiNavigation& ai) {
  for (std::uint32_t from = 0; from < kAreas; ++from) {
    for (std::uint32_t to = 0; to < kAreas; ++to) {
      const std::uint32_t word =
          mpd::U32(section, ((from * kAreas) + to) * mpd::kWordBytes);
      if (word == 0) continue;
      const auto first = static_cast<std::uint16_t>(word & kHalfMask);
      const auto second = static_cast<std::uint16_t>(word >> kHalfBits);
      const std::string where = RouteName(from, to);
      if ((first & kEndpointDefined) == 0 ||
          (second != 0 && (second & kEndpointDefined) == 0)) {
        return std::unexpected(std::format(
            "ai_navigation {}: an endpoint without x or step kind reads as "
            "none but is not zero (0x{:08x})",
            where, word));
      }
      RoomAiRoute route;
      route.from_area = from;
      route.to_area = to;
      auto end = DecodeEnd(first, where);
      if (!end) return std::unexpected(end.error());
      route.first = *end;
      if (second != 0) {
        end = DecodeEnd(second, where);
        if (!end) return std::unexpected(end.error());
        route.second = *end;
      }
      ai.routes.push_back(std::move(route));
    }
  }
  return {};
}

std::expected<RoomAiWaypointSlots, std::string> DecodeSlots(
    Section section, std::size_t at, std::string_view where) {
  RoomAiWaypointSlots slots;
  for (std::size_t slot = 0; slot < kWaypointSlots; ++slot) {
    const std::uint16_t half = mpd::U16(section, at + (slot * mpd::kHalfBytes));
    if ((half & kWaypointUnused) != 0 ||
        ((half & kWaypointActive) == 0 && half != 0)) {
      return std::unexpected(
          std::format("ai_navigation {} slot {}: 0x{:04x} sets unread bits",
                      where, slot, half));
    }
    if ((half & kWaypointActive) == 0) {
      slots.emplace_back();
      continue;
    }
    slots.emplace_back(
        RoomTile{.x = static_cast<std::int32_t>(half & kCoordinateMask),
                 .z = static_cast<std::int32_t>((half >> kCoordinateBits) &
                                                kCoordinateMask)});
  }
  while (!slots.empty() && !slots.back()) slots.pop_back();
  return slots;
}

Status DecodeWaypoints(Section section, RoomAiNavigation& ai) {
  for (std::size_t row = 0; row < kPatrolRows; ++row) {
    auto slots = DecodeSlots(
        section, kPatrolAt + (row * kWaypointSlots * mpd::kHalfBytes),
        std::format("patrol route {}", row));
    if (!slots) return std::unexpected(slots.error());
    ai.patrol_routes.push_back(std::move(*slots));
  }
  while (!ai.patrol_routes.empty() && ai.patrol_routes.back().empty()) {
    ai.patrol_routes.pop_back();
  }
  auto room = DecodeSlots(section, kRoomWaypointsAt, "room waypoints");
  if (!room) return std::unexpected(room.error());
  ai.room_waypoints = std::move(*room);
  return {};
}

RoomTile GateEnd(std::uint16_t half) {
  return {.x = static_cast<std::int32_t>(half & kCoordinateMask),
          .z = static_cast<std::int32_t>((half >> kCoordinateBits) &
                                         kCoordinateMask)};
}

void DecodeGateEnds(Section section, RoomAiNavigation& ai,
                    RoomNavigationImport& import) {
  std::vector<std::uint16_t> reserved;
  bool any_reserved = false;
  for (std::size_t end = 0; end < kGateEnds; ++end) {
    const std::uint16_t half =
        mpd::U16(section, kGateEndsAt + (end * mpd::kHalfBytes));
    reserved.push_back(static_cast<std::uint16_t>((half >> kGateReservedShift) &
                                                  kGateReservedMask));
    any_reserved = any_reserved || reserved.back() != 0;
  }
  for (std::size_t link = 0; link < kGateEnds / 2; ++link) {
    const std::size_t at = kGateEndsAt + (link * 2 * mpd::kHalfBytes);
    const RoomTile ground = GateEnd(mpd::U16(section, at));
    const RoomTile deck = GateEnd(mpd::U16(section, at + mpd::kHalfBytes));
    if (ground == RoomTile{} && deck == RoomTile{}) continue;
    ai.platform_links.push_back(
        {.platform = static_cast<std::uint32_t>(link / kLinksPerPlatform),
         .link = static_cast<std::uint32_t>(link % kLinksPerPlatform),
         .ground = ground,
         .deck = deck});
  }
  if (any_reserved) import.gate_end_reserved = std::move(reserved);
}

void DecodeTail(Section section, std::size_t tiles, RoomAiNavigation& ai,
                RoomNavigationImport& import) {
  const Section tail = section.subspan(kHeaderBytes);
  const std::size_t covered = std::min(tail.size(), tiles);
  for (std::size_t index = 0; index < covered; ++index) {
    ai.blocked_directions.push_back(mpd::U8(tail, index));
  }
  const Section rest = tail.subspan(covered);
  const std::size_t pad =
      (kTailAlignment - (covered % kTailAlignment)) % kTailAlignment;
  // A short table ends the section; a full one is zero-padded to a word.
  const bool canonical = (covered < tiles && rest.empty()) ||
                         (covered == tiles && rest.size() == pad &&
                          std::ranges::all_of(rest, [](std::byte value) {
                            return value == std::byte{0};
                          }));
  if (!canonical) import.ai_tail = Bytes(rest.begin(), rest.end());
}

std::expected<std::uint16_t, std::string> EncodeEnd(const RoomAiRouteEnd& end,
                                                    std::string_view where) {
  if (end.tile.x < 0 || end.tile.z < 0 ||
      end.tile.x > static_cast<std::int32_t>(kCoordinateMask) ||
      end.tile.z > static_cast<std::int32_t>(kCoordinateMask) ||
      end.step_kind > kTwoBitMask) {
    return std::unexpected(std::format(
        "ai {}: tile ({}, {}) or step kind {} does not fit the route word's 5, "
        "5 and 2 bits",
        where, end.tile.x, end.tile.z, end.step_kind));
  }
  const std::uint32_t modifier =
      end.platform_gate ? *end.platform_gate : end.step_length - 1;
  if (modifier > kTwoBitMask || (!end.platform_gate && end.step_length < 1)) {
    return std::unexpected(std::format(
        "ai {}: the step length or gate selector does not fit the route "
        "word's 2 bits",
        where));
  }
  const auto half = static_cast<std::uint16_t>(
      static_cast<std::uint32_t>(end.tile.z) |
      (static_cast<std::uint32_t>(end.tile.x) << kCoordinateBits) |
      (end.platform_gate ? kEndpointGate : 0U) |
      (end.step_kind << kStepKindShift) | (modifier << kModifierShift));
  if ((half & kEndpointDefined) == 0) {
    return std::unexpected(std::format(
        "ai {}: an endpoint at x 0 with step kind 0 reads as none in the "
        "route word",
        where));
  }
  return half;
}

std::expected<std::uint32_t, std::string> RouteWord(const RoomAiRoute& route) {
  const std::string where = RouteName(route.from_area, route.to_area);
  if (route.from_area >= kAreas || route.to_area >= kAreas) {
    return std::unexpected(
        std::format("ai {}: the AI tables hold areas 0 to 15", where));
  }
  const auto first = EncodeEnd(route.first, where);
  if (!first) return std::unexpected(first.error());
  std::uint32_t word = *first;
  if (route.second) {
    const auto second = EncodeEnd(*route.second, where);
    if (!second) return std::unexpected(second.error());
    word |= static_cast<std::uint32_t>(*second) << kHalfBits;
  }
  return word;
}

Status EncodeRoutes(const RoomAiNavigation& ai, Bytes& bytes) {
  for (const RoomAiRoute& route : ai.routes) {
    const auto word = RouteWord(route);
    if (!word) return std::unexpected(word.error());
    mpd::PutU32(bytes,
                ((route.from_area * kAreas) + route.to_area) * mpd::kWordBytes,
                *word);
  }
  return {};
}

std::expected<std::uint16_t, std::string> WaypointWord(const RoomTile& tile) {
  if (tile.x < 0 || tile.z < 0 ||
      tile.x > static_cast<std::int32_t>(kCoordinateMask) ||
      tile.z > static_cast<std::int32_t>(kCoordinateMask)) {
    return std::unexpected(
        std::format("tile ({}, {}) does not fit the waypoint word's 5 bits",
                    tile.x, tile.z));
  }
  return static_cast<std::uint16_t>(
      kWaypointActive | static_cast<std::uint32_t>(tile.x) |
      (static_cast<std::uint32_t>(tile.z) << kCoordinateBits));
}

Status EncodeSlots(const RoomAiWaypointSlots& slots, std::size_t at,
                   std::string_view where, Bytes& bytes) {
  if (slots.size() > kWaypointSlots) {
    return std::unexpected(std::format("ai {}: {} slots; the AI tables hold 8",
                                       where, slots.size()));
  }
  for (std::size_t slot = 0; slot < slots.size(); ++slot) {
    if (!slots[slot]) continue;
    const auto word = WaypointWord(*slots[slot]);
    if (!word) {
      return std::unexpected(
          std::format("ai {} slot {}: {}", where, slot, word.error()));
    }
    mpd::PutU16(bytes, at + (slot * mpd::kHalfBytes), *word);
  }
  return {};
}

Status EncodeWaypoints(const RoomAiNavigation& ai, Bytes& bytes) {
  if (ai.patrol_routes.size() > kPatrolRows) {
    return std::unexpected(std::format(
        "ai: {} patrol routes; the AI tables hold 4", ai.patrol_routes.size()));
  }
  for (std::size_t row = 0; row < ai.patrol_routes.size(); ++row) {
    if (auto slots =
            EncodeSlots(ai.patrol_routes[row],
                        kPatrolAt + (row * kWaypointSlots * mpd::kHalfBytes),
                        std::format("patrol route {}", row), bytes);
        !slots) {
      return slots;
    }
  }
  return EncodeSlots(ai.room_waypoints, kRoomWaypointsAt, "room waypoints",
                     bytes);
}

std::expected<std::uint16_t, std::string> GateHalf(const RoomTile& tile,
                                                   std::string_view where) {
  if (tile.x < 0 || tile.z < 0 ||
      tile.x > static_cast<std::int32_t>(kCoordinateMask) ||
      tile.z > static_cast<std::int32_t>(kCoordinateMask)) {
    return std::unexpected(
        std::format("ai {}: tile ({}, {}) does not fit the gate word's 5 bits",
                    where, tile.x, tile.z));
  }
  return static_cast<std::uint16_t>(
      static_cast<std::uint32_t>(tile.x) |
      (static_cast<std::uint32_t>(tile.z) << kCoordinateBits));
}

Status EncodeLinks(const RoomAiNavigation& ai,
                   const RoomNavigationImport* import, Bytes& bytes) {
  for (const RoomAiPlatformLink& link : ai.platform_links) {
    const std::string where =
        std::format("platform link {}.{}", link.platform, link.link);
    if (link.link >= kLinksPerPlatform || link.platform >= kLinkedPlatforms) {
      return std::unexpected(std::format(
          "ai {}: the AI tables hold links 0 and 1 of platforms 0 to 3",
          where));
    }
    const std::size_t end =
        ((link.platform * kLinksPerPlatform) + link.link) * 2;
    const auto ground = GateHalf(link.ground, where);
    if (!ground) return std::unexpected(ground.error());
    const auto deck = GateHalf(link.deck, where);
    if (!deck) return std::unexpected(deck.error());
    mpd::PutU16(bytes, kGateEndsAt + (end * mpd::kHalfBytes), *ground);
    mpd::PutU16(bytes, kGateEndsAt + ((end + 1) * mpd::kHalfBytes), *deck);
  }
  if (import != nullptr && import->gate_end_reserved.size() == kGateEnds) {
    for (std::size_t end = 0; end < kGateEnds; ++end) {
      const std::size_t at = kGateEndsAt + (end * mpd::kHalfBytes);
      const auto reserved = static_cast<std::uint32_t>(
          import->gate_end_reserved[end] & kGateReservedMask);
      mpd::PutU16(bytes, at,
                  static_cast<std::uint16_t>(mpd::U16(bytes, at) |
                                             (reserved << kGateReservedShift)));
    }
  }
  return {};
}

std::array<std::int32_t, kBoundBytes> BoundBytes(const RoomAiNavigation& ai) {
  return {ai.bounds.max.x, ai.bounds.max.z, ai.bounds.min.x, ai.bounds.min.z};
}

// The runtime settings hold the delay, the engagement limit and the bounds in
// bytes (Battle/Ai/RoomAiMap.cpp SettingsRefusal).
Status CheckSettings(const RoomAiNavigation& ai) {
  if (ai.default_action_delay > kByteMax || ai.engagement_limit > kByteMax) {
    return std::unexpected(
        std::format("ai: action delay {} or engagement limit {} is past 255",
                    ai.default_action_delay, ai.engagement_limit));
  }
  for (const std::int32_t bound : BoundBytes(ai)) {
    if (auto fits = Fits(bound, 0, kByteMax, "ai: a bound"); !fits) {
      return fits;
    }
  }
  return {};
}

Status EncodeSettings(const RoomAiNavigation& ai, Bytes& bytes) {
  if (auto settings = CheckSettings(ai); !settings) {
    return settings;
  }
  if (ai.engagement_limit > kEngagementMask) {
    return std::unexpected(
        std::format("ai: engagement limit {} does not fit the MPD's 3 bits",
                    ai.engagement_limit));
  }
  mpd::PutU32(bytes, kSettingsAt,
              (ai.allows_non_spell_actions ? 1U << kNonSpellBit : 0U) |
                  (ai.default_action_delay << kDelayShift) |
                  (ai.engagement_limit << kEngagementShift));
  const std::array<std::int32_t, kBoundBytes> bounds = BoundBytes(ai);
  for (std::size_t index = 0; index < bounds.size(); ++index) {
    mpd::PutU8(bytes, kBoundsAt + index,
               static_cast<std::uint8_t>(bounds[index]));
  }
  return {};
}

}  // namespace

Status CheckAiDomains(const RoomNavigation& navigation) {
  if (!navigation.ai) return {};
  const RoomAiNavigation& ai = *navigation.ai;
  Bytes scratch(kHeaderBytes);
  for (auto status : {EncodeRoutes(ai, scratch), EncodeWaypoints(ai, scratch),
                      EncodeLinks(ai, nullptr, scratch), CheckSettings(ai)}) {
    if (!status) return status;
  }
  return {};
}

Status DecodeAi(Section section, RoomNavigation& navigation,
                RoomNavigationImport& import) {
  if (section.empty()) return {};
  if (section.size() < kHeaderBytes) {
    return std::unexpected(std::format(
        "ai_navigation: {} bytes are shorter than the 0x498-byte header",
        section.size()));
  }
  const std::uint32_t settings = mpd::U32(section, kSettingsAt);
  if ((settings & kSettingsUnread) != 0) {
    return std::unexpected(std::format(
        "ai_navigation: settings 0x{:08x} set the unread bits 0-19", settings));
  }
  RoomAiNavigation ai;
  ai.allows_non_spell_actions = ((settings >> kNonSpellBit) & 1U) != 0;
  ai.default_action_delay = (settings >> kDelayShift) & kDelayMask;
  ai.engagement_limit = (settings >> kEngagementShift) & kEngagementMask;
  ai.bounds = {.min = {.x = mpd::U8(section, kBoundsAt + kBoundsMinX),
                       .z = mpd::U8(section, kBoundsAt + kBoundsMinZ)},
               .max = {.x = mpd::U8(section, kBoundsAt),
                       .z = mpd::U8(section, kBoundsAt + kBoundsMaxZ)}};
  if (auto routes = DecodeRoutes(section, ai); !routes) {
    return routes;
  }
  if (auto waypoints = DecodeWaypoints(section, ai); !waypoints) {
    return waypoints;
  }
  DecodeGateEnds(section, ai, import);
  const Section stale = section.subspan(kStaleAt, kStaleBytes);
  if (std::ranges::any_of(
          stale, [](std::byte value) { return value != std::byte{}; })) {
    import.ai_stale = Bytes(stale.begin(), stale.end());
  }
  DecodeTail(section, TileCount(navigation.collision), ai, import);
  navigation.ai = std::move(ai);
  return {};
}

std::expected<Bytes, std::string> EncodeAi(const RoomNavigation& navigation,
                                           const RoomNavigationImport* import) {
  if (!navigation.ai) return Bytes{};
  const RoomAiNavigation& ai = *navigation.ai;
  if (ai.blocked_directions.size() > TileCount(navigation.collision)) {
    return std::unexpected(std::format(
        "ai: {} blocked-direction tiles; the collision grid has {}",
        ai.blocked_directions.size(), TileCount(navigation.collision)));
  }
  Bytes bytes(kHeaderBytes);
  for (auto status :
       {EncodeRoutes(ai, bytes), EncodeWaypoints(ai, bytes),
        EncodeLinks(ai, import, bytes), EncodeSettings(ai, bytes)}) {
    if (!status) return std::unexpected(status.error());
  }
  if (import != nullptr && import->ai_stale &&
      import->ai_stale->size() == kStaleBytes) {
    std::ranges::copy(*import->ai_stale, bytes.begin() + kStaleAt);
  }
  for (const std::uint8_t value : ai.blocked_directions) {
    mpd::AppendU8(bytes, value);
  }
  if (import != nullptr && import->ai_tail) {
    bytes.insert(bytes.end(), import->ai_tail->begin(), import->ai_tail->end());
  } else if (ai.blocked_directions.size() == TileCount(navigation.collision)) {
    while (bytes.size() % kTailAlignment != 0) mpd::AppendU8(bytes, 0);
  }
  return bytes;
}

}  // namespace VS::Content::room_navigation

namespace VS::Content {

std::expected<std::uint32_t, std::string> RoomAiRouteWord(
    const RoomAiRoute& route) {
  return room_navigation::RouteWord(route);
}

std::expected<std::uint16_t, std::string> RoomAiWaypointWord(
    const RoomTile& tile) {
  return room_navigation::WaypointWord(tile);
}

}  // namespace VS::Content
