#pragma once

#include <expected>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/ActionCatalog.hpp"
#include "Content/AnimationSetRequests.hpp"
#include "Content/CdDrive.hpp"
#include "Content/ConvertedZones.hpp"
#include "Content/DataStore.hpp"
#include "Content/EffectPackages.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/RoomGameplay.hpp"
#include "Content/RoomGeometry.hpp"
#include "Content/RoomNavigation.hpp"
#include "Content/RoomReferences.hpp"
#include "Content/ZoneTables.hpp"
#include "Core/Sha256.hpp"

// Converted rooms the room loader reads in place of MAP\MAP*.MPD
// (ASSET_PIPELINE.md §6.3, #198): room.json and its geometry, the references
// it names resolved against the zone tables, the item catalog, the base action
// table and the tiled backgrounds, and the texture pages of the zone holding
// the room. Loading never converts; the store's startup check refuses a stale
// or missing room output, and a room that does not read back is an error
// naming its file.
namespace VS::Content {

struct ConvertedRoom {
  std::string id;    // room.entrance-to-darkness
  std::string zone;  // the zone whose room table holds it; empty for none
  RoomDefinition room;

  bool operator==(const ConvertedRoom&) const = default;
};
using SharedRoom = std::shared_ptr<const ConvertedRoom>;

// The id of the room extracted room file `entry` converts to: its mpd-room
// output's id (the canonical id over an alias).
[[nodiscard]] std::expected<std::string, std::string> ConvertedRoomIdOf(
    const DataStore& store, const DataStore::Entry& entry);

// The texture pages of `zone`'s images by table index, from the source TIM
// rectangle each image's sidecar records; no zone file or PNG is read.
[[nodiscard]] std::expected<std::vector<RoomZoneTexture>, std::string>
LoadZoneRoomTextures(const DataStore& store, const ZoneRecord& zone);

// A converted room as its author edits it: room.json, the reader of the files
// beside it (geometry.gltf and .bin, collision images and sound sequences), and
// the references, zone texture pages and enemy catalog they read against. An
// authoring tool reads the source, changes the JSON or serves changed files,
// and reads the result with ConvertedRoomOf, as the game loads it.
struct ConvertedRoomSource {
  std::string id;
  std::string zone;  // as ConvertedRoom::zone
  JsonDocument json;
  ImageFileReader read;
  std::string where;  // rooms/<slug>/room.json, for errors
  RoomReferences references;
  std::vector<RoomZoneTexture> textures;
  // The enemies placements may name; null when the data has no enemy catalog.
  std::shared_ptr<const EnemyCatalog> enemies;
};

// Room `room_id`'s source from its mpd-room output, checked against its
// conversion; its records are not read.
[[nodiscard]] std::expected<ConvertedRoomSource, std::string>
ReadConvertedRoomSource(const DataStore& store, std::string_view room_id);

// The room `source` holds (RoomOf). Refuses a room.json naming another room,
// a placement naming an enemy `source.enemies` does not define, and any enemy
// placement when it is null.
[[nodiscard]] std::expected<SharedRoom, std::string> ConvertedRoomOf(
    const ConvertedRoomSource& source);

// Room `room_id` read from its mpd-room output: ConvertedRoomOf its
// ReadConvertedRoomSource.
[[nodiscard]] std::expected<SharedRoom, std::string> LoadConvertedRoom(
    const DataStore& store, std::string_view room_id);

[[nodiscard]] std::expected<SaveRoom, std::string> LoadSaveRoom(
    const DataStore& store, std::string_view room_id);

// A room's navigation and gameplay records.
struct ConvertedRoomRecords {
  std::string id;
  std::string zone;  // as ConvertedRoom::zone
  RoomNavigation navigation;
  RoomGameplay gameplay;

  bool operator==(const ConvertedRoomRecords&) const = default;
};

// Reads rooms' navigation and gameplay records without their geometry,
// effects and textures, for readers of many rooms (the encounter catalog).
// The catalogs room references resolve against are read once, on Open.
// NOLINTNEXTLINE(bugprone-exception-escape): std::map's noexcept move.
class RoomRecordsReader {
 public:
  [[nodiscard]] static std::expected<RoomRecordsReader, std::string> Open(
      const DataStore& store);

  // Room `room_id`'s records, read from its mpd-room output as
  // LoadConvertedRoom reads them (RoomRecordsOf), its enemies checked as
  // ConvertedRoomOf checks them.
  [[nodiscard]] std::expected<ConvertedRoomRecords, std::string> Load(
      std::string_view room_id);

  // Capture room JSON, collision images and sound definitions, not imports.
  // Subsequent loads use that snapshot. Its digest also covers this reader's
  // effective reference domains and source-registration metadata. Does not
  // validate room contents.
  [[nodiscard]] std::expected<Core::Sha256Digest, std::string> Capture();

  // After Capture, the two parts a room's loaded records depend on: the
  // reference domains and source registrations shared by every room, and the
  // captured bytes of `room_id`'s own files. Empty before Capture.
  [[nodiscard]] std::optional<Core::Sha256Digest> CapturedContext() const;
  [[nodiscard]] std::expected<Core::Sha256Digest, std::string>
  CapturedRoomInputs(std::string_view room_id) const;

 private:
  struct Captured;

  RoomRecordsReader(const DataStore& store, SharedZoneRecords zones,
                    std::vector<RoomBackgroundId> backgrounds,
                    std::shared_ptr<const ActionIds> actions)
      : store_(&store),
        zones_(std::move(zones)),
        backgrounds_(std::move(backgrounds)),
        actions_(std::move(actions)) {}

  const DataStore* store_;
  SharedZoneRecords zones_;
  std::vector<RoomBackgroundId> backgrounds_;
  std::shared_ptr<const ActionIds> actions_;
  std::shared_ptr<const EnemyCatalog> enemies_;
  std::vector<RoomEnemyImport> enemy_imports_;  // enemies_'s
  // The animation set requests room scripts name; null when the store has
  // none.
  std::shared_ptr<const AnimationSetRequests> requests_;
  // The effects room scripts name (PublishedEffectIds).
  EffectIds effects_;
  ImageFileReader files_;
  std::shared_ptr<const Captured> captured_;
  // RoomReferencesOf by the id of the zone holding the room ("" for none).
  std::map<std::string, RoomReferences, std::less<>> references_;
};

// The room a read of `file` names when it starts an extracted MAP\MAP*.MPD,
// which loads from its conversion instead of the disc.
[[nodiscard]] std::optional<std::string> LiveConvertedRoomId(
    DiscFileExtent file);

// The room the room loader's read of `file` loads: the converted room of the
// extracted MAP\MAP*.MPD the read starts (LoadConvertedRoom). The game never
// reads a room file; a read that starts none, or whose room does not load,
// is an error naming the read or the room.
[[nodiscard]] std::expected<SharedRoom, std::string> ReadLiveConvertedRoom(
    DiscFileExtent file);
[[nodiscard]] std::expected<SharedRoom, std::string> ReadConvertedRoom(
    const DataStore* store, DiscFileExtent file);

}  // namespace VS::Content
