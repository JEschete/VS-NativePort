#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/JsonText.hpp"
#include "Content/MpdFile.hpp"
#include "Content/RoomEffects.hpp"
#include "Content/RoomGameplay.hpp"
#include "Content/RoomGeometry.hpp"
#include "Content/RoomNavigation.hpp"
#include "Content/RoomReferences.hpp"
#include "Content/ZoneTables.hpp"

// A whole room (ASSET_PIPELINE.md §6.3, #198): the four record families an
// MPD file converts to, read and written together. room.json holds the
// records, naming other assets by id, with geometry.gltf/.bin, collision
// images and sound sequences beside it. Only an exact offline rebuild needs
// import/room.json and the per-sequence imports. A placeholder MPD (no room
// data) is a room whose families are all empty.
namespace VS::Content {

class AssetCatalog;
class EffectIds;
class EnemyCatalog;
struct AnimationSetRequests;

inline constexpr std::string_view kRoomSchema = "vs.room";
// Version 11 names the room's sound sequences by id.
inline constexpr std::uint32_t kRoomSchemaVersion = 11;
inline constexpr std::string_view kRoomImportSchema = "vs.room-import";
// Version 3 records the enemy-imports rows the room bound (enemy_imports).
inline constexpr std::uint32_t kRoomImportSchemaVersion = 3;
inline constexpr std::string_view kRoomFile = "room.json";
inline constexpr std::string_view kRoomImportFile = "import/room.json";

struct RoomDefinition {
  RoomGeometry geometry;
  RoomNavigation navigation;
  RoomEffects effects;
  RoomGameplay gameplay;
  bool operator==(const RoomDefinition&) const = default;
};

struct RoomImport {
  RoomGeometryImport geometry;
  RoomNavigationImport navigation;
  RoomEffectsImport effects;
  RoomGameplayImport gameplay;
  bool operator==(const RoomImport&) const = default;
};

struct RoomDecoded {
  RoomDefinition room;
  RoomImport import;
  std::vector<ImageFile> sound_files;
  bool operator==(const RoomDecoded&) const = default;
};

// The records of `file`. Refuses room sections no family owns that hold
// bytes, any family's decoding error and a room ValidateRoom refuses.
// `backgrounds` names the tiled background by its layout id
// (DecodeRoomGameplay).
[[nodiscard]] std::expected<RoomDecoded, std::string> DecodeRoom(
    const MpdFile& file, std::span<const RoomBackgroundId> backgrounds = {},
    std::string_view room_id = "room.unnamed");

// Each family's checks, the navigation's and the effects' against the
// geometry's groups and polygons.
[[nodiscard]] std::expected<void, std::string> ValidateRoom(
    const RoomDefinition& room);

// The MPD file `room` encodes to: with the decoded import its original bytes,
// without one the canonical encoding. Refuses what the MPD sections cannot
// hold, past the runtime's domains ValidateRoom checks. `backgrounds` gives
// the tiled background's FAR file; `read` serves the room's sound imports.
// The game never encodes a room: it loads the records (ConvertedRooms.hpp).
[[nodiscard]] std::expected<MpdFile, std::string> EncodeRoom(
    const RoomDefinition& room, const RoomImport* import,
    std::span<const RoomBackgroundId> backgrounds = {},
    const ImageFileReader& read = {});

// --- Room effect numbers

// The first effect script's number: door locks and the environment name a
// room effect by one number (Field/RoomEffects.cpp StartRoomEffect), a
// texture effect slot below this, an effect script from it on.
inline constexpr std::uint32_t kRoomEffectScriptBase = 64;

enum class RoomEffectKind : std::uint8_t { kNone, kTextureEffect, kScript };
struct RoomEffectTarget {
  RoomEffectKind kind = RoomEffectKind::kNone;
  std::uint32_t index = 0;  // into texture_effects or effect_scripts
  bool operator==(const RoomEffectTarget&) const = default;
};
// The effect `number` starts in a room with `effects`; kNone for a number
// the room has no effect for, which the game ignores.
[[nodiscard]] RoomEffectTarget RoomEffectTargetOf(const RoomEffects& effects,
                                                  std::uint32_t number);

// --- References

// An enemy-imports row (EnemyCatalog.hpp kEnemyImportsPath) as rooms bind it:
// zone `zone`'s template `slot`, imported as enemy definition `enemy`.
struct RoomEnemyImport {
  std::string id;  // enemy-import.map.zone009.0
  std::string enemy;
  std::uint32_t zone = 0;  // the zone number (FieldZoneNumber)
  std::uint32_t slot = 0;
  bool operator==(const RoomEnemyImport&) const = default;
};
// The enemy-imports rows of `enemies`' definitions.
[[nodiscard]] std::vector<RoomEnemyImport> RoomEnemyImportsOf(
    const EnemyCatalog& enemies);
// The rows of enemy-imports table `text`, read without the other enemy
// tables; errors name `file`.
[[nodiscard]] std::expected<std::vector<RoomEnemyImport>, std::string>
ReadRoomEnemyImports(std::string_view text, std::string_view file);

// The catalogs a room's references come from.
struct RoomCatalogs {
  std::span<const ZoneRecord> zones;
  std::span<const ItemDefinition> items;
  std::span<const RoomBackgroundId> backgrounds;
  // Action ids by action number; an empty id binds nothing (ActionIds).
  std::span<const std::string> actions;
  // Every zone's; the room's zone binds its templates by them.
  std::span<const RoomEnemyImport> enemy_imports;
  // The catalogs the room scripts name (EventReferences.hpp); null leaves
  // their domains unbound and the scripts' arguments numbers.
  const AnimationSetRequests* requests = nullptr;
  const AssetCatalog* assets = nullptr;
  const EffectIds* effects = nullptr;
};
// The references room `room_id` names: every zone's rooms by zone and slot,
// every item, background and action, the event domains its scripts name
// (AddEventCatalogReferences), and the rooms (by slot, kHomeZoneRoomDomain),
// enemy templates (by their enemy-imports rows) and images of the zone whose
// room table holds the room (none when no zone holds it). Refuses a zone id
// without a zone number and ids bound twice.
[[nodiscard]] std::expected<RoomReferences, std::string> RoomReferencesOf(
    const RoomCatalogs& catalogs, std::string_view room_id);
// An enemy-imports row a room bound and the enemy definition it named.
struct RoomEnemyBinding {
  std::string row;
  std::string enemy;
  bool operator==(const RoomEnemyBinding&) const = default;
};
// A room's bindings, one per row, sorted by row id.
using RoomEnemyBindings = std::vector<RoomEnemyBinding>;
// Names each templated enemy of `room` by the enemy definition the zone
// template imports as: the enemy of the row `references` binds its template
// slot to (RoomReferencesOf). Refuses a template no row of `imports` imports.
// Returns the rows it bound.
[[nodiscard]] std::expected<RoomEnemyBindings, std::string> BindRoomEnemies(
    RoomDefinition& room, const RoomReferences& references,
    std::span<const RoomEnemyImport> imports);
// Each tiled background's id by RoomBackgroundKey: the canonical FAR layout
// outputs `manifest` holds (no compatibility aliases), each keyed by the
// sector and sector-rounded size of the extracted file it was made from, the
// read Field/BackgroundLive.cpp resolves. Refuses an output whose source
// `entries` do not hold.
[[nodiscard]] std::expected<std::vector<RoomBackgroundId>, std::string>
RoomBackgroundIdsOf(std::span<const DataStore::Entry> entries,
                    const ConversionManifest& manifest);

// --- Files

// room.json: schema, schema_version, id, the room's name when it has one
// (`display_name`, empty for none) and the four families' members.
[[nodiscard]] std::expected<JsonDocument, std::string> RoomJson(
    std::string_view id, const RoomDefinition& room,
    const RoomReferences& references, std::string_view display_name = {});

struct RoomDocument {
  std::string id;
  RoomDefinition room;
  bool operator==(const RoomDocument&) const = default;
};
// The room room.json (`json`) and the files `read` serves hold; `textures`
// are the zone's texture pages the geometry's materials bind to. Errors name
// `where` and the member or file at fault.
[[nodiscard]] std::expected<RoomDocument, std::string> RoomOf(
    const JsonDocument& json, const RoomReferences& references,
    const ImageFileReader& read, std::span<const RoomZoneTexture> textures,
    std::string_view where);

// A room's navigation and gameplay records, read without its geometry and
// effects.
struct RoomRecordsDocument {
  std::string id;
  RoomNavigation navigation;
  RoomGameplay gameplay;
  bool operator==(const RoomRecordsDocument&) const = default;
};
// The navigation and gameplay room.json (`json`) and the collision images
// `read` serves hold, checked as RoomOf checks them except against the
// geometry, which is not read: view occlusion and platform group indices are
// left to RoomOf. The other families must be objects.
[[nodiscard]] std::expected<RoomRecordsDocument, std::string> RoomRecordsOf(
    const JsonDocument& json, const RoomReferences& references,
    const ImageFileReader& read, std::string_view where);

// Offline saves need the entry scene and save-point triggers, not actor
// placements, scripts or their model and animation resources.
struct SaveRoom {
  std::string id;
  RoomNavigation navigation;
  std::optional<RoomEnvironment> environment;
  std::size_t placement_count;
};
[[nodiscard]] std::expected<SaveRoom, std::string> SaveRoomOf(
    const JsonDocument& json, const RoomReferences& references,
    const ImageFileReader& read, std::string_view where);

// geometry.gltf and .bin (none without groups) and the collision images (none
// without a collision map). DecodeRoom supplies the audio files separately.
[[nodiscard]] std::expected<std::vector<ImageFile>, std::string> RoomFiles(
    const RoomDefinition& room, const RoomReferences& references,
    const RoomGeometryGltfSpec& spec);

// import/room.json: the source's disc path and hash, the enemy-imports rows
// the converter bound (BindRoomEnemies) and each family's import.
[[nodiscard]] JsonDocument RoomImportJson(
    const JsonSource& source, const RoomImport& import,
    const RoomEnemyBindings& enemy_imports = {});
struct RoomImportDocument {
  JsonSource source;
  RoomImport import;
  RoomEnemyBindings enemy_imports;
};
[[nodiscard]] std::expected<RoomImportDocument, std::string> RoomImportOf(
    const JsonDocument& json, std::string_view where);

// --- Conversion

// The converter that writes rooms (VS.Extract `rooms`) and its version.
inline constexpr std::string_view kRoomConverterName = "mpd-room";
// Version 12 writes the room scripts as typed event programs, 13 names
// their catalog arguments by id (#202), 14 their effects (#216) and 15
// their splash images by semantic id (#209). Version 16 publishes the
// room-local sound programs and their individual imports (#501).
inline constexpr std::uint32_t kRoomConverterVersion = 16;
inline constexpr std::string_view kRoomDirectory = "rooms";
inline constexpr std::string_view kRoomBoundDirectory = "bound";
inline constexpr std::string_view kRoomIdPrefix = "room.";

// Where room `room_id` converts to: rooms/<slug> for room.<slug>, the
// semantic id VS.Extract names it by (Extract/RoomNaming.hpp), e.g.
// rooms/entrance-to-darkness. A slug is lowercase letters, digits and inner
// hyphens; the disc-file ids of version 3 rooms (room.map.map009) are
// refused. The manifest output of the id names the room file.
[[nodiscard]] std::expected<std::string, std::string> RoomDirectoryOf(
    std::string_view room_id);
// The directory of zone `legacy_zone`'s bound preview images
// (RoomBoundImagePng), textures/zone/ZONE009/bound, which the zone's rooms
// share.
[[nodiscard]] std::expected<std::string, std::string> RoomBoundImageDirectory(
    std::uint32_t legacy_zone);

}  // namespace VS::Content
