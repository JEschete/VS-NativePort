#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/DataStore.hpp"
#include "Content/ZndFile.hpp"

// Semantic room ids (#198, ASSET_PIPELINE.md §6.3): each MAP\MAPnnn.MPD is
// named room.<slug> after the English name the area maps (SMALL\*.ARM) give
// the zone room slot that loads it, room.entrance-to-darkness for MAP009. A
// room no area map names is room.untitled-<nnn>. The id the disc file
// suggests, room.map.map009, stays a compatibility alias in manifest.json.
// The ids follow from the extracted disc files alone, so every converter that
// names rooms (zones, rooms) agrees on them. Area map conversion is #201's;
// this reads only the room-name table.
namespace VS::Extract {

// The extracted file a zone reads at `read`: it must start at that sector,
// have `extension` and be read as its whole sectors.
[[nodiscard]] std::expected<const Content::DataStore::Entry*, std::string>
ZoneFileRead(std::span<const Content::DataStore::Entry> files,
             const Content::ZndFileEntry& read, std::string_view extension);

// One room an area map names: zone `zone`'s room slot `slot` (the map number
// the area map records, less one).
struct AreaRoomName {
  std::uint32_t zone = 0;
  std::uint32_t slot = 0;
  std::string name;  // English, as the area map shows it
  bool operator==(const AreaRoomName&) const = default;
};

// The room names an area map's name table holds, in record order. A name that
// is empty or does not read as plain ASCII text (placeholder records) is left
// out, as is a record with no room slot. An area map with no bytes after its
// room payloads has no name table and names nothing.
[[nodiscard]] std::expected<std::vector<AreaRoomName>, std::string>
DecodeAreaRoomNames(std::span<const std::byte> bytes);

// A room file zone `zone` loads in room slot `slot`.
struct RoomPlacement {
  std::string room;  // MAP/MAP009.MPD
  std::uint32_t zone = 0;
  std::uint32_t slot = 0;
};

// A file's semantic id and the display name it came from.
struct PathIdentity {
  std::string id;            // room.entrance-to-darkness
  std::string display_name;  // Entrance to Darkness; empty when untitled
  bool operator==(const PathIdentity&) const = default;
};
// By file path.
using PathIdentities = std::map<std::string, PathIdentity, std::less<>>;

// Names every file in `paths` with an id starting with `prefix`: a file
// `named` names takes its name's slug and keeps the name, any other the slug
// `untitled` gives for its path. A repeated slug takes the next free -2, -3
// suffix in path order.
[[nodiscard]] std::expected<PathIdentities, std::string> NamePaths(
    std::span<const std::string> paths,
    const std::map<std::string_view, std::string_view>& named,
    std::string_view prefix,
    const std::function<
        std::expected<std::string, std::string>(std::string_view)>& untitled);

using RoomIdentity = PathIdentity;
using RoomIdentities = PathIdentities;

// Names every room in `rooms` (disc paths): by the first of its placements,
// in zone and slot order, that an entry of `names` names (the first of
// several entries for one slot wins), else untitled. A repeated id takes the
// next free -2, -3 suffix in path order.
[[nodiscard]] std::expected<RoomIdentities, std::string> NameRooms(
    std::span<const std::string> rooms,
    std::span<const RoomPlacement> placements,
    std::span<const AreaRoomName> names);

// NameRooms over the extracted files: every raw .MPD, the room slots of every
// raw ZONE*.ZND and the names of every raw SMALL/*.ARM in path order.
[[nodiscard]] std::expected<RoomIdentities, std::string> ReadRoomIdentities(
    const std::filesystem::path& root,
    std::span<const Content::DataStore::Entry> entries);

// Fileless aliases for earlier unnamed world records, if applicable.
[[nodiscard]] std::string PreviousRoomId(std::string_view source,
                                         std::string_view id);
[[nodiscard]] std::string PreviousZoneId(std::uint32_t number,
                                         std::string_view id);

// The room file `room_id` names in `identities`, or nothing.
[[nodiscard]] const std::string* RoomFileOf(const RoomIdentities& identities,
                                            std::string_view room_id);

// Updates the rest of a row whose room `legacy` became `id`: gets the CSV
// header and the row's fields.
using RenamedRoomRow = std::function<void(
    std::span<const std::string> header, std::span<std::string> fields,
    std::string_view legacy, std::string_view id)>;

// The CSV `text` (read from `path`) with every room id the disc file suggests
// (room.map.map009) in its `room` column replaced by the room's semantic id,
// `renamed` applied to each such row. Nothing when no row names one; the
// extracted files under `root` are read only when one does.
[[nodiscard]] std::expected<std::optional<std::string>, std::string>
RenameLegacyRooms(const std::filesystem::path& root, std::string_view text,
                  std::string_view path, const RenamedRoomRow& renamed);

// Semantic zone ids (#199): each MAP\ZONEnnn.ZND is named zone.<slug> after
// the area (the map menu's scene name in MENU5.PRG's mapNames) whose area map
// names most of the zone's rooms, zone.wine-cellar for ZONE009; a tie goes to
// the lowest scene, and a scene without a name names no zone. A zone with
// rooms no area map names is zone.untitled-<nnn>; a zone with no room is
// zone.unused-<nnn> and dummy content. A repeated id takes the next free -2,
// -3 suffix in zone order. The zone number stays the zone's legacy_zone.
inline constexpr std::string_view kAreaNamesSource = "MENU/MENU5.PRG";

// The area names mapNames holds, by scene: a halfword offset per scene (the
// first is also the scene count), then the names as game text. A scene whose
// name is empty or not plain text has an empty name.
[[nodiscard]] std::expected<std::vector<std::string>, std::string>
DecodeAreaNames(std::span<const std::byte> table);

// The rooms scene `scene`'s area map (SMALL/SCENnnn.ARM; DUMMY.ARM is scene
// 0) names.
struct SceneRoomNames {
  std::uint32_t scene = 0;
  std::vector<AreaRoomName> rooms;
};

// A zone file: its number and whether any of its room slots loads a room.
struct ZoneRooms {
  std::uint32_t zone = 0;
  bool has_rooms = false;
};

struct ZoneIdentity {
  std::string id;            // zone.wine-cellar
  std::string display_name;  // Wine Cellar; empty when untitled or unused
  std::uint32_t legacy_zone = 0;
  bool dummy = false;
  bool operator==(const ZoneIdentity&) const = default;
};
// By zone number.
using ZoneIdentities = std::map<std::uint32_t, ZoneIdentity>;

[[nodiscard]] std::expected<ZoneIdentities, std::string> NameZones(
    std::span<const ZoneRooms> zones, std::span<const std::string> area_names,
    std::span<const SceneRoomNames> scenes);

// NameZones over the extracted files: every raw MAP/ZONE*.ZND, the area maps
// and MENU5.PRG's area names (none when MENU5.PRG is not extracted).
[[nodiscard]] std::expected<ZoneIdentities, std::string> ReadZoneIdentities(
    const std::filesystem::path& root,
    std::span<const Content::DataStore::Entry> entries);

// MENU5.PRG's area names by scene (DecodeAreaNames), read from `root`.
[[nodiscard]] std::expected<std::vector<std::string>, std::string>
ReadAreaNames(const std::filesystem::path& root);

// The scene whose area map is at `path` (SMALL/DUMMY.ARM is 0,
// SMALL/SCENnnn.ARM is nnn), or nothing for another path.
[[nodiscard]] std::optional<std::uint32_t> AreaMapScene(std::string_view path);

// The raw files ReadZoneIdentities reads, in path order: every zone, every
// area map and MENU5.PRG.
[[nodiscard]] std::vector<std::string> ZoneIdentitySources(
    std::span<const Content::DataStore::Entry> entries);

// The CSV `text` (read from `path`) with every zone id the file suggests
// (zone.map.zone009, what version 18 tables hold) in its `column` replaced
// by the zone's semantic id. With `add_columns` (the zones table, whose
// `column` is its id) the legacy_zone and dummy columns a table without them
// lacks follow `column`. Nothing when nothing changes; the extracted files
// under `root` are read only when a cell names a legacy id.
[[nodiscard]] std::expected<std::optional<std::string>, std::string>
RenameLegacyZones(const std::filesystem::path& root, std::string_view text,
                  std::string_view path, std::string_view column,
                  bool add_columns);

}  // namespace VS::Extract
