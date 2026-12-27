#pragma once

#include <cstddef>
#include <expected>
#include <filesystem>
#include <string>

// The mpd-room converter (ASSET_PIPELINE.md §6.3, #198): every MAP\*.MPD
// becomes rooms\<slug>\room.json, its glTF geometry, collision images, local
// audio\sfx\ sequences, audio\import\ provenance and import\room.json
// (Content/RoomDefinition.hpp), recorded in manifest.json.
// A room is named by its semantic id, room.<slug> (Extract/RoomNaming.hpp),
// and room.json carries its area-map name as display_name; the id of its disc
// file (room.map.map009) stays in the manifest as a compatibility alias.
// The glTF's materials show the zone texture pages through their palettes as
// preview images under textures\zone\<ZONE>\bound\, which every room of the
// zone shares and nothing reads back.
//
// A room names other assets by id from the catalogs earlier converters wrote:
// the zone tables (its zone's images and enemies, and the rooms its doors
// lead to), the item table and the tiled backgrounds. Each output depends on
// the disc files those ids come from, so a changed zone, item or background
// source converts the rooms again.
namespace VS::Extract {

struct RoomConversionReport {
  std::size_t converted = 0;
  std::size_t unchanged = 0;  // sources, dependencies and version match
  std::size_t removed = 0;    // files no current output lists
};

// Converts every MPD files.tsv lists under `root` and records them in
// root\manifest.json. The zone tables must already be converted, and name
// their rooms by the ids this converter gives them. Every room
// must decode strictly, rebuild its exact bytes from its records and import,
// and read back from its written files to the same records before anything
// is written. When every room's source, dependencies and the converter
// version are unchanged and the files exist, nothing is written (so edits to
// room.json survive) unless `force`. An unforced run on named version 15
// rooms upgrades the existing documents, not the disc copies, and refuses
// incomplete or stale conversions rather than discarding edits.
[[nodiscard]] std::expected<RoomConversionReport, std::string> ConvertDiscRooms(
    const std::filesystem::path& root, bool force);

}  // namespace VS::Extract
