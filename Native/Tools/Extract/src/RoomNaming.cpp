// Semantic room ids (RoomNaming.hpp).
#include "Extract/RoomNaming.hpp"

#include <algorithm>
#include <array>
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
#include "Extract/SceneAuthoring.hpp"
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
constexpr std::string_view kZoneIdPrefix = "zone.";

// Reviewed placements without area-map titles. Require both the zone and
// MPD extent, not just a filename reused by a different import.
struct WorldRole {
  std::uint32_t room;
  std::uint32_t zone;
  std::uint32_t bytes;
  std::string_view slug;
  bool primary = false;
};
constexpr auto kWorldRoles = std::to_array<WorldRole>({
    {0, 100, 14000, "patrol-and-trap-grid", true},
    {1, 1, 49968, "scene-hostage-report", true},
    {2, 2, 61412, "scene-good-luck-caption", true},
    {3, 3, 56476, "scene-manor-occupation", true},
    {4, 4, 53552, "scene-character-models-credit", true},
    {5, 5, 59880, "scene-sydney-objective", true},
    {6, 6, 54060, "scene-executive-producers-credit", true},
    {7, 7, 76964, "scene-producer-director-credit", true},
    {8, 8, 62132, "scene-cellar-transition", true},
    {22, 9, 57592, "chamber-of-fear-alternate"},
    {23, 9, 57424, "scene-cellar-briefing"},
    {35, 13, 12920, "catacombs-no-exits"},
    {45, 13, 58168, "the-lamenting-mother-alternate"},
    {55, 15, 55200, "passage-of-the-refugees-alternate"},
    {56, 15, 12920, "sanctum-no-exits"},
    {62, 18, 57176, "scene-secondary-residence-dawn", true},
    {64, 22, 12920, "cathedral-basement-no-exits"},
    {65, 22, 12920, "cathedral-basement-no-exits-2"},
    {66, 22, 12920, "cathedral-basement-no-exits-3"},
    {68, 22, 12920, "cathedral-basement-no-exits-4"},
    {73, 23, 12920, "cathedral-upper-no-exits"},
    {100, 26, 60664, "scene-atrium-transition", true},
    {101, 27, 64564, "scene-family-farewell-transition", true},
    {102, 27, 46448, "scene-battle-mode-entry"},
    {103, 57, 60540, "scene-hardin-past-entry", true},
    {104, 58, 54780, "scene-dark-coast-transition", true},
    {125, 29, 12920, "keep-no-exits"},
    {131, 60, 56004, "scene-joshua-transition", true},
    {132, 61, 61288, "scene-three-sliding-actors", true},
    {133, 62, 56768, "scene-neesa-and-tieger", true},
    {134, 63, 59864, "scene-camera-shake-pair", true},
    {135, 64, 60980, "scene-dragon-and-dullahan", true},
    {136, 65, 43544, "scene-low-sun-transition", true},
    {137, 66, 67744, "scene-city-low-sun", true},
    {138, 67, 56776, "scene-secondary-residence-one-week-later", true},
    {161, 32, 12944, "town-center-west-no-exits"},
    {167, 32, 12920, "town-center-west-no-exits-2"},
    {168, 32, 12920, "town-center-west-no-exits-3"},
    {169, 32, 12920, "town-center-west-no-exits-4"},
    {170, 32, 12920, "town-center-west-no-exits-5"},
    {172, 33, 46344, "scene-cathedral-report", true},
    {178, 68, 54472, "scene-wanderer-caption", true},
    {211, 10, 68872, "scene-cathedral-report-to-cellar", true},
    {212, 19, 50152, "scene-picnic-vision", true},
    {213, 20, 40724, "scene-headquarters-night", true},
    {214, 21, 49280, "scene-player-companion-dialog", true},
    {215, 1, 49532, "scene-hostage-report-alternate"},
    {216, 2, 60744, "scene-good-luck-caption-alternate"},
    {217, 3, 56828, "scene-manor-raiders"},
    {218, 4, 52632, "scene-pursuit"},
    {219, 5, 59160, "scene-sydney-objective-alternate"},
    {341, 53, 54064, "quarry-wage-paying-adjacent"},
    {408, 12, 62664, "the-gallows-alternate"},
    {412, 9, 56856, "room-of-rotten-grapes-alternate"},
    {413, 59, 59892, "scene-blood-sin-theft-entry", true},
    {414, 69, 57220, "scene-heart-seer-entry", true},
    {415, 70, 49856, "scene-family-farewell-entry", true},
    {416, 0, 1584, "dialog-integer-script", true},
    {417, 0, 1676, "palette-and-camera-script"},
    {427, 96, 43752, "skeleton-basilisk-group", true},
    {428, 97, 32004, "soldier-gremlin-group", true},
    {429, 98, 78092, "soldier-gargoyle-group", true},
    {430, 99, 13964, "soldier-slime-group", true},
    {506, 250, 37756, "debug-event-selectors", true},
});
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

constexpr std::string_view kEmptyRoom = "room.empty-placeholder";
constexpr std::uint32_t kFirstEmpty = 418;
constexpr std::uint32_t kLastEmpty = 511;
constexpr std::uint32_t kEmptyBytes = 660;

const WorldRole* RoleOf(const DataStore::Entry& file, std::uint32_t zone) {
  const auto room = StemNumber(file.path, kRoomPrefix);
  if (!room) return nullptr;
  const auto found = std::ranges::find(kWorldRoles, *room, &WorldRole::room);
  if (found == kWorldRoles.end() || found->zone != zone ||
      found->bytes != file.size) {
    return nullptr;
  }
  return &*found;
}

Result<void> ApplyRoomRoles(RoomIdentities& names,
                            std::span<const DataStore::Entry> entries,
                            std::span<const RoomPlacement> placements) {
  std::map<std::string_view, const DataStore::Entry*> files;
  for (const auto& file : entries) files.emplace(file.path, &file);
  std::set<std::string> taken;
  for (const auto& [path, name] : names) taken.insert(name.id);
  std::size_t empty = 0;
  for (const auto& placement : placements) {
    auto& name = names.at(placement.room);
    if (!name.id.starts_with("room.untitled-")) continue;
    const auto& file = *files.at(placement.room);
    std::string id;
    if (const auto* role = RoleOf(file, placement.zone)) {
      id = std::format("{}{}", Content::kRoomIdPrefix, role->slug);
    } else if (placement.zone == 0 && placement.slot >= kFirstEmpty &&
               placement.slot <= kLastEmpty && file.size == kEmptyBytes &&
               StemNumber(file.path, kRoomPrefix) == placement.slot) {
      ++empty;
      id = empty == 1 ? std::string(kEmptyRoom)
                      : std::format("{}-{}", kEmptyRoom, empty);
    } else {
      continue;
    }
    if (!taken.insert(id).second) {
      return std::unexpected(id + ": duplicate room role");
    }
    // Leave the area title empty: scene roles must not displace a titled
    // room as the first owner of a shared animation set.
    name.id = std::move(id);
  }
  return {};
}
}  // namespace

std::string PreviousRoomId(std::string_view source, std::string_view id) {
  const auto number = StemNumber(source, kRoomPrefix);
  if (!number) return {};
  const auto role = std::ranges::find(kWorldRoles, *number, &WorldRole::room);
  if (role != kWorldRoles.end()) {
    if (id != std::format("{}{}", Content::kRoomIdPrefix, role->slug)) {
      return {};
    }
  } else if (*number < kFirstEmpty || *number > kLastEmpty ||
             !id.starts_with(kEmptyRoom)) {
    return {};
  }
  return std::format("room.untitled-{:03}", *number);
}

std::string PreviousZoneId(std::uint32_t number, std::string_view id) {
  for (const auto& role : kWorldRoles) {
    if (role.primary && role.zone == number &&
        id == std::format("{}{}", kZoneIdPrefix, role.slug)) {
      return std::format("zone.untitled-{:03}", number);
    }
  }
  return {};
}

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
  return NamePaths(rooms, named, Content::kRoomIdPrefix, UntitledSlug);
}

Result<PathIdentities> NamePaths(
    std::span<const std::string> paths,
    const std::map<std::string_view, std::string_view>& named,
    std::string_view prefix,
    const std::function<Result<std::string>(std::string_view)>& untitled) {
  std::vector<std::string_view> ordered(paths.begin(), paths.end());
  std::ranges::sort(ordered);
  PathIdentities identities;
  std::set<std::string, std::less<>> taken;
  for (const std::string_view path : ordered) {
    PathIdentity identity;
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
      auto untitled_slug = untitled(path);
      if (!untitled_slug) return std::unexpected(untitled_slug.error());
      slug = *std::move(untitled_slug);
    }
    std::string unique = slug;
    for (std::size_t suffix = 2; taken.contains(unique); ++suffix) {
      unique = std::format("{}-{}", slug, suffix);
    }
    taken.insert(unique);
    identity.id = std::string(prefix) + unique;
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
  auto ids = NameRooms(rooms, placements, names);
  if (!ids) return std::unexpected(ids.error());
  if (auto roles = ApplyRoomRoles(*ids, entries, placements); !roles) {
    return std::unexpected(roles.error());
  }
  return ids;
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
  return FormatEditedRows(*std::move(records));
}

namespace {

constexpr std::string_view kScenePrefix = "SCEN";
constexpr std::string_view kDummyAreaMap = "SMALL/DUMMY.ARM";
constexpr std::string_view kUnused = "unused-";
constexpr std::string_view kLegacyZone = "legacy_zone";
constexpr std::string_view kDummy = "dummy";
constexpr std::string_view kYes = "yes";
constexpr std::string_view kNo = "no";
// mapNames' place and size in MENU5.PRG (G01228).
constexpr std::size_t kAreaNamesAt = 0x5BFC;
constexpr std::size_t kAreaNamesBytes = 564;

// The scene whose area map is at `path`, or nothing.
std::optional<std::uint32_t> SceneOf(std::string_view path) {
  if (path == kDummyAreaMap) return 0;
  return StemNumber(path, kScenePrefix);
}

bool IsZoneFile(const DataStore::Entry& entry) {
  return entry.form == kRawForm &&
         Content::ZoneFileNumber(entry.path).has_value();
}

bool IsAreaMap(const DataStore::Entry& entry) {
  return entry.form == kRawForm && entry.path.starts_with(kAreaMapDirectory) &&
         entry.path.ends_with(kAreaMapExtension);
}

// The scene each zone's named rooms mostly belong to, among scenes with a
// name: the lowest of the most-naming scenes.
std::map<std::uint32_t, std::uint32_t> MajorityScenes(
    std::span<const std::string> area_names,
    std::span<const SceneRoomNames> scenes) {
  std::map<std::uint32_t, std::map<std::uint32_t, std::size_t>> counts;
  for (const SceneRoomNames& scene : scenes) {
    if (scene.scene >= area_names.size() || area_names[scene.scene].empty()) {
      continue;
    }
    for (const AreaRoomName& room : scene.rooms) {
      ++counts[room.zone][scene.scene];
    }
  }
  std::map<std::uint32_t, std::uint32_t> majority;
  for (const auto& [zone, by_scene] : counts) {
    const auto most = std::ranges::max_element(
        by_scene, [](const auto& left, const auto& right) {
          return left.second < right.second ||
                 (left.second == right.second && left.first > right.first);
        });
    majority.emplace(zone, most->first);
  }
  return majority;
}

}  // namespace

Result<std::vector<std::string>> DecodeAreaNames(
    std::span<const std::byte> table) {
  const std::size_t halfwords = table.size() / kHalfBytes;
  if (halfwords == 0) return std::unexpected("no area names");
  const std::size_t count = source_bytes::Read(table, 0, kHalfBytes);
  if (count == 0 || count > halfwords) {
    return std::unexpected(
        std::format("{} area names do not fit {} bytes", count, table.size()));
  }
  std::vector<std::string> names;
  for (std::size_t scene = 0; scene < count; ++scene) {
    const std::size_t offset =
        source_bytes::Read(table, scene * kHalfBytes, kHalfBytes);
    if (offset < count || offset >= halfwords) {
      return std::unexpected(std::format(
          "scene {}'s name offset {} is outside the names", scene, offset));
    }
    auto name =
        DecodeAssetName(WithoutChunkSizes(table.subspan(offset * kHalfBytes)));
    names.push_back(name && SemanticSlug(*name) ? *std::move(name)
                                                : std::string());
  }
  return names;
}

Result<ZoneIdentities> NameZones(std::span<const ZoneRooms> zones,
                                 std::span<const std::string> area_names,
                                 std::span<const SceneRoomNames> scenes) {
  const auto majority = MajorityScenes(area_names, scenes);
  std::vector<const ZoneRooms*> ordered;
  for (const ZoneRooms& zone : zones) ordered.push_back(&zone);
  std::ranges::sort(ordered, {}, &ZoneRooms::zone);
  ZoneIdentities identities;
  std::set<std::string, std::less<>> taken;
  for (const ZoneRooms* zone : ordered) {
    ZoneIdentity identity{.id = {},
                          .display_name = {},
                          .legacy_zone = zone->zone,
                          .dummy = !zone->has_rooms};
    std::string slug;
    const auto scene = majority.find(zone->zone);
    if (identity.dummy) {
      slug = std::format("{}{:03}", kUnused, zone->zone);
    } else if (scene != majority.end()) {
      identity.display_name = area_names[scene->second];
      auto named = SemanticSlug(identity.display_name);
      if (!named) {
        return std::unexpected(
            std::format("{}: {}", identity.display_name, named.error()));
      }
      slug = *std::move(named);
    } else {
      slug = std::format("{}{:03}", kUntitled, zone->zone);
    }
    std::string unique = slug;
    for (std::size_t suffix = 2; taken.contains(unique); ++suffix) {
      unique = std::format("{}-{}", slug, suffix);
    }
    taken.insert(unique);
    identity.id = std::string(kZoneIdPrefix) + unique;
    if (!identities.try_emplace(zone->zone, std::move(identity)).second) {
      return std::unexpected(
          std::format("zone {} is listed twice", zone->zone));
    }
  }
  return identities;
}

std::vector<std::string> ZoneIdentitySources(
    std::span<const DataStore::Entry> entries) {
  std::vector<std::string> paths;
  for (const DataStore::Entry& entry : entries) {
    if (IsZoneFile(entry) || IsAreaMap(entry) ||
        (entry.form == kRawForm && entry.path == kAreaNamesSource)) {
      paths.push_back(entry.path);
    }
  }
  std::ranges::sort(paths);
  return paths;
}

Result<ZoneIdentities> ReadZoneIdentities(
    const fs::path& root, std::span<const DataStore::Entry> entries) {
  std::vector<ZoneRooms> zones;
  std::vector<SceneRoomNames> scenes;
  std::map<std::uint32_t, std::string_view> roles;
  for (const DataStore::Entry& entry : entries) {
    if (IsZoneFile(entry)) {
      auto source = ReadSource(root, entry.path);
      if (!source) return std::unexpected(source.error());
      auto file = Content::DecodeZndFile(source->bytes);
      if (!file) {
        return std::unexpected(std::format("{}: {}", entry.path, file.error()));
      }
      zones.push_back(
          {.zone = *Content::ZoneFileNumber(entry.path),
           .has_rooms = std::ranges::any_of(file->rooms, [](const auto& read) {
             return read.sector != 0 || read.bytes != 0;
           })});
      const auto number = zones.back().zone;
      for (const auto& read : file->rooms) {
        if (read.sector == 0 && read.bytes == 0) continue;
        const auto room = ZoneFileRead(entries, read, Content::kRoomExtension);
        if (!room) continue;
        if (const auto* role = RoleOf(**room, number); role && role->primary) {
          roles.emplace(number, role->slug);
          break;
        }
      }
    } else if (IsAreaMap(entry)) {
      const auto scene = SceneOf(entry.path);
      if (!scene) continue;
      auto source = ReadSource(root, entry.path);
      if (!source) return std::unexpected(source.error());
      auto rooms = DecodeAreaRoomNames(source->bytes);
      if (!rooms) {
        return std::unexpected(
            std::format("{}: {}", entry.path, rooms.error()));
      }
      scenes.push_back({.scene = *scene, .rooms = *std::move(rooms)});
    }
  }
  // Without the map menu no area names a zone.
  const bool has_menu = std::ranges::any_of(entries, [](const auto& entry) {
    return entry.form == kRawForm && entry.path == kAreaNamesSource;
  });
  std::vector<std::string> titles;
  if (has_menu) {
    auto names = ReadAreaNames(root);
    if (!names) return std::unexpected(names.error());
    titles = *std::move(names);
  }
  auto ids = NameZones(zones, titles, scenes);
  if (!ids) return std::unexpected(ids.error());
  for (const auto& [number, slug] : roles) {
    auto& zone = ids->at(number);
    if (zone.id.starts_with("zone.untitled-")) {
      zone.id = std::format("{}{}", kZoneIdPrefix, slug);
    }
  }
  return ids;
}

Result<std::vector<std::string>> ReadAreaNames(const fs::path& root) {
  auto menu = ReadSource(root, kAreaNamesSource);
  if (!menu) return std::unexpected(menu.error());
  if (menu->bytes.size() < kAreaNamesAt + kAreaNamesBytes) {
    return std::unexpected(
        std::format("{} is too short for mapNames", kAreaNamesSource));
  }
  auto names = DecodeAreaNames(
      std::span(menu->bytes).subspan(kAreaNamesAt, kAreaNamesBytes));
  if (!names) {
    return std::unexpected(
        std::format("{} mapNames: {}", kAreaNamesSource, names.error()));
  }
  return names;
}

std::optional<std::uint32_t> AreaMapScene(std::string_view path) {
  return SceneOf(path);
}

Result<std::optional<std::string>> RenameLegacyZones(const fs::path& root,
                                                     std::string_view text,
                                                     std::string_view path,
                                                     std::string_view column,
                                                     bool add_columns) {
  auto records = Content::ParseCsv(text, path);
  if (!records) return std::unexpected(records.error());
  if (records->empty()) return std::nullopt;
  std::vector<std::string>& header = records->front().fields;
  const auto found = std::ranges::find(header, column);
  if (found == header.end()) return std::nullopt;
  const auto at = static_cast<std::size_t>(found - header.begin());
  const bool add =
      add_columns && std::ranges::find(header, kLegacyZone) == header.end();
  std::optional<ZoneIdentities> zones;
  bool changed = add;
  for (Content::CsvRecord& record : *records | std::views::drop(1)) {
    if (record.fields.size() <= at) continue;
    const std::string legacy = record.fields[at];
    auto file = Content::DiscPathOfFileId(Content::kZoneIdKind, legacy,
                                          Content::kZndExtension);
    const auto number =
        file.has_value() ? Content::ZoneFileNumber(*file) : std::nullopt;
    if (!number.has_value()) {
      if (add) {
        return std::unexpected(std::format(
            "{} line {}: {} lacks legacy_zone and dummy, but {} is no zone "
            "file's id",
            path, record.line, column, legacy));
      }
      continue;
    }
    if (!zones.has_value()) {
      auto start = StartRun(root);
      if (!start) return std::unexpected(start.error());
      auto identities = ReadZoneIdentities(root, start->entries);
      if (!identities) return std::unexpected(identities.error());
      zones = *std::move(identities);
    }
    const auto identity = zones->find(*number);
    if (identity == zones->end()) {
      return std::unexpected(std::format("{} line {}: {} is no extracted zone",
                                         path, record.line, legacy));
    }
    record.fields[at] = identity->second.id;
    if (add) {
      const auto next = record.fields.begin() + static_cast<std::ptrdiff_t>(at);
      record.fields.insert(next + 1,
                           {std::to_string(*number),
                            std::string(identity->second.dummy ? kYes : kNo)});
    }
    changed = true;
  }
  if (!changed) return std::nullopt;
  if (add) {
    header.insert(header.begin() + static_cast<std::ptrdiff_t>(at) + 1,
                  {std::string(kLegacyZone), std::string(kDummy)});
  }
  return FormatEditedRows(*std::move(records));
}

}  // namespace VS::Extract
