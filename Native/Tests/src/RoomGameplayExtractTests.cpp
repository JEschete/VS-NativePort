#include <array>
#include <cctype>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/JsonText.hpp"
#include "Content/MpdFile.hpp"
#include "Content/RoomGameplay.hpp"
#include "Content/RoomReferences.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/MpdRooms.hpp"

// The gameplay family over the extracted rooms (#198): exact rebuilds,
// canonical encodings and the JSON form, with the corpus counts.
namespace {

namespace fs = std::filesystem;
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
// The bytes each section's import patches, in RoomGameplaySection order.
constexpr SectionCounts kPatchedBytes{
    0, 41, 0, 597, 0, 85, 0, 0, 127, 14, 1120,
};

// One CSV row split at commas; the catalogs read here quote nothing in the
// columns they use.
std::vector<std::string> Cells(const std::string& line) {
  std::vector<std::string> cells;
  std::size_t start = 0;
  while (true) {
    const std::size_t comma = line.find(',', start);
    cells.push_back(line.substr(start, comma - start));
    if (comma == std::string::npos) break;
    start = comma + 1;
  }
  return cells;
}

std::int64_t Number(std::string_view text) {
  std::int64_t value = -1;
  std::from_chars(text.data(), text.data() + text.size(), value);
  return value;
}

// "zone.map.zone009" -> 9.
std::int64_t ZoneNumber(std::string_view id) {
  return Number(id.substr(id.rfind("zone") + 4));
}

std::vector<std::vector<std::string>> Catalog(const fs::path& catalogs,
                                              std::string_view name) {
  std::ifstream file(catalogs / name);
  std::vector<std::vector<std::string>> rows;
  std::string line;
  std::getline(file, line);
  while (std::getline(file, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (!line.empty()) rows.push_back(Cells(line));
  }
  return rows;
}

// NOLINTNEXTLINE(bugprone-exception-escape): std::map's noexcept move.
struct Catalogs {
  // room.map.mapNNN -> zone number.
  std::map<std::string, std::int64_t> zone_of_room;
  std::vector<std::vector<std::string>> rooms;
  std::vector<std::vector<std::string>> enemies;
  std::vector<std::vector<std::string>> items;
};

const Catalogs& ReadCatalogs() {
  static const Catalogs catalogs = [] {
    Catalogs read;
    const auto models = VS::test_support::ExtractedModels();
    if (!models) return read;
    const fs::path root = models->parent_path().parent_path() / "catalogs";
    read.rooms = Catalog(root, "world/zone-rooms.csv");
    read.enemies = Catalog(root, "enemies/zone-enemies.csv");
    read.items = Catalog(root, "items/items.csv");
    for (const auto& row : read.rooms) {
      read.zone_of_room[row.at(3)] = ZoneNumber(row.at(0));
    }
    return read;
  }();
  return catalogs;
}

// The references a room's JSON form names: rooms, items and the enemy
// templates of the room's zone.
content::RoomReferences ReferencesFor(std::string_view room_name) {
  const Catalogs& catalogs = ReadCatalogs();
  content::RoomReferences references;
  for (const auto& row : catalogs.rooms) {
    const std::int64_t key =
        (ZoneNumber(row.at(0)) << kZoneShift) | Number(row.at(2));
    REQUIRE(references.Add("zone-room", key, row.at(3)).has_value());
  }
  for (const auto& row : catalogs.items) {
    REQUIRE(references.Add("item", Number(row.at(1)), row.at(0)).has_value());
  }
  for (const auto& [key, id] : ExtractedBackgroundIds()) {
    REQUIRE(
        references.Add(content::kRoomBackgroundDomain, key, id).has_value());
  }
  std::string room_id = "room.map." + std::string(room_name);
  for (char& each : room_id) each = static_cast<char>(std::tolower(each));
  const auto zone = catalogs.zone_of_room.find(room_id);
  if (zone == catalogs.zone_of_room.end()) return references;
  for (const auto& row : catalogs.enemies) {
    if (ZoneNumber(row.at(2)) == zone->second) {
      REQUIRE(
          references.Add("enemy", Number(row.at(3)), row.at(0)).has_value());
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
  INFO(ErrorOf(content::EncodeRoomGameplay(decoded.records, &decoded.import,
                                           exact, ExtractedBackgroundIds())));
  CHECK(content::EncodeMpdFile(exact) == room.bytes);

  content::MpdFile canonical = room.file;
  REQUIRE(content::EncodeRoomGameplay(decoded.records, nullptr, canonical,
                                      ExtractedBackgroundIds())
              .has_value());
  const auto again =
      content::DecodeRoomGameplay(canonical, ExtractedBackgroundIds());
  if (!again) {
    FAIL_CHECK("canonical: " << again.error());
    return;
  }
  CHECK(again->records == decoded.records);
  CHECK(again->import.sections.empty());
}

// The JSON form of the records and of the import read back to the same.
void CheckJson(const ExtractedRoom& room,
               const content::RoomGameplayDecoded& decoded) {
  const content::RoomReferences references = ReferencesFor(room.name);
  const auto json = content::RoomGameplayJson(decoded.records, references);
  if (!json) {
    FAIL_CHECK("json: " << json.error());
    return;
  }
  const auto read =
      content::RoomGameplayOf(Reparsed(*json), references, "gameplay");
  if (!read) {
    FAIL_CHECK("read: " << read.error());
    return;
  }
  CHECK(*read == decoded.records);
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
