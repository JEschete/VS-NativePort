#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "Content/EmbeddedAudio.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/JsonText.hpp"
#include "Content/MpdFields.hpp"
#include "Content/MpdFile.hpp"
#include "Content/RoomGameplay.hpp"
#include "Content/RoomReferences.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/MpdRooms.hpp"

// The room gameplay records on synthetic rooms (#198): the canonical
// encoding, the import, the JSON form and its fixtures, and the refusals.
namespace {

namespace content = VS::Content;
using Catch::Matchers::ContainsSubstring;
using VS::test_support::ErrorOf;
using VS::test_support::JsonFixture;
using VS::test_support::Reparsed;
using VS::test_support::Required;
using VS::test_support::RoomSection;

constexpr std::uint32_t kZone = 9;
constexpr std::uint32_t kRoomSlot = 16;
constexpr std::uint32_t kKeyItem = 0x1C;
constexpr std::uint32_t kEventFile = 0x200;
constexpr std::uint32_t kDoorBytes = 12;
// MpdDoorRecord reserved09 and MpdEnvironment reserved24.
constexpr std::uint32_t kReservedDoorByte = 9;
constexpr std::uint32_t kReservedEnvironmentByte = 0x24;
constexpr std::uint32_t kFarSector = 0x1234;
constexpr std::uint32_t kFarBytes = 0x800;
constexpr std::string_view kBackgroundId = "background.test.layout";
// The sample enemy's zone template, the enemy-imports row that imported it
// and the enemy definition that row binds.
constexpr std::uint32_t kTemplateSlot = 1;
constexpr std::string_view kTemplateId = "enemy-import.map.zone009.1";
constexpr std::string_view kEnemyId = "enemy.zombie-fighter";

std::vector<std::byte> Bytes(std::initializer_list<int> values) {
  std::vector<std::byte> bytes;
  for (const int value : values) bytes.push_back(static_cast<std::byte>(value));
  return bytes;
}

content::RoomDoor SampleDoor() {
  content::RoomDoor door;
  door.tile_x = 3;
  door.tile_z = 4;
  door.floor_layer = 1;
  door.target = {.zone = kZone, .slot = kRoomSlot + 1};
  door.required_flag = 0x12;
  door.required_flag_value = 1;
  door.entry_tile_x = 5;
  door.entry_tile_z = 6;
  door.entry_surface = 2;
  door.entry_facing = 3;
  door.entry_step = true;
  door.minimap_door = 1;
  return door;
}

content::RoomEnvironment SampleEnvironment() {
  content::RoomEnvironment environment;
  environment.sky.at(0) = {.red = 0x10, .green = 0x20, .blue = 0x30};
  environment.sky.at(4) = {.red = 0x40, .green = 0x50, .blue = 0x60};
  environment.sky_rotation = {0, 0x400, 0};
  environment.freeze_effect = 2;
  environment.workshop = 1;
  environment.trap_level = 3;
  environment.weather = content::RoomWeatherKind::kRain;
  environment.wind_direction = {.base = 0x100, .limit = 0x200, .interval = 1};
  environment.intensity = {.base = 4, .limit = 8, .interval = 2};
  environment.wind_elevation = {.base = 1, .limit = 3, .interval = 3};
  environment.weather_area = {
      .origin_x = 1, .origin_z = 2, .end_x = 10, .end_z = 12};
  environment.area_map_scene = 7;
  environment.fall_to = content::RoomSlotRef{.zone = kZone, .slot = 2};
  environment.flight_ceiling = 4;
  return environment;
}

content::RoomMinimapRoom SampleMinimap() {
  content::RoomMinimapRoom room;
  room.zone = kZone;
  room.slot = static_cast<std::int32_t>(kRoomSlot);
  room.vertices = {{.x = 0, .y = -8, .z = 0},
                   {.x = 64, .y = -8, .z = 0},
                   {.x = 0, .y = -8, .z = 64},
                   {.x = 64, .y = -8, .z = 64}};
  room.triangles = {{0, 1, 2}};
  room.quads = {{0, 1, 2, 3}};
  room.bright_lines = {{0, 1}};
  room.dim_lines = {{2, 3}};
  content::RoomMinimapDoor door;
  door.vertex = 1;
  door.links_to = 0;
  door.state = content::kMinimapDoorEntered;
  room.doors = {door, content::RoomMinimapDoor{}};
  return room;
}

content::RoomContainer SampleContainer() {
  content::RoomContainer container;
  container.tile_x = 7;
  container.tile_z = 8;
  container.lid_rotation = 1;
  container.lock = content::RoomContainerLock::kKey;
  container.required_item = kKeyItem;
  container.opened_flag = 5;
  container.facing = 2;
  return container;
}

content::RoomTrigger SampleTrigger(content::RoomTriggerRun run,
                                   std::uint32_t target) {
  content::RoomTrigger trigger;
  trigger.requests =
      run == content::RoomTriggerRun::kDoorScript
          ? content::kTriggerOnPlayerTile
          : content::kTriggerOnRoomEntry | content::kTriggerOnFieldFrame;
  trigger.run = run;
  trigger.target = target;
  // Type 1 (player tile) takes two operands, type 9 (player state) none.
  trigger.conditions.push_back(
      {.type = 1,
       .negated = false,
       .arguments = content::TriggerArguments{.tile_x = 3, .tile_z = 4}});
  trigger.conditions.push_back(
      {.type = 9, .negated = true, .arguments = content::TriggerArguments{}});
  return trigger;
}

// Shows line 0 in box 0, waits `frames` frames and ends.
content::RoomEventScript SampleScript(int frames) {
  constexpr std::uint8_t kShowDialogText = 0x11;
  constexpr std::uint8_t kWaitFrames = 0xF0;
  constexpr std::uint8_t kFinishEvent = 0xFF;
  content::RoomEventScript script;
  script.instructions.resize(3);
  script.instructions.at(0).opcode = kShowDialogText;
  script.instructions.at(1).opcode = kWaitFrames;
  script.instructions.at(1).arguments.at(0) = frames;
  script.instructions.at(2).opcode = kFinishEvent;
  script.text = {{.id = "line-0", .markup = "Ashley"}};
  return script;
}

content::RoomEnemyPlacement SampleEnemy() {
  content::RoomEnemyPlacement enemy;
  enemy.enemy = kTemplateSlot;
  enemy.slot = content::kRoomFirstEnemySlot;
  enemy.flag_test = content::RoomFlagTest::kAtLeast;
  enemy.flag_value = 3;
  enemy.stat_test = content::RoomStatTest::kFlagEqual;
  enemy.stat_value = 2;
  enemy.stat_flag = 0x21;
  enemy.scene_test = content::RoomSceneTest::kFlag1Set;
  enemy.tile_x = 10;
  enemy.tile_z = 11;
  enemy.surface = 1;
  enemy.facing_quadrant = 2;
  enemy.ai.group = 1;
  enemy.ai.decision = 4;
  enemy.ai.wander_radius = 2;
  // passive (2), shares_ally_hostility (bit 3), flee below half HP (2 at bit
  // 7) and terrain preset 1 (bit 9).
  constexpr std::uint32_t kOverride = 2u | (1u << 3) | (2u << 7) | (1u << 9);
  enemy.ai.settings_override = kOverride;
  enemy.ai.allow_fallback = true;
  enemy.drop = content::RoomItemDrop{.item = 1, .amount = 1};
  enemy.random_drop = content::RoomItemDrop{.item = kKeyItem, .amount = 50};
  enemy.disposition = content::RoomDisposition::kNeutral;
  enemy.retain_after_defeat = true;
  enemy.variant = 1;
  enemy.combat_pose = 2;
  return enemy;
}

content::RoomObjectPlacement SampleObject() {
  content::RoomObjectPlacement object;
  object.flag = 0x30;
  object.flag_min = 1;
  object.flag_max = 2;
  object.tile_x = 4;
  object.tile_z = 5;
  // Layer 1, raised two tiles.
  object.surface = 0x21;
  object.facing_quadrant = 1;
  object.gimmick = content::RoomGimmickKind::kBreakable;
  object.durability = 3;
  object.material = 2;
  return object;
}

content::RoomLoot SampleLoot() {
  content::RoomLoot loot;
  content::RoomLootWeapon weapon;
  weapon.difficulty_flags = content::kRoomLootDifficulties;
  weapon.blade.item = 1;
  weapon.blade.max_dp = 100;
  weapon.blade.dp = 100;
  weapon.blade.classes.at(0) = 3;
  weapon.grip.item = 96;
  weapon.grip.gem_slots = 1;
  content::RoomLootGem gem;
  gem.item = 0xC0;
  gem.strength = 2;
  weapon.gems = {gem};
  // "Bat" and the end mark.
  weapon.name = {0x0B, 0x24, 0x37, 0xE7};
  loot.weapon = weapon;
  content::RoomLootArmor shield;
  shield.item = 128;
  shield.max_dp = 50;
  loot.shield =
      content::RoomLootShield{.difficulty_flags = content::kRoomLootDifficulty0,
                              .shield = shield,
                              .gems = {}};
  loot.armor = {std::nullopt, content::RoomLootPart<content::RoomLootArmor>{
                                  .difficulty_flags = content::kRoomLootNormal,
                                  .record = shield}};
  loot.items = {
      content::RoomLootItem{.item = kKeyItem,
                            .difficulty_flags = content::kRoomLootDifficulties,
                            .count = 2}};
  return loot;
}

constexpr std::string_view kSound = "sequence.sfx.room.unnamed.sound-1";

content::ImageFileReader SoundReader() {
  static const auto files = Required(
      content::EncodeEmbeddedAudio(VS::test_support::RoomSoundBlob(200),
                                   content::SequenceSource::kEffect, kSound));
  return content::FileListReader(files);
}

auto ReadGameplay(const content::JsonDocument& json,
                  const content::RoomReferences& references) {
  return content::RoomGameplayOf(json, references, "gameplay", SoundReader());
}

content::RoomGameplay SampleGameplay() {
  content::RoomGameplay records;
  records.doors = {SampleDoor()};
  records.environment = SampleEnvironment();
  records.minimap = {SampleMinimap()};
  records.tiled_background =
      content::RoomTiledBackground{.id = std::string(kBackgroundId)};
  records.containers = {SampleContainer()};
  records.sound_effects = {
      Required(content::ReadEmbeddedAudio(SoundReader(), kSound))};
  records.triggers = {
      SampleTrigger(content::RoomTriggerRun::kDoorScript, 1),
      SampleTrigger(content::RoomTriggerRun::kEventFile, kEventFile)};
  records.entry_script = SampleScript(1);
  records.door_scripts = {std::nullopt, SampleScript(5)};
  records.placements = {SampleEnemy(), SampleObject()};
  records.loot = SampleLoot();
  return records;
}

// The sample as the converter writes it: its enemy bound to the definition
// its zone template imports (BindRoomEnemies), which the MPD form leaves out.
content::RoomGameplay BoundGameplay() {
  content::RoomGameplay records = SampleGameplay();
  std::get<content::RoomEnemyPlacement>(records.placements.at(0)).enemy_id =
      std::string(kEnemyId);
  return records;
}

content::RoomReferences SampleReferences() {
  content::RoomReferences references;
  const auto room = [&](std::uint32_t slot, const std::string& id) {
    REQUIRE(references.Add("zone-room", (std::int64_t{kZone} << 16) | slot, id)
                .has_value());
  };
  room(2, "room.room-of-cheap-white-wine");
  room(kRoomSlot, "room.the-heros-winehall");
  room(kRoomSlot + 1, "room.the-gallows");
  REQUIRE(references.Add("item", 1, "blade.battle-knife").has_value());
  REQUIRE(references.Add("item", 96, "grip.short-hilt").has_value());
  REQUIRE(references.Add("item", 128, "shield.pelta-shield").has_value());
  REQUIRE(references
              .Add(content::kRoomEnemyTemplateDomain, kTemplateSlot,
                   std::string(kTemplateId))
              .has_value());
  REQUIRE(references
              .Add(content::kRoomBackgroundDomain,
                   content::RoomBackgroundKey(kFarSector, kFarBytes),
                   std::string(kBackgroundId))
              .has_value());
  return references;
}

// The layout table the sample's MPD encoding maps its background by.
std::span<const content::RoomBackgroundId> SampleTable() {
  static const std::vector<content::RoomBackgroundId> table{
      {content::RoomBackgroundKey(kFarSector, kFarBytes),
       std::string(kBackgroundId)}};
  return table;
}

content::MpdFile Encoded(const content::RoomGameplay& records,
                         const content::RoomGameplayImport* import) {
  content::MpdFile file;
  const auto encoded = content::EncodeRoomGameplay(
      records, import, file, SampleTable(), SoundReader());
  INFO(ErrorOf(encoded));
  REQUIRE(encoded.has_value());
  return file;
}

std::string EncodeError(const content::RoomGameplay& records) {
  content::MpdFile file;
  const auto encoded = content::EncodeRoomGameplay(
      records, nullptr, file, SampleTable(), SoundReader());
  REQUIRE_FALSE(encoded.has_value());
  return encoded.error();
}

std::expected<content::RoomGameplayDecoded, std::string> Decode(
    const content::MpdFile& file) {
  return content::DecodeRoomGameplay(file, SampleTable());
}

std::string DecodeError(const content::MpdFile& file) {
  const auto decoded = Decode(file);
  REQUIRE_FALSE(decoded.has_value());
  return decoded.error();
}

// The room fixture `name` in Native/Tests/data/rooms.
content::JsonDocument Fixture(std::string_view name) {
  return JsonFixture(std::format("rooms/{}", name));
}

// What placement validation reports once `edit` changes the sample.
std::string PlacedError(const auto& edit) {
  content::RoomGameplay edited = SampleGameplay();
  edit(edited);
  return ErrorOf(content::ValidateRoomGameplay(edited));
}

}  // namespace

TEST_CASE("Gameplay records encode canonically and decode back",
          "[content-tables][mpd][room-play]") {
  const content::RoomGameplay records = SampleGameplay();
  REQUIRE(content::ValidateRoomGameplay(records).has_value());
  const content::MpdFile file = Encoded(records, nullptr);
  REQUIRE(file.room.has_value());
  CHECK(content::MpdSection(file, content::MpdRoomSection::kDoors).size() ==
        kDoorBytes);
  const auto decoded = Required(Decode(file));
  CHECK(decoded.records == records);
  CHECK(decoded.import.sections.empty());
  REQUIRE(decoded.sound_files.size() == 2);
  const auto read = content::FileListReader(decoded.sound_files);
  const auto sound = Required(content::ReadEmbeddedAudio(read, kSound));
  CHECK(*sound.sequence == *records.sound_effects.at(0).sequence);
  CHECK(Required(content::RebuildEmbeddedAudio(read, sound)) ==
        VS::test_support::RoomSoundBlob(200));
}

TEST_CASE("A placeholder room holds only the file-level gameplay sections",
          "[content-tables][mpd][room-play]") {
  content::RoomGameplay records;
  records.triggers = {
      SampleTrigger(content::RoomTriggerRun::kEventFile, kEventFile)};
  records.placements = {SampleObject()};
  const content::MpdFile file = Encoded(records, nullptr);
  CHECK_FALSE(file.room.has_value());
  CHECK(Required(Decode(file)).records == records);
  // Every MPD holds the 16-entry trigger table, even with no triggers.
  const content::MpdFile empty = Encoded(content::RoomGameplay{}, nullptr);
  CHECK_FALSE(empty.triggers.empty());
  CHECK(Required(Decode(empty)).records == content::RoomGameplay{});
  CHECK(DecodeError(content::MpdFile{}) ==
        "triggers: the record offsets run past the section");
}

TEST_CASE("The gameplay import rebuilds residue bytes exactly",
          "[content-tables][mpd][room-play]") {
  content::MpdFile file = Encoded(SampleGameplay(), nullptr);
  // A reserved door byte and a reserved environment word: values no reader
  // takes.
  RoomSection(file, content::MpdRoomSection::kDoors).at(kReservedDoorByte) =
      std::byte{0x5A};
  RoomSection(file, content::MpdRoomSection::kEnvironment)
      .at(kReservedEnvironmentByte) = std::byte{1};
  const auto decoded = Required(Decode(file));
  CHECK(decoded.records == SampleGameplay());
  REQUIRE(decoded.import.sections.size() == 2);
  CHECK(decoded.import.sections.at(0).section ==
        content::RoomGameplaySection::kDoors);
  CHECK(decoded.import.sections.at(0).patches ==
        std::vector<content::RoomGameplayPatch>{
            {.offset = kReservedDoorByte, .bits = 0x5A}});
  CHECK(decoded.import.sections.at(1).section ==
        content::RoomGameplaySection::kEnvironment);
  const content::MpdFile rebuilt = Encoded(decoded.records, &decoded.import);
  CHECK(content::EncodeMpdFile(rebuilt) == content::EncodeMpdFile(file));

  CHECK(content::RoomGameplayImportJson(decoded.import) ==
        Fixture("room-gameplay-import.json"));
  CHECK(Required(content::RoomGameplayImportOf(
            Reparsed(Fixture("room-gameplay-import.json")), "import")) ==
        decoded.import);
}

TEST_CASE("Placement AI words decode to what the runtime reads",
          "[content-tables][mpd][room-play]") {
  // The first placement record's settings and AI words (MpdEnemySpawn).
  constexpr std::size_t kSettingsWord = 0x10;
  constexpr std::size_t kAiWord = 0x14;
  constexpr unsigned kLinkedShift = 9;
  constexpr unsigned kRadiusShift = 16;
  constexpr unsigned kWanderXShift = 22;
  constexpr std::uint32_t kPastGroups = 17;
  constexpr std::uint32_t kStaleX = 5;
  constexpr std::uint32_t kOverride = 0x155;
  // Override bits without their flag, as every shipped enemy holds.
  constexpr std::uint32_t kInertBits = 0x680;
  content::RoomGameplay records = SampleGameplay();
  auto& enemy = std::get<content::RoomEnemyPlacement>(records.placements.at(0));
  enemy.ai.settings_override.reset();
  const content::RoomEnemyAi plain = enemy.ai;
  content::RoomEnemyAi follows_none = plain;
  follows_none.linked_group = content::kRoomNoLinkedGroup;
  content::RoomEnemyAi roams = plain;
  roams.wander_radius = content::kRoomWanderRoams;
  content::RoomEnemyAi overridden = plain;
  overridden.settings_override = kOverride;
  struct Case {
    std::string_view name;
    std::size_t word;
    std::uint32_t bits;
    content::RoomEnemyAi ai;
    bool patched;
  };
  const std::vector<Case> cases{
      {"a linked group past 16 follows none", kSettingsWord,
       kPastGroups << kLinkedShift, follows_none, true},
      {"a roaming wander keeps no centre", kSettingsWord,
       (content::kRoomWanderRoams << kRadiusShift) | (kStaleX << kWanderXShift),
       roams, true},
      {"the override flag carries its bits", kAiWord, 1u | (kOverride << 1),
       overridden, false},
      {"override bits without the flag are inert", kAiWord, kInertBits, plain,
       true},
  };
  for (const Case& entry : cases) {
    CAPTURE(entry.name);
    content::MpdFile file = Encoded(records, nullptr);
    const std::span<std::byte> bytes(file.placements);
    content::mpd::PutU32(bytes, entry.word,
                         content::mpd::U32(bytes, entry.word) | entry.bits);
    const auto decoded = Required(Decode(file));
    const auto* read = std::get_if<content::RoomEnemyPlacement>(
        &decoded.records.placements.at(0));
    REQUIRE(read != nullptr);
    CHECK(read->ai == entry.ai);
    CHECK(decoded.import.sections.empty() != entry.patched);
    CHECK(content::EncodeMpdFile(Encoded(decoded.records, &decoded.import)) ==
          content::EncodeMpdFile(file));
  }
}

TEST_CASE("Placement bits the game does not read stay in the import",
          "[content-tables][mpd][room-play]") {
  // The enemy record's surface and variant bytes and the object record's
  // surface byte (0x28-byte placement records).
  constexpr std::size_t kEnemySurface = 0xD;
  constexpr std::size_t kVariant = 0x25;
  constexpr std::size_t kObjectSurface = 0x28 + 0xC;
  const content::RoomGameplay records = SampleGameplay();
  content::MpdFile file = Encoded(records, nullptr);
  const std::span<std::byte> bytes(file.placements);
  bytes[kEnemySurface] |= std::byte{0x02};
  bytes[kVariant] |= std::byte{0x04};
  bytes[kObjectSurface] |= std::byte{0x0E};
  const auto decoded = Required(Decode(file));
  CHECK(decoded.records == records);
  REQUIRE(decoded.import.sections.size() == 1);
  CHECK(decoded.import.sections.at(0).section ==
        content::RoomGameplaySection::kPlacements);
  CHECK(content::EncodeMpdFile(Encoded(decoded.records, &decoded.import)) ==
        content::EncodeMpdFile(file));
}

TEST_CASE("Only a breakable gimmick reads its durability",
          "[content-tables][mpd][room-play]") {
  // The object record's model halfword, high byte: the gimmick kind in bits
  // 4-7 and the durability in bits 0-3.
  constexpr std::size_t kGimmickByte = 0x28 + 0xF;
  content::RoomGameplay records = SampleGameplay();
  auto& object =
      std::get<content::RoomObjectPlacement>(records.placements.at(1));
  CHECK(content::RoomObjectActorId(object) == 0x301);
  object.gimmick = content::RoomGimmickKind::kSliding;
  object.durability = 0;
  CHECK(content::RoomObjectActorId(object) == 2);
  content::MpdFile file = Encoded(records, nullptr);
  const std::span<std::byte> bytes(file.placements);
  CHECK(bytes[kGimmickByte] == std::byte{0x20});
  bytes[kGimmickByte] = std::byte{0x25};
  const auto decoded = Required(Decode(file));
  CHECK(decoded.records == records);
  CHECK(decoded.import.sections.size() == 1);
  CHECK(content::EncodeMpdFile(Encoded(decoded.records, &decoded.import)) ==
        content::EncodeMpdFile(file));
  bytes[kGimmickByte] = std::byte{0x10};
  CHECK(DecodeError(file) ==
        "placements record 1: a breakable gimmick has no durability");
  bytes[kGimmickByte] = std::byte{0x80};
  CHECK(DecodeError(file) ==
        "placements record 1: gimmick kind 8 has no model");
}

TEST_CASE("An untemplated enemy places on its whole surface byte",
          "[content-tables][mpd][room-play]") {
  content::RoomGameplay dropped = SampleGameplay();
  auto& enemy = std::get<content::RoomEnemyPlacement>(dropped.placements.at(0));
  enemy.enemy = content::kRoomUntemplatedEnemy;
  enemy.surface = content::kRoomDropInLayer;
  const auto decoded_drop = Required(Decode(Encoded(dropped, nullptr)));
  CHECK(decoded_drop.records == dropped);
  CHECK(decoded_drop.import.sections.empty());
  const content::RoomReferences references = SampleReferences();
  const auto json = Required(content::RoomGameplayJson(dropped, references));
  const content::JsonDocument& placed = json.at("placements").at(0);
  CHECK(placed.at("drops_in") == true);
  CHECK(placed.at("tile").at("layer") == 0);
  CHECK(Required(ReadGameplay(Reparsed(json), references)) == dropped);
  content::JsonDocument platform = json;
  platform["placements"][0]["drops_in"] = false;
  platform["placements"][0]["tile"]["layer"] = 3;
  enemy.surface = 3;
  CHECK(Required(ReadGameplay(platform, references)) == dropped);
  platform["placements"][0].erase("drops_in");
  CHECK_THAT(ErrorOf(ReadGameplay(platform, references)),
             ContainsSubstring("gameplay.placements[0].drops_in"));
}

TEST_CASE("Placement validation refuses values the game's records do not hold",
          "[content-tables][mpd][room-play]") {
  CHECK(
      PlacedError([](content::RoomGameplay& edited) {
        std::get<content::RoomEnemyPlacement>(edited.placements.at(0)).surface =
            2;
      }) == "placements record 0: layer 2 is past 1 or palette set 1 past 1");
  CHECK(PlacedError([](content::RoomGameplay& edited) {
          std::get<content::RoomEnemyPlacement>(edited.placements.at(0))
              .combat_pose = content::kRoomCombatPoses;
        }) == "placements record 0: combat pose 3 is not 0 to 2");
  CHECK(PlacedError([](content::RoomGameplay& edited) {
          std::get<content::RoomObjectPlacement>(edited.placements.at(1))
              .surface = 0x23;
        }) ==
        "placements record 1: surface 0x23 is not a layer and raised "
        "tiles");
  CHECK(PlacedError([](content::RoomGameplay& edited) {
          std::get<content::RoomObjectPlacement>(edited.placements.at(1))
              .gimmick =
              static_cast<content::RoomGimmickKind>(content::kRoomGimmickKinds);
        }) == "placements record 1: gimmick kind 8 is not 0 to 7");
  CHECK(PlacedError([](content::RoomGameplay& edited) {
          std::get<content::RoomObjectPlacement>(edited.placements.at(1))
              .durability = content::kRoomGimmickDurabilityMax + 1;
        }) == "placements record 1: durability 16 is outside 1 to 15");
  CHECK(PlacedError([](content::RoomGameplay& edited) {
          std::get<content::RoomObjectPlacement>(edited.placements.at(1))
              .gimmick = content::RoomGimmickKind::kCarried;
        }) == "placements record 1: only a breakable gimmick has durability");
}

TEST_CASE("Placement validation pairs each enemy's name with its template slot",
          "[content-tables][mpd][room-play]") {
  CHECK(PlacedError([](content::RoomGameplay& edited) {
          auto& enemy =
              std::get<content::RoomEnemyPlacement>(edited.placements.at(0));
          enemy.enemy = content::kRoomUntemplatedEnemy;
          enemy.enemy_id = std::string(kEnemyId);
        }) ==
        "placements record 0: the untemplated enemy names no enemy, not "
        "'enemy.zombie-fighter'");
  CHECK(PlacedError([](content::RoomGameplay& edited) {
          std::get<content::RoomEnemyPlacement>(edited.placements.at(0)).enemy =
              content::kRoomNoTemplateSlot;
        }) ==
        "placements record 0: an enemy with no zone template slot must name "
        "its enemy");
}

TEST_CASE("The gameplay JSON form matches its fixture and reads back",
          "[content-tables][mpd][room-play]") {
  const content::RoomReferences references = SampleReferences();
  const auto json =
      Required(content::RoomGameplayJson(BoundGameplay(), references));
  CHECK(json == Fixture("room-gameplay.json"));
  CHECK(Required(ReadGameplay(Reparsed(json), references)) == BoundGameplay());
  // Names without a catalog entry stay their legacy numbers.
  CHECK(json.at("loot").at("items").at(0).at("item") == kKeyItem);
}

TEST_CASE("Room subroutine arguments do not require an action catalog",
          "[content-tables][mpd][room-play]") {
  const content::RoomReferences references = SampleReferences();
  content::JsonDocument json =
      Required(content::RoomGameplayJson(BoundGameplay(), references));
  json["entry_script"] = {{"instructions",
                           {{{"op", "run_special_operation"},
                             {"operation", "call_subroutine"},
                             {"argument", 0}},
                            {{"op", "finish_event"}}}}};

  const auto read = ReadGameplay(json, references);
  if (!read) FAIL(read.error());
  if (!read->entry_script) FAIL("missing room entry script");
  CHECK(read->entry_script->instructions.front().arguments[1] == 0);

  const auto written = Required(content::RoomGameplayJson(*read, references));
  CHECK(written["entry_script"]["instructions"][0]["argument"] == 0);
}

TEST_CASE("A placement names its enemy and the zone template it came from",
          "[content-tables][mpd][room-play]") {
  const content::RoomReferences references = SampleReferences();
  const auto json =
      Required(content::RoomGameplayJson(BoundGameplay(), references));
  const content::JsonDocument& placed = json.at("placements").at(0);
  CHECK(placed.at("enemy").get<std::string>() == kEnemyId);
  CHECK(placed.at("template").get<std::string>() == kTemplateId);
  // The MPD form holds only the template slot: the converter binds its
  // enemy before writing the room.
  CHECK(ErrorOf(content::RoomGameplayJson(SampleGameplay(), references)) ==
        "placements record 0: zone template 1 names no enemy definition; bind "
        "the zone's enemy imports first (BindRoomEnemies)");
  const auto decoded = Required(Decode(Encoded(BoundGameplay(), nullptr)));
  CHECK(decoded.records == SampleGameplay());

  content::JsonDocument unnamed = json;
  unnamed["placements"][0].erase("enemy");
  CHECK(ErrorOf(ReadGameplay(unnamed, references)) ==
        "gameplay.placements[0].enemy is missing");
}

TEST_CASE(
    "Native chest identities round-trip as names and cannot become MPD zero",
    "[content-tables][mpd][room-play][native-item-drops]") {
  auto references = SampleReferences();
  REQUIRE(
      references.AddNativeItem("blade.practice", content::ItemKind::kBlade));
  REQUIRE(references.AddNativeItem("consumable.tonic",
                                   content::ItemKind::kConsumable));
  auto json = Required(content::RoomGameplayJson(BoundGameplay(), references));
  auto& blade = json["loot"]["weapon"]["blade"];
  blade["item"] = "blade.practice";
  blade.erase("sub_id");
  json["loot"]["items"][0]["item"] = "consumable.tonic";
  auto records = Required(ReadGameplay(json, references));
  CHECK(Required(content::RoomGameplayJson(records, references)) == json);
  CHECK_THAT(EncodeError(records), ContainsSubstring("blade.practice"));
  if (!records.loot) FAIL("missing native chest");
  records.loot->weapon.reset();
  CHECK_THAT(EncodeError(records), ContainsSubstring("consumable.tonic"));
  blade["sub_id"] = 1;
  CHECK_THAT(ErrorOf(ReadGameplay(json, references)),
             ContainsSubstring("ambiguous native item"));
}

TEST_CASE(
    "Enemy drops preserve named stacks, added guarantees and the random roll",
    "[content-tables][mpd][room-play][native-item-drops]") {
  auto references = SampleReferences();
  REQUIRE(references.AddNativeItem("consumable.tonic",
                                   content::ItemKind::kConsumable));
  auto json = Required(content::RoomGameplayJson(BoundGameplay(), references));
  auto& placement = json["placements"][0];
  placement["random_drop"]["item"] = "consumable.tonic";
  auto records = Required(ReadGameplay(json, references));
  CHECK_THAT(EncodeError(records), ContainsSubstring("consumable.tonic"));
  placement["additional_drops"] = content::JsonDocument::array(
      {{{"item", "consumable.tonic"}, {"count", 7}}});
  records = Required(ReadGameplay(json, references));
  CHECK(Required(content::RoomGameplayJson(records, references)) == json);
  CHECK_THAT(EncodeError(records), ContainsSubstring("additional drops"));
  placement["additional_drops"][0]["count"] = 256;
  CHECK_THAT(ErrorOf(ReadGameplay(json, references)),
             ContainsSubstring("additional drop count"));
}

TEST_CASE("Loot cannot borrow an unknown identity or put a blade in a stack",
          "[content-tables][mpd][room-play][native-item-drops]") {
  auto references = SampleReferences();
  REQUIRE(
      references.AddNativeItem("blade.practice", content::ItemKind::kBlade));
  REQUIRE_FALSE(references.Add("item", 100, "blade.practice"));
  auto json = Required(content::RoomGameplayJson(BoundGameplay(), references));
  auto& name = json["loot"]["items"][0]["item"];
  name = "consumable.missing";
  CHECK_THAT(ErrorOf(ReadGameplay(json, references)),
             ContainsSubstring("unknown item id"));
  name = "blade.practice";
  CHECK_THAT(ErrorOf(ReadGameplay(json, references)),
             ContainsSubstring("not a miscellaneous item"));
  name = 323;
  json["loot"]["weapon"]["grip"]["item"] = "blade.practice";
  CHECK_THAT(ErrorOf(ReadGameplay(json, references)),
             ContainsSubstring("wrong equipment kind"));
}

TEST_CASE(
    "Room trigger scene roles and original numbers dispatch the same event",
    "[content-tables][mpd][room-play][scene-authoring]") {
  auto records = BoundGameplay();
  records.triggers.at(1).target = 89;
  const auto references = SampleReferences();
  auto json = Required(content::RoomGameplayJson(records, references));
  auto& event = json.at("triggers").at(1).at("run").at("event");
  CHECK(event == "event.family-farewell");
  CHECK(Required(ReadGameplay(json, references)) == records);
  event = 89;
  CHECK(Required(ReadGameplay(json, references)) == records);
  event = "event.unknown-scene";
  CHECK_THAT(ErrorOf(ReadGameplay(json, references)),
             ContainsSubstring("unknown event id"));
}

TEST_CASE("Named room conditions preserve packed flags and signed queries",
          "[room-play][scene-authoring]") {
  const auto references = SampleReferences();
  auto json = Required(content::RoomGameplayJson(BoundGameplay(), references));
  auto& when = json.at("triggers").at(0).at("when");
  when = content::JsonDocument::parse(R"([
    {"condition":"flag-pair","not":false,"operands":[47,255,255]},
    {"condition":"flag-immediate","not":true,"operands":[80,4,255]},
    {"condition":"inventory-count","not":false,"operands":[1,0,255,255]},
    {"condition":"actor-pair","not":false,"operands":[31,16,64,0]},
    {"condition":"gimmick-position","not":false,"operands":[8,1,2,3,4]}
  ])");
  const auto parsed = Required(ReadGameplay(json, references));
  const auto named = Required(content::RoomGameplayJson(parsed, references));
  const auto& rows = named.at("triggers").at(0).at("when");
  CHECK(rows.at(0).at("operands") ==
        content::JsonDocument::parse(
            R"({"test":"equal","flag":1023,"other_flag":1023})"));
  CHECK(rows.at(1).at("operands") ==
        content::JsonDocument::parse(
            R"({"test":"greater","flag":1,"immediate":255})"));
  CHECK(rows.at(2).at("operands") ==
        content::JsonDocument::parse(
            R"({"item":"blade.battle-knife","store_flag":-1})"));
  CHECK(rows.at(3).at("operands") ==
        content::JsonDocument::parse(
            R"({"actor":{"slot":31},"other_actor":{"model":64}})"));
  CHECK(rows.at(4).at("operands") ==
        content::JsonDocument::parse(
            R"({"gimmick":8,"tile_x":1,"tile_z":2,"level":3,"facing":4})"));
  CHECK(Required(ReadGameplay(named, references)) == parsed);
  CHECK(Required(Decode(Encoded(parsed, nullptr))).records.triggers ==
        parsed.triggers);
}

TEST_CASE("An enemy placed by its definition alone has no MPD form",
          "[content-tables][mpd][room-play]") {
  content::RoomGameplay authored = BoundGameplay();
  auto& enemy =
      std::get<content::RoomEnemyPlacement>(authored.placements.at(0));
  enemy.enemy = content::kRoomNoTemplateSlot;
  REQUIRE(content::ValidateRoomGameplay(authored).has_value());
  const content::RoomReferences references = SampleReferences();
  const auto json = Required(content::RoomGameplayJson(authored, references));
  const content::JsonDocument& placed = json.at("placements").at(0);
  CHECK(placed.at("enemy").get<std::string>() == kEnemyId);
  CHECK_FALSE(placed.contains("template"));
  CHECK(Required(ReadGameplay(Reparsed(json), references)) == authored);
  CHECK(EncodeError(authored) ==
        "placements record 0: enemy.zombie-fighter has no zone template "
        "slot; the MPD form names an enemy only by its zone's template");
}

namespace {

struct ReaderEdit {
  std::string_view pointer;
  content::JsonDocument value;
  std::string_view error;
};

// Each edit alone makes the reader refuse the sample and name the error.
void CheckReaderEdits(const std::vector<ReaderEdit>& edits) {
  const content::RoomReferences references = SampleReferences();
  const content::JsonDocument json =
      Required(content::RoomGameplayJson(BoundGameplay(), references));
  for (const ReaderEdit& edit : edits) {
    CAPTURE(edit.pointer);
    content::JsonDocument edited = json;
    edited[content::JsonDocument::json_pointer(std::string(edit.pointer))] =
        edit.value;
    const auto read = ReadGameplay(edited, references);
    REQUIRE_FALSE(read.has_value());
    CHECK_THAT(read.error(), ContainsSubstring(std::string(edit.error)));
  }
}

}  // namespace

TEST_CASE("Named trigger tests reject missing, foreign and out-of-range fields",
          "[room-play][scene-authoring]") {
  using content::JsonDocument;
  CheckReaderEdits({
      {"/triggers/0/when/0/operands/tile_z", 256, "operands.tile_z"},
      {"/triggers/0/when/0/operands", JsonDocument::parse(R"({"tile_x":1})"),
       "tile_z"},
      {"/triggers/0/when/1/operands", JsonDocument::parse(R"({"flag":1})"),
       "unknown member 'flag'"},
      {"/triggers/0/when/0",
       JsonDocument::parse(
           R"({"condition":"flag-pair","not":false,"operands":{"flag":0,"test":"equal","other_flag":1024}})"),
       "operands.other_flag"},
      {"/triggers/0/when/0",
       JsonDocument::parse(
           R"({"condition":"actor-retention","not":true,"operands":{"actor":{"slot":32}}})"),
       "operands.actor.slot"},
  });
}

TEST_CASE("The gameplay JSON reader names the member at fault",
          "[content-tables][mpd][room-play]") {
  using content::JsonDocument;
  CheckReaderEdits({
      {"/sound_effects/0", JsonDocument::object(),
       "gameplay.sound_effects[0]: expected a sound sequence id"},
      {"/sound_effects/0", "sequence.sfx.room.unknown.sound-1",
       "gameplay.sound_effects[0]: missing sound sequence"},
      {"/sound_effects/0", "../sound", "invalid sound sequence id"},
      {"/doors/0/extra", 1, "gameplay.doors[0] has an unknown member 'extra'"},
      {"/doors/0/entry/drops_in", true,
       "gameplay.doors[0].entry.tile: a drop in lands on layer 0, not 2"},
      {"/doors/0/entry/tile/layer", 7,
       "gameplay.doors[0].entry.tile.layer must be a whole number from 0 to 6"},
      {"/doors/0/entry/surface", 2,
       "gameplay.doors[0].entry has an unknown member 'surface'"},
      {"/doors/0/target", "room.untitled-999", "gameplay.doors[0].target"},
      {"/environment/sky/zenith", "red",
       "gameplay.environment.sky.zenith must be a colour #rrggbb"},
      {"/environment/weather/kind", "hail",
       "gameplay.environment.weather.kind must be one of"},
      {"/environment/workshop", 7, "environment: workshop 7 is not 0 to 6"},
      {"/containers/0/required_item", 0,
       "containers record 0: key and sigil locks, and only they, name a "
       "required item"},
      {"/triggers/0/run/door_script", 0,
       "triggers record 0: door event selects empty door script 0"},
      {"/triggers/0/when/0/operands", JsonDocument::parse("[3]"),
       "gameplay.triggers[0].when[0].operands: condition type 1 takes 2 "
       "operands, not 1"},
      {"/entry_script/instructions/1/op", "wait_forever",
       "'wait_forever' is not an operation"},
      {"/placements/0/disposition", "angry",
       "gameplay.placements[0].disposition must be one of"},
      {"/placements/0/enemy", nullptr,
       "gameplay.placements[0].template: the untemplated enemy has no "
       "template"},
      {"/placements/0/enemy", 1,
       "gameplay.placements[0].enemy must be a string"},
      {"/placements/0/enemy", "",
       "gameplay.placements[0].enemy: name an enemy definition, or null for "
       "the untemplated enemy"},
      {"/placements/0/enemy", "Bad Id",
       "gameplay: placements record 0: 'Bad Id' is not a content id"},
      {"/placements/0/template", "enemy-import.map.zone010.1",
       "gameplay.placements[0].template: 'enemy-import.map.zone010.1' is no "
       "enemy-imports row of the room's zone"},
      {"/placements/0/template", nullptr,
       "gameplay.placements[0].template must be a enemy-template id or a "
       "whole number from 0 to 255"},
      {"/placements/0/slot", 1,
       "placements record 0: actor slot 1 is not 0 or 2 to 9"},
      {"/placements/0/tile/layer", 2,
       "gameplay.placements[0].tile.layer must be a whole number from 0 to 1"},
      {"/placements/0/drops_in", false,
       "gameplay.placements[0] has an unknown member 'drops_in'"},
      {"/placements/0/palette_set", 2,
       "gameplay.placements[0].palette_set must be a whole number from 0 to 1"},
      {"/placements/0/combat_pose", "crouching",
       "gameplay.placements[0].combat_pose must be one of idle, ready, "
       "alternate-ready"},
      {"/placements/0/combat_pose", 1, "gameplay.placements[0].combat_pose"},
      {"/placements/0/ai/decision", "chase",
       "gameplay.placements[0].ai.decision must be one of"},
      {"/placements/0/ai/follows_group", 16,
       "gameplay.placements[0].ai.follows_group must be a whole number from 0 "
       "to 15"},
      {"/placements/0/ai/wander", "stand",
       "gameplay.placements[0].ai.wander must be \"roam\" or an object with "
       "center and radius"},
      {"/placements/0/ai/wander/radius", 63,
       "gameplay.placements[0].ai.wander.radius must be a whole number from 0 "
       "to 62"},
      {"/placements/0/ai/template_override/flee_rule", "always",
       "gameplay.placements[0].ai.template_override.flee_rule must be one of"},
      {"/placements/0/ai/patrol_turn_back_one_in", 100,
       "gameplay.placements[0].ai.patrol_turn_back_one_in must be 512 or 128"},
      {"/tiled_background", "background.unknown",
       "gameplay.tiled_background: unknown background id "
       "\"background.unknown\""},
      {"/tiled_background",
       JsonDocument::parse(R"({"far_lba": 4660, "far_bytes": 2048})"),
       "gameplay.tiled_background must be a background id or null"},
      {"/loot/weapon/blade/category", "rapier",
       "gameplay.loot.weapon.blade.category must be one of none, dagger"},
      {"/loot/weapon/blade/category", 1,
       "gameplay.loot.weapon.blade.category must be one of"},
      {"/loot/shield/classes", JsonDocument::parse(R"({"human": 0})"),
       "gameplay.loot.shield.classes.beast is missing"},
      {"/loot/items/0/difficulties", JsonDocument::parse(R"(["hard"])"),
       "gameplay.loot.items[0].difficulties[0] is not a known flag"},
      {"/loot/items/0/difficulties", JsonDocument::array(),
       "loot item 0: difficulty flags 0 are not 1 (difficulty 0), 2 (normal) "
       "or 3 (both)"},
      {"/loot/weapon/name", "A name longer than its slot",
       "bytes with its E7; a name holds 24"},
  });
}

TEST_CASE("The gameplay JSON reader names the object member at fault",
          "[content-tables][mpd][room-play]") {
  CheckReaderEdits({
      {"/placements/1/tile/layer", 2,
       "gameplay.placements[1].tile.layer must be a whole number from 0 to 1"},
      {"/placements/1/raised_tiles", 16,
       "gameplay.placements[1].raised_tiles must be a whole number from 0 to "
       "15"},
      {"/placements/1/gimmick", 2, "gameplay.placements[1].gimmick"},
      {"/placements/1/gimmick", "crate",
       "gameplay.placements[1].gimmick must be one of rolling, breakable"},
      {"/placements/1/gimmick", "sliding",
       "gameplay.placements[1].durability: only a breakable gimmick has "
       "durability"},
      {"/placements/1/durability", 0,
       "placements record 1: durability 0 is outside 1 to 15"},
      {"/placements/1/model", 2,
       "gameplay.placements[1] has an unknown member 'model'"},
  });
}

TEST_CASE("Gameplay records past the MPD fields validate but do not encode",
          "[content-tables][mpd][room-play]") {
  const content::RoomReferences references = SampleReferences();
  content::RoomGameplay records = BoundGameplay();
  records.triggers.resize(17, records.triggers.at(1));
  REQUIRE(content::ValidateRoomGameplay(records).has_value());
  const auto json = Required(content::RoomGameplayJson(records, references));
  CHECK(Required(ReadGameplay(Reparsed(json), references)) == records);
  CHECK(EncodeError(records) ==
        "triggers: 17 records do not fit the 16-entry table");
}

TEST_CASE("Gameplay validation refuses what the runtime does not hold",
          "[content-tables][mpd][room-play]") {
  content::RoomGameplay records = SampleGameplay();
  records.doors.at(0).tile_x = 40;
  constexpr std::string_view kDoor =
      "doors record 0: tile x 40 is outside 0 to 31";
  CHECK(ErrorOf(content::ValidateRoomGameplay(records)) == kDoor);
  CHECK(EncodeError(records) == kDoor);
  const content::RoomReferences references = SampleReferences();
  content::JsonDocument json =
      Required(content::RoomGameplayJson(BoundGameplay(), references));
  json["doors"][0]["tile"]["x"] = 40;
  const auto read = ReadGameplay(json, references);
  REQUIRE_FALSE(read.has_value());
  CHECK_THAT(read.error(), ContainsSubstring(std::string(kDoor)));

  // The placement AI holds only what its JSON form names.
  const auto enemy_error = [](const auto& edit) {
    content::RoomGameplay placed = SampleGameplay();
    edit(std::get<content::RoomEnemyPlacement>(placed.placements.at(0)).ai);
    return ErrorOf(content::ValidateRoomGameplay(placed));
  };
  CHECK(enemy_error([](content::RoomEnemyAi& ai) {
          ai.linked_group = content::kRoomNoLinkedGroup + 1;
        }) == "placements record 0: linked group 17 is not 0 to 16");
  CHECK(enemy_error([](content::RoomEnemyAi& ai) {
          ai.wander_radius = content::kRoomWanderRoams;
          ai.wander_x = 1;
        }) == "placements record 0: a roaming wander has no centre");
  CHECK_THAT(enemy_error([](content::RoomEnemyAi& ai) {
               ai.settings_override = content::kRoomSettingsOverrideMask + 1;
             }),
             ContainsSubstring("template override"));
}

TEST_CASE("Gameplay decoding and import refusals name the section",
          "[content-tables][mpd][room-play]") {
  content::MpdFile file = Encoded(SampleGameplay(), nullptr);
  auto& doors = RoomSection(file, content::MpdRoomSection::kDoors);
  doors.pop_back();
  CHECK(DecodeError(file) == "doors: 11 bytes are not whole 12-byte records");

  content::RoomGameplayImport import;
  const content::RoomGameplaySectionImport same{
      .section = content::RoomGameplaySection::kDoors,
      .bytes = kDoorBytes,
      .patches = {}};
  import.sections = {same, same};
  content::MpdFile out;
  CHECK(ErrorOf(content::EncodeRoomGameplay(SampleGameplay(), &import, out,
                                            SampleTable(), SoundReader())) ==
        "import section 1 is out of order or repeated");
  import.sections = {{.section = content::RoomGameplaySection::kDoors,
                      .bytes = kDoorBytes,
                      .patches = {{.offset = kDoorBytes, .bits = 1}}}};
  CHECK(ErrorOf(content::EncodeRoomGameplay(SampleGameplay(), &import, out,
                                            SampleTable(), SoundReader())) ==
        "doors: an import patch at 12 is past its 12 bytes");

  content::RoomGameplay records = SampleGameplay();
  records.containers.at(0).required_item = 0;
  CHECK(ErrorOf(content::ValidateRoomGameplay(records)) ==
        "containers record 0: key and sigil locks, and only they, name a "
        "required item");
}

TEST_CASE("Loot keeps the bytes staging overwrites as import provenance",
          "[content-tables][mpd][room-play]") {
  // Loot offsets: the weapon blade's assembled weapon, the first item's
  // flags, the shield's index and the second armour slot's limb.
  constexpr std::size_t kBladeAssembled = 4 + 42;
  constexpr std::size_t kItemFlags = 0x214 + 2;
  constexpr std::size_t kShieldIndex = 0xF0 + 4 + 39;
  constexpr std::size_t kArmorLimb = 0x170 + 0x2C + 4 + 38;
  content::MpdFile file = Encoded(SampleGameplay(), nullptr);
  file.loot.at(kBladeAssembled) = std::byte{3};
  file.loot.at(kItemFlags) |= std::byte{0xFC};
  const auto decoded = Required(Decode(file));
  CHECK(decoded.records == SampleGameplay());
  CHECK(content::EncodeMpdFile(Encoded(decoded.records, &decoded.import)) ==
        content::EncodeMpdFile(file));

  // Flag bits only past the difficulties the game sets leave the slot empty.
  file.loot.at(kItemFlags) = std::byte{4};
  const auto empty = Required(Decode(file));
  content::RoomLoot no_items = SampleLoot();
  no_items.items.clear();
  CHECK(empty.records.loot == no_items);
  CHECK(content::EncodeMpdFile(Encoded(empty.records, &empty.import)) ==
        content::EncodeMpdFile(file));

  // Staging keeps a shield's index and a worn piece's limb, which the form
  // leaves out.
  content::MpdFile kept = Encoded(SampleGameplay(), nullptr);
  kept.loot.at(kShieldIndex) = std::byte{2};
  CHECK(DecodeError(kept) ==
        "loot shield: the index byte 2 is not 0, which the room form cannot "
        "hold");
  kept = Encoded(SampleGameplay(), nullptr);
  kept.loot.at(kArmorLimb) = std::byte{1};
  CHECK(DecodeError(kept) ==
        "loot armor 1: the limb byte 1 is not 0, which the room form cannot "
        "hold");
}

TEST_CASE("Loot validation refuses values its names and difficulties miss",
          "[content-tables][mpd][room-play]") {
  const auto error = [](const content::RoomLoot& loot) {
    content::RoomGameplay records = SampleGameplay();
    records.loot = loot;
    return ErrorOf(content::ValidateRoomGameplay(records));
  };
  content::RoomLoot loot = SampleLoot();
  content::RoomLootWeapon weapon =
      loot.weapon.value_or(content::RoomLootWeapon{});
  weapon.blade.category = 99;
  loot.weapon = weapon;
  CHECK(error(loot) == "loot weapon: category 99 has no name");
  // The name lacks its end mark.
  weapon = SampleLoot().weapon.value_or(content::RoomLootWeapon{});
  weapon.name = {0x0B, 0x24, 0x37};
  loot.weapon = weapon;
  CHECK_THAT(error(loot), ContainsSubstring("loot weapon name"));
  loot = SampleLoot();
  loot.items = {content::RoomLootItem{
      .item = kKeyItem, .difficulty_flags = 4, .count = 1}};
  CHECK(error(loot) ==
        "loot item 0: difficulty flags 4 are not 1 (difficulty 0), 2 (normal) "
        "or 3 (both)");
}

TEST_CASE("A tiled background maps between its layout id and its FAR file",
          "[content-tables][mpd][room-play]") {
  const content::MpdFile file = Encoded(SampleGameplay(), nullptr);
  const auto section =
      content::MpdSection(file, content::MpdRoomSection::kTiledBackground);
  REQUIRE(section.size() == 0x8C);
  // The layout's FAR file goes in at 0x84: its sector, then its size.
  CHECK(std::vector(section.begin() + 0x84, section.end()) ==
        Bytes({0x34, 0x12, 0, 0, 0, 0x08, 0, 0}));

  const auto unbound = content::DecodeRoomGameplay(file);
  REQUIRE_FALSE(unbound.has_value());
  CHECK(unbound.error() ==
        "tiled_background: no converted layout is the FAR file at sector 4660 "
        "(2048 bytes); run VS.Extract backgrounds");

  content::RoomGameplay records = SampleGameplay();
  records.tiled_background =
      content::RoomTiledBackground{.id = "background.other"};
  CHECK(EncodeError(records) ==
        "tiled_background: background background.other is no converted FAR "
        "file");
  records.tiled_background = content::RoomTiledBackground{.id = "Not An Id"};
  CHECK(ErrorOf(content::ValidateRoomGameplay(records)) ==
        "tiled_background: 'Not An Id' is not a content id");
}
