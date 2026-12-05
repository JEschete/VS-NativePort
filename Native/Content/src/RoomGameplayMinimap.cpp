#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/MpdFields.hpp"
#include "Content/RoomGameplay.hpp"
#include "Content/RoomGameplayFormat.hpp"

// The minimap scene (Field/MinimapScene.hpp) and the room sound-effect bank
// (Engine/Audio/SfxCore.cpp, SoundEffectPrograms.hpp).
namespace VS::Content::room_gameplay {
namespace {

using mpd::AppendU16;
using mpd::AppendU32;
using mpd::AppendU8;
using mpd::kHalfBytes;
using mpd::kWordBytes;
using mpd::S16;
using mpd::U16;
using mpd::U32;
using mpd::U8;

constexpr std::size_t kSceneRecordBytes = 12;
constexpr std::size_t kScenePayloadLengthAt = 4;
constexpr std::size_t kSceneZoneAt = 8;
constexpr std::size_t kSceneMapAt = 10;
constexpr std::size_t kVertexBytes = 8;
constexpr std::uint32_t kMaxVertices = 256;
constexpr std::uint8_t kNoLink = 0xFF;
// A door's word: its vertex, the room it links to, its states and its gate.
constexpr std::size_t kDoorFields = 4;
constexpr std::size_t kDoorGateAt = 3;
constexpr std::int64_t kSignedHalfMin = -0x8000;
constexpr std::int64_t kSignedHalfMax = 0x7FFF;
constexpr std::int64_t kByteMax = 0xFF;
constexpr std::int64_t kHalfMax = 0xFFFF;

constexpr std::size_t kAkaoHeaderBytes = 0x10;
constexpr std::array<std::byte, 4> kAkaoMagic{
    std::byte{'A'},
    std::byte{'K'},
    std::byte{'A'},
    std::byte{'O'},
};
constexpr std::size_t kEntriesAt = 4;
constexpr std::size_t kSelectorAt = 8;
constexpr std::uint32_t kBankMask = 0x7FFF;
constexpr std::uint32_t kMaxSoundEntries = 4;

// Reads a payload front to back, failing once on the first overrun.
class PayloadReader {
 public:
  PayloadReader(ByteSpan bytes, std::string where)
      : bytes_(bytes), where_(std::move(where)) {}

  [[nodiscard]] std::expected<std::uint32_t, std::string> Count(
      std::size_t entry_bytes, std::string_view what) {
    if (at_ + kWordBytes > bytes_.size()) return Overrun(what);
    const std::uint32_t count = U32(bytes_, at_);
    at_ += kWordBytes;
    if (count > (bytes_.size() - at_) / entry_bytes) return Overrun(what);
    return count;
  }
  [[nodiscard]] ByteSpan Take(std::size_t size) {
    const ByteSpan taken = bytes_.subspan(at_, size);
    at_ += size;
    return taken;
  }
  [[nodiscard]] bool AtEnd() const { return at_ == bytes_.size(); }
  [[nodiscard]] const std::string& Where() const { return where_; }

 private:
  std::unexpected<std::string> Overrun(std::string_view what) const {
    return std::unexpected(
        std::format("{}: the {} run past the room payload", where_, what));
  }

  ByteSpan bytes_;
  std::string where_;
  std::size_t at_ = 0;
};

template <std::size_t kCorners>
std::expected<std::vector<std::array<std::uint32_t, kCorners>>, std::string>
CornersOf(PayloadReader& reader, std::string_view what) {
  auto count = reader.Count(kWordBytes, what);
  if (!count) return std::unexpected(count.error());
  std::vector<std::array<std::uint32_t, kCorners>> entries(*count);
  for (auto& entry : entries) {
    const ByteSpan word = reader.Take(kWordBytes);
    for (std::size_t corner = 0; corner < kCorners; ++corner) {
      entry.at(corner) = U8(word, corner);
    }
  }
  return entries;
}

std::expected<void, std::string> ReadTables(PayloadReader& reader,
                                            RoomMinimapRoom& room) {
  auto triangles = CornersOf<kRoomMinimapTriangleCorners>(reader, "triangles");
  if (!triangles) return std::unexpected(triangles.error());
  room.triangles = std::move(*triangles);
  auto quads = CornersOf<kRoomMinimapQuadCorners>(reader, "quads");
  if (!quads) return std::unexpected(quads.error());
  room.quads = std::move(*quads);
  auto bright = CornersOf<2>(reader, "bright lines");
  if (!bright) return std::unexpected(bright.error());
  room.bright_lines = std::move(*bright);
  auto dim = CornersOf<2>(reader, "dim lines");
  if (!dim) return std::unexpected(dim.error());
  room.dim_lines = std::move(*dim);
  auto doors = CornersOf<kDoorFields>(reader, "doors");
  if (!doors) return std::unexpected(doors.error());
  for (const auto& door : *doors) {
    room.doors.push_back(
        {.vertex = door[0],
         .links_to = door[1] == kNoLink ? std::nullopt
                                        : std::optional<std::uint32_t>(door[1]),
         .state = door[2] & kMinimapDoorStates,
         .gate = door[kDoorGateAt]});
  }
  return {};
}

std::expected<RoomMinimapRoom, std::string> SceneRoomAt(ByteSpan record,
                                                        ByteSpan payload,
                                                        std::size_t index) {
  RoomMinimapRoom room{
      .zone = static_cast<std::uint32_t>(
          static_cast<std::uint16_t>(S16(record, kSceneZoneAt))),
      .slot = S16(record, kSceneMapAt) - 1,
      .vertices = {},
      .triangles = {},
      .quads = {},
      .bright_lines = {},
      .dim_lines = {},
      .doors = {}};
  PayloadReader reader(payload, std::format("minimap_scene record {}", index));
  auto vertices = reader.Count(kVertexBytes, "vertices");
  if (!vertices) return std::unexpected(vertices.error());
  for (std::uint32_t vertex = 0; vertex < *vertices; ++vertex) {
    const ByteSpan bytes = reader.Take(kVertexBytes);
    room.vertices.push_back({.x = S16(bytes, 0),
                             .y = S16(bytes, kHalfBytes),
                             .z = S16(bytes, 2 * kHalfBytes)});
  }
  if (auto tables = ReadTables(reader, room); !tables) {
    return std::unexpected(tables.error());
  }
  if (!reader.AtEnd()) {
    return std::unexpected(std::format(
        "{}: bytes follow the tables in the room payload", reader.Where()));
  }
  return room;
}

template <std::size_t kCorners>
void AppendCorners(std::span<const std::array<std::uint32_t, kCorners>> entries,
                   std::vector<std::byte>& bytes) {
  AppendU32(bytes, static_cast<std::uint32_t>(entries.size()));
  for (const auto& entry : entries) {
    for (std::size_t corner = 0; corner < kWordBytes; ++corner) {
      AppendU8(bytes, corner < kCorners
                          ? static_cast<std::uint8_t>(entry.at(corner))
                          : std::uint8_t{0});
    }
  }
}

std::expected<void, std::string> CheckCorners(
    std::span<const std::uint32_t> corners, const std::string& where) {
  for (const std::uint32_t corner : corners) {
    if (auto fits = CheckFits(where, "vertex index", corner, 0, kByteMax);
        !fits) {
      return fits;
    }
  }
  return {};
}

template <std::size_t kCorners>
std::expected<void, std::string> CheckTable(
    std::span<const std::array<std::uint32_t, kCorners>> entries,
    const std::string& where) {
  for (const auto& entry : entries) {
    if (auto fits = CheckCorners(entry, where); !fits) {
      return fits;
    }
  }
  return {};
}

std::expected<void, std::string> CheckSceneRoom(const RoomMinimapRoom& room,
                                                const std::string& where) {
  if (auto fits = CheckFits(where, "zone", room.zone, 0, kHalfMax); !fits) {
    return fits;
  }
  if (auto fits = CheckFits(where, "slot", room.slot, kSignedHalfMin - 1,
                            kSignedHalfMax - 1);
      !fits) {
    return fits;
  }
  if (auto fits = CheckFits(where, "vertex count",
                            static_cast<std::int64_t>(room.vertices.size()), 0,
                            kMaxVertices);
      !fits) {
    return fits;
  }
  for (const RoomMinimapVertex& vertex : room.vertices) {
    for (const std::int32_t value : {vertex.x, vertex.y, vertex.z}) {
      if (auto fits = CheckFits(where, "vertex coordinate", value,
                                kSignedHalfMin, kSignedHalfMax);
          !fits) {
        return fits;
      }
    }
  }
  if (auto fits =
          CheckTable<kRoomMinimapTriangleCorners>(room.triangles, where);
      !fits) {
    return fits;
  }
  if (auto fits = CheckTable<kRoomMinimapQuadCorners>(room.quads, where);
      !fits) {
    return fits;
  }
  if (auto fits = CheckTable<2>(room.bright_lines, where); !fits) {
    return fits;
  }
  if (auto fits = CheckTable<2>(room.dim_lines, where); !fits) {
    return fits;
  }
  for (const RoomMinimapDoor& door : room.doors) {
    const std::array<std::uint32_t, 3> bytes{
        door.vertex, door.links_to.value_or(0), door.gate};
    if (auto fits = CheckCorners(bytes, where); !fits) {
      return fits;
    }
    if (door.links_to && *door.links_to == kNoLink) {
      return std::unexpected(std::format(
          "{}: door link 255 is the minimap's value for no link", where));
    }
  }
  return {};
}

std::vector<std::byte> ScenePayload(const RoomMinimapRoom& room) {
  std::vector<std::byte> bytes;
  AppendU32(bytes, static_cast<std::uint32_t>(room.vertices.size()));
  for (const RoomMinimapVertex& vertex : room.vertices) {
    AppendU16(bytes, static_cast<std::uint16_t>(vertex.x));
    AppendU16(bytes, static_cast<std::uint16_t>(vertex.y));
    AppendU16(bytes, static_cast<std::uint16_t>(vertex.z));
    AppendU16(bytes, 0);
  }
  AppendCorners<kRoomMinimapTriangleCorners>(room.triangles, bytes);
  AppendCorners<kRoomMinimapQuadCorners>(room.quads, bytes);
  AppendCorners<2>(room.bright_lines, bytes);
  AppendCorners<2>(room.dim_lines, bytes);
  std::vector<std::array<std::uint32_t, kDoorFields>> doors;
  for (const RoomMinimapDoor& door : room.doors) {
    doors.push_back(
        {door.vertex, door.links_to.value_or(kNoLink), door.state, door.gate});
  }
  AppendCorners<kDoorFields>(doors, bytes);
  return bytes;
}

std::expected<RoomSoundEffect, std::string> SoundEffectAt(ByteSpan blob,
                                                          std::size_t index) {
  const std::string where = std::format("sound_data effect {}", index);
  if (blob.size() < kAkaoHeaderBytes ||
      !std::ranges::equal(blob.first(kAkaoMagic.size()), kAkaoMagic)) {
    return std::unexpected(
        std::format("{}: the program blob has no AKAO header", where));
  }
  const std::uint32_t entries = U32(blob, kEntriesAt);
  if (entries > kMaxSoundEntries) {
    return std::unexpected(
        std::format("{}: more entries than offset words", where));
  }
  const ByteSpan programs = blob.subspan(kAkaoHeaderBytes);
  return RoomSoundEffect{.sample_bank = U32(blob, kSelectorAt) & kBankMask,
                         .entries = entries,
                         .programs = {programs.begin(), programs.end()}};
}

// The sound engine reads the bank's 15 selector bits and up to four offset
// words (Audio::SoundEffectBank).
std::expected<void, std::string> CheckSoundEffect(const RoomSoundEffect& effect,
                                                  std::size_t index) {
  const std::string where = std::format("sound_data effect {}", index + 1);
  if (auto fits =
          CheckFits(where, "sample bank", effect.sample_bank, 0, kBankMask);
      !fits) {
    return fits;
  }
  return CheckFits(where, "entry count", effect.entries, 0, kMaxSoundEntries);
}

}  // namespace

std::expected<void, std::string> CheckMinimapDomains(
    const RoomGameplay& records) {
  for (std::size_t index = 0; index < records.minimap.size(); ++index) {
    if (auto fits =
            CheckSceneRoom(records.minimap[index],
                           std::format("minimap_scene record {}", index));
        !fits) {
      return fits;
    }
  }
  for (std::size_t index = 0; index < records.sound_effects.size(); ++index) {
    if (auto fits = CheckSoundEffect(records.sound_effects[index], index);
        !fits) {
      return fits;
    }
  }
  return {};
}

std::expected<std::vector<RoomMinimapRoom>, std::string> DecodeMinimap(
    ByteSpan section) {
  if (section.empty()) return std::vector<RoomMinimapRoom>{};
  if (section.size() < kWordBytes) {
    return std::unexpected("minimap_scene: the section has no room count");
  }
  const std::uint32_t count = U32(section, 0);
  if (count == 0 || count > (section.size() - kWordBytes) / kSceneRecordBytes) {
    return std::unexpected(std::format(
        "minimap_scene: {} room records do not fit the section", count));
  }
  std::vector<RoomMinimapRoom> rooms;
  std::size_t payload_at = kWordBytes + count * kSceneRecordBytes;
  for (std::uint32_t index = 0; index < count; ++index) {
    const ByteSpan record = section.subspan(
        kWordBytes + index * kSceneRecordBytes, kSceneRecordBytes);
    const std::uint32_t length = U32(record, kScenePayloadLengthAt);
    if (length > section.size() - payload_at) {
      return std::unexpected(std::format(
          "minimap_scene record {}: the room payload runs past the section",
          index));
    }
    auto room = SceneRoomAt(record, section.subspan(payload_at, length), index);
    if (!room) return std::unexpected(room.error());
    rooms.push_back(std::move(*room));
    payload_at += length;
  }
  if (payload_at != section.size()) {
    return std::unexpected("minimap_scene: bytes follow the room payloads");
  }
  return rooms;
}

std::expected<Bytes, std::string> EncodeMinimap(
    std::span<const RoomMinimapRoom> rooms) {
  if (rooms.empty()) return Bytes{};
  Bytes section;
  AppendU32(section, static_cast<std::uint32_t>(rooms.size()));
  Bytes payloads;
  for (std::size_t index = 0; index < rooms.size(); ++index) {
    const RoomMinimapRoom& room = rooms[index];
    if (auto fits =
            CheckSceneRoom(room, std::format("minimap_scene record {}", index));
        !fits) {
      return std::unexpected(fits.error());
    }
    const Bytes payload = ScenePayload(room);
    AppendU32(section, 0);
    AppendU32(section, static_cast<std::uint32_t>(payload.size()));
    AppendU16(section, static_cast<std::uint16_t>(room.zone));
    AppendU16(section, static_cast<std::uint16_t>(room.slot + 1));
    payloads.insert(payloads.end(), payload.begin(), payload.end());
  }
  section.insert(section.end(), payloads.begin(), payloads.end());
  return section;
}

std::expected<std::vector<RoomSoundEffect>, std::string> DecodeSoundEffects(
    ByteSpan section) {
  if (section.empty()) return std::vector<RoomSoundEffect>{};
  if (section.size() < kWordBytes) {
    return std::unexpected("sound_data: the section has no effect count");
  }
  const std::uint32_t count = U32(section, 0);
  if (count == 0 || count > section.size() / kWordBytes - 1) {
    return std::unexpected(std::format(
        "sound_data: {} effect offsets do not fit the section", count));
  }
  const std::size_t table_end = (count + 1) * kWordBytes;
  std::vector<RoomSoundEffect> effects;
  for (std::uint32_t index = 1; index < count; ++index) {
    const std::size_t at = U32(section, (index + 1) * kWordBytes);
    const std::size_t end = index + 1 < count
                                ? U32(section, (index + 2) * kWordBytes)
                                : section.size();
    if (at < table_end || end <= at || end > section.size()) {
      return std::unexpected(std::format(
          "sound_data effect {}: offset {} is not after the previous effect "
          "inside the section",
          index, at));
    }
    auto effect = SoundEffectAt(section.subspan(at, end - at), index);
    if (!effect) return std::unexpected(effect.error());
    effects.push_back(std::move(*effect));
  }
  return effects;
}

std::expected<Bytes, std::string> EncodeSoundEffects(
    std::span<const RoomSoundEffect> effects) {
  if (effects.empty()) return Bytes{};
  const std::size_t count = effects.size() + 1;
  Bytes section;
  AppendU32(section, static_cast<std::uint32_t>(count));
  AppendU32(section, 0);
  std::size_t at = (count + 1) * kWordBytes;
  for (const RoomSoundEffect& effect : effects) {
    AppendU32(section, static_cast<std::uint32_t>(at));
    at += kAkaoHeaderBytes + effect.programs.size();
  }
  for (std::size_t index = 0; index < effects.size(); ++index) {
    const RoomSoundEffect& effect = effects[index];
    if (auto fits = CheckSoundEffect(effect, index); !fits) {
      return std::unexpected(fits.error());
    }
    section.insert(section.end(), kAkaoMagic.begin(), kAkaoMagic.end());
    AppendU32(section, effect.entries);
    AppendU32(section, effect.sample_bank);
    AppendU32(section, 0);
    section.insert(section.end(), effect.programs.begin(),
                   effect.programs.end());
  }
  return section;
}

}  // namespace VS::Content::room_gameplay
