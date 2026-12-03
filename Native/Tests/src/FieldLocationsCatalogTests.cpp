#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/DataStore.hpp"
#include "Content/FieldLocationCatalog.hpp"
#include "Content/ZoneTables.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/FieldLocationsConversion.hpp"
#include "Field/LocationCatalogLive.hpp"
#include "Field/MapLive.hpp"
#include "Save/NativeFilePresentation.hpp"
#include "State/Progress.hpp"
#include "TestSupport/FieldLocationsRoot.hpp"
#include "TestSupport/ScratchDataRoot.hpp"

namespace {
namespace content = VS::Content;
namespace extract = VS::Extract;
namespace support = VS::test_support;

constexpr std::uint8_t kDebugZone = 0;
constexpr std::uint8_t kTruncatedSlot = 250;
constexpr std::uint32_t kCountedWord = 0x3;
// The original game's location table and countable set.
constexpr std::size_t kOriginalLocations = 421;
constexpr std::size_t kOriginalUnresolved = 91;
constexpr std::uint32_t kOriginalCountable = 361;
constexpr std::uint32_t kOriginalHalfVisited = 180;

std::string ReadText(const std::filesystem::path& file) {
  std::ifstream stream(file, std::ios::binary);
  REQUIRE(stream.good());
  return {std::istreambuf_iterator<char>(stream), {}};
}

std::string Replaced(std::string text, std::string_view from,
                     std::string_view to) {
  const auto at = text.find(from);
  REQUIRE(at != std::string::npos);
  text.replace(at, from.size(), to);
  return text;
}

// The zone tables of the sample locations: zone 9 slots 0 and 1, zone 12 slot
// 0.
support::FieldLocationTables SampleTables() {
  return support::FieldLocationTablesFor(support::SampleFieldLocations());
}

// An original-shaped source: locations 0 and 1 lead to zone 9 slots 0 and 1
// and count, location 2 leads to zone 12 slot 0, location 3 to a debug slot
// the zone tables do not hold, and the rest to zone 0 slot 0.
extract::FieldLocationsSource Original() {
  extract::FieldLocationsSource source;
  source.destinations[0] = {.zone = 9, .room = 0};
  source.destinations[1] = {.zone = 9, .room = 1};
  source.destinations[2] = {.zone = 12, .room = 0};
  source.destinations[3] = {.zone = kDebugZone, .room = kTruncatedSlot};
  source.countable_room_words[0] = kCountedWord;
  return source;
}

std::expected<extract::ImportedFieldLocations, std::string> Import(
    const extract::FieldLocationsSource& source) {
  const auto tables = SampleTables();
  return extract::DecodeFieldLocations(
      extract::ReconstructFieldLocationsSource(source),
      extract::ReconstructCountableRoomsSource(source), tables.zones,
      tables.rooms);
}

// The error the edited tables give; empty when they parse.
std::string Refusal(const support::FieldLocationTables& tables) {
  const auto parsed = content::ParseFieldLocationCatalog(tables.Texts());
  return parsed ? std::string{} : parsed.error();
}

std::string Padded(std::size_t offset,
                   const std::vector<std::byte>& records) {
  std::string bytes(offset, '\0');
  for (const auto byte : records) bytes += static_cast<char>(byte);
  return bytes;
}

// The disc files the converter reads and the zone tables it names rooms by.
void Source(const support::ScratchDataRoot& root, std::string_view prefix) {
  const auto source = Original();
  const std::string base(prefix);
  const auto locations =
      Padded(extract::kFieldLocationsSourceOffset,
             extract::ReconstructFieldLocationsSource(source));
  const auto rooms =
      Padded(extract::kCountableRoomsSourceOffset,
             extract::ReconstructCountableRoomsSource(source));
  root.Write(base + "/disc/SLUS_010.40", locations);
  root.Write(base + "/disc/BATTLE/BATTLE.PRG", rooms);
  root.Write(base + "/files.tsv",
             "lba\tsize\tform\tpath\n24\t" + std::to_string(locations.size()) +
                 "\traw\tSLUS_010.40\n1000\t" + std::to_string(rooms.size()) +
                 "\traw\tBATTLE/BATTLE.PRG\n");
  support::WriteFieldLocationZones(root.Root() / base, SampleTables());
}

std::filesystem::path ConfiguredData() { return {"Native\\data"}; }

// `size` bytes at `offset` of the configured extracted disc file `path`;
// empty when the disc is not extracted.
std::vector<std::byte> ConfiguredBytes(std::string_view path,
                                       std::size_t offset, std::size_t size) {
  const auto file = ConfiguredData() / "disc" / std::filesystem::path(path);
  if (!std::filesystem::is_regular_file(file)) return {};
  const auto bytes = extract::ReadFileBytes(file);
  if (!bytes || bytes->size() < offset + size) {
    FAIL("configured " << path << " is shorter than its field table");
  }
  const auto section = std::span(*bytes).subspan(offset, size);
  return {section.begin(), section.end()};
}
}  // namespace

TEST_CASE(
    "Field locations source reloads offline and keeps unreachable pairs",
    "[field-locations]") {
  const auto source = Original();
  const auto locations = extract::ReconstructFieldLocationsSource(source);
  const auto rooms = extract::ReconstructCountableRoomsSource(source);
  REQUIRE(locations.size() == extract::kFieldLocationsSourceBytes);
  REQUIRE(rooms.size() == extract::kCountableRoomsSourceBytes);
  CHECK(extract::DecodeFieldLocationsSource(locations, rooms) == source);
  CHECK_FALSE(extract::DecodeFieldLocationsSource(
      std::span(locations).first(locations.size() - 1), rooms));
  CHECK_FALSE(extract::DecodeFieldLocationsSource(
      locations, std::span(rooms).first(rooms.size() - 1)));
  // The provenance keeps every pair, the unreachable ones included, and every
  // mask word.
  const auto text = extract::FormatFieldLocationsProvenance(
      source, {.locations = std::string(64, 'a'),
               .countable_rooms = std::string(64, 'b')});
  const auto restored =
      extract::ParseFieldLocationsProvenance(std::as_bytes(std::span(text)));
  REQUIRE(restored);
  if (!restored) return;
  CHECK(*restored == source);
  CHECK(extract::ReconstructFieldLocationsSource(*restored) == locations);
  CHECK(extract::ReconstructCountableRoomsSource(*restored) == rooms);
  const auto moved = Replaced(text, "\"byte_offset\": 260300",
                              "\"byte_offset\": 260302");
  CHECK_FALSE(
      extract::ParseFieldLocationsProvenance(std::as_bytes(std::span(moved))));

  const auto imported = Import(source);
  REQUIRE(imported);
  if (!imported) return;
  CHECK(imported->original == source);
  CHECK(imported->definitions.locations.size() == 3);
  REQUIRE(imported->unresolved.size() == content::kFieldLocationCount - 3);
  CHECK(imported->unresolved.front() == 3);
  // A counted location must lead to a room the zone tables hold.
  auto counted = source;
  counted.countable_room_words[0] |= 1U << 3U;
  const auto refused = Import(counted);
  REQUIRE_FALSE(refused);
  if (!refused) {
    CHECK(refused.error().contains(
        "field location 3 counts toward map completion, but zone 0 room "
        "slot 250 names no room"));
  }
}

TEST_CASE("Field locations import names each room and its table reads back",
          "[field-locations][content-tables]") {
  const auto imported = Import(Original());
  REQUIRE(imported);
  if (!imported) return;
  const auto& catalog = imported->definitions;
  REQUIRE(catalog.locations.size() == 3);
  CHECK(catalog.locations[0] ==
        content::FieldLocation{.id = "location.test.zone009-slot000",
                               .location = 0,
                               .zone = "zone.map.zone009",
                               .room = "room.test.zone009-slot000",
                               .zone_number = 9,
                               .room_slot = 0,
                               .counted = true});
  const auto* third = catalog.Find(2);
  REQUIRE(third != nullptr);
  CHECK((third->zone_number == 12 && !third->counted));
  CHECK(catalog.Find(3) == nullptr);
  CHECK(catalog.LocationOf(9, 1) == 1);
  CHECK_FALSE(catalog.LocationOf(kDebugZone, kTruncatedSlot));
  const auto countable = catalog.Countable();
  CHECK(countable.total == 2);
  CHECK(countable.bits[0] == kCountedWord);

  const auto text = content::FormatFieldLocations(catalog);
  CHECK(text.starts_with(
      "id,display_name,location,zone,room,map_completion\n"
      "location.test.zone009-slot000,Location 0 (zone 9 room 0),0,"
      "zone.map.zone009,room.test.zone009-slot000,counted\n"));
  CHECK(text.contains(",2,zone.map.zone012,room.test.zone012-slot000,"
                      "not-counted\n"));
  const auto tables = SampleTables();
  CHECK(text == tables.locations);
  const auto parsed = content::ParseFieldLocationCatalog(tables.Texts());
  REQUIRE(parsed);
  if (parsed) CHECK(*parsed == catalog);
}

TEST_CASE("Committed field locations schema matches the authoring contract",
          "[field-locations][content-tables]") {
  auto schema = ReadText(
      "Native\\Content\\schemas\\catalogs\\world\\field-locations.schema.json");
  std::erase(schema, '\r');
  CHECK(schema == content::FormatTableSchema(content::FieldLocationsSpec()));
}

TEST_CASE("Field locations tables refuse rows the field cannot reach",
          "[field-locations]") {
  const auto valid = SampleTables();
  CHECK(Refusal(valid).empty());
  const auto edited = [&valid](std::string support::FieldLocationTables::* table,
                               std::string_view from, std::string_view to) {
    auto tables = valid;
    tables.*table = Replaced(tables.*table, from, to);
    return Refusal(tables);
  };
  constexpr auto kLocations = &support::FieldLocationTables::locations;
  CHECK(edited(kLocations, "\nlocation.test.zone009-slot001,",
               "\nlocation.test.zone009-slot000,")
            .contains("repeats the key (id=location.test.zone009-slot000)"));
  CHECK(edited(kLocations, ",1,zone.map.zone009,", ",0,zone.map.zone009,")
            .contains("0 repeats the location of line 2"));
  CHECK_FALSE(
      edited(kLocations, ",2,zone.map.zone012,", ",512,zone.map.zone012,")
          .empty());
  CHECK(edited(kLocations, ",zone.map.zone012,room",
               ",zone.map.zone013,room")
            .contains("'zone.map.zone013' names no row of zones"));
  CHECK(edited(kLocations, ",zone.map.zone009,room.test.zone009-slot001",
               ",zone.map.zone012,room.test.zone009-slot001")
            .contains("room.test.zone009-slot001 is not in zone.map.zone012's "
                      "room table (zone-rooms)"));
  CHECK(edited(kLocations, ",room.test.zone009-slot001,",
               ",room.test.zone009-slot000,")
            .contains("room.test.zone009-slot000 is already the room of line "
                      "2"));
  CHECK_FALSE(edited(kLocations, ",not-counted\n", ",sometimes\n").empty());
  // A zone id must carry the zone number the save and the room loader keep.
  auto unnumbered = valid;
  for (auto* text : {&unnumbered.locations, &unnumbered.zones,
                     &unnumbered.rooms}) {
    std::string& table = *text;
    for (auto at = table.find("zone.map.zone012"); at != std::string::npos;
         at = table.find("zone.map.zone012")) {
      table.replace(at, std::string_view("zone.map.zone012").size(),
                    "zone.map.cellar");
    }
  }
  CHECK(Refusal(unnumbered).contains("zone.map.cellar has no zone number"));
}

TEST_CASE(
    "Field locations converter preserves ownership edits and is stable on "
    "a second run",
    "[field-locations]") {
  support::ScratchDataRoot root("test-field-locations-convert");
  Source(root, "source");
  const auto data = root.Root() / "source";
  const auto first = extract::ConvertDiscFieldLocations(data, false);
  REQUIRE(first);
  if (first) CHECK(first->converted == 1);
  const auto csv = data / content::kFieldLocationsPath;
  const auto schema = data / "catalogs/world/field-locations.schema.json";
  const auto text = ReadText(csv);
  CHECK(text == SampleTables().locations);
  CHECK(std::filesystem::is_regular_file(data /
                                         extract::kFieldLocationsImportPath));
  const auto stamp = std::filesystem::last_write_time(csv);
  std::filesystem::remove(schema);
  REQUIRE(extract::ConvertDiscFieldLocations(data, false));
  CHECK(ReadText(csv) == text);
  CHECK(std::filesystem::last_write_time(csv) == stamp);
  CHECK(std::filesystem::is_regular_file(schema));
  const auto repeat = extract::ConvertDiscFieldLocations(data, false);
  REQUIRE(repeat);
  if (repeat) CHECK(repeat->unchanged == 1);
  REQUIRE(content::DataStore::Open(data));
  const auto* store = content::DataStore::Get();
  REQUIRE(store != nullptr);
  const auto* catalog = store->FieldLocations();
  REQUIRE(catalog != nullptr);
  CHECK(catalog->Countable().total == 2);

  // An authored edit survives a rerun and reaches the loaded catalog.
  const auto authored = Replaced(text, "room.test.zone009-slot001,counted",
                                 "room.test.zone009-slot001,not-counted");
  root.Write("source/" + std::string(content::kFieldLocationsPath), authored);
  REQUIRE(extract::ConvertDiscFieldLocations(data, false));
  CHECK(ReadText(csv) == authored);
  REQUIRE(content::DataStore::Open(data));
  const auto* reopened = content::DataStore::Get();
  REQUIRE(reopened != nullptr);
  const auto* edited = reopened->FieldLocations();
  REQUIRE(edited != nullptr);
  CHECK(edited->Countable().total == 1);

  Source(root, "foreign");
  root.Write("foreign/" + std::string(content::kFieldLocationsPath),
             "not owned");
  CHECK_FALSE(
      extract::ConvertDiscFieldLocations(root.Root() / "foreign", true));
}

TEST_CASE(
    "Field locations converter refuses stale sources without replacing "
    "authored data",
    "[field-locations]") {
  support::ScratchDataRoot root("test-field-locations-convert");
  Source(root, "source");
  const auto data = root.Root() / "source";
  REQUIRE(extract::ConvertDiscFieldLocations(data, false));
  const auto csv = data / content::kFieldLocationsPath;
  const auto original = ReadText(csv);
  auto source = ReadText(data / "disc/SLUS_010.40");
  source.front() = 'x';
  root.Write("source/disc/SLUS_010.40", source);
  CHECK_FALSE(extract::ConvertDiscFieldLocations(data, false));
  CHECK(ReadText(csv) == original);
}

TEST_CASE(
    "An authored field locations catalog changes every map completion share",
    "[field-locations][field][save]") {
  const support::FieldLocationsRoot locations;
  const auto saved = VS::State::roomVisitProgress;
  VS::State::roomVisitProgress = {};
  VS::State::RoomVisitFlags visits{};
  visits.room_flags[0] = 0x3;
  // The sample counts locations 0 and 1: both visited is 100%.
  CHECK(VS::Field::LiveCountableRooms().total == 2);
  VS::State::roomVisitProgress = visits;
  CHECK(VS::Field::LiveMapCompletionPercent() == 100);
  CHECK(VS::Game::Save::FileMapCompletion(
            visits, VS::Field::LiveCountableRooms()) == 100);
  // Four counted locations: the same visits are half.
  locations.Publish(
      support::FieldLocationTablesFor(support::CountedFieldLocations(4)));
  CHECK(VS::Field::LiveCountableRooms().total == 4);
  CHECK(VS::Field::LiveMapCompletionPercent() == 50);
  CHECK(VS::Game::Save::FileMapCompletion(
            visits, VS::Field::LiveCountableRooms()) == 50);
  // The save mirrors location 55 into 54 before counting.
  const std::array<support::SampleFieldLocation, 2> mirrored{{
      {.location = 54, .zone = 9, .slot = 0, .counted = true},
      {.location = 60, .zone = 9, .slot = 1, .counted = true},
  }};
  locations.Publish(support::FieldLocationTablesFor(mirrored));
  VS::State::RoomVisitFlags far{};
  far.room_flags[1] = 0x800000;
  CHECK(VS::Game::Save::FileMapCompletion(
            far, VS::Field::LiveCountableRooms()) == 50);
  CHECK(far.room_flags[1] == 0x800000);
  // Nothing counted is 0%, not a division by zero.
  locations.Publish(support::FieldLocationTablesFor(
      std::span<const support::SampleFieldLocation>{}));
  CHECK(VS::Field::LiveCountableRooms().total == 0);
  CHECK(VS::Game::Save::FileMapCompletion(
            visits, VS::Field::LiveCountableRooms()) == 0);
  VS::State::roomVisitProgress = saved;
}

TEST_CASE(
    "Field locations configured disc and persisted provenance reload the "
    "original tables exactly",
    "[field-locations][content-tables][extract]") {
  const auto locations = ConfiguredBytes(
      content::kFieldLocationsSource, extract::kFieldLocationsSourceOffset,
      extract::kFieldLocationsSourceBytes);
  const auto rooms = ConfiguredBytes(content::kCountableRoomsSource,
                                     extract::kCountableRoomsSourceOffset,
                                     extract::kCountableRoomsSourceBytes);
  if (locations.empty() || rooms.empty()) {
    SKIP("configured extracted SLUS_010.40 or BATTLE.PRG is unavailable");
  }
  const auto zones = ReadText(
      ConfiguredData() / content::ZoneTablePath(content::ZoneTable::kZones));
  const auto zone_rooms = ReadText(
      ConfiguredData() / content::ZoneTablePath(content::ZoneTable::kRooms));
  const auto imported =
      extract::DecodeFieldLocations(locations, rooms, zones, zone_rooms);
  REQUIRE(imported);
  if (!imported) return;
  const auto& original = imported->original;
  CHECK(std::ranges::equal(
      extract::ReconstructFieldLocationsSource(original), locations));
  CHECK(std::ranges::equal(extract::ReconstructCountableRoomsSource(original),
                           rooms));
  const auto& catalog = imported->definitions;
  CHECK(catalog.locations.size() == kOriginalLocations);
  CHECK(imported->unresolved.size() == kOriginalUnresolved);
  const auto countable = catalog.Countable();
  CHECK(countable.total == kOriginalCountable);
  CHECK(countable.bits == original.countable_room_words);
  CHECK(countable.Percent(kOriginalHalfVisited) == 49);
  CHECK(countable.Percent(kOriginalCountable) == 100);
  CHECK(countable.Complete(kOriginalCountable));
  CHECK_FALSE(countable.Complete(kOriginalCountable - 1));

  const auto provenance = extract::ReadFileBytes(
      ConfiguredData() / extract::kFieldLocationsImportPath);
  REQUIRE(provenance);
  if (!provenance) return;
  const auto restored = extract::ParseFieldLocationsProvenance(*provenance);
  REQUIRE(restored);
  if (restored) CHECK(*restored == original);
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::OpenShared(ConfiguredData()));
  const auto* store = content::DataStore::Get();
  REQUIRE(store != nullptr);
  const auto* loaded = store->FieldLocations();
  REQUIRE(loaded != nullptr);
  CHECK(*loaded == catalog);
}
