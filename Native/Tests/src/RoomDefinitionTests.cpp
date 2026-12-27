#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "Content/ActionCatalog.hpp"
#include "Content/AnimationSetRequests.hpp"
#include "Content/AssetCatalog.hpp"
#include "Content/BackgroundLayout.hpp"
#include "Content/CatalogTable.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Content/EffectPackageLoading.hpp"
#include "Content/EffectPackages.hpp"
#include "Content/EnemyCatalog.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/JsonText.hpp"
#include "Content/MpdFile.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/RoomGeometry.hpp"
#include "Content/RoomReferences.hpp"
#include "Content/ZndFile.hpp"
#include "Content/ZoneTables.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/MpdRooms.hpp"

// The whole room (#198): the four record families composed into one
// definition, its room.json and files, its import, the references a
// conversion binds and every extracted room through all of them.
namespace {

namespace fs = std::filesystem;
namespace content = VS::Content;
using Catch::Matchers::ContainsSubstring;
using content::RoomPolygonKind;
using VS::test_support::ErrorOf;
using VS::test_support::ExtractedRoom;
using VS::test_support::ExtractedRooms;
using VS::test_support::JsonFixture;
using VS::test_support::ParseGltf;
using VS::test_support::ReadModel;
using VS::test_support::Reparsed;
using VS::test_support::Required;

constexpr std::uint32_t kZone = 9;
constexpr std::uint32_t kSlot = 16;
constexpr std::int64_t kIronKey = 459;
constexpr std::uint32_t kFarSector = 0x1234;
constexpr std::uint32_t kFarBytes = 0x800;
constexpr std::uint16_t kPage = 8;  // zone texture 0
constexpr std::uint16_t kClut = 0x3830;
constexpr std::uint8_t kExtent = 255;
constexpr std::string_view kRoomId = "room.the-heros-winehall";

// --------------------------------------------------------------- sample room

std::vector<content::RoomZoneTexture> Textures() {
  using content::RoomZoneTexture;
  using content::TimRect;
  return {
      RoomZoneTexture{
          .index = 0,
          .rect = TimRect{.x = 512, .y = 0, .width = 64, .height = 256}},
      RoomZoneTexture{
          .index = 1,
          .rect = TimRect{.x = 768, .y = 224, .width = 256, .height = 3}},
  };
}

content::RoomPolygon Polygon(std::span<const content::RoomVector> corners) {
  content::RoomPolygon polygon;
  for (std::size_t corner = 0; corner < corners.size(); ++corner) {
    polygon.corners.at(corner) = corners[corner];
    polygon.uvs.at(corner) =
        content::RoomUv{.u = (corner & 1U) != 0 ? kExtent : std::uint8_t{0},
                        .v = (corner & 2U) != 0 ? kExtent : std::uint8_t{0}};
    polygon.colors.at(corner) = content::RoomColor{.r = 128, .g = 96, .b = 64};
  }
  polygon.texture_page = kPage;
  polygon.clut = kClut;
  return polygon;
}

content::RoomPolygon Triangle(std::int16_t x) {
  const std::array<content::RoomVector, 3> corners{
      content::RoomVector{x, 0, 0},
      {static_cast<std::int16_t>(x + 64), 0, 0},
      {x, -64, 0}};
  return Polygon(corners);
}

content::RoomPolygon Quad(std::int16_t z) {
  const std::array<content::RoomVector, 4> corners{
      content::RoomVector{0, 0, z}, {128, 0, z}, {0, -128, z}, {128, -128, z}};
  return Polygon(corners);
}

// Group 0: two triangles and a quad; group 1: a quad; group 2: empty.
content::RoomGeometry SampleGeometry() {
  content::RoomGeometry geometry;
  content::RoomGeometryGroup first;
  first.facing_mask = 0x0F;
  first.origin = {100, -200, 300};
  first.triangles = {Triangle(0), Triangle(256)};
  first.quads = {Quad(16)};
  content::RoomGeometryGroup second;
  second.origin = {-400, 0, 800};
  second.quads = {Quad(-32)};
  content::RoomGeometryGroup empty;
  empty.origin = {1, 2, 3};
  geometry.groups = {first, second, empty};
  return geometry;
}

content::RoomNavigation SampleNavigation() {
  content::RoomNavigation navigation;
  constexpr std::uint32_t kColumns = 2;
  constexpr std::uint32_t kRows = 1;
  constexpr std::size_t kSamplesPerTile = 16;
  content::RoomCollision collision{.columns = kColumns,
                                   .rows = kRows,
                                   .height_origin = -16,
                                   .floor = {},
                                   .ceiling = {}};
  for (std::size_t at = 0; at < kSamplesPerTile * kColumns * kRows; ++at) {
    collision.floor.push_back(static_cast<std::uint8_t>(8 + (at % 3)));
    collision.ceiling.push_back(0x20);
  }
  navigation.collision = collision;
  navigation.tiles = {{.surface_kind = 2}, {.door = true}};
  navigation.camera_bounds = content::RoomCameraBounds{.min = {.x = 0, .z = 0},
                                                       .max = {.x = 1, .z = 0}};
  navigation.lock_triggers = {{.tile = {.x = 1, .z = 0},
                               .layer = 0,
                               .companion = content::RoomDoorCompanion::kNone,
                               .lock = content::RoomLockKind::kItem,
                               .item = kIronKey,
                               .open_effect = content::kRoomEffectScriptBase,
                               .linked_lock = std::nullopt,
                               .enabled = true}};
  navigation.view_occlusion = {{.tile = {.x = 0, .z = 0},
                                .layer = 0,
                                .facing = 2,
                                .far_camera = false,
                                .hide_groups = {0, 2}}};
  return navigation;
}

content::RoomEffects SampleEffects() {
  content::RoomEffects effects;
  content::RoomLighting lighting;
  lighting.fallback = {.rgb = {0x60, 0x50, 0x40}};
  content::RoomLightingTriangle triangle;
  triangle.corners = {{{0, 0}, {0, 512}, {256, 0}}};
  triangle.colors = {{{255, 128, 64}, {64, 255, 128}, {128, 64, 255}}};
  lighting.floor = {triangle};
  effects.lighting = lighting;
  content::RoomTextureFrames frames;
  frames.polygon = {.group = 0, .kind = RoomPolygonKind::kTriangle, .index = 1};
  frames.base = {16, 32};
  frames.frame_size = {8, 8};
  frames.frames = 4;
  frames.columns = 2;
  frames.delay = 3;
  frames.corners = {{0, 0}, {7, 0}, {0, 7}};
  effects.texture_effects = {{.starts_active = true, .effect = frames}};
  content::RoomEffectScript script;
  script.objects = {1};
  script.commands = {
      content::RoomScriptAdvanceMotion{
          .duration = 30, .motion = content::RoomScriptMotion::kDamped},
      content::RoomScriptStartEffect{
          {.kind = content::RoomEffectSlotKind::kTextureEffect, .index = 0}},
      content::RoomScriptHideGroup{2},
      content::RoomScriptJump{0},
  };
  effects.effect_scripts = {script};
  return effects;
}

content::RoomGameplay SampleGameplay() {
  content::RoomGameplay gameplay;
  content::RoomDoor door;
  door.tile_x = 1;
  door.tile_z = 0;
  door.target = {.zone = kZone, .slot = kSlot + 1};
  door.entry_tile_x = 5;
  door.entry_tile_z = 6;
  gameplay.doors = {door};
  content::RoomEnvironment environment;
  environment.sky.at(0) = {.red = 0x10, .green = 0x20, .blue = 0x30};
  environment.freeze_effect = 0;
  gameplay.environment = environment;
  gameplay.tiled_background =
      content::RoomTiledBackground{.id = "background.test.layout"};
  return gameplay;
}

content::RoomDefinition SampleRoom() {
  return {.geometry = SampleGeometry(),
          .navigation = SampleNavigation(),
          .effects = SampleEffects(),
          .gameplay = SampleGameplay()};
}

std::vector<content::ZoneRecord> SampleZones() {
  content::ZoneRecord zone;
  zone.id = "zone.wine-cellar";
  zone.legacy_zone = kZone;
  zone.rooms.assign(kSlot + 2, "");
  zone.rooms[kSlot] = std::string(kRoomId);
  zone.rooms[kSlot + 1] = "room.the-gallows";
  zone.textures = {"image.map.zone009.00", "image.map.zone009.01"};
  content::ZoneRecord other;
  other.id = "zone.the-catacombs";
  other.legacy_zone = kZone + 1;
  other.rooms = {"room.the-weeping-corridor"};
  other.textures = {"image.map.zone010.00"};
  return {zone, other};
}

std::vector<content::ItemDefinition> SampleItems() {
  return {{.id = "key.iron-key",
           .legacy_id = kIronKey,
           .kind = content::ItemKind::kKey},
          {.id = "consumable.tonic", .kind = content::ItemKind::kConsumable}};
}

// Template 0 of the sample room's zone and of the other zone, as their
// enemy-imports rows import them.
std::vector<content::RoomEnemyImport> SampleEnemyImports() {
  return {{.id = "enemy-import.map.zone009.0",
           .enemy = "enemy.mandel",
           .zone = kZone,
           .slot = 0},
          {.id = "enemy-import.map.zone010.0",
           .enemy = "enemy.bat",
           .zone = kZone + 1,
           .slot = 0}};
}

using Backgrounds = std::vector<content::RoomBackgroundId>;

Backgrounds SampleBackgrounds() {
  return {{content::RoomBackgroundKey(kFarSector, kFarBytes),
           "background.test.layout"}};
}

// The layout table the sample room's MPD encoding maps its background by.
std::span<const content::RoomBackgroundId> SampleTable() {
  static const Backgrounds table = SampleBackgrounds();
  return table;
}

content::RoomReferences SampleReferences() {
  const auto zones = SampleZones();
  const auto items = SampleItems();
  const auto backgrounds = SampleBackgrounds();
  const auto imports = SampleEnemyImports();
  // Action 9 alone is named; the empty ids bind nothing.
  std::vector<std::string> actions(10);
  actions[9] = "action.gust";
  return Required(content::RoomReferencesOf({.zones = zones,
                                             .items = items,
                                             .backgrounds = backgrounds,
                                             .actions = actions,
                                             .enemy_imports = imports,
                                             .requests = nullptr,
                                             .assets = nullptr,
                                             .effects = nullptr},
                                            kRoomId));
}

// Catalogs holding `zones` and nothing else.
content::RoomCatalogs ZonesOnly(std::span<const content::ZoneRecord> zones) {
  return {.zones = zones,
          .items = {},
          .backgrounds = {},
          .actions = {},
          .enemy_imports = {},
          .requests = nullptr,
          .assets = nullptr,
          .effects = nullptr};
}

content::RoomGeometryGltfSpec Spec(
    std::span<const content::RoomZoneTexture> textures) {
  return {.textures = textures,
          .image_uri = [](std::uint32_t image, std::uint16_t clut) {
            return std::format("../../images/map/zone009/{}",
                               content::RoomBoundImageName(image, clut));
          }};
}

content::JsonSource SampleSource() {
  return {.source = "MAP/MAP025.MPD", .source_sha256 = std::string(64, 'a')};
}

// The room fixture `name` in Native/Tests/data/rooms.
content::JsonDocument Fixture(std::string_view name) {
  return JsonFixture(std::format("rooms/{}", name));
}

std::expected<content::RoomDocument, std::string> ReadRoom(
    const content::JsonDocument& json) {
  const auto textures = Textures();
  const content::RoomReferences references = SampleReferences();
  const auto files =
      Required(content::RoomFiles(SampleRoom(), references, Spec(textures)));
  return content::RoomOf(json, references, content::FileListReader(files),
                         textures, "room.json");
}

content::JsonDocument SampleJson() {
  return Required(content::RoomJson(kRoomId, SampleRoom(), SampleReferences()));
}

content::MpdFile Encoded(
    const content::RoomDefinition& room, const content::RoomImport* import,
    std::span<const content::RoomBackgroundId> backgrounds = SampleTable(),
    const content::ImageFileReader& read = {}) {
  const auto file = content::EncodeRoom(room, import, backgrounds, read);
  INFO(ErrorOf(file));
  REQUIRE(file.has_value());
  return *file;
}

std::expected<content::RoomDecoded, std::string> Decode(
    const content::MpdFile& file) {
  return content::DecodeRoom(file, SampleTable());
}

std::string DecodeError(const content::MpdFile& file) {
  const auto decoded = Decode(file);
  REQUIRE_FALSE(decoded.has_value());
  return decoded.error();
}

std::string ValidateError(const content::RoomDefinition& room) {
  const auto valid = content::ValidateRoom(room);
  REQUIRE_FALSE(valid.has_value());
  return valid.error();
}

}  // namespace

TEST_CASE("A room encodes its four families and decodes back",
          "[content-tables][mpd][room]") {
  const content::RoomDefinition room = SampleRoom();
  REQUIRE(content::ValidateRoom(room).has_value());
  const content::MpdFile file = Encoded(room, nullptr);
  REQUIRE(file.room.has_value());
  const auto decoded = Required(Decode(file));
  CHECK(decoded.room == room);
  CHECK(Encoded(decoded.room, &decoded.import) == file);
  CHECK(Required(content::EncodeMpdFile(file)) ==
        Required(content::EncodeMpdFile(Encoded(room, &decoded.import))));

  // An empty definition holds no room data.
  const content::MpdFile empty = Encoded({}, nullptr);
  CHECK_FALSE(empty.room.has_value());
  CHECK(Required(Decode(empty)) == content::RoomDecoded{});
}

TEST_CASE("A room's import rebuilds its original bytes",
          "[content-tables][mpd][room]") {
  content::RoomDecoded decoded =
      Required(Decode(Encoded(SampleRoom(), nullptr)));
  decoded.import.geometry.groups.at(1).flag_0200 = true;
  decoded.import.navigation.section7 = std::vector<std::byte>(256);
  decoded.import.navigation.section7->front() = std::byte{1};
  const content::MpdFile original = Encoded(decoded.room, &decoded.import);
  const auto read = Required(Decode(original));
  CHECK(read == decoded);
  // Without the import the encoding is the canonical one, with the same
  // records.
  const content::MpdFile canonical = Encoded(read.room, nullptr);
  CHECK(canonical != original);
  CHECK(Required(Decode(canonical)).room == decoded.room);
}

TEST_CASE("A room writes and reads its fixture and files",
          "[content-tables][mpd][room]") {
  const content::JsonDocument json = SampleJson();
  CHECK(json == Fixture("room.json"));
  const auto read = Required(ReadRoom(Reparsed(json)));
  CHECK(read.id == kRoomId);
  CHECK(read.room == SampleRoom());

  // The references name what the catalogs hold.
  CHECK(json.at("gameplay").at("doors").at(0).at("target") ==
        "room.the-gallows");
  CHECK(json.at("gameplay").at("tiled_background") == "background.test.layout");
  CHECK(json.at("navigation").at("locks").at(0).at("item") == "key.iron-key");

  const auto files = Required(
      content::RoomFiles(SampleRoom(), SampleReferences(), Spec(Textures())));
  std::vector<std::string> names;
  for (const content::ImageFile& file : files) names.push_back(file.name);
  CHECK(names == std::vector<std::string>{"geometry.gltf", "geometry.bin",
                                          "collision.floor.png",
                                          "collision.ceiling.png"});
}

TEST_CASE("A room import writes and reads its fixture",
          "[content-tables][mpd][room]") {
  content::RoomDecoded decoded =
      Required(Decode(Encoded(SampleRoom(), nullptr)));
  decoded.import.geometry.groups.at(1).flag_0200 = true;
  const content::RoomEnemyBindings bound{
      {"enemy-import.map.zone025.0", "enemy.mandel"}};
  const content::JsonDocument json =
      content::RoomImportJson(SampleSource(), decoded.import, bound);
  CHECK(json == Fixture("room-import.json"));
  const auto read =
      Required(content::RoomImportOf(Reparsed(json), "import/room.json"));
  CHECK(read.source.source == SampleSource().source);
  CHECK(read.source.source_sha256 == SampleSource().source_sha256);
  CHECK(read.import == decoded.import);
  CHECK(read.enemy_imports == bound);
}

TEST_CASE("A room refuses sections no family reads",
          "[content-tables][mpd][room]") {
  content::MpdFile file = Encoded(SampleRoom(), nullptr);
  VS::test_support::RoomSection(file, content::MpdRoomSection::kRoomCode) =
      std::vector<std::byte>(4);
  CHECK(DecodeError(file) ==
        "room section room_code holds 4 bytes; no record reads it");

  content::MpdFile hollow;
  hollow.room.emplace();
  CHECK_THAT(DecodeError(hollow), ContainsSubstring("holds no section"));
}

TEST_CASE("A room checks its families against its geometry",
          "[content-tables][mpd][room]") {
  content::RoomDefinition room = SampleRoom();
  room.navigation.view_occlusion.at(0).hide_groups = {3};
  const std::string hidden =
      "navigation.view_occlusion 0: group 3 is not one of the 3 geometry "
      "groups";
  CHECK(ValidateError(room) == hidden);
  CHECK(ErrorOf(content::EncodeRoom(room, nullptr)) == hidden);
  CHECK(ErrorOf(content::RoomJson(kRoomId, room, SampleReferences())) ==
        std::format("{}: {}", kRoomId, hidden));

  room = SampleRoom();
  room.geometry.groups.at(0).triangles.pop_back();
  CHECK_THAT(ValidateError(room), ContainsSubstring("triangle 1"));

  // The geometry the JSON holds bounds the navigation it reads.
  content::JsonDocument json = SampleJson();
  json["navigation"]["view_occlusion"][0]["hide_groups"][0] = 4U;
  CHECK_THAT(ErrorOf(ReadRoom(json)), ContainsSubstring("group 4"));
}

TEST_CASE("The room form refuses malformed documents",
          "[content-tables][mpd][room]") {
  struct Edit {
    std::string name;
    std::function<void(content::JsonDocument&)> apply;
    std::string error;
  };
  const std::vector<Edit> edits{
      {"schema", [](auto& json) { json["schema"] = "vs.room-x"; },
       "room.json is vs.room-x version 11; this build reads vs.room version "
       "11"},
      {"version", [](auto& json) { json["schema_version"] = 12; },
       "room.json is vs.room version 12"},
      {"inline sound programs", [](auto& json) { json["schema_version"] = 10; },
       "room.json is vs.room version 10"},
      // Schema 9 held the entry and door scripts as MPD bytecode.
      {"bytecode scripts", [](auto& json) { json["schema_version"] = 9; },
       "room.json is vs.room version 9"},
      // Schema 8 named a placement's enemy by its zone template only.
      {"zone template enemies", [](auto& json) { json["schema_version"] = 8; },
       "room.json is vs.room version 8"},
      // Schema 7 numbered its gimmick models.
      {"gimmick models", [](auto& json) { json["schema_version"] = 7; },
       "room.json is vs.room version 7"},
      // Schema 6 numbered its view occlusion facings.
      {"view facings", [](auto& json) { json["schema_version"] = 6; },
       "room.json is vs.room version 6"},
      // Schema 5 numbered its placement layers, poses and navigation flags.
      {"placement layers", [](auto& json) { json["schema_version"] = 5; },
       "room.json is vs.room version 5"},
      // Schema 4 numbered its placement AI fields.
      {"placement numbers", [](auto& json) { json["schema_version"] = 4; },
       "room.json is vs.room version 4"},
      // Schema 3 numbered its loot fields and difficulty flags.
      {"loot numbers", [](auto& json) { json["schema_version"] = 3; },
       "room.json is vs.room version 3"},
      // Schema 2 authored the lighting fallback's unread top byte.
      {"fallback code", [](auto& json) { json["schema_version"] = 2; },
       "room.json is vs.room version 2"},
      // Schema 1 numbered its trap kinds.
      {"trap kinds", [](auto& json) { json["schema_version"] = 1; },
       "room.json is vs.room version 1"},
      {"unknown", [](auto& json) { json["extra"] = 1; }, "extra"},
      {"id", [](auto& json) { json["id"] = "Room 25"; },
       "room.json.id: 'Room 25' is not a content id"},
      {"missing", [](auto& json) { json.erase("effects"); }, "effects"},
      {"family", [](auto& json) { json["gameplay"] = 1; },
       "room.json.gameplay: expected an object"},
      {"nested", [](auto& json) { json["effects"]["lighting"] = "dim"; },
       "room.json.effects.lighting"},
  };
  for (const Edit& edit : edits) {
    CAPTURE(edit.name);
    content::JsonDocument json = SampleJson();
    edit.apply(json);
    CHECK_THAT(ErrorOf(ReadRoom(json)), ContainsSubstring(edit.error));
  }
  CHECK(
      ErrorOf(content::RoomJson("Room 25", SampleRoom(), SampleReferences())) ==
      "'Room 25' is not a content id");
}

TEST_CASE("The room import form refuses malformed documents",
          "[content-tables][mpd][room]") {
  content::JsonDocument import =
      content::RoomImportJson(SampleSource(), content::RoomImport{});
  import["navigation"] = content::JsonDocument::array();
  CHECK(ErrorOf(content::RoomImportOf(import, "import")) ==
        "import.navigation: expected an object");
  import = content::RoomImportJson(SampleSource(), content::RoomImport{});
  import["schema"] = "vs.room";
  CHECK(ErrorOf(content::RoomImportOf(import, "import")) ==
        "import is vs.room version 3; this build reads vs.room-import version "
        "3");
  // Import version 2 did not record the enemy-imports rows the room bound.
  import = content::RoomImportJson(SampleSource(), content::RoomImport{});
  import["schema_version"] = 2;
  CHECK_THAT(ErrorOf(content::RoomImportOf(import, "import")),
             ContainsSubstring("vs.room-import version 2"));
  import = content::RoomImportJson(SampleSource(), content::RoomImport{});
  import["enemy_imports"]["enemy-import.map.zone025.0"] = 7;
  CHECK(ErrorOf(content::RoomImportOf(import, "import")) ==
        "import.enemy_imports.enemy-import.map.zone025.0: expected an enemy "
        "definition id");
  // Import version 1 left the lighting fallback's top byte in the room.
  import = content::RoomImportJson(SampleSource(), content::RoomImport{});
  import["schema_version"] = 1;
  CHECK_THAT(ErrorOf(content::RoomImportOf(import, "import")),
             ContainsSubstring("vs.room-import version 1"));
}

TEST_CASE("Room effect numbers name a texture effect or a script",
          "[content-tables][mpd][room]") {
  using content::RoomEffectKind;
  using content::RoomEffectTarget;
  const content::RoomEffects effects = SampleEffects();
  const auto target = [&](std::uint32_t number) {
    return content::RoomEffectTargetOf(effects, number);
  };
  CHECK(target(0) ==
        RoomEffectTarget{.kind = RoomEffectKind::kTextureEffect, .index = 0});
  CHECK(target(1) == RoomEffectTarget{});
  CHECK(target(content::kRoomEffectScriptBase - 1) == RoomEffectTarget{});
  CHECK(target(content::kRoomEffectScriptBase) ==
        RoomEffectTarget{.kind = RoomEffectKind::kScript, .index = 0});
  CHECK(target(content::kRoomEffectScriptBase + 1) == RoomEffectTarget{});
}

TEST_CASE("A room's references come from the catalogs",
          "[content-tables][mpd][room]") {
  const content::RoomReferences references = SampleReferences();
  using content::RoomZoneRoomKey;
  CHECK(Required(references.IdOf(content::kRoomZoneRoomDomain,
                                 RoomZoneRoomKey(kZone, kSlot))) == kRoomId);
  CHECK(Required(references.IdOf(content::kRoomZoneRoomDomain,
                                 RoomZoneRoomKey(10, 0))) ==
        "room.the-weeping-corridor");
  CHECK(Required(references.IdOf(content::kRoomItemDomain, kIronKey)) ==
        "key.iron-key");
  CHECK(references.NativeItemKind("consumable.tonic") ==
        content::ItemKind::kConsumable);
  CHECK_FALSE(
      references.LegacyOf(content::kRoomItemDomain, "consumable.tonic"));
  CHECK(Required(references.IdOf(content::kRoomActionDomain, 9)) ==
        "action.gust");
  CHECK_FALSE(references.IdOf(content::kRoomActionDomain, 8).has_value());
  CHECK(Required(references.IdOf(content::kRoomEnemyTemplateDomain, 0)) ==
        "enemy-import.map.zone009.0");
  // The images and enemy templates are the home zone's alone.
  CHECK(Required(references.IdOf(content::kRoomImageDomain, 1)) ==
        "image.map.zone009.01");
  CHECK_FALSE(
      references.LegacyOf(content::kRoomImageDomain, "image.map.zone010.00")
          .has_value());
  CHECK_FALSE(references
                  .LegacyOf(content::kRoomEnemyTemplateDomain,
                            "enemy-import.map.zone010.0")
                  .has_value());
}

TEST_CASE("Room enemy placements name the enemy their zone template imports",
          "[content-tables][mpd][room]") {
  content::RoomDefinition room = SampleRoom();
  room.gameplay.placements.emplace_back(
      content::RoomEnemyPlacement{.enemy = 0});
  const content::RoomReferences references = SampleReferences();
  const auto imports = SampleEnemyImports();
  CHECK(Required(content::BindRoomEnemies(room, references, imports)) ==
        content::RoomEnemyBindings{
            {"enemy-import.map.zone009.0", "enemy.mandel"}});
  const auto json = Required(content::RoomJson(kRoomId, room, references));
  const content::JsonDocument& placed =
      json.at("gameplay").at("placements").at(0);
  CHECK(placed.at("enemy") == "enemy.mandel");
  CHECK(placed.at("template") == "enemy-import.map.zone009.0");
  CHECK(Required(ReadRoom(json)).room == room);

  // A template no row of the zone imports leaves the room unconverted.
  content::RoomDefinition unimported = SampleRoom();
  unimported.gameplay.placements.emplace_back(
      content::RoomEnemyPlacement{.enemy = 1});
  CHECK(ErrorOf(content::BindRoomEnemies(unimported, references, imports)) ==
        "placements record 0: no enemy-imports row imports the zone's "
        "template 1 (run VS.Extract enemies first)");
}

TEST_CASE("Rooms read their zones' templates from the enemy-imports table",
          "[content-tables][mpd][room]") {
  const std::vector<std::vector<std::string>> rows{
      {"enemy-import.map.zone009.1", "enemy.zombie-fighter", "MAP/ZONE009.ZND",
       std::string(64, 'a'), "9", "1", "1480", "15", "19", "3290200348"}};
  const std::string text =
      content::FormatTable(content::EnemyImportTableSpec(), rows);
  CHECK(
      Required(content::ReadRoomEnemyImports(text, "enemy-imports.csv")) ==
      std::vector<content::RoomEnemyImport>{{.id = "enemy-import.map.zone009.1",
                                             .enemy = "enemy.zombie-fighter",
                                             .zone = kZone,
                                             .slot = 1}});
  CHECK_THAT(
      ErrorOf(content::ReadRoomEnemyImports("id,enemy\n", "enemy-imports.csv")),
      ContainsSubstring("enemy-imports.csv"));
}

TEST_CASE("A room's references refuse zones that do not name it once",
          "[content-tables][mpd][room]") {
  using content::RoomZoneRoomKey;
  const auto zones = SampleZones();
  const auto imports = SampleEnemyImports();
  content::RoomCatalogs catalogs = ZonesOnly(zones);
  catalogs.enemy_imports = imports;
  const auto elsewhere =
      Required(content::RoomReferencesOf(catalogs, "room.untitled-999"));
  CHECK_FALSE(elsewhere.IdOf(content::kRoomEnemyTemplateDomain, 0).has_value());
  CHECK(Required(elsewhere.IdOf(content::kRoomZoneRoomDomain,
                                RoomZoneRoomKey(kZone, kSlot))) == kRoomId);

  // The zone number is the record's legacy_zone, whatever its id.
  auto renamed = SampleZones();
  renamed[1].id = "zone.debug";
  const auto other = Required(content::RoomReferencesOf(
      ZonesOnly(renamed), "room.the-weeping-corridor"));
  CHECK(Required(other.IdOf(content::kRoomZoneRoomDomain,
                            RoomZoneRoomKey(kZone + 1, 0))) ==
        "room.the-weeping-corridor");
  auto twice = SampleZones();
  twice[1].rooms = {std::string(kRoomId)};
  CHECK_THAT(ErrorOf(content::RoomReferencesOf(ZonesOnly(twice), kRoomId)),
             ContainsSubstring(std::string(kRoomId)));
}

TEST_CASE("Tiled backgrounds are named by their FAR file's sectors",
          "[content-tables][mpd][room]") {
  using content::ConversionOutput;
  const std::vector<content::DataStore::Entry> entries{
      {.path = "SMALL/BG.FAR", .lba = kFarSector, .size = 3000, .form = "raw"},
  };
  const auto output = [](std::string id, std::string source,
                         std::string_view converter, std::string alias) {
    ConversionOutput made;
    made.id = std::move(id);
    made.source = std::move(source);
    made.converter = std::string(converter);
    made.alias_of = std::move(alias);
    return made;
  };
  content::ConversionManifest manifest;
  manifest.outputs = {
      output("background.bg.layout", "SMALL/BG.FAR", content::kFarConverterName,
             ""),
      output("background.legacy", "SMALL/BG.FAR", content::kFarConverterName,
             "background.bg.layout"),
      output("image.bg", "SMALL/BG.TIM", "tim-png", ""),
  };
  CHECK(Required(content::RoomBackgroundIdsOf(entries, manifest)) ==
        Backgrounds{{content::RoomBackgroundKey(kFarSector, 2 * 2048),
                     "background.bg.layout"}});
  manifest.outputs[0].source = "SMALL/GONE.FAR";
  CHECK(ErrorOf(content::RoomBackgroundIdsOf(entries, manifest)) ==
        "background background.bg.layout: no extracted file is "
        "SMALL/GONE.FAR");
}

// ------------------------------------------------------------ extracted rooms

namespace {

// The disc's rooms with an open effect or freeze effect number that names no
// effect in the room; the game starts nothing for them.
constexpr std::size_t kRooms = 512;

// NOLINTNEXTLINE(bugprone-exception-escape): std::map's noexcept move.
struct ExtractedCatalogs {
  fs::path root;  // Native/data
  std::vector<content::ZoneRecord> zones;
  std::vector<content::ItemDefinition> items;
  Backgrounds backgrounds;
  content::ActionIds actions;
  std::vector<content::RoomEnemyImport> enemy_imports;
  // The catalogs room scripts name, so the corpus round trips their ids.
  std::optional<content::AnimationSetRequests> requests;
  std::optional<content::AssetCatalog> assets;
  content::EffectIds effects;
};

std::string TextOf(const fs::path& path) {
  const std::vector<std::byte> bytes = ReadModel(path);
  return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

const ExtractedCatalogs& Catalogs() {
  static const ExtractedCatalogs catalogs = [] {
    ExtractedCatalogs read;
    const auto rooms = VS::test_support::ExtractedRoomFiles();
    if (!rooms) return read;
    read.root = rooms->parent_path().parent_path();
    read.zones = Required(content::ReadZoneTables(
        [&](std::string_view path) -> std::expected<std::string, std::string> {
          return TextOf(read.root / fs::path(path));
        },
        content::ZoneTableScope::kPublished));
    const auto items = Required(
        content::ParseItems(TextOf(read.root / content::kItemTablePath)));
    read.items.assign(items.Definitions().begin(), items.Definitions().end());
    read.backgrounds = VS::test_support::ExtractedBackgroundIds();
    read.actions = Required(
        content::ReadActionIds(TextOf(read.root / content::kActionsPath)));
    read.enemy_imports = Required(content::ReadRoomEnemyImports(
        TextOf(read.root / content::kEnemyImportsPath),
        content::kEnemyImportsPath));
    read.requests = Required(content::ParseAnimationSetRequests(
        TextOf(read.root / content::kAnimationSetRequestsPath)));
    read.assets = Required(content::AssetCatalog::Load(read.root, 1));
    const auto manifest = Required(content::LoadConversionManifest(read.root));
    if (manifest) {
      read.effects = Required(content::PublishedEffectIds(*manifest));
    }
    return read;
  }();
  return catalogs;
}

struct CorpusCounts {
  std::size_t rooms = 0;
  std::size_t placeholders = 0;
  std::size_t open_effects = 0;
  std::size_t unresolved_open_effects = 0;
  std::size_t freeze_effects = 0;
  std::size_t unresolved_freeze_effects = 0;
  std::size_t backgrounds = 0;
  std::size_t materials = 0;
};

// A corpus count and the value measured on the disc.
struct ExpectedCount {
  std::string_view name;
  std::size_t CorpusCounts::* field;
  std::size_t expected;
};

constexpr std::array<ExpectedCount, 8> kExpectedCounts{{
    {"rooms", &CorpusCounts::rooms, kRooms},
    {"placeholders", &CorpusCounts::placeholders, 91},
    {"backgrounds", &CorpusCounts::backgrounds, 6},
    // Every lock opens an effect the room holds; 21 freeze numbers name
    // nothing, which the game ignores.
    {"open_effects", &CorpusCounts::open_effects, 529},
    {"unresolved_open_effects", &CorpusCounts::unresolved_open_effects, 0},
    {"freeze_effects", &CorpusCounts::freeze_effects, 419},
    {"unresolved_freeze_effects", &CorpusCounts::unresolved_freeze_effects, 21},
    // The distinct materials of the 421 rooms with geometry.
    {"materials", &CorpusCounts::materials, 7255},
}};

// The zone texture pages of the zone whose room table holds `room_id`.
std::vector<content::RoomZoneTexture> TexturesOf(
    const ExtractedCatalogs& catalogs, std::string_view room_id,
    std::map<std::string, std::vector<content::RoomZoneTexture>>& cache) {
  for (const content::ZoneRecord& zone : catalogs.zones) {
    if (std::ranges::find(zone.rooms, room_id) == zone.rooms.end()) continue;
    auto found = cache.find(zone.id);
    if (found == cache.end()) {
      const content::ZndFile file = Required(content::DecodeZndFile(ReadModel(
          catalogs.root / "disc" / content::ZoneFilePath(zone.legacy_zone))));
      found =
          cache.emplace(zone.id, Required(content::RoomZoneTexturesOf(file)))
              .first;
    }
    return found->second;
  }
  return {};
}

void CountEffects(const content::RoomDefinition& room, CorpusCounts& counts) {
  for (const content::RoomLockTrigger& lock : room.navigation.lock_triggers) {
    ++counts.open_effects;
    if (content::RoomEffectTargetOf(room.effects, lock.open_effect).kind ==
        content::RoomEffectKind::kNone) {
      ++counts.unresolved_open_effects;
    }
  }
  const auto& environment = room.gameplay.environment;
  if (environment && environment->freeze_effect) {
    ++counts.freeze_effects;
    if (content::RoomEffectTargetOf(room.effects, *environment->freeze_effect)
            .kind == content::RoomEffectKind::kNone) {
      ++counts.unresolved_freeze_effects;
    }
  }
}

// `room` as the converter writes it: each templated enemy names the definition
// its zone template imports.
content::RoomDefinition BoundRoom(content::RoomDefinition room,
                                  const content::RoomReferences& references) {
  const auto bound =
      content::BindRoomEnemies(room, references, Catalogs().enemy_imports);
  INFO(ErrorOf(bound));
  REQUIRE(bound.has_value());
  return room;
}

void CheckRoom(const ExtractedRoom& extracted, CorpusCounts& counts,
               std::map<std::string, std::vector<content::RoomZoneTexture>>&
                   zone_textures) {
  const ExtractedCatalogs& catalogs = Catalogs();
  const std::string id = VS::test_support::ExtractedRoomId(extracted.name);
  const auto decoded =
      Required(content::DecodeRoom(extracted.file, catalogs.backgrounds, id));
  ++counts.rooms;
  if (!extracted.file.room) ++counts.placeholders;
  if (decoded.room.gameplay.tiled_background) ++counts.backgrounds;
  CountEffects(decoded.room, counts);

  // Both encodings use the individual sound imports for program placement.
  const auto sounds = content::FileListReader(decoded.sound_files);
  const content::MpdFile rebuilt =
      Encoded(decoded.room, &decoded.import, catalogs.backgrounds, sounds);
  CHECK(rebuilt == extracted.file);
  CHECK(Required(content::EncodeMpdFile(rebuilt)) == extracted.bytes);
  CHECK(Required(content::DecodeRoom(Encoded(decoded.room, nullptr,
                                             catalogs.backgrounds, sounds),
                                     catalogs.backgrounds, id))
            .room == decoded.room);

  // room.json and its files, then import/room.json.
  const auto references = Required(content::RoomReferencesOf(
      {.zones = catalogs.zones,
       .items = catalogs.items,
       .backgrounds = catalogs.backgrounds,
       .actions = catalogs.actions,
       .enemy_imports = catalogs.enemy_imports,
       .requests = catalogs.requests ? &*catalogs.requests : nullptr,
       .assets = catalogs.assets ? &*catalogs.assets : nullptr,
       .effects = &catalogs.effects},
      id));
  const content::RoomDefinition bound = BoundRoom(decoded.room, references);
  const auto textures = TexturesOf(catalogs, id, zone_textures);
  const auto json =
      Reparsed(Required(content::RoomJson(id, bound, references)));
  auto files = Required(content::RoomFiles(
      bound, references, {.textures = textures, .image_uri = {}}));
  files.insert(files.end(), decoded.sound_files.begin(),
               decoded.sound_files.end());
  const auto gltf = std::ranges::find(files, content::kRoomGeometryGltf,
                                      &content::ImageFile::name);
  if (gltf != files.end()) {
    counts.materials += ParseGltf(gltf->bytes)["materials"].size();
  }
  const auto read = Required(content::RoomOf(
      json, references, content::FileListReader(files), textures, id));
  CHECK(read.id == id);
  CHECK(read.room == bound);
  const auto import = Required(
      content::RoomImportOf(Reparsed(content::RoomImportJson(
                                {.source = "MAP/" + extracted.name + ".MPD",
                                 .source_sha256 = std::string(64, '0')},
                                decoded.import)),
                            id));
  CHECK(import.import == decoded.import);
  CHECK(Encoded(read.room, &import.import, catalogs.backgrounds,
                content::FileListReader(files)) == extracted.file);
}

}  // namespace

TEST_CASE("Every extracted room converts whole and rebuilds exactly",
          "[content-tables][mpd][room][extract]") {
  if (ExtractedRooms().empty()) SKIP("Extracted Native/data is unavailable");
  CorpusCounts counts;
  std::map<std::string, std::vector<content::RoomZoneTexture>> zone_textures;
  for (const ExtractedRoom& room : ExtractedRooms()) {
    CAPTURE(room.name);
    CheckRoom(room, counts, zone_textures);
  }
  for (const ExpectedCount& count : kExpectedCounts) {
    CAPTURE(count.name);
    CHECK(counts.*count.field == count.expected);
  }
  CHECK(Catalogs().backgrounds.size() == 4);
}
