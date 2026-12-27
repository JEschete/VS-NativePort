#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/JsonText.hpp"
#include "Content/MpdFile.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/RoomGameplay.hpp"
#include "Content/RoomReferences.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/MpdRooms.hpp"

// The gameplay family over the extracted rooms (#198): exact rebuilds,
// canonical encodings and the JSON form, with the corpus counts.
namespace {

namespace content = VS::Content;
using VS::test_support::ErrorOf;
using VS::test_support::ExtractedBackgroundIds;
using VS::test_support::ExtractedRoom;
using VS::test_support::ExtractedRooms;
using VS::test_support::Reparsed;

constexpr unsigned kZoneShift = 16;

// The disc's counts (#198 corpus survey).
constexpr std::size_t kRooms = 512;
constexpr std::size_t kDoors = 1001;
constexpr std::size_t kEnvironments = 421;
constexpr std::size_t kMinimapSections = 367;
constexpr std::size_t kTiledBackgrounds = 6;
constexpr std::size_t kContainers = 65;
constexpr std::size_t kSoundSections = 89;
constexpr std::size_t kTriggerRecords = 576;
constexpr std::size_t kEntryScripts = 389;
constexpr std::size_t kDoorScriptSections = 201;
// Door scripts by selector; some selectors share one script's offset.
constexpr std::size_t kDoorScripts = 317;
constexpr std::size_t kEnemies = 694;
constexpr std::size_t kObjects = 324;
constexpr std::size_t kLootSections = 144;
using SectionCounts = std::array<std::size_t, content::kRoomGameplaySections>;
// The bytes each section's import patches, in RoomGameplaySection order. Loot
// includes the unread difficulty bits 2-7 of the eight item slots flagged 255;
// placements include each enemy's override bits set without the override flag.
// The entry and door scripts patch what the typed event programs do not hold
// (EventScriptImport): reserved bits, ignored text bits, gaps and padding.
constexpr SectionCounts kPatchedBytes{
    0, 41, 0, 597, 0, 85, 0, 724, 801, 708, 1128,
};

std::int64_t Number(std::string_view text) {
  std::int64_t value = -1;
  std::from_chars(text.data(), text.data() + text.size(), value);
  return value;
}

// NOLINTNEXTLINE(bugprone-exception-escape): std::map's noexcept move.
struct Catalogs {
  // room id -> zone number.
  std::map<std::string, std::int64_t> zone_of_room;
  // zone id -> zone number.
  std::map<std::string, std::int64_t, std::less<>> zone_numbers;
  std::vector<std::vector<std::string>> rooms;
  std::vector<content::RoomEnemyImport> enemy_imports;
  std::vector<std::vector<std::string>> items;
};

const Catalogs& ReadCatalogs() {
  static const Catalogs catalogs = [] {
    Catalogs read;
    using VS::test_support::ExtractedCatalogRows;
    read.rooms = ExtractedCatalogRows("world/zone-rooms.csv");
    // id, enemy, source, source_sha256, zone_index, template_index, ...
    for (const auto& row : ExtractedCatalogRows("enemies/enemy-imports.csv")) {
      read.enemy_imports.push_back(
          {.id = row.at(0),
           .enemy = row.at(1),
           .zone = static_cast<std::uint32_t>(Number(row.at(4))),
           .slot = static_cast<std::uint32_t>(Number(row.at(5)))});
    }
    read.items = ExtractedCatalogRows("items/items.csv");
    read.zone_numbers = VS::test_support::ExtractedZoneNumbers();
    for (const auto& row : read.rooms) {
      read.zone_of_room[row.at(3)] = read.zone_numbers.at(row.at(0));
    }
    return read;
  }();
  return catalogs;
}

// The references a room's JSON form names: rooms, items and the enemy
// templates of the room's zone, by the enemy-imports rows importing them.
content::RoomReferences ReferencesFor(std::string_view room_name) {
  const Catalogs& catalogs = ReadCatalogs();
  content::RoomReferences references;
  for (const auto& row : catalogs.rooms) {
    const std::int64_t key =
        (catalogs.zone_numbers.at(row.at(0)) << kZoneShift) | Number(row.at(2));
    REQUIRE(references.Add("zone-room", key, row.at(3)).has_value());
  }
  for (const auto& row : catalogs.items) {
    REQUIRE(references.Add("item", Number(row.at(1)), row.at(0)).has_value());
  }
  for (const auto& [key, id] : ExtractedBackgroundIds()) {
    REQUIRE(
        references.Add(content::kRoomBackgroundDomain, key, id).has_value());
  }
  const auto zone =
      catalogs.zone_of_room.find(VS::test_support::ExtractedRoomId(room_name));
  if (zone == catalogs.zone_of_room.end()) return references;
  for (const content::RoomEnemyImport& import : catalogs.enemy_imports) {
    if (import.zone == zone->second) {
      REQUIRE(
          references
              .Add(content::kRoomEnemyTemplateDomain, import.slot, import.id)
              .has_value());
    }
  }
  return references;
}

struct Counts {
  std::size_t rooms = 0;
  std::size_t doors = 0;
  std::size_t environments = 0;
  std::size_t minimaps = 0;
  std::size_t backgrounds = 0;
  std::size_t containers = 0;
  std::size_t sound_sections = 0;
  std::size_t trigger_records = 0;
  std::size_t entry_scripts = 0;
  std::size_t door_script_sections = 0;
  std::size_t door_scripts = 0;
  std::size_t enemies = 0;
  std::size_t objects = 0;
  std::size_t loot = 0;
  std::array<std::size_t, content::kRoomGameplaySections> patched_bytes{};
};

void Count(const content::RoomGameplayDecoded& decoded, Counts& counts) {
  const content::RoomGameplay& records = decoded.records;
  ++counts.rooms;
  counts.doors += records.doors.size();
  counts.environments += records.environment ? 1 : 0;
  counts.minimaps += records.minimap.empty() ? 0 : 1;
  counts.backgrounds += records.tiled_background ? 1 : 0;
  counts.containers += records.containers.size();
  counts.sound_sections += records.sound_effects.empty() ? 0 : 1;
  CHECK(decoded.sound_files.size() == 2 * records.sound_effects.size());
  counts.trigger_records += records.triggers.size();
  counts.entry_scripts += records.entry_script ? 1 : 0;
  counts.door_script_sections += records.door_scripts.empty() ? 0 : 1;
  for (const auto& script : records.door_scripts) {
    counts.door_scripts += script ? 1 : 0;
  }
  for (const auto& placement : records.placements) {
    ++(std::holds_alternative<content::RoomEnemyPlacement>(placement)
           ? counts.enemies
           : counts.objects);
  }
  counts.loot += records.loot ? 1 : 0;
  for (const auto& section : decoded.import.sections) {
    counts.patched_bytes.at(static_cast<std::size_t>(section.section)) +=
        section.patches.size();
  }
}

// The exact rebuild with the import and the canonical one without it.
void CheckRebuilds(const ExtractedRoom& room,
                   const content::RoomGameplayDecoded& decoded) {
  content::MpdFile exact = room.file;
  const auto read = content::FileListReader(decoded.sound_files);
  const auto rebuilt = content::EncodeRoomGameplay(
      decoded.records, &decoded.import, exact, ExtractedBackgroundIds(), read);
  INFO(ErrorOf(rebuilt));
  REQUIRE(rebuilt.has_value());
  CHECK(content::EncodeMpdFile(exact) == room.bytes);

  content::MpdFile canonical = room.file;
  REQUIRE(content::EncodeRoomGameplay(decoded.records, nullptr, canonical,
                                      ExtractedBackgroundIds(), read)
              .has_value());
  const auto again =
      content::DecodeRoomGameplay(canonical, ExtractedBackgroundIds());
  if (!again) {
    FAIL_CHECK("canonical: " << again.error());
    return;
  }
  CHECK(again->records == decoded.records);
  CHECK(again->sound_files == decoded.sound_files);
  CHECK(again->import.sections.empty());
}

// The JSON form of the records, with each templated enemy bound to the
// definition its zone template imports as the converter writes it, and of the
// import, read back to the same.
void CheckJson(const ExtractedRoom& room,
               const content::RoomGameplayDecoded& decoded) {
  const content::RoomReferences references = ReferencesFor(room.name);
  content::RoomDefinition bound;
  bound.gameplay = decoded.records;
  const auto enemies =
      content::BindRoomEnemies(bound, references, ReadCatalogs().enemy_imports);
  if (!enemies) {
    FAIL_CHECK("bind: " << enemies.error());
    return;
  }
  const auto json = content::RoomGameplayJson(bound.gameplay, references);
  if (!json) {
    FAIL_CHECK("json: " << json.error());
    return;
  }
  const auto read =
      content::RoomGameplayOf(Reparsed(*json), references, "gameplay",
                              content::FileListReader(decoded.sound_files));
  if (!read) {
    FAIL_CHECK("read: " << read.error());
    return;
  }
  CHECK(*read == bound.gameplay);
  for (std::size_t i = 0; i < bound.gameplay.sound_effects.size(); ++i) {
    CHECK(*read->sound_effects.at(i).sequence ==
          *bound.gameplay.sound_effects.at(i).sequence);
  }
  const auto import = content::RoomGameplayImportOf(
      Reparsed(content::RoomGameplayImportJson(decoded.import)), "gameplay");
  INFO(ErrorOf(import));
  REQUIRE(import.has_value());
  CHECK(*import == decoded.import);
}

void CheckRoom(const ExtractedRoom& room, Counts& counts) {
  CAPTURE(room.name);
  const auto decoded =
      content::DecodeRoomGameplay(room.file, ExtractedBackgroundIds());
  if (!decoded) {
    FAIL_CHECK(decoded.error());
    return;
  }
  Count(*decoded, counts);
  CheckRebuilds(room, *decoded);
  CheckJson(room, *decoded);
}

// A corpus count and the value measured on the disc.
struct ExpectedCount {
  std::string_view name;
  std::size_t Counts::* field;
  std::size_t expected;
};

constexpr std::array<ExpectedCount, 14> kExpectedCounts{{
    {"rooms", &Counts::rooms, kRooms},
    {"doors", &Counts::doors, kDoors},
    {"environments", &Counts::environments, kEnvironments},
    {"minimaps", &Counts::minimaps, kMinimapSections},
    {"backgrounds", &Counts::backgrounds, kTiledBackgrounds},
    {"containers", &Counts::containers, kContainers},
    {"sound_sections", &Counts::sound_sections, kSoundSections},
    {"trigger_records", &Counts::trigger_records, kTriggerRecords},
    {"entry_scripts", &Counts::entry_scripts, kEntryScripts},
    {"door_script_sections", &Counts::door_script_sections,
     kDoorScriptSections},
    {"door_scripts", &Counts::door_scripts, kDoorScripts},
    {"enemies", &Counts::enemies, kEnemies},
    {"objects", &Counts::objects, kObjects},
    {"loot", &Counts::loot, kLootSections},
}};

}  // namespace

TEST_CASE("Extracted rooms decode their gameplay records and rebuild",
          "[content-tables][mpd][room-play][extract]") {
  if (ExtractedRooms().empty()) SKIP("Extracted Native/data is unavailable");
  Counts counts;
  for (const ExtractedRoom& room : ExtractedRooms()) CheckRoom(room, counts);
  for (const ExpectedCount& count : kExpectedCounts) {
    CAPTURE(count.name);
    CHECK(counts.*count.field == count.expected);
  }
  CHECK(counts.patched_bytes == kPatchedBytes);
}
