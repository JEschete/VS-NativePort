// The MAP\MAP*.MPD room file codec (MpdFile.hpp).
#include "Content/MpdFile.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/MpdFields.hpp"

namespace VS::Content {
namespace {

constexpr std::size_t kFileSectionCount = 6;
constexpr std::size_t kSectionEntryBytes = 2 * mpd::kWordBytes;
static_assert(kFileSectionCount * kSectionEntryBytes == kMpdHeaderBytes);

enum class FileSection : std::uint8_t {
  kRoom,
  kTriggers,
  kEntryScript,
  kDoorScripts,
  kPlacements,
  kLoot,
};

struct FileSectionInfo {
  std::string_view name;
  // The game reads the size as a halfword.
  bool halfword;
};

constexpr std::array<FileSectionInfo, kFileSectionCount> kFileSections{{
    {.name = "room data", .halfword = false},
    {.name = "trigger section", .halfword = true},
    {.name = "entry script", .halfword = true},
    {.name = "door script section", .halfword = true},
    {.name = "placement section", .halfword = false},
    {.name = "loot section", .halfword = false},
}};

constexpr std::array<std::string_view, kMpdRoomSectionCount> kRoomSectionNames{
    "geometry",       "collision_map",    "tile_cells",    "doors",
    "lighting",       "ai_navigation",    "section7",      "section8",
    "floor_triggers", "lock_triggers",    "environment",   "texture_effects",
    "effect_scripts", "room_code",        "minimap_scene", "tiled_background",
    "view_triggers",  "moving_platforms", "containers",    "sound_data",
    "section15",      "section16",        "section17",     "zone_bounds",
};

constexpr std::size_t kMaxWord = std::numeric_limits<std::uint32_t>::max();

// The room data's sections, or nothing for a placeholder room.
[[nodiscard]] std::expected<std::optional<MpdRoomSections>, std::string>
DecodeRoom(std::span<const std::byte> data) {
  if (data.size() < kMpdRoomLengthsBytes) {
    if (data.size() == kMpdPlaceholderRoomBytes &&
        std::ranges::all_of(
            data, [](std::byte value) { return value == std::byte{}; })) {
      return std::nullopt;
    }
    return std::unexpected(std::format(
        "the room data's {} bytes are neither a {}-byte zero placeholder nor "
        "{} bytes of section lengths",
        data.size(), kMpdPlaceholderRoomBytes, kMpdRoomLengthsBytes));
  }
  MpdRoomSections sections;
  std::size_t at = kMpdRoomLengthsBytes;
  for (std::size_t index = 0; index < kMpdRoomSectionCount; ++index) {
    const std::uint32_t length = mpd::U32(data, index * mpd::kWordBytes);
    if (length > data.size() - at) {
      return std::unexpected(
          std::format("the {} section's {} bytes run past the {}-byte room "
                      "data",
                      kRoomSectionNames.at(index), length, data.size()));
    }
    const auto bytes = data.subspan(at, length);
    sections.at(index).assign(bytes.begin(), bytes.end());
    at += length;
  }
  if (at != data.size()) {
    return std::unexpected(std::format(
        "{} bytes follow the room data's last section", data.size() - at));
  }
  return sections;
}

[[nodiscard]] std::expected<void, std::string> AppendRoom(
    std::vector<std::byte>& data, const std::optional<MpdRoomSections>& room) {
  if (!room) {
    data.resize(data.size() + kMpdPlaceholderRoomBytes);
    return {};
  }
  for (std::size_t index = 0; index < kMpdRoomSectionCount; ++index) {
    const std::size_t length = room->at(index).size();
    if (length > kMaxWord) {
      return std::unexpected(std::format(
          "the {} section's {} bytes exceed the largest length the game reads",
          kRoomSectionNames.at(index), length));
    }
    mpd::AppendU32(data, static_cast<std::uint32_t>(length));
  }
  for (const std::vector<std::byte>& section : *room) {
    data.insert(data.end(), section.begin(), section.end());
  }
  return {};
}

}  // namespace

std::string_view MpdRoomSectionName(MpdRoomSection section) {
  return kRoomSectionNames.at(static_cast<std::size_t>(section));
}

std::span<const std::byte> MpdSection(const MpdFile& room,
                                      MpdRoomSection section) {
  if (!room.room) return {};
  return room.room->at(static_cast<std::size_t>(section));
}

std::expected<MpdFile, std::string> DecodeMpdFile(
    std::span<const std::byte> data) {
  if (data.size() < kMpdHeaderBytes) {
    return std::unexpected(
        std::format("{} bytes are too short for the {}-byte header",
                    data.size(), kMpdHeaderBytes));
  }
  std::array<std::span<const std::byte>, kFileSectionCount> sections;
  std::size_t next = kMpdHeaderBytes;
  for (std::size_t section = 0; section < kFileSectionCount; ++section) {
    const FileSectionInfo& info = kFileSections.at(section);
    const std::uint32_t offset = mpd::U32(data, section * kSectionEntryBytes);
    const std::uint32_t size =
        mpd::U32(data, (section * kSectionEntryBytes) + mpd::kWordBytes);
    if (offset != next) {
      return std::unexpected(
          std::format("the {} starts at 0x{:X}, not 0x{:X} where the one "
                      "before it ends",
                      info.name, offset, next));
    }
    if (info.halfword && size > kMpdHalfwordSectionMax) {
      return std::unexpected(
          std::format("the {}'s {} bytes exceed the {} the game reads",
                      info.name, size, kMpdHalfwordSectionMax));
    }
    if (size > data.size() - next) {
      return std::unexpected(
          std::format("the {}'s {} bytes at 0x{:X} run past the {}-byte file",
                      info.name, size, offset, data.size()));
    }
    sections.at(section) = data.subspan(next, size);
    next += size;
  }
  if (next != data.size()) {
    return std::unexpected(
        std::format("{} bytes follow the loot section", data.size() - next));
  }
  auto decoded =
      DecodeRoom(sections.at(static_cast<std::size_t>(FileSection::kRoom)));
  if (!decoded) return std::unexpected(decoded.error());
  MpdFile room;
  room.room = std::move(*decoded);
  const auto copy = [&sections](FileSection section) {
    const auto bytes = sections.at(static_cast<std::size_t>(section));
    return std::vector<std::byte>(bytes.begin(), bytes.end());
  };
  room.triggers = copy(FileSection::kTriggers);
  room.entry_script = copy(FileSection::kEntryScript);
  room.door_scripts = copy(FileSection::kDoorScripts);
  room.placements = copy(FileSection::kPlacements);
  room.loot = copy(FileSection::kLoot);
  return room;
}

std::expected<std::vector<std::byte>, std::string> EncodeMpdFile(
    const MpdFile& room) {
  std::vector<std::byte> data(kMpdHeaderBytes);
  std::array<std::size_t, kFileSectionCount + 1> bounds{};
  bounds.at(0) = data.size();
  if (auto appended = AppendRoom(data, room.room); !appended) {
    return std::unexpected(appended.error());
  }
  const std::array<const std::vector<std::byte>*, kFileSectionCount - 1>
      sections{&room.triggers, &room.entry_script, &room.door_scripts,
               &room.placements, &room.loot};
  for (std::size_t index = 0; index < sections.size(); ++index) {
    const std::vector<std::byte>& section = *sections.at(index);
    const FileSectionInfo& info = kFileSections.at(index + 1);
    if (info.halfword && section.size() > kMpdHalfwordSectionMax) {
      return std::unexpected(
          std::format("the {}'s {} bytes exceed the {} the game reads",
                      info.name, section.size(), kMpdHalfwordSectionMax));
    }
    bounds.at(index + 1) = data.size();
    data.insert(data.end(), section.begin(), section.end());
  }
  bounds.at(kFileSectionCount) = data.size();
  if (data.size() > kMaxWord) {
    return std::unexpected(std::format(
        "the room's {} bytes exceed the largest offset the game reads",
        data.size()));
  }
  for (std::size_t section = 0; section < kFileSectionCount; ++section) {
    mpd::PutU32(data, section * kSectionEntryBytes,
                static_cast<std::uint32_t>(bounds.at(section)));
    mpd::PutU32(data, (section * kSectionEntryBytes) + mpd::kWordBytes,
                static_cast<std::uint32_t>(bounds.at(section + 1) -
                                           bounds.at(section)));
  }
  return data;
}

}  // namespace VS::Content
