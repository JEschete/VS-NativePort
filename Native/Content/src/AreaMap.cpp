#include "Content/AreaMap.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <limits>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/ConversionManifest.hpp"
#include "Content/EventScript.hpp"
#include "Content/GameTextCodec.hpp"
#include "Content/RoomReferences.hpp"

namespace VS::Content {
namespace {

constexpr std::size_t kWordBytes = 4;
constexpr std::size_t kHalfBytes = 2;
constexpr std::size_t kByteBits = 8;
// A room record: a word the game sets once the room is visited, the payload
// size, then the zone and the map number (the room's slot plus one).
constexpr std::size_t kRecordBytes = 12;
constexpr std::size_t kRecordSizeAt = 4;
constexpr std::size_t kRecordZoneAt = 8;
constexpr std::size_t kRecordMapAt = 10;
// x, y and z halfwords and a pad halfword.
constexpr std::size_t kVertexBytes = 8;
constexpr std::size_t kEntryBytes = 4;
// A marker entry: its vertex, destination, kind bits and door state bytes.
constexpr std::size_t kMarkerVertexAt = 0;
constexpr std::size_t kMarkerLinkAt = 1;
constexpr std::size_t kMarkerKindsAt = 2;
constexpr std::size_t kMarkerDoorAt = 3;
// A name table entry: the name, then the previous and next room's indices.
constexpr std::size_t kNameBytes = 32;
constexpr std::size_t kNameEntryBytes = 36;
// One-byte vertex indices.
constexpr std::size_t kVertexLimit = 256;
// The destination byte of an exit to nowhere and of every other marker.
constexpr std::uint8_t kNowhere = 0xFF;
constexpr std::int64_t kHalfMin = std::numeric_limits<std::int16_t>::min();
constexpr std::int64_t kHalfMax = std::numeric_limits<std::int16_t>::max();
// The layout controls every named room's text starts with.
constexpr std::array kNamePrefix{
    std::byte{0xF8}, std::byte{0x00}, std::byte{0xFB},
    std::byte{0x04}, std::byte{0xFB}, std::byte{0x06},
};
constexpr std::string_view kUnmappedGlyph = "{glyph:";

std::uint32_t ReadUnsigned(std::span<const std::byte> bytes, std::size_t at,
                           std::size_t width) {
  std::uint32_t value = 0;
  for (std::size_t index = 0; index < width; ++index) {
    value |= std::to_integer<std::uint32_t>(bytes[at + index])
             << (kByteBits * index);
  }
  return value;
}

std::int32_t ReadHalf(std::span<const std::byte> bytes, std::size_t at) {
  return static_cast<std::int16_t>(ReadUnsigned(bytes, at, kHalfBytes));
}

void Append(std::vector<std::byte>& bytes, std::uint32_t value,
            std::size_t width) {
  for (std::size_t index = 0; index < width; ++index) {
    bytes.push_back(static_cast<std::byte>(value >> (kByteBits * index)));
  }
}

void AppendHalf(std::vector<std::byte>& bytes, std::int64_t value) {
  Append(bytes, static_cast<std::uint32_t>(value), kHalfBytes);
}

// Reads a room payload front to back, refusing to read past its end.
class PayloadReader {
 public:
  PayloadReader(std::span<const std::byte> bytes, std::string where)
      : bytes_(bytes), where_(std::move(where)) {}

  // The count word of a table of `entry_bytes` entries, once they fit.
  std::expected<std::size_t, std::string> Table(std::string_view table,
                                                std::size_t entry_bytes) {
    if (bytes_.size() - at_ < kWordBytes) {
      return std::unexpected(
          std::format("{} ends before its {} count", where_, table));
    }
    const std::uint32_t count = ReadUnsigned(bytes_, at_, kWordBytes);
    at_ += kWordBytes;
    if (count > (bytes_.size() - at_) / entry_bytes) {
      return std::unexpected(std::format("{}: {} {} do not fit its {} bytes",
                                         where_, count, table, bytes_.size()));
    }
    return count;
  }

  std::span<const std::byte> Take(std::size_t bytes) {
    const auto taken = bytes_.subspan(at_, bytes);
    at_ += bytes;
    return taken;
  }

  [[nodiscard]] std::size_t Left() const { return bytes_.size() - at_; }
  [[nodiscard]] const std::string& Where() const { return where_; }

 private:
  std::span<const std::byte> bytes_;
  std::string where_;
  std::size_t at_ = 0;
};

template <std::size_t kCount>
std::expected<std::vector<std::array<std::uint32_t, kCount>>, std::string>
IndexTable(PayloadReader& reader, std::string_view table) {
  auto count = reader.Table(table, kEntryBytes);
  if (!count) return std::unexpected(count.error());
  std::vector<std::array<std::uint32_t, kCount>> rows(*count);
  for (auto& row : rows) {
    const auto entry = reader.Take(kEntryBytes);
    for (std::size_t corner = 0; corner < kCount; ++corner) {
      row.at(corner) = std::to_integer<std::uint32_t>(entry[corner]);
    }
  }
  return rows;
}

std::expected<std::vector<AreaMapMarker>, std::string> MarkersOf(
    PayloadReader& reader, const RoomReferences& references) {
  auto count = reader.Table("markers", kEntryBytes);
  if (!count) return std::unexpected(count.error());
  std::vector<AreaMapMarker> markers;
  for (std::size_t index = 0; index < *count; ++index) {
    const auto entry = reader.Take(kEntryBytes);
    const auto link = std::to_integer<std::uint8_t>(entry[kMarkerLinkAt]);
    AreaMapMarker marker{
        .vertex = std::to_integer<std::uint32_t>(entry[kMarkerVertexAt]),
        .kinds = std::to_integer<std::uint8_t>(entry[kMarkerKindsAt]),
        .leads_to = std::nullopt,
        .door_state = std::to_integer<std::uint8_t>(entry[kMarkerDoorAt])};
    if ((marker.kinds & ~kAreaMapKnownKinds) != 0) {
      return std::unexpected(
          std::format("{} marker {}: unknown kind bits {:#04x}", reader.Where(),
                      index, marker.kinds & ~kAreaMapKnownKinds));
    }
    if ((marker.kinds & AreaMapKindBit(AreaMapMarkerKind::kExit)) != 0 &&
        link != kNowhere) {
      auto id = references.IdOf(kAreaDomain, link);
      if (!id) {
        return std::unexpected(
            std::format("{} marker {}: {}", reader.Where(), index, id.error()));
      }
      marker.leads_to = *std::move(id);
    }
    markers.push_back(std::move(marker));
  }
  return markers;
}

std::expected<AreaMapRoom, std::string> DecodeRoom(
    std::span<const std::byte> payload, const RoomReferences& references,
    std::string where) {
  PayloadReader reader(payload, std::move(where));
  AreaMapRoom room;
  auto vertices = reader.Table("vertices", kVertexBytes);
  if (!vertices) return std::unexpected(vertices.error());
  for (std::size_t index = 0; index < *vertices; ++index) {
    const auto vertex = reader.Take(kVertexBytes);
    room.vertices.push_back({.x = ReadHalf(vertex, 0),
                             .y = ReadHalf(vertex, kHalfBytes),
                             .z = ReadHalf(vertex, 2 * kHalfBytes)});
  }
  auto triangles = IndexTable<kAreaMapTriangleCorners>(reader, "triangles");
  if (!triangles) return std::unexpected(triangles.error());
  room.triangles = *std::move(triangles);
  auto quads = IndexTable<kAreaMapQuadCorners>(reader, "quads");
  if (!quads) return std::unexpected(quads.error());
  room.quads = *std::move(quads);
  auto outlines = IndexTable<2>(reader, "outlines");
  if (!outlines) return std::unexpected(outlines.error());
  room.outlines = *std::move(outlines);
  auto dim_edges = IndexTable<2>(reader, "dim edges");
  if (!dim_edges) return std::unexpected(dim_edges.error());
  room.dim_edges = *std::move(dim_edges);
  auto markers = MarkersOf(reader, references);
  if (!markers) return std::unexpected(markers.error());
  room.markers = *std::move(markers);
  if (reader.Left() != 0) {
    return std::unexpected(std::format("{} holds {} bytes after its markers",
                                       reader.Where(), reader.Left()));
  }
  return room;
}

// A name the text codec reads back as plain markup; else none, which the
// import keeps byte for byte (the dummy maps' untranslated names).
std::optional<std::string> NameOf(std::span<const std::byte> slot) {
  if (!std::ranges::equal(slot.first(kNamePrefix.size()), kNamePrefix)) {
    return std::nullopt;
  }
  auto decoded = DecodeGameText(slot.subspan(kNamePrefix.size()), "name");
  if (!decoded || decoded->markup.contains(kUnmappedGlyph)) {
    return std::nullopt;
  }
  return std::move(decoded->markup);
}

// Reads the name table after the payloads at `at`: every room's name and
// next room.
std::expected<void, std::string> ReadNames(std::span<const std::byte> bytes,
                                           std::size_t at, AreaMap& area,
                                           std::string_view where) {
  const std::size_t count = area.rooms.size();
  for (std::size_t index = 0; index < count; ++index) {
    const std::size_t entry = at + (index * kNameEntryBytes);
    AreaMapRoom& room = area.rooms[index];
    room.name = NameOf(bytes.subspan(entry, kNameBytes));
    const std::int32_t next = ReadHalf(bytes, entry + kNameBytes + kHalfBytes);
    if (next < 0 || static_cast<std::size_t>(next) >= count) {
      return std::unexpected(
          std::format("{} room {}: next room {} is not one of its {} rooms",
                      where, index, next, count));
    }
    room.next = static_cast<std::uint32_t>(next);
  }
  return {};
}

std::string RoomWhere(std::string_view where, std::size_t index) {
  return std::format("{} room {}", where, index);
}

template <std::size_t kCount>
std::expected<void, std::string> CheckIndices(
    std::span<const std::array<std::uint32_t, kCount>> rows,
    std::size_t vertices, std::string_view table, std::string_view where) {
  for (std::size_t row = 0; row < rows.size(); ++row) {
    for (const std::uint32_t vertex : rows[row]) {
      if (vertex >= vertices) {
        return std::unexpected(std::format("{} {} {} names vertex {} of {}",
                                           where, table, row, vertex,
                                           vertices));
      }
    }
  }
  return {};
}

std::expected<void, std::string> CheckMarkers(const AreaMapRoom& room,
                                              std::string_view where) {
  for (std::size_t index = 0; index < room.markers.size(); ++index) {
    const AreaMapMarker& marker = room.markers[index];
    const std::string at = std::format("{} marker {}", where, index);
    if (marker.vertex >= room.vertices.size()) {
      return std::unexpected(std::format("{} names vertex {} of {}", at,
                                         marker.vertex, room.vertices.size()));
    }
    if ((marker.kinds & ~kAreaMapKnownKinds) != 0) {
      return std::unexpected(std::format("{}: unknown kind bits {:#04x}", at,
                                         marker.kinds & ~kAreaMapKnownKinds));
    }
    if (!marker.leads_to) continue;
    if ((marker.kinds & AreaMapKindBit(AreaMapMarkerKind::kExit)) == 0) {
      return std::unexpected(std::format("{} leads to {} but is not an exit",
                                         at, *marker.leads_to));
    }
    if (!IsContentId(*marker.leads_to)) {
      return std::unexpected(std::format("{} leads to '{}', not an area id", at,
                                         *marker.leads_to));
    }
  }
  return {};
}

std::expected<void, std::string> CheckRoom(const AreaMapRoom& room,
                                           std::string_view where) {
  const std::size_t vertices = room.vertices.size();
  if (auto checked = CheckIndices<kAreaMapTriangleCorners>(
          room.triangles, vertices, "triangle", where);
      !checked) {
    return checked;
  }
  if (auto checked = CheckIndices<kAreaMapQuadCorners>(room.quads, vertices,
                                                       "quad", where);
      !checked) {
    return checked;
  }
  if (auto checked = CheckIndices<2>(room.outlines, vertices, "outline", where);
      !checked) {
    return checked;
  }
  if (auto checked =
          CheckIndices<2>(room.dim_edges, vertices, "dim edge", where);
      !checked) {
    return checked;
  }
  return CheckMarkers(room, where);
}

std::expected<void, std::string> CheckOrder(const AreaMap& area,
                                            std::string_view where) {
  const bool ordered = area.rooms.front().next.has_value();
  std::vector<bool> named(area.rooms.size());
  for (std::size_t index = 0; index < area.rooms.size(); ++index) {
    const AreaMapRoom& room = area.rooms[index];
    const std::string at = RoomWhere(where, index);
    if (room.next.has_value() != ordered) {
      return std::unexpected(std::format(
          "{}: every room or none must name the room NEXT shows", at));
    }
    if (!room.next) continue;
    if (*room.next >= area.rooms.size()) {
      return std::unexpected(std::format("{}: next room {} is not one of {}",
                                         at, *room.next, area.rooms.size()));
    }
    if (named[*room.next]) {
      return std::unexpected(std::format(
          "{}: room {} already follows another room", at, *room.next));
    }
    named[*room.next] = true;
  }
  return {};
}

std::expected<std::uint8_t, std::string> DestinationByte(
    const AreaMapMarker& marker, const RoomReferences& references,
    std::string_view where) {
  if (!marker.leads_to) return kNowhere;
  auto scene = references.LegacyOf(kAreaDomain, *marker.leads_to);
  if (!scene) {
    return std::unexpected(std::format("{}: {}", where, scene.error()));
  }
  if (*scene < 0 || *scene >= kNowhere) {
    return std::unexpected(std::format(
        "{}: scene {} of {} does not fit the format's destination byte", where,
        *scene, *marker.leads_to));
  }
  return static_cast<std::uint8_t>(*scene);
}

template <std::size_t kCount>
void AppendIndices(std::vector<std::byte>& bytes,
                   std::span<const std::array<std::uint32_t, kCount>> rows) {
  Append(bytes, static_cast<std::uint32_t>(rows.size()), kWordBytes);
  for (const auto& row : rows) {
    for (const std::uint32_t vertex : row) {
      bytes.push_back(static_cast<std::byte>(vertex));
    }
    bytes.resize(bytes.size() + kEntryBytes - kCount);
  }
}

std::expected<std::vector<std::byte>, std::string> EncodeRoom(
    const AreaMapRoom& room, const RoomReferences& references,
    std::string_view where) {
  if (room.vertices.size() > kVertexLimit) {
    return std::unexpected(
        std::format("{} has {} vertices; the format holds {}", where,
                    room.vertices.size(), kVertexLimit));
  }
  std::vector<std::byte> bytes;
  Append(bytes, static_cast<std::uint32_t>(room.vertices.size()), kWordBytes);
  for (std::size_t index = 0; index < room.vertices.size(); ++index) {
    const AreaMapVertex& vertex = room.vertices[index];
    for (const std::int32_t axis : {vertex.x, vertex.y, vertex.z}) {
      if (axis < kHalfMin || axis > kHalfMax) {
        return std::unexpected(
            std::format("{} vertex {}: {} does not fit the format's 16 bits",
                        where, index, axis));
      }
      AppendHalf(bytes, axis);
    }
    AppendHalf(bytes, 0);
  }
  AppendIndices<kAreaMapTriangleCorners>(bytes, room.triangles);
  AppendIndices<kAreaMapQuadCorners>(bytes, room.quads);
  AppendIndices<2>(bytes, room.outlines);
  AppendIndices<2>(bytes, room.dim_edges);
  Append(bytes, static_cast<std::uint32_t>(room.markers.size()), kWordBytes);
  for (std::size_t index = 0; index < room.markers.size(); ++index) {
    const AreaMapMarker& marker = room.markers[index];
    auto destination = DestinationByte(
        marker, references, std::format("{} marker {}", where, index));
    if (!destination) return std::unexpected(destination.error());
    bytes.push_back(static_cast<std::byte>(marker.vertex));
    bytes.push_back(static_cast<std::byte>(*destination));
    bytes.push_back(static_cast<std::byte>(marker.kinds));
    bytes.push_back(static_cast<std::byte>(marker.door_state));
  }
  return bytes;
}

std::expected<void, std::string> AppendNames(std::vector<std::byte>& bytes,
                                             const AreaMap& area,
                                             std::string_view where) {
  std::vector<std::uint32_t> previous(area.rooms.size());
  for (std::size_t index = 0; index < area.rooms.size(); ++index) {
    previous[*area.rooms[index].next] = static_cast<std::uint32_t>(index);
  }
  for (std::size_t index = 0; index < area.rooms.size(); ++index) {
    const AreaMapRoom& room = area.rooms[index];
    std::vector<std::byte> name(kNameBytes);
    if (room.name) {
      auto encoded = EncodeAreaRoomName(*room.name, RoomWhere(where, index));
      if (!encoded) return std::unexpected(encoded.error());
      if (encoded->size() > kNameBytes) {
        return std::unexpected(
            std::format("{}: its name takes {} bytes; the format holds {}",
                        RoomWhere(where, index), encoded->size(), kNameBytes));
      }
      std::ranges::copy(*encoded, name.begin());
    }
    bytes.insert(bytes.end(), name.begin(), name.end());
    AppendHalf(bytes, previous[index]);
    AppendHalf(bytes, *room.next);
  }
  return {};
}

std::expected<void, std::string> CheckRecordFits(const AreaMap& area,
                                                 std::string_view where) {
  if (area.rooms.size() > static_cast<std::size_t>(kHalfMax)) {
    return std::unexpected(std::format("{} has {} rooms; the format holds {}",
                                       where, area.rooms.size(), kHalfMax));
  }
  for (std::size_t index = 0; index < area.rooms.size(); ++index) {
    const AreaMapRoom& room = area.rooms[index];
    if (room.zone > kHalfMax || room.slot >= kHalfMax) {
      return std::unexpected(
          std::format("{}: zone {} slot {} does not fit the format's 16 bits",
                      RoomWhere(where, index), room.zone, room.slot));
    }
    if (!room.next && room.name) {
      return std::unexpected(
          std::format("{}: the format keeps names only with a NEXT order",
                      RoomWhere(where, index)));
    }
  }
  return {};
}

// Everything ValidateAreaMap checks but the id, which a decoded file does not
// have yet.
std::expected<void, std::string> CheckRooms(const AreaMap& area,
                                            std::string_view where) {
  if (area.rooms.empty()) {
    return std::unexpected(std::format("{} has no rooms", where));
  }
  std::set<std::pair<std::uint32_t, std::uint32_t>> seen;
  for (std::size_t index = 0; index < area.rooms.size(); ++index) {
    const AreaMapRoom& room = area.rooms[index];
    const std::string at = RoomWhere(where, index);
    if (!seen.emplace(room.zone, room.slot).second) {
      return std::unexpected(
          std::format("{} repeats zone {} slot {}", at, room.zone, room.slot));
    }
    if (auto checked = CheckRoom(room, at); !checked) {
      return checked;
    }
  }
  return CheckOrder(area, where);
}

}  // namespace

std::expected<void, std::string> ValidateAreaMap(const AreaMap& area,
                                                 std::string_view where) {
  if (!area.id.starts_with(kAreaIdPrefix) || !IsContentId(area.id)) {
    return std::unexpected(std::format("{}: '{}' is not an area id ({}...)",
                                       where, area.id, kAreaIdPrefix));
  }
  return CheckRooms(area, where);
}

std::expected<DecodedAreaMap, std::string> DecodeAreaMapBytes(
    std::span<const std::byte> bytes, const RoomReferences& references,
    std::string_view where) {
  if (bytes.size() < kWordBytes) {
    return std::unexpected(std::format("{} has no room count", where));
  }
  const std::uint32_t count = ReadUnsigned(bytes, 0, kWordBytes);
  if (count == 0 || count > (bytes.size() - kWordBytes) / kRecordBytes) {
    return std::unexpected(std::format("{}: {} rooms do not fit its {} bytes",
                                       where, count, bytes.size()));
  }
  DecodedAreaMap decoded;
  std::size_t payload = kWordBytes + (count * kRecordBytes);
  for (std::size_t index = 0; index < count; ++index) {
    const std::size_t record = kWordBytes + (index * kRecordBytes);
    const std::uint32_t size =
        ReadUnsigned(bytes, record + kRecordSizeAt, kWordBytes);
    const std::int32_t zone = ReadHalf(bytes, record + kRecordZoneAt);
    const std::int32_t map = ReadHalf(bytes, record + kRecordMapAt);
    const std::string at = RoomWhere(where, index);
    if (zone < 0 || map < 1) {
      return std::unexpected(
          std::format("{}: zone {} map {} is not a room", at, zone, map));
    }
    if (size > bytes.size() - payload) {
      return std::unexpected(
          std::format("{}: its {} bytes run past the file", at, size));
    }
    auto room = DecodeRoom(bytes.subspan(payload, size), references, at);
    if (!room) return std::unexpected(room.error());
    room->zone = static_cast<std::uint32_t>(zone);
    room->slot = static_cast<std::uint32_t>(map - 1);
    decoded.area.rooms.push_back(*std::move(room));
    payload += size;
  }
  if (payload != bytes.size()) {
    if (bytes.size() - payload < count * kNameEntryBytes) {
      return std::unexpected(
          std::format("{}: {} bytes after the rooms do not hold their names",
                      where, bytes.size() - payload));
    }
    if (auto names = ReadNames(bytes, payload, decoded.area, where); !names) {
      return std::unexpected(names.error());
    }
  }
  if (auto valid = CheckRooms(decoded.area, where); !valid) {
    return std::unexpected(valid.error());
  }
  auto canonical = EncodeAreaMapBytes(decoded.area, references, nullptr, where);
  if (!canonical) return std::unexpected(canonical.error());
  auto import = DiffEventBytes(*canonical, bytes, where);
  if (!import) return std::unexpected(import.error());
  decoded.import = *std::move(import);
  return decoded;
}

std::expected<std::vector<std::byte>, std::string> EncodeAreaMapBytes(
    const AreaMap& area, const RoomReferences& references,
    const EventScriptImport* import, std::string_view where) {
  if (auto valid = CheckRooms(area, where); !valid) {
    return std::unexpected(valid.error());
  }
  if (auto fits = CheckRecordFits(area, where); !fits) {
    return std::unexpected(fits.error());
  }
  std::vector<std::byte> bytes;
  std::vector<std::byte> payloads;
  Append(bytes, static_cast<std::uint32_t>(area.rooms.size()), kWordBytes);
  for (std::size_t index = 0; index < area.rooms.size(); ++index) {
    const AreaMapRoom& room = area.rooms[index];
    auto payload = EncodeRoom(room, references, RoomWhere(where, index));
    if (!payload) return std::unexpected(payload.error());
    Append(bytes, 0, kWordBytes);
    Append(bytes, static_cast<std::uint32_t>(payload->size()), kWordBytes);
    AppendHalf(bytes, room.zone);
    AppendHalf(bytes, static_cast<std::int64_t>(room.slot) + 1);
    payloads.insert(payloads.end(), payload->begin(), payload->end());
  }
  bytes.insert(bytes.end(), payloads.begin(), payloads.end());
  if (area.rooms.front().next) {
    if (auto names = AppendNames(bytes, area, where); !names) {
      return std::unexpected(names.error());
    }
  }
  if (import == nullptr) return bytes;
  return ApplyEventImport(std::move(bytes), *import, where);
}

std::expected<std::vector<std::byte>, std::string> EncodeAreaRoomName(
    std::string_view markup, std::string_view where) {
  auto text = EncodeGameText(markup, where);
  if (!text) return std::unexpected(text.error());
  std::vector<std::byte> bytes(kNamePrefix.begin(), kNamePrefix.end());
  bytes.insert(bytes.end(), text->begin(), text->end());
  return bytes;
}

std::string AreaMapPath(std::string_view id) {
  const std::string_view slug =
      id.starts_with(kAreaIdPrefix) ? id.substr(kAreaIdPrefix.size()) : id;
  return std::format("{}/{}.json", kAreaMapDirectory, slug);
}

std::string AreaMapImportPath(std::string_view id) {
  const std::string_view slug =
      id.starts_with(kAreaIdPrefix) ? id.substr(kAreaIdPrefix.size()) : id;
  return std::format("{}/import/{}.json", kAreaMapDirectory, slug);
}

}  // namespace VS::Content
