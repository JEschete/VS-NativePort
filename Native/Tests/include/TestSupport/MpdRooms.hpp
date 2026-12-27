#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/CatalogTable.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Content/EmbeddedAudio.hpp"
#include "Content/MpdFields.hpp"
#include "Content/MpdFile.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/RoomReferences.hpp"
#include "TestSupport/ModelFixtures.hpp"

// The extracted MAP\MAP*.MPD room files, for the room record family tests
// (MpdFileTests.cpp, Room*RecordTests.cpp, #198).
namespace VS::test_support {

// The value of an optional the test has established must be present.
template <class Optional>
[[nodiscard]] auto& Engaged(Optional& optional) {
  REQUIRE(optional.has_value());
  if (!optional.has_value()) throw std::logic_error("expected a value");
  return *optional;
}

// The bytes of `section` in a room file that has a room.
[[nodiscard]] inline std::vector<std::byte>& RoomSection(
    Content::MpdFile& file, Content::MpdRoomSection section) {
  return Engaged(file.room).at(static_cast<std::size_t>(section));
}

// Effect entries share the pair at 0x20. Its first voice ends immediately;
// the second is absent. Padding also tests exact offline reconstruction.
[[nodiscard]] inline std::vector<std::byte> RoomSoundBlob(
    std::uint32_t bank, std::uint32_t entries = 1) {
  std::vector<std::byte> bytes(0x20);
  Content::mpd::PutU32(bytes, 0, 0x4F414B41);
  Content::mpd::PutU32(bytes, 4, entries);
  Content::mpd::PutU32(bytes, 8, bank);
  Content::mpd::AppendU32(bytes, 0xFFFF0000);
  Content::mpd::AppendU32(bytes, 0xA0);
  return bytes;
}

[[nodiscard]] inline Content::RoomSoundEffect RoomSound(std::string_view id,
                                                        std::uint32_t bank) {
  const auto files = Required(Content::EncodeEmbeddedAudio(
      RoomSoundBlob(bank), Content::SequenceSource::kEffect, id));
  return Required(
      Content::ReadEmbeddedAudio(Content::FileListReader(files), id));
}

// A collision section as the original loader held it: the stored pattern
// count (offset 6) replaced by the tile count, the width (offset 0) times the
// height (offset 2) truncated to 16 bits. The room file's sampler
// (Field/CollisionSampling.hpp) reads the section so.
inline void ResolveCollisionCellCount(std::vector<std::byte>& collision) {
  constexpr std::size_t kCellCountAt = 6;
  REQUIRE(collision.size() >= kCellCountAt + sizeof(std::int16_t));
  const std::span<std::byte> header(collision);
  std::int16_t width = 0;
  std::int16_t height = 0;
  std::memcpy(&width, header.first(sizeof width).data(), sizeof width);
  std::memcpy(&height, header.subspan(sizeof width, sizeof height).data(),
              sizeof height);
  const auto cells = static_cast<std::int16_t>(width * height);
  std::memcpy(header.subspan(kCellCountAt, sizeof cells).data(), &cells,
              sizeof cells);
}

struct ExtractedRoom {
  std::string name;  // "MAP009"
  std::vector<std::byte> bytes;
  Content::MpdFile file;
};

// Native/data/disc/MAP, found from the working directory up.
[[nodiscard]] inline std::optional<std::filesystem::path> ExtractedRoomFiles() {
  const auto models = ExtractedModels();
  if (!models) return std::nullopt;
  return models->parent_path() / "MAP";
}

// Every extracted room file in name order, decoded; read once per run.
// Empty without extracted data.
[[nodiscard]] inline const std::vector<ExtractedRoom>& ExtractedRooms() {
  static const std::vector<ExtractedRoom> rooms = [] {
    std::vector<ExtractedRoom> read;
    const auto directory = ExtractedRoomFiles();
    if (!directory) return read;
    for (const auto& entry : std::filesystem::directory_iterator(*directory)) {
      if (entry.path().extension() != Content::kMpdExtension) continue;
      ExtractedRoom room{.name = entry.path().stem().string(),
                         .bytes = ReadModel(entry.path()),
                         .file = {}};
      CAPTURE(room.name);
      room.file = Required(Content::DecodeMpdFile(room.bytes));
      read.push_back(std::move(room));
    }
    std::ranges::sort(read, {}, &ExtractedRoom::name);
    return read;
  }();
  return rooms;
}

// The converted layouts the room codec names tiled backgrounds by, keyed by
// their FAR file; read once per run. Empty without extracted data.
[[nodiscard]] inline const std::vector<Content::RoomBackgroundId>&
ExtractedBackgroundIds() {
  static const std::vector<Content::RoomBackgroundId> ids = [] {
    const auto directory = ExtractedRoomFiles();
    if (!directory) return std::vector<Content::RoomBackgroundId>{};
    const std::filesystem::path root = directory->parent_path().parent_path();
    const auto entries = Required(Content::DataStore::LoadManifest(root));
    const auto manifest = Required(Content::LoadConversionManifest(root));
    REQUIRE(manifest.has_value());
    if (!manifest) return std::vector<Content::RoomBackgroundId>{};
    return Required(Content::RoomBackgroundIdsOf(entries, *manifest));
  }();
  return ids;
}

// The data rows of extracted catalog `name` (world/zone-rooms.csv) as RFC 4180
// records, without the header. Empty without extracted data.
[[nodiscard]] inline std::vector<std::vector<std::string>> ExtractedCatalogRows(
    std::string_view name) {
  std::vector<std::vector<std::string>> rows;
  const auto directory = ExtractedRoomFiles();
  if (!directory) return rows;
  const std::filesystem::path path = directory->parent_path().parent_path() /
                                     "catalogs" / std::filesystem::path(name);
  std::ifstream input(path, std::ios::binary);
  REQUIRE(input.good());
  const std::string text{std::istreambuf_iterator<char>(input), {}};
  auto records = Required(Content::ParseCsv(text, path.string()));
  for (std::size_t index = 1; index < records.size(); ++index) {
    rows.push_back(std::move(records[index].fields));
  }
  return rows;
}

// Each extracted zone's legacy_zone (MAP/ZONE009.ZND -> 9) by its id.
[[nodiscard]] inline std::map<std::string, std::int64_t, std::less<>>
ExtractedZoneNumbers() {
  constexpr std::size_t kLegacyZoneColumn = 2;  // id, display_name, ...
  std::map<std::string, std::int64_t, std::less<>> numbers;
  for (const auto& row : ExtractedCatalogRows("world/zones.csv")) {
    REQUIRE(row.size() > kLegacyZoneColumn);
    numbers.emplace(row[0], std::stoll(row[kLegacyZoneColumn]));
  }
  return numbers;
}

// Each converted room's id keyed by its room file's name (MAP009 ->
// room.entrance-to-darkness), from the conversion manifest; read once per
// run. Empty without extracted data.
[[nodiscard]] inline const std::map<std::string, std::string, std::less<>>&
ExtractedRoomIds() {
  static const std::map<std::string, std::string, std::less<>> ids = [] {
    std::map<std::string, std::string, std::less<>> read;
    const auto directory = ExtractedRoomFiles();
    if (!directory) return read;
    const auto manifest = Required(Content::LoadConversionManifest(
        directory->parent_path().parent_path()));
    REQUIRE(manifest.has_value());
    if (!manifest) return read;
    for (const Content::ConversionOutput& output : manifest->outputs) {
      if (output.converter != Content::kRoomConverterName ||
          !output.alias_of.empty()) {
        continue;
      }
      read.emplace(std::filesystem::path(output.source).stem().string(),
                   output.id);
    }
    return read;
  }();
  return ids;
}

// The id of extracted room file `name` (MAP009); the rooms must be converted.
[[nodiscard]] inline std::string ExtractedRoomId(std::string_view name) {
  const auto& ids = ExtractedRoomIds();
  const auto found = ids.find(name);
  INFO(name << " has no converted room (run VS.Extract rooms <dir>)");
  REQUIRE(found != ids.end());
  return found == ids.end() ? std::string{} : found->second;
}

}  // namespace VS::test_support
