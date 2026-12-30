#include <Windows.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <map>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/AreaMap.hpp"
#include "Content/AreaMapLoading.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Content/EventReferences.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/RoomReferences.hpp"
#include "Extract/AreaMapConversion.hpp"
#include "TestSupport/AreaScenes.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/ScratchDataRoot.hpp"

namespace {
namespace content = VS::Content;
using VS::test_support::ReadTestFile;
using VS::test_support::ReplacedOnce;

constexpr std::uint32_t kSampleZone = 9;
constexpr std::uint32_t kSampleScene = 7;
constexpr std::uint32_t kYardScene = 3;
constexpr std::size_t kAreaCount = 32;

// The native writer's form of a two-room area (the schema tests' fixture).
std::string Document() {
  auto text = ReadTestFile("Native\\Tests\\data\\areas\\sample-area.json");
  std::erase(text, '\r');
  return text;
}

std::span<const std::byte> Bytes(std::string_view text) {
  return std::as_bytes(std::span(text));
}

// The fixture's rooms (zone 9 slots 0 and 1), its own scene and the area its
// exit leads to.
content::RoomReferences SampleReferences(bool bind_yard = true) {
  content::RoomReferences references;
  REQUIRE(references.Add(content::kRoomZoneRoomDomain,
                         content::RoomZoneRoomKey(kSampleZone, 0),
                         "room.sample-hall"));
  REQUIRE(references.Add(content::kRoomZoneRoomDomain,
                         content::RoomZoneRoomKey(kSampleZone, 1),
                         "room.sample-vault"));
  REQUIRE(
      references.Add(content::kAreaDomain, kSampleScene, "area.sample-cellar"));
  if (bind_yard) {
    REQUIRE(
        references.Add(content::kAreaDomain, kYardScene, "area.sample-yard"));
  }
  return references;
}

std::expected<content::AreaMap, std::string> Load(std::string_view text) {
  return content::ParseAreaMapDocument(Bytes(text), "test", SampleReferences());
}

std::string Refusal(std::string_view from, std::string_view to) {
  const auto loaded = Load(ReplacedOnce(Document(), from, to));
  return loaded ? std::string() : loaded.error();
}

content::AreaMap Sample() {
  auto loaded = Load(Document());
  INFO((loaded ? std::string() : loaded.error()));
  REQUIRE(loaded);
  return loaded ? *std::move(loaded) : content::AreaMap{};
}

std::string EncodeRefusal(const content::AreaMap& area,
                          const content::RoomReferences& references) {
  const auto encoded =
      content::EncodeAreaMapBytes(area, references, nullptr, "test");
  return encoded ? std::string() : encoded.error();
}

const content::DataStore& ExtractedStore() {
  const auto models = VS::test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  return VS::test_support::ExtractedSharedStore(*models);
}

// The loaded references plus each area's scene, which exits encode.
content::RoomReferences AreaReferences(const content::DataStore& store,
                                       const content::AreaMapCatalog& areas) {
  const auto loaded = content::LoadEventReferences(store);
  REQUIRE(loaded);
  content::RoomReferences references = **loaded;
  for (const content::AreaMap& area : areas.Areas()) {
    REQUIRE(references.Add(content::kAreaDomain, area.scene, area.id));
  }
  return references;
}

constexpr std::string_view kNamesSource = "MENU/MENU5.PRG";

// Copies every area map and the area names' program from the extracted data
// into `root`, listing them; without the zone tables the rooms keep their
// zone and slot.
void WriteAreaSources(const VS::test_support::ScratchDataRoot& root,
                      const content::DataStore& extracted) {
  std::string listing = "lba\tsize\tform\tpath\n";
  std::size_t lba = 100;
  for (const content::DataStore::Entry& entry : extracted.Entries()) {
    const bool area = entry.path.starts_with(content::kAreaMapSourcePrefix) &&
                      entry.path.ends_with(content::kAreaMapSourceExtension);
    if (!area && entry.path != kNamesSource) continue;
    const auto bytes = ReadTestFile(extracted.Root() / "disc" / entry.path);
    root.Write(std::format("disc/{}", entry.path), bytes);
    listing += std::format("{}\t{}\traw\t{}\n", lba, bytes.size(), entry.path);
    lba += 100;
  }
  root.Write(content::DataStore::ManifestName, listing);
}

// Checks the fixture area's own fields.
void CheckSampleHeader(const content::AreaMap& area) {
  CHECK(area.id == "area.sample-cellar");
  CHECK(area.scene == kSampleScene);
  CHECK(area.name == "Sample Cellar");
  CHECK_FALSE(area.origin);
}

// Checks the fixture's hall and vault markers.
void CheckSampleMarkers(const content::AreaMapRoom& hall,
                        const content::AreaMapRoom& vault) {
  REQUIRE(hall.markers.size() == 3);
  CHECK(hall.markers[1].leads_to == "area.sample-yard");
  CHECK(hall.markers[2].door_state == 65);
  REQUIRE(vault.markers.size() == 1);
  CHECK(vault.markers[0].kinds ==
        (content::AreaMapKindBit(content::AreaMapMarkerKind::kSave) |
         content::AreaMapKindBit(content::AreaMapMarkerKind::kWorkshop) |
         content::AreaMapKindBit(content::AreaMapMarkerKind::kChest)));
}

// Checks the fixture's two rooms: the hall, then the vault NEXT shows.
void CheckSampleRooms(const content::AreaMap& area) {
  REQUIRE(area.rooms.size() == 2);
  const content::AreaMapRoom& hall = area.rooms[0];
  const content::AreaMapRoom& vault = area.rooms[1];
  CHECK(hall.zone == kSampleZone);
  CHECK(vault.slot == 1);
  CHECK(hall.next == 1U);
  CHECK(vault.next == 0U);
  CheckSampleMarkers(hall, vault);
}

// Checks the fixture hall's encoded name appears in the disc file `bytes`.
void CheckHallNameEncoded(const std::vector<std::byte>& bytes) {
  const auto name = content::EncodeAreaRoomName("Sample Hall", "name");
  REQUIRE(name);
  if (!name) return;
  const auto found = std::ranges::search(bytes, *name);
  CHECK_FALSE(found.empty());
}

// Checks `area` encodes to a disc file that decodes back to its rooms with no
// patches and, re-encoded with its import, to the same bytes.
void CheckDiscRoundTrip(const content::AreaMap& area,
                        const content::RoomReferences& references) {
  const auto bytes =
      content::EncodeAreaMapBytes(area, references, nullptr, "test");
  INFO((bytes ? std::string() : bytes.error()));
  REQUIRE(bytes);
  if (!bytes) return;
  const auto decoded = content::DecodeAreaMapBytes(*bytes, references, "test");
  INFO((decoded ? std::string() : decoded.error()));
  REQUIRE(decoded);
  if (!decoded) return;
  CHECK(decoded->import.patches.empty());
  CHECK(decoded->area.rooms == area.rooms);
  const auto again = content::EncodeAreaMapBytes(decoded->area, references,
                                                 &decoded->import, "test");
  REQUIRE(again);
  if (again) CHECK(*again == *bytes);
  CheckHallNameEncoded(*bytes);
}
}  // namespace

TEST_CASE("Area maps round trip through JSON and the original encoding",
          "[area-map]") {
  const auto references = SampleReferences();
  const std::string document = Document();
  const content::AreaMap area = Sample();
  CheckSampleHeader(area);
  CheckSampleRooms(area);
  CHECK(content::FormatAreaMapDocument(area, references) == document);
  CheckDiscRoundTrip(area, references);
}

namespace {
// Checks validation refuses two rooms naming one zone slot.
void CheckRepeatedSlotRefused() {
  content::AreaMap repeated = Sample();
  repeated.rooms[1].slot = 0;
  const auto valid = content::ValidateAreaMap(repeated, "test");
  REQUIRE_FALSE(valid);
  if (!valid) CHECK(valid.error().contains("repeats zone 9 slot 0"));
}
}  // namespace

TEST_CASE("Area map documents refuse what the map terminal cannot show",
          "[area-map]") {
  CHECK(Refusal(R"("kinds": ["exit"])", R"("kinds": ["save"])")
            .contains("but is not an exit"));
  CHECK(
      Refusal("[0, 1, 2, 3]", "[0, 1, 2, 9]").contains("names vertex 9 of 4"));
  CHECK(Refusal(R"("vertex": 2,)", R"("vertex": 4,)")
            .contains("names vertex 4 of 4"));
  CHECK(Refusal(R"("next": "room.sample-hall")", R"("next": null)")
            .contains("every room or none must name the room NEXT shows"));
  CHECK(
      Refusal(R"("next": "room.sample-vault")", R"("next": "room.sample-hall")")
          .contains("already follows another room"));
  CHECK(Refusal(R"("area.sample-cellar")", R"("room.sample-cellar")")
            .contains("is not an area id"));
  CHECK(Refusal(R"("kinds": ["ashley"])", R"("kinds": ["door"])")
            .contains("kinds[0] is not a known flag"));
  CHECK(Refusal("[8, -4, 8]", "[8, -4, 32768]").contains("32768"));
  CHECK_FALSE(Refusal(R"("rooms": [)", R"("extra": 1, "rooms": [)").empty());
  CheckRepeatedSlotRefused();
}

// The typed form holds what the disc format cannot; only the encoding to
// that format refuses it.
TEST_CASE("Area maps hold content the disc format cannot", "[area-map]") {
  const auto references = SampleReferences();
  content::AreaMap area = Sample();
  content::AreaMapRoom& hall = area.rooms[0];
  hall.vertices.resize(300, {.x = -32768, .y = 0, .z = 32767});
  hall.outlines.push_back({0, 299});
  CHECK(content::ValidateAreaMap(area, "test"));
  CHECK(EncodeRefusal(area, references)
            .contains("has 300 vertices; the format holds 256"));

  area = Sample();
  area.rooms[0].name = "A Hall Whose Name Runs Past The Format";
  CHECK(content::ValidateAreaMap(area, "test"));
  CHECK(EncodeRefusal(area, references).contains("the format holds 32"));

  area = Sample();
  CHECK(EncodeRefusal(area, SampleReferences(false))
            .contains("area.sample-yard"));
}

TEST_CASE("Area map decoding refuses malformed files", "[area-map]") {
  const auto references = SampleReferences();
  const auto bytes =
      content::EncodeAreaMapBytes(Sample(), references, nullptr, "test");
  REQUIRE(bytes);
  if (!bytes) return;
  const auto refusal = [&references](std::vector<std::byte> file) {
    const auto decoded = content::DecodeAreaMapBytes(file, references, "map");
    return decoded ? std::string() : decoded.error();
  };
  CHECK(refusal({}).contains("has no room count"));
  auto rooms = *bytes;
  rooms[0] = std::byte{0xFF};
  CHECK(refusal(rooms).contains("rooms do not fit its"));
  auto truncated = *bytes;
  truncated.resize(truncated.size() - 1);
  CHECK(!refusal(truncated).empty());
  auto kinds = *bytes;
  // The first marker's kind byte: after the header, the hall's vertex and
  // edge tables and the marker's vertex and destination bytes.
  constexpr std::size_t kHeader = 4 + (2 * 12);
  constexpr std::size_t kHallTables = 4 + (4 * 8) + 4 + 4 + 4 + 4 + (4 * 4) + 4;
  constexpr std::size_t kMarkers = 4;
  kinds[kHeader + kHallTables + kMarkers + 2] = std::byte{0x40};
  CHECK(refusal(kinds).contains("unknown kind bits 0x40"));
}

TEST_CASE("Committed area map schema matches the authoring contract",
          "[area-map]") {
  auto schema =
      ReadTestFile("Native\\Content\\schemas\\areas\\area-map.schema.json");
  std::erase(schema, '\r');
  CHECK(schema == content::FormatAreaMapSchema());
}

namespace {
// Checks `area`'s disc file rebuilds byte for byte from the area and its
// import record.
void CheckRebuiltArea(const content::DataStore& store,
                      const content::RoomReferences& references,
                      const content::ImageFileReader& files,
                      const content::AreaMap& area) {
  INFO(area.id);
  REQUIRE(area.origin);
  if (!area.origin) return;
  const auto* source = store.Find(area.origin->source);
  REQUIRE(source != nullptr);
  const auto original = store.ReadAll(*source);
  const auto import_text = files(content::AreaMapImportPath(area.id));
  REQUIRE(original);
  REQUIRE(import_text);
  if (!original || !import_text) return;
  const auto import =
      content::ParseAreaMapImport(*import_text, area.id, area.id);
  REQUIRE(import);
  if (!import) return;
  const auto rebuilt =
      content::EncodeAreaMapBytes(area, references, &*import, area.id);
  INFO((rebuilt ? std::string() : rebuilt.error()));
  REQUIRE(rebuilt);
  if (rebuilt) {
    CHECK(std::ranges::equal(*rebuilt, std::as_bytes(std::span(*original))));
  }
}

// Checks the converted wine cellar keeps its scene, name and rooms.
void CheckWineCellar(const content::AreaMapCatalog& catalog) {
  const content::AreaMap* cellar = catalog.Find("area.wine-cellar");
  REQUIRE(cellar != nullptr);
  if (cellar == nullptr) return;
  CHECK(cellar->scene == 1);
  CHECK(cellar->name == "Wine Cellar");
  CHECK(cellar->rooms.size() == 18);
  CHECK(cellar->rooms[0].name == "Entrance to Darkness");
}
}  // namespace

TEST_CASE("Converted area maps load and rebuild their disc files",
          "[area-map][extract]") {
  const auto& store = ExtractedStore();
  const auto areas = content::LoadAreaMaps(store);
  INFO((areas ? std::string() : areas.error()));
  REQUIRE(areas);
  if (!areas) return;
  const content::AreaMapCatalog& catalog = **areas;
  REQUIRE(catalog.Areas().size() == kAreaCount);
  const auto references = AreaReferences(store, catalog);
  const auto files = content::DirectoryFileReader(store.Root());
  std::set<std::uint32_t> placeholders;
  for (std::uint32_t scene = 0; scene < kAreaCount; ++scene) {
    const content::AreaMap* area = catalog.FindScene(scene);
    REQUIRE(area != nullptr);
    if (area == nullptr) continue;
    if (area->placeholder) placeholders.insert(scene);
    CheckRebuiltArea(store, references, files, *area);
  }
  CHECK(placeholders == std::set<std::uint32_t>{0, 18, 31});
  CheckWineCellar(catalog);
}

namespace {
using VS::test_support::ScratchDataRoot;

auto AreaTree(const std::filesystem::path& root) {
  std::map<std::filesystem::path, std::string> files;
  for (const auto& entry :
       std::filesystem::recursive_directory_iterator(root)) {
    if (entry.is_regular_file()) {
      files.emplace(entry.path(), ReadTestFile(entry.path()));
    }
  }
  return files;
}

std::string ConvertAreas(const ScratchDataRoot& root, bool force) {
  const auto report = VS::Extract::ConvertDiscAreaMaps(root.Root(), force);
  if (!report) return report.error();
  CHECK(report->converted == kAreaCount);
  return {};
}

// Why a store opened over `root` refuses its area maps (empty if it does not).
std::string AreaRefusal(const ScratchDataRoot& root) {
  root.Open();
  const auto* store = content::DataStore::Get();
  REQUIRE(store != nullptr);
  if (store == nullptr) return "no store";
  const auto loaded = content::LoadAreaMaps(*store);
  return loaded ? std::string() : loaded.error();
}

// Changes the area names' program under `root` from the extracted one.
void ChangeNames(const ScratchDataRoot& root,
                 const content::DataStore& extracted, char mask) {
  auto bytes = ReadTestFile(extracted.Root() / "disc" / kNamesSource);
  bytes.back() = static_cast<char>(bytes.back() ^ mask);
  root.Write(std::format("disc/{}", kNamesSource), bytes);
}

// Checks the wine cellar's output records the names' program as its one
// dependency.
void CheckNamesDependency(const ScratchDataRoot& root) {
  const auto manifest = content::LoadConversionManifest(root.Root());
  REQUIRE(manifest);
  REQUIRE(*manifest);
  if (!manifest || !*manifest) return;
  const auto* output = (*manifest)->Find("area.wine-cellar");
  REQUIRE(output != nullptr);
  if (output == nullptr) return;
  REQUIRE(output->dependencies.size() == 1);
  CHECK(output->dependencies[0].source == kNamesSource);
}

// Checks an authored edit survives a change of names until a forced
// conversion replaces it.
void CheckEditKeptUntilForced(const ScratchDataRoot& root,
                              const content::DataStore& extracted) {
  const std::string path = content::AreaMapPath("area.wine-cellar");
  const std::string edited =
      ReplacedOnce(ReadTestFile(root.Root() / path), R"("door_state": 0)",
                   R"("door_state": 7)");
  root.Write(path, edited);
  ChangeNames(root, extracted, 2);
  CHECK(ConvertAreas(root, false).contains("--force"));
  CHECK(ReadTestFile(root.Root() / path) == edited);
  CHECK(ConvertAreas(root, true).empty());
  CHECK(ReadTestFile(root.Root() / path) != edited);
  CHECK(AreaRefusal(root).empty());
}
}  // namespace

TEST_CASE("Missing ARM companions do not authorize replacing an edited map",
          "[area-map][table-repair]") {
  namespace support = VS::test_support;
  using VS::Extract::ConvertDiscAreaMaps;
  const auto name = support::AreaRoomNameBytes("Hall");
  const support::ModelRoot fixture(
      {{.path = std::string(kNamesSource),
        .bytes = support::AreaNamesProgram()},
       {.path = "SMALL/SCEN001.ARM",
        .bytes = support::OneRoomAreaFile(9, 0, std::span(name))},
       {.path = "SMALL/SCEN002.ARM",
        .bytes = support::OneRoomAreaFile(9, 1, std::span(name))}});
  const auto& root = fixture.Root();
  REQUIRE(support::Required(ConvertDiscAreaMaps(root, false)).converted == 2);
  const auto original = AreaTree(root);
  constexpr std::string_view kId = "area.unused-001";
  const auto path = content::AreaMapPath(kId);
  const auto archive = content::AreaMapImportPath(kId);
  const auto edited = ReplacedOnce(ReadTestFile(root / path), "Hall", "Vault");
  REQUIRE(content::ParseAreaMapDocument(Bytes(edited), path, {}));
  support::WriteTestFile(root, path, edited);
  REQUIRE(support::Required(ConvertDiscAreaMaps(root, false)).unchanged == 2);
  CHECK(ReadTestFile(root / path) == edited);

  SECTION("repairing another area's import leaves the edit intact") {
    const auto before = AreaTree(root);
    REQUIRE(std::filesystem::remove(
        root / content::AreaMapImportPath("area.unused-002")));
    const auto repaired = support::Required(ConvertDiscAreaMaps(root, false));
    CHECK(repaired.converted == 1);
    CHECK(repaired.unchanged == 1);
    CHECK((AreaTree(root) == before));
  }
  for (const auto& missing :
       {archive, std::string(content::kAreaMapSchemaPath)}) {
    DYNAMIC_SECTION("missing " << missing) {
      REQUIRE(std::filesystem::remove(root / missing));
      const auto before = AreaTree(root);
      const auto refused = ConvertDiscAreaMaps(root, false);
      REQUIRE_FALSE(refused);
      CHECK(refused.error().contains(path));
      CHECK(refused.error().contains(missing));
      CHECK(refused.error().contains("--force"));
      CHECK((AreaTree(root) == before));
    }
  }
  for (const auto& locked : {archive, std::string("manifest.json")}) {
    DYNAMIC_SECTION("locked " << locked) {
      REQUIRE(std::filesystem::remove(root / content::kAreaMapSchemaPath));
      const auto before = AreaTree(root);
      const HANDLE lock =
          CreateFileW((root / locked).c_str(), GENERIC_READ, FILE_SHARE_READ,
                      nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
      REQUIRE(lock != INVALID_HANDLE_VALUE);
      const auto refused = ConvertDiscAreaMaps(root, true);
      CloseHandle(lock);
      REQUIRE_FALSE(refused);
      CHECK(refused.error().contains(
          std::filesystem::path(locked).filename().string()));
      CHECK((AreaTree(root) == before));
    }
  }
  CHECK(support::Required(ConvertDiscAreaMaps(root, true)).converted == 2);
  CHECK((AreaTree(root) == original));
  CHECK(support::Required(ConvertDiscAreaMaps(root, false)).unchanged == 2);
  CHECK((AreaTree(root) == original));
}

// An area output records the program its name comes from: changing it makes
// the runtime refuse the maps until the converter runs again, which replaces
// unedited files and keeps authored edits unless forced.
TEST_CASE("Area outputs go stale with the names they come from",
          "[area-map][extract]") {
  const auto& extracted = ExtractedStore();
  const ScratchDataRoot root("area-dependency");
  WriteAreaSources(root, extracted);
  REQUIRE(ConvertAreas(root, false).empty());
  CheckNamesDependency(root);
  CHECK(AreaRefusal(root).empty());

  ChangeNames(root, extracted, 1);
  CHECK(AreaRefusal(root).contains(
      std::format("stale area-map-json dependency {}", kNamesSource)));
  CHECK(ConvertAreas(root, false).empty());
  CHECK(AreaRefusal(root).empty());

  CheckEditKeptUntilForced(root, extracted);

  std::filesystem::remove(root.Root() / "disc" / kNamesSource);
  CHECK(AreaRefusal(root).contains("MENU5.PRG"));
}
