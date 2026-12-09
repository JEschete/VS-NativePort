#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "Content/AssetCatalog.hpp"
#include "Content/CdDrive.hpp"
#include "Content/DataStore.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/TimFile.hpp"
#include "Content/ZndFile.hpp"
#include "Content/ZoneTables.hpp"

// Converted zones the room loader reads in place of MAP\ZONE*.ZND
// (ASSET_PIPELINE.md §6.9, #517, #199): the zone and enemy tables
// (ZoneTables.hpp) and each zone's texture images. The loader reads a zone's
// records (LoadLiveZone); the rebuild into the zone file's exact bytes is a
// preservation check. The rows name files by id; each file's sector and read
// size come from the extracted disc files as they are now, so a room or
// archetype that changes size moves with its file. Loading never converts.
namespace VS::Content {

// A zone texture's image: image.map.zone009.00 is the first TIM of
// MAP/ZONE009.ZND, written as textures/zone/ZONE009/00.png and its sidecar.
[[nodiscard]] std::string ZoneTextureId(std::uint32_t legacy_zone,
                                        std::size_t index);
struct ZoneTextureLocation {
  std::string directory;  // textures/zone/ZONE009
  std::string stem;       // 00
  std::string source;     // the zone file, MAP/ZONE009.ZND

  bool operator==(const ZoneTextureLocation&) const = default;
};
[[nodiscard]] std::expected<ZoneTextureLocation, std::string>
ZoneTextureLocationOf(std::string_view image_id);

// How a rebuild finds what a zone's rows name.
struct ZoneFileResolver {
  // The first sector and read size (whole sectors) of the extracted file.
  std::function<std::expected<ZndFileEntry, std::string>(
      std::string_view disc_path)>
      file;
  // The same for the room file a room id names.
  std::function<std::expected<ZndFileEntry, std::string>(
      std::string_view room_id)>
      room;
  // The TIM bytes of a zone texture image.
  std::function<std::expected<std::vector<std::byte>, std::string>(
      std::string_view image_id)>
      texture;
};

// The zone file `zone` describes: its rooms and archetypes by their files'
// extents, its templates, music and textures.
[[nodiscard]] std::expected<ZndFile, std::string> ZndFileOf(
    const ZoneRecord& zone, const ZoneFileResolver& resolve);

// The resolver the runtime uses: extracted files from `store`, rooms by
// their mpd-room manifest outputs (an alias names its room's file too), and
// texture images from their files, each checked against its zone's manifest
// output.
[[nodiscard]] ZoneFileResolver StoreZoneResolver(const DataStore& store);

// Zone texture `image_id`'s image, checked against its zone's manifest
// output: its id, source and hash, and the source TIM it records.
[[nodiscard]] std::expected<ImageDocument, std::string> LoadZoneTexture(
    const DataStore& store, std::string_view image_id);
// The VRAM rectangle of zone texture `image_id`'s source TIM, read from its
// sidecar alone and checked as LoadZoneTexture checks the image.
[[nodiscard]] std::expected<TimRect, std::string> LoadZoneTextureRect(
    const DataStore& store, std::string_view image_id);

using SharedZoneRecords = std::shared_ptr<const std::vector<ZoneRecord>>;

// The zone tables under `store`'s root. Reuses immutable records only when
// the captured CSV contents (including the action catalog) are identical;
// a changed snapshot is validated before replacing the cached records.
[[nodiscard]] std::expected<SharedZoneRecords, std::string>
LoadConvertedZoneTables(const DataStore& store);

// The room in room slot `slot` of zone `zone`, the zone whose legacy_zone is
// `zone` (its file is MAP/ZONE<zone, three digits>.ZND), from the zone tables
// under `store`'s root: the room a saved (zone, room) location names. Refuses
// a zone the tables lack and a slot the zone lacks or leaves empty.
[[nodiscard]] std::expected<std::string, std::string> ZoneSlotRoomId(
    const DataStore& store, std::uint32_t zone, std::size_t slot);

// The zone file's bytes rebuilt from the znd-tables output of the extracted
// zone file starting at `lba`. The tables are read once while their files are
// unchanged. Preservation checks only: the room loader reads LoadLiveZone.
[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
LoadConvertedZone(const DataStore& store, std::uint32_t lba);

// The audio a zone plays as indices of the audio catalog's tables: its
// music table entry (0 for none, as the game numbers no music) and the
// wave_banks table entry the music plays with.
struct ZoneAudio {
  std::int32_t music = 0;
  std::int32_t wave_bank = 0;

  bool operator==(const ZoneAudio&) const = default;
};

// Zone `zone`'s music and wave_bank asset ids resolved in `catalog`'s audio
// tables; an asset a table lists more than once is its lowest entry. Refuses
// an id the catalog lacks or the table does not list, music that is the
// music table's first entry, and music without a catalog.
[[nodiscard]] std::expected<ZoneAudio, std::string> ZoneAudioOf(
    const ZoneRecord& zone, const AssetCatalog* catalog);

// The audio of the zone whose legacy_zone is `zone`, from the zone tables
// and asset catalog of `store`.
[[nodiscard]] std::expected<ZoneAudio, std::string> LegacyZoneAudio(
    const DataStore& store, std::uint32_t zone);

// What the room loader reads of a zone (#199): its records, with no zone
// file built. Room files keep the extents the original's table held.
struct LiveZone {
  std::string id;             // zone.wine-cellar
  std::int32_t music_id = 0;  // the number scripts compare
  ZoneAudio audio;            // what the zone plays
  // Each room slot's room file: its first sector and whole-sector size;
  // zero for an empty slot.
  std::vector<DiscFileExtent> room_files;
  // Each zone texture's image block (its VRAM rectangle and halfwords), in
  // table order.
  std::vector<TimBlock> textures;
};
using SharedLiveZone = std::shared_ptr<const LiveZone>;

// The zone of the extracted zone file starting at `lba`, from the zone
// tables and texture images under `store`'s root.
[[nodiscard]] std::expected<SharedLiveZone, std::string> LoadLiveZone(
    const DataStore& store, std::uint32_t lba);

// Native (#517, #199): the zone a read of `file` names, from the current
// data store; refuses a read that starts no extracted MAP\ZONE*.ZND.
[[nodiscard]] std::expected<SharedLiveZone, std::string> ReadLiveConvertedZone(
    DiscFileExtent file);

// The first sector and whole-sector size of archetype `archetype_id`'s
// extracted ZUD file, the file a spawn of it loads.
[[nodiscard]] std::expected<DiscFileExtent, std::string> ArchetypeFileExtent(
    const DataStore& store, std::string_view archetype_id);

}  // namespace VS::Content
