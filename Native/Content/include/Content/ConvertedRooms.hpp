#pragma once

#include <cstddef>
#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Content/CdDrive.hpp"
#include "Content/DataStore.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/RoomGeometry.hpp"
#include "Content/ZoneTables.hpp"

// Converted rooms the room loader reads in place of MAP\MAP*.MPD
// (ASSET_PIPELINE.md §6.3, #198): room.json and its geometry, the references
// it names resolved against the zone tables, the item catalog and the tiled
// backgrounds, and the texture pages of the zone holding the room. Loading
// never converts; the store's startup check refuses a stale or missing room
// output, and a room that does not read back is an error naming its file.
namespace VS::Content {

struct ConvertedRoom {
  std::string id;    // room.map.map009
  std::string zone;  // the zone whose room table holds it; empty for none
  RoomDefinition room;

  bool operator==(const ConvertedRoom&) const = default;
};
using SharedRoom = std::shared_ptr<const ConvertedRoom>;

// The texture pages of `zone`'s images by table index, from the source TIM
// rectangle each image's sidecar records; no zone file or PNG is read.
[[nodiscard]] std::expected<std::vector<RoomZoneTexture>, std::string>
LoadZoneRoomTextures(const DataStore& store, const ZoneRecord& zone);

// Room `room_id` read from its mpd-room output.
[[nodiscard]] std::expected<SharedRoom, std::string> LoadConvertedRoom(
    const DataStore& store, std::string_view room_id);

// The room a read of `file` names when it starts an extracted MAP\MAP*.MPD,
// which loads from its conversion instead of the disc.
[[nodiscard]] std::optional<std::string> LiveConvertedRoomId(
    DiscFileExtent file);

// EC-04-T-MPD (#198, Docs/plan/EC_REGISTER_2.md): the room file the
// section loader still parses, encoded from the records. Deleted once every
// room consumer reads the records.
[[nodiscard]] std::expected<std::vector<std::byte>, std::string> RoomFileBytes(
    const RoomDefinition& room);

}  // namespace VS::Content
