// Semantic room ids (RoomNaming.hpp).
#include "Extract/RoomNaming.hpp"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "Content/CatalogTable.hpp"
#include "Content/DataStore.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/ZndFile.hpp"
#include "Content/ZoneTables.hpp"
#include "Extract/AssetLabels.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/WorkshopAuthoring.hpp"
#include "Render/EncodedText.hpp"

namespace VS::Extract {
namespace {

namespace fs = std::filesystem;
using Content::DataStore;

template <typename T>
using Result = std::expected<T, std::string>;

constexpr std::string_view kRawForm = "raw";
constexpr std::string_view kAreaMapDirectory = "SMALL/";
constexpr std::string_view kAreaMapExtension = ".ARM";
constexpr std::string_view kZonePrefix = "ZONE";
constexpr std::string_view kRoomPrefix = "MAP";
constexpr std::string_view kUntitled = "untitled-";
// An area map: a word room count, then per room a 12-byte record (visited
// word, payload length word, zone and map halfwords), the payloads, and per
// room a 36-byte name entry (32 name bytes, previous and next halfwords).
constexpr std::size_t kWordBytes = 4;
constexpr std::size_t kHalfBytes = 2;
constexpr std::size_t kRecordBytes = 12;
constexpr std::size_t kPayloadLengthAt = 4;
constexpr std::size_t kZoneAt = 8;
constexpr std::size_t kMapAt = 10;
constexpr std::size_t kNameEntryBytes = 36;
constexpr std::size_t kNameBytes = 32;

std::int16_t Half(std::span<const std::byte> bytes, std::size_t at) {
  return static_cast<std::int16_t>(
      static_cast<std::uint16_t>(source_bytes::Read(bytes, at, kHalfBytes)));
}

// The name without its chunk-size controls, which only lay it out
// (names start F8 00 before their font controls).
std::vector<std::byte> WithoutChunkSizes(std::span<const std::byte> name) {
  std::vector<std::byte> kept;
  for (std::size_t index = 0; index < name.size(); ++index) {
    const auto code = std::to_integer<std::uint8_t>(name[index]);
    if (code == Render::kTextTerminator) break;
    if (code == Render::kTextChunkSize) {
      ++index;
      continue;
    }
    kept.push_back(name[index]);
    if (code >= Render::kTextFirstParameterized && index + 1 < name.size()) {
      kept.push_back(name[++index]);
    }
  }
  return kept;
}

// The digits of a disc file's stem after `prefix` (ZONE009 -> 9), or nothing.
std::optional<std::uint32_t> StemNumber(std::string_view path,
                                        std::string_view prefix) {
  const std::size_t slash = path.rfind('/');
  const std::size_t dot = path.rfind('.');
  if (slash == std::string_view::npos || dot == std::string_view::npos ||
      dot <= slash) {
    return std::nullopt;
  }
  const std::string_view stem = path.substr(slash + 1, dot - slash - 1);
  if (!stem.starts_with(prefix) || stem.size() == prefix.size()) {
    return std::nullopt;
  }
  const std::string_view digits = stem.substr(prefix.size());
  std::uint32_t number = 0;
  const auto [end, error] =
      std::from_chars(digits.data(), digits.data() + digits.size(), number);
  if (error != std::errc() || end != digits.data() + digits.size()) {
    return std::nullopt;
  }
  return number;
}

// untitled-009 for MAP/MAP009.MPD; another stem's slug after untitled-.
Result<std::string> UntitledSlug(std::string_view path) {
  const std::size_t slash = path.rfind('/');
  const std::size_t dot = path.rfind('.');
  std::string_view stem =
      path.substr(slash == std::string_view::npos ? 0 : slash + 1);
  if (dot != std::string_view::npos && dot > slash) {
    stem = stem.substr(0, stem.size() - (path.size() - dot));
  }
  if (stem.starts_with(kRoomPrefix) && stem.size() > kRoomPrefix.size()) {
    stem.remove_prefix(kRoomPrefix.size());
  }
  auto slug = SemanticSlug(stem);
  if (!slug) {
    return std::unexpected(std::format("{}: {}", path, slug.error()));
  }
  return std::string(kUntitled) + *slug;
}

}  // namespace

Result<const DataStore::Entry*> ZoneFileRead(
    std::span<const DataStore::Entry> files, const Content::ZndFileEntry& read,
    std::string_view extension) {
  const auto found = std::ranges::find_if(files, [&](const auto& entry) {
    return entry.form == kRawForm &&
           entry.lba == static_cast<std::uint32_t>(read.sector) &&
           entry.path.ends_with(extension);
  });
  if (found == files.end() || read.bytes < 0 ||
      std::uint64_t{found->SectorCount()} * DataStore::kDataSectorBytes !=
          static_cast<std::uint64_t>(read.bytes)) {
    return std::unexpected(
        std::format("sector {} ({} bytes) is no extracted {} file's read",
                    read.sector, read.bytes, extension));
  }
  return &*found;
}

Result<std::vector<AreaRoomName>> DecodeAreaRoomNames(
    std::span<const std::byte> bytes) {
  if (bytes.size() < kWordBytes) return std::unexpected("no room count");
  const std::size_t count = source_bytes::Read(bytes, 0, kWordBytes);
  if (count > (bytes.size() - kWordBytes) / kRecordBytes) {
    return std::unexpected(std::format("{} room records do not fit {} bytes",
                                       count, bytes.size()));
  }
  std::size_t names_at = kWordBytes + (count * kRecordBytes);
  for (std::size_t index = 0; index < count; ++index) {
    const std::size_t length = source_bytes::Read(
        bytes, kWordBytes + (index * kRecordBytes) + kPayloadLengthAt,
        kWordBytes);
    if (length > bytes.size() - names_at) {
      return std::unexpected(
          std::format("room {}'s {}-byte payload does not fit", index, length));
    }
    names_at += length;
  }
  std::vector<AreaRoomName> names;
  const std::size_t remaining = bytes.size() - names_at;
  if (remaining == 0) return names;
  if (count > remaining / kNameEntryBytes) {
    return std::unexpected(
        std::format("the room-name table holds fewer than {} names", count));
  }
  for (std::size_t index = 0; index < count; ++index) {
    const std::size_t record = kWordBytes + (index * kRecordBytes);
    const std::int16_t zone = Half(bytes, record + kZoneAt);
    const std::int16_t map = Half(bytes, record + kMapAt);
    if (zone < 0 || map < 1) continue;
    const auto encoded =
        bytes.subspan(names_at + (index * kNameEntryBytes), kNameBytes);
    auto name = DecodeAssetName(WithoutChunkSizes(encoded));
    if (!name || name->empty() || !SemanticSlug(*name)) continue;
    names.push_back({.zone = static_cast<std::uint32_t>(zone),
                     .slot = static_cast<std::uint32_t>(map - 1),
                     .name = *std::move(name)});
  }
  return names;
}

Result<RoomIdentities> NameRooms(std::span<const std::string> rooms,
                                 std::span<const RoomPlacement> placements,
                                 std::span<const AreaRoomName> names) {
  std::map<std::pair<std::uint32_t, std::uint32_t>, std::string_view> by_slot;
  for (const AreaRoomName& name : names) {
    by_slot.try_emplace({name.zone, name.slot}, name.name);
  }
  std::vector<const RoomPlacement*> ordered;
  for (const RoomPlacement& placement : placements) {
    ordered.push_back(&placement);
  }
  std::ranges::sort(ordered, {}, [](const RoomPlacement* placement) {
    return std::pair(placement->zone, placement->slot);
  });
  std::map<std::string_view, std::string_view> named;
  for (const RoomPlacement* placement : ordered) {
    const auto name = by_slot.find({placement->zone, placement->slot});
    if (name != by_slot.end()) named.try_emplace(placement->room, name->second);
  }
  std::vector<std::string_view> paths(rooms.begin(), rooms.end());
  std::ranges::sort(paths);
  RoomIdentities identities;
  std::set<std::string, std::less<>> taken;
  for (const std::string_view path : paths) {
    RoomIdentity identity;
    std::string slug;
    if (const auto name = named.find(path); name != named.end()) {
      auto named_slug = SemanticSlug(name->second);
      if (!named_slug) {
        return std::unexpected(
            std::format("{}: {}", name->second, named_slug.error()));
      }
      slug = *std::move(named_slug);
      identity.display_name = name->second;
    } else {
      auto untitled = UntitledSlug(path);
      if (!untitled) return std::unexpected(untitled.error());
      slug = *std::move(untitled);
    }
    std::string unique = slug;
    for (std::size_t suffix = 2; taken.contains(unique); ++suffix) {
      unique = std::format("{}-{}", slug, suffix);
    }
    taken.insert(unique);
    identity.id = std::string(Content::kRoomIdPrefix) + unique;
    if (!identities.try_emplace(std::string(path), std::move(identity))
             .second) {
      return std::unexpected(std::format("{} is listed twice", path));
    }
  }
  return identities;
}

Result<RoomIdentities> ReadRoomIdentities(
    const fs::path& root, std::span<const DataStore::Entry> entries) {
  std::vector<std::string> rooms;
  std::vector<std::string> zones;
  std::vector<std::string> area_maps;
  for (const DataStore::Entry& entry : entries) {
    if (entry.form != kRawForm) continue;
    if (entry.path.ends_with(Content::kRoomExtension)) {
      rooms.push_back(entry.path);
    } else if (entry.path.ends_with(Content::kZndExtension)) {
      zones.push_back(entry.path);
    } else if (entry.path.starts_with(kAreaMapDirectory) &&
               entry.path.ends_with(kAreaMapExtension)) {
      area_maps.push_back(entry.path);
    }
  }
  std::vector<RoomPlacement> placements;
  for (const std::string& path : zones) {
    const auto zone = StemNumber(path, kZonePrefix);
    if (!zone) continue;
    auto source = ReadSource(root, path);
    if (!source) return std::unexpected(source.error());
    auto file = Content::DecodeZndFile(source->bytes);
    if (!file) {
      return std::unexpected(std::format("{}: {}", path, file.error()));
    }
    for (std::size_t slot = 0; slot < file->rooms.size(); ++slot) {
      const Content::ZndFileEntry& read = file->rooms[slot];
      if (read.sector == 0 && read.bytes == 0) continue;
      auto room = ZoneFileRead(entries, read, Content::kRoomExtension);
      if (!room) {
        return std::unexpected(
            std::format("{}: room slot {}: {}", path, slot, room.error()));
      }
      placements.push_back({.room = (*room)->path,
                            .zone = *zone,
                            .slot = static_cast<std::uint32_t>(slot)});
    }
  }
  std::ranges::sort(area_maps);
  std::vector<AreaRoomName> names;
  for (const std::string& path : area_maps) {
    auto source = ReadSource(root, path);
    if (!source) return std::unexpected(source.error());
    auto decoded = DecodeAreaRoomNames(source->bytes);
    if (!decoded) {
      return std::unexpected(std::format("{}: {}", path, decoded.error()));
    }
    names.insert(names.end(), decoded->begin(), decoded->end());
  }
  return NameRooms(rooms, placements, names);
}

const std::string* RoomFileOf(const RoomIdentities& identities,
                              std::string_view room_id) {
  const auto found = std::ranges::find(
      identities, room_id,
      [](const auto& entry) { return std::string_view(entry.second.id); });
  return found == identities.end() ? nullptr : &found->first;
}

Result<std::optional<std::string>> RenameLegacyRooms(
    const fs::path& root, std::string_view text, std::string_view path,
    const RenamedRoomRow& renamed) {
  auto records = Content::ParseCsv(text, path);
  if (!records) return std::unexpected(records.error());
  if (records->empty()) return std::nullopt;
  const std::vector<std::string> header = records->front().fields;
  const auto room_column = std::ranges::find(header, "room");
  if (room_column == header.end()) return std::nullopt;
  const auto room_at = static_cast<std::size_t>(room_column - header.begin());
  std::optional<RoomIdentities> rooms;
  bool changed = false;
  for (Content::CsvRecord& record : *records | std::views::drop(1)) {
    if (record.fields.size() <= room_at) continue;
    const std::string legacy = record.fields[room_at];
    auto file = Content::DiscPathOfFileId(Content::kRoomIdKind, legacy,
                                          Content::kRoomExtension);
    if (!file) continue;
    if (!rooms) {
      auto start = StartRun(root);
      if (!start) return std::unexpected(start.error());
      auto identities = ReadRoomIdentities(root, start->entries);
      if (!identities) return std::unexpected(identities.error());
      rooms = *std::move(identities);
    }
    const auto identity = rooms->find(*file);
    if (identity == rooms->end()) {
      return std::unexpected(std::format("{} line {}: {} is no extracted room",
                                         path, record.line, legacy));
    }
    record.fields[room_at] = identity->second.id;
    if (renamed) renamed(header, record.fields, legacy, identity->second.id);
    changed = true;
  }
  if (!changed) return std::nullopt;
  std::vector<std::vector<std::string>> fields;
  fields.reserve(records->size());
  for (Content::CsvRecord& record : *records) {
    fields.push_back(std::move(record.fields));
  }
  return Content::FormatCsv(fields);
}

}  // namespace VS::Extract
