#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/MpdFile.hpp"
#include "TestSupport/ModelFixtures.hpp"

namespace {

namespace fs = std::filesystem;
namespace content = VS::Content;
using Bytes = std::vector<std::byte>;
using VS::test_support::ErrorOf;
using VS::test_support::ExtractedModels;
using VS::test_support::LittleWord;
using VS::test_support::ReadModel;

// Measured on the configured disc (ASSET_PIPELINE.md §6.3).
constexpr std::size_t kExtractedFileCount = 512;
constexpr std::size_t kExtractedPlaceholderCount = 91;
constexpr std::size_t kExtractedEntryScriptCount = 389;
constexpr std::size_t kExtractedDoorScriptCount = 201;
constexpr std::size_t kExtractedPlacementCount = 301;
constexpr std::size_t kExtractedLootCount = 144;
constexpr std::size_t kExtractedBytes = 22'450'140;
// Header words: each section's offset and size.
constexpr std::size_t kEntryScriptOffsetAt = 0x10;
constexpr std::size_t kPlacementSizeAt = 0x24;

void PutWord(Bytes& bytes, std::size_t at, std::uint32_t word) {
  for (std::size_t index = 0; index < 4; ++index) {
    bytes.at(at + index) = static_cast<std::byte>(word >> (8U * index));
  }
}

// A room file with these sections, its header pointing at each in turn.
Bytes Packed(const Bytes& room, const Bytes& triggers = {},
             const Bytes& loot = {}) {
  Bytes bytes(content::kMpdHeaderBytes);
  const Bytes none;
  std::size_t word = 0;
  for (const Bytes* section : {&room, &triggers, &none, &none, &none, &loot}) {
    PutWord(bytes, word, static_cast<std::uint32_t>(bytes.size()));
    PutWord(bytes, word + 4, static_cast<std::uint32_t>(section->size()));
    bytes.insert(bytes.end(), section->begin(), section->end());
    word += 8;
  }
  return bytes;
}

// Room section `index` holds `index % 3` bytes of `index + 1`; the entry
// script and the loot are empty.
content::MpdFile SampleRoom() {
  content::MpdFile room;
  room.room.emplace();
  for (std::size_t index = 0; index < content::kMpdRoomSectionCount; ++index) {
    room.room->at(index) = Bytes(index % 3, static_cast<std::byte>(index + 1));
  }
  room.triggers = Bytes(4, std::byte{0x21});
  room.door_scripts = Bytes(2, std::byte{0x22});
  room.placements = Bytes(0x28, std::byte{0x23});
  return room;
}

Bytes Encoded(const content::MpdFile& room) {
  return VS::test_support::Required(content::EncodeMpdFile(room));
}

Bytes Placeholder() { return Bytes(content::kMpdPlaceholderRoomBytes); }

// What the extracted MPD files hold.
struct CorpusCounts {
  std::size_t files = 0;
  std::size_t placeholders = 0;
  std::size_t entry_scripts = 0;
  std::size_t door_scripts = 0;
  std::size_t placements = 0;
  std::size_t loot = 0;
  std::size_t bytes = 0;

  void Add(const content::MpdFile& room, std::size_t size) {
    ++files;
    bytes += size;
    if (!room.room) ++placeholders;
    if (!room.entry_script.empty()) ++entry_scripts;
    if (!room.door_scripts.empty()) ++door_scripts;
    if (!room.placements.empty()) ++placements;
    if (!room.loot.empty()) ++loot;
  }
};

// Decodes the extracted file at `path`, checks it rebuilds exactly and counts
// it.
void CheckExtractedRoom(const fs::path& path, CorpusCounts& counts) {
  CAPTURE(path.filename().string());
  const Bytes bytes = ReadModel(path);
  const auto room = content::DecodeMpdFile(bytes);
  INFO(ErrorOf(room));
  REQUIRE(room.has_value());
  CHECK(Encoded(*room) == bytes);
  counts.Add(*room, bytes.size());
}

}  // namespace

TEST_CASE("MPD files round-trip their room sections and file sections",
          "[content-tables][mpd]") {
  const content::MpdFile room = SampleRoom();
  const Bytes bytes = Encoded(room);
  // 8 sections of 1 byte and 8 of 2 after the lengths.
  constexpr std::size_t kRoom = content::kMpdRoomLengthsBytes + 8 + 16;
  constexpr std::size_t kTriggersAt = 0x30 + kRoom;
  constexpr std::size_t kDoorsAt = kTriggersAt + 4;
  constexpr std::size_t kEnd = kDoorsAt + 2 + 0x28;
  REQUIRE(bytes.size() == kEnd);
  // An empty section starts where the one before it ends.
  const std::vector<std::uint32_t> header{0x30,         kRoom, kTriggersAt, 4,
                                          kDoorsAt,     0,     kDoorsAt,    2,
                                          kDoorsAt + 2, 0x28,  kEnd,        0};
  for (std::size_t word = 0; word < header.size(); ++word) {
    CAPTURE(word);
    CHECK(LittleWord(bytes, 4 * word) == header.at(word));
  }
  for (std::size_t index = 0; index < content::kMpdRoomSectionCount; ++index) {
    CAPTURE(index);
    CHECK(LittleWord(bytes, 0x30 + (4 * index)) == index % 3);
  }
  const auto decoded = content::DecodeMpdFile(bytes);
  REQUIRE(decoded == room);
  const auto lighting =
      content::MpdSection(*decoded, content::MpdRoomSection::kLighting);
  CHECK(Bytes(lighting.begin(), lighting.end()) == Bytes{std::byte{5}});
  CHECK(content::MpdRoomSectionName(content::MpdRoomSection::kZoneBounds) ==
        "zone_bounds");
}

TEST_CASE("MPD placeholder rooms are 64 zero bytes without sections",
          "[content-tables][mpd]") {
  const content::MpdFile placeholder;
  const Bytes placeholder_bytes = Encoded(placeholder);
  CHECK(placeholder_bytes == Packed(Placeholder()));
  CHECK(content::DecodeMpdFile(placeholder_bytes) == placeholder);
  CHECK(content::MpdSection(placeholder, content::MpdRoomSection::kGeometry)
            .empty());
  // Room data whose 24 sections are all empty is not a placeholder.
  content::MpdFile no_sections;
  no_sections.room.emplace();
  CHECK(Encoded(no_sections) == Packed(Bytes(content::kMpdRoomLengthsBytes)));
  CHECK(content::DecodeMpdFile(Encoded(no_sections)) == no_sections);
}

TEST_CASE("MPD coding names the bytes it rejects", "[content-tables][mpd]") {
  struct Refused {
    Bytes bytes;
    std::string_view error;
  };
  const Bytes bytes = Packed(Placeholder());
  Bytes short_header(bytes.begin(), bytes.begin() + 47);
  Bytes trailing = bytes;
  trailing.push_back(std::byte{0});
  Bytes moved_empty = bytes;
  PutWord(moved_empty, kEntryScriptOffsetAt, 0);
  Bytes overrun = bytes;
  PutWord(overrun, kPlacementSizeAt, 1);
  Bytes marked_placeholder = Placeholder();
  marked_placeholder.at(10) = std::byte{1};
  Bytes long_section(content::kMpdRoomLengthsBytes);
  constexpr std::size_t kAiNavigationLengthAt = std::size_t{5} * 4;
  PutWord(long_section, kAiNavigationLengthAt, 4);
  Bytes trailing_room(content::kMpdRoomLengthsBytes + 4);
  const Bytes oversized(content::kMpdHalfwordSectionMax + 1);
  const std::vector<Refused> refusals{
      {short_header, "47 bytes are too short for the 48-byte header"},
      {trailing, "1 bytes follow the loot section"},
      {moved_empty,
       "the entry script starts at 0x0, not 0x70 where the one before it "
       "ends"},
      {overrun,
       "the placement section's 1 bytes at 0x70 run past the "
       "112-byte file"},
      {Packed(Placeholder(), oversized),
       "the trigger section's 65536 bytes exceed the 65535 the game reads"},
      {Packed(marked_placeholder),
       "the room data's 64 bytes are neither a 64-byte zero placeholder nor "
       "96 bytes of section lengths"},
      {Packed(long_section),
       "the ai_navigation section's 4 bytes run past the 96-byte room data"},
      {Packed(trailing_room), "4 bytes follow the room data's last section"},
  };
  for (const Refused& refused : refusals) {
    CAPTURE(refused.error);
    CHECK(ErrorOf(content::DecodeMpdFile(refused.bytes)) == refused.error);
  }
  content::MpdFile too_long;
  too_long.door_scripts = oversized;
  CHECK(ErrorOf(content::EncodeMpdFile(too_long)) ==
        "the door script section's 65536 bytes exceed the 65535 the game "
        "reads");
}

TEST_CASE("Extracted MPD files decode and rebuild their exact bytes",
          "[content-tables][mpd][extract]") {
  const auto models = ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  CorpusCounts counts;
  for (const auto& entry :
       fs::directory_iterator(models->parent_path() / "MAP")) {
    if (entry.path().extension() == fs::path(content::kMpdExtension)) {
      CheckExtractedRoom(entry.path(), counts);
    }
  }
  CHECK(counts.files == kExtractedFileCount);
  CHECK(counts.placeholders == kExtractedPlaceholderCount);
  CHECK(counts.entry_scripts == kExtractedEntryScriptCount);
  CHECK(counts.door_scripts == kExtractedDoorScriptCount);
  CHECK(counts.placements == kExtractedPlacementCount);
  CHECK(counts.loot == kExtractedLootCount);
  CHECK(counts.bytes == kExtractedBytes);
}
