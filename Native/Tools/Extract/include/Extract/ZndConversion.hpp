#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/AssetCatalog.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/ZndFile.hpp"
#include "Content/ZoneTables.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/RoomNaming.hpp"

// The znd-tables converter (ASSET_PIPELINE.md §6.9, #517): every
// MAP\ZONE*.ZND becomes rows of the zone tables under catalogs\world\ and
// the enemy-kinds table under catalogs\enemies\ (Content/ZoneTables.hpp),
// and the TIMs of its texture table become images under
// textures\zone\<ZONE>\ (Content/ConvertedZones.hpp), recorded in
// manifest.json.
//
// A zone names files by sector and read size; the converter names each by its
// id instead (a room's semantic id, RoomNaming.hpp; an enemy's ZUD by its
// semantic archetype id, ModelNaming.hpp), and refuses a sector that starts
// no such file or a size that is not its read. Its enemy templates are
// formatted into the import-only template tables and read back in memory, which
// must rebuild the zone byte for byte; those tables are not written (#199). The
// tables are shared by every zone, so a run that converts any zone writes them
// all. Each zone's output has its semantic id (RoomNaming.hpp) and a
// compatibility alias under the id its file gave it (zone.map.zone009).
namespace VS::Extract {

struct ZoneConversion {
  SourceFile znd;
  // The extracted disc files, which name the sectors the zone reads.
  std::span<const Content::DataStore::Entry> files;
  // Every room file's id.
  const RoomIdentities* rooms = nullptr;
  // Every ZUD file's archetype id (ModelNaming.hpp).
  const PathIdentities* archetypes = nullptr;
  // Every zone file's id, by zone number.
  const ZoneIdentities* zones = nullptr;
  // The asset catalog whose audio tables name the zone's music; needed only
  // for a zone that plays music.
  const Content::AssetCatalog* catalog = nullptr;
};

// The asset ids of the music and wave bank a zone file playing music
// `music_id` loads: the music table's entry `music_id` and the wave bank the
// original's _soundFileMap pairs with it. Both empty for music 0. Refuses
// music outside the tables, an entry that lists an asset an earlier entry
// lists, and music without a catalog.
struct ZoneAudioIds {
  std::string music;
  std::string wave_bank;
};
[[nodiscard]] std::expected<ZoneAudioIds, std::string> ZoneAudioIdsOf(
    const Content::AssetCatalog* catalog, std::int32_t music_id);
// The asset catalog under `root`; none when root has no catalogs\assets.json.
[[nodiscard]] std::expected<std::optional<Content::AssetCatalog>, std::string>
LoadAudioCatalog(const std::filesystem::path& root);

struct ConvertedZone {
  Content::ZoneRecord record;
  // The zone's manifest entry, listing its texture images' files; the shared
  // tables are added when the run writes them.
  Content::ConversionOutput output;
  std::string image_directory;  // textures/zone/<ZONE>
  std::vector<Content::ImageFile> image_files;
};

// Import-only records with checked ZUD reads and original slot/reserved bytes;
// each names its ZUD by the archetype id `archetypes` gives it
// (ReadArchetypeIdentities). Does not read authored zone tables or convert
// textures and room membership.
[[nodiscard]] std::expected<std::vector<Content::ZoneEnemyRecord>, std::string>
DecodeZoneEnemyRecords(std::string_view source, const Content::ZndFile& zone,
                       std::span<const Content::DataStore::Entry> files,
                       const PathIdentities& archetypes);

// Every extracted zone file's templates, decoded from the disc file as
// DecodeZoneEnemyRecords does: one record per zone, by semantic zone id, with
// its id, legacy_zone, dummy, music_id and enemies (no rooms, textures or
// audio ids). Import only: enemies are authored in the enemy catalogs.
[[nodiscard]] std::expected<std::vector<Content::ZoneRecord>, std::string>
ReadSourceZoneTemplates(const std::filesystem::path& root,
                        std::span<const Content::DataStore::Entry> entries);

// One zone's rows, images and manifest entry. The zone must decode strictly;
// its rows and images must rebuild the exact source bytes.
[[nodiscard]] std::expected<ConvertedZone, std::string> ConvertZone(
    const ZoneConversion& conversion);

struct ZoneConversionReport {
  std::size_t converted = 0;
  std::size_t unchanged = 0;              // source and converter version match
  std::size_t removed = 0;                // files no current output lists
  std::size_t dependencies_recorded = 0;  // previously untracked outputs
};

// Converts every ZND files.tsv lists under `root` and records them in
// root\manifest.json. The zud-json outputs of the archetypes the zones name
// must already be recorded. When every zone's source and the converter
// version and source dependencies are unchanged and the files exist, the
// authored files stay untouched. Changed inputs require `force`; missing or
// stale archetype inputs fail even then. Older untracked outputs acquire
// validated dependency hashes without replacing authored files.
// Every zone converts and the tables read back to the same rows before
// anything is written.
[[nodiscard]] std::expected<ZoneConversionReport, std::string> ConvertDiscZones(
    const std::filesystem::path& root, bool force);

}  // namespace VS::Extract
