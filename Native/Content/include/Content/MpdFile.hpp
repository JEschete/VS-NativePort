#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The MAP\MAP*.MPD room files, split strictly into their sections for the
// asset pipeline (ASSET_PIPELINE.md §6.3, #198). The room loader reads a room
// file when the room changes (Field/RoomLoading.hpp DecodeRoomFile and
// LoadRoomSections); the typed section families (RoomNavigation.hpp,
// RoomGeometry.hpp, RoomGameplay.hpp) decode the sections this codec splits.
//
// A file is a 0x30-byte header of six (offset, size) little-endian word pairs,
// for the room data, the event triggers, the entry script, the door scripts,
// the placements and the loot, then those sections back to back to the end of
// the file in that order. An empty section's offset is where the one before it
// ends. The game reads the trigger, entry script and door script sizes as
// halfwords. The room data is either 64 zero bytes (a placeholder room, the
// unused debug slots of zone 0) or 24 section lengths followed by those
// sections back to back.
namespace VS::Content {

inline constexpr std::string_view kMpdExtension = ".MPD";
inline constexpr std::size_t kMpdHeaderBytes = 0x30;
inline constexpr std::size_t kMpdRoomSectionCount = 24;
inline constexpr std::size_t kMpdRoomLengthsBytes = kMpdRoomSectionCount * 4;
inline constexpr std::size_t kMpdPlaceholderRoomBytes = 64;
// The largest trigger, entry script and door script section the game reads.
inline constexpr std::size_t kMpdHalfwordSectionMax = 0xFFFF;

// The room data's sections in file order (Field/RoomLoading.hpp
// RoomSectionId names the same slots).
enum class MpdRoomSection : std::uint8_t {
  kGeometry,
  kCollisionMap,
  kTileCells,
  kDoors,
  kLighting,
  kAiNavigation,
  kSection7,
  kSection8,
  kFloorTriggers,
  kLockTriggers,
  kEnvironment,
  kTextureEffects,
  kEffectScripts,
  kRoomCode,
  kMinimapScene,
  kTiledBackground,
  kViewTriggers,
  kMovingPlatforms,
  kContainers,
  kSoundData,
  kSection15,
  kSection16,
  kSection17,
  kZoneBounds,
};

// The section's snake_case name, as errors and authored files name it.
[[nodiscard]] std::string_view MpdRoomSectionName(MpdRoomSection section);

using MpdSectionBytes = std::vector<std::byte>;
using MpdRoomSections = std::array<MpdSectionBytes, kMpdRoomSectionCount>;

struct MpdFile {
  // The room data's sections; nothing for a placeholder room.
  std::optional<MpdRoomSections> room;
  std::vector<std::byte> triggers;
  std::vector<std::byte> entry_script;
  std::vector<std::byte> door_scripts;
  std::vector<std::byte> placements;
  std::vector<std::byte> loot;

  bool operator==(const MpdFile&) const = default;
};

// The room section's bytes; nothing for a placeholder room.
[[nodiscard]] std::span<const std::byte> MpdSection(const MpdFile& room,
                                                    MpdRoomSection section);

// Decodes a whole room file. It refuses what EncodeMpdFile would not rebuild
// byte for byte: sections that do not follow each other from the header to
// the end of the file, an empty section whose offset is not where the one
// before it ends, room data that is neither a placeholder nor section lengths
// that its sections fill exactly, and halfword-sized sections larger than the
// game reads. Errors name the section at fault.
[[nodiscard]] std::expected<MpdFile, std::string> DecodeMpdFile(
    std::span<const std::byte> data);
// The file `room` is, its sections packed from the header on. A file
// DecodeMpdFile returned rebuilds byte for byte.
[[nodiscard]] std::expected<std::vector<std::byte>, std::string> EncodeMpdFile(
    const MpdFile& room);

}  // namespace VS::Content
