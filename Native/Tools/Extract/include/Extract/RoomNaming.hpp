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

struct RoomIdentity {
  std::string id;            // room.entrance-to-darkness
  std::string display_name;  // Entrance to Darkness; empty when untitled
  bool operator==(const RoomIdentity&) const = default;
};
// By room file path.
using RoomIdentities = std::map<std::string, RoomIdentity, std::less<>>;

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

}  // namespace VS::Extract
