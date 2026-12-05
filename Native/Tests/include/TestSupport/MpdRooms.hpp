#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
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

}  // namespace VS::test_support
