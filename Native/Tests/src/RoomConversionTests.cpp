#include <lodepng.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "Actors/Spawning.hpp"
#include "Audio/SoundEffectBank.hpp"
#include "Battle/Encounter.hpp"
#include "Content/ActionCatalog.hpp"
#include "Content/CatalogTable.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/ConvertedRooms.hpp"
#include "Content/ConvertedZones.hpp"
#include "Content/DataStore.hpp"
#include "Content/EmbeddedAudio.hpp"
#include "Content/EnemyCatalog.hpp"
#include "Content/GameTextCodec.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"
#include "Content/MpdFields.hpp"
#include "Content/MpdFile.hpp"
#include "Content/NativeImage.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/RoomGameplay.hpp"
#include "Content/RoomGeometry.hpp"
#include "Content/RoomNavigation.hpp"
#include "Content/SourceBytes.hpp"
#include "Content/TimFile.hpp"
#include "Content/ZndFile.hpp"
#include "Content/ZoneTables.hpp"
#include "Core/Log.hpp"
#include "Extract/AssetPipeline.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/RoomConversion.hpp"
#include "Extract/RoomNaming.hpp"
#include "Extract/ZndConversion.hpp"
#include "Field/LoadedRoom.hpp"
#include "TestSupport/ActionRoot.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/MpdRooms.hpp"
#include "TestSupport/RoomInstances.hpp"
#include "TestSupport/ScratchDataRoot.hpp"

// The mpd-room converter (#198): rooms convert whole from a data root whose
// zones are converted, under the names the area maps give them, keep native
// edits while nothing changed, convert again when a zone they name does, and
// refuse bad input before writing anything.
namespace {

namespace fs = std::filesystem;
namespace content = VS::Content;
namespace extract = VS::Extract;
using Bytes = std::vector<std::byte>;
using Catch::Matchers::ContainsSubstring;
using VS::test_support::ErrorOf;
using VS::test_support::ModelRoot;
using VS::test_support::ReadModel;
using VS::test_support::ReadTestFile;
using VS::test_support::Required;

constexpr std::int32_t kSector = 2048;
constexpr std::int32_t kRoomSector = 100;  // MAP001, one sector
// The page TIM's 4 x 4 words at page column 8 (x 512) and the palette row
// at (768, 224) that clut 0x3830 selects.
constexpr std::int16_t kPageX = 512;
constexpr std::uint16_t kPageWords = 4;
constexpr std::uint16_t kPageRows = 4;
constexpr std::uint16_t kPage = 8;
constexpr std::int16_t kPaletteX = 768;
constexpr std::int16_t kPaletteY = 224;
constexpr std::uint16_t kClut = 0x3830;
constexpr std::uint8_t kRightTexel = 15;
constexpr std::uint8_t kBottomTexel = 3;
constexpr std::string_view kRoomDirectory = "rooms/untitled-001";
// No area map names the fixture's rooms, so they are untitled.
constexpr std::string_view kRoomId = "room.untitled-001";
constexpr std::string_view kPlaceholderId = "room.untitled-002";
constexpr std::string_view kBound = "textures/zone/ZONE001/bound/00-3830.png";

Bytes Tim(content::TimRect rect, std::span<const std::uint16_t> words) {
  content::TimFile tim{
      .id = content::kTimMagic,
      .flags = 2,
      .clut = std::nullopt,
      .image = {.rect = rect, .words = {words.begin(), words.end()}}};
  return Required(content::EncodeTim(tim));
}

// Texel x of row y is (x + y) % 16, four to a word from the low bits.
std::vector<std::uint16_t> PageWords() {
  std::vector<std::uint16_t> words;
  for (unsigned row = 0; row < kPageRows; ++row) {
    for (unsigned word = 0; word < kPageWords; ++word) {
      unsigned value = 0;
      for (unsigned texel = 0; texel < 4; ++texel) {
        value |= (((word * 4) + texel + row) % 16) << (texel * 4);
      }
      words.push_back(static_cast<std::uint16_t>(value));
    }
  }
  return words;
}

// Colour 0 is transparent, colour 1 opaque black, the rest grey ramps;
// `shift` changes every opaque colour but black.
std::array<std::uint16_t, 16> PaletteWords(std::uint16_t shift = 0) {
  std::array<std::uint16_t, 16> words{0x0000, 0x8000};
  for (std::size_t entry = 2; entry < words.size(); ++entry) {
    words.at(entry) = static_cast<std::uint16_t>((entry + shift) * 0x0421U);
  }
  return words;
}

content::ZndFile SampleZone(std::uint16_t shift = 0) {
  content::ZndFile zone;
  zone.music_id = 0;
  zone.rooms = {{.sector = kRoomSector, .bytes = kSector}};
  const auto palette = PaletteWords(shift);
  zone.textures = std::vector<Bytes>{
      Tim({.x = kPageX, .y = 0, .width = kPageWords, .height = kPageRows},
          PageWords()),
      Tim({.x = kPaletteX, .y = kPaletteY, .width = 16, .height = 1}, palette)};
  return zone;
}

// One triangle sampling the whole page through the palette.
content::RoomDefinition SampleRoom() {
  content::RoomPolygon polygon;
  const std::array<content::RoomVector, 3> corners{
      content::RoomVector{0, 0, 0}, {64, 0, 0}, {0, -64, 0}};
  const std::array<content::RoomUv, 3> uvs{content::RoomUv{.u = 0, .v = 0},
                                           {.u = kRightTexel, .v = 0},
                                           {.u = 0, .v = kBottomTexel}};
  for (std::size_t corner = 0; corner < corners.size(); ++corner) {
    polygon.corners.at(corner) = corners.at(corner);
    polygon.uvs.at(corner) = uvs.at(corner);
    polygon.colors.at(corner) =
        content::RoomColor{.r = 128, .g = 128, .b = 128};
  }
  polygon.texture_page = kPage;
  polygon.clut = kClut;
  content::RoomGeometryGroup group;
  group.origin = {10, -20, 30};
  group.triangles = {polygon};
  content::RoomDefinition room;
  room.geometry.groups = {group};
  return room;
}

Bytes RoomBytes(const content::RoomDefinition& room,
                std::span<const content::RoomBackgroundId> backgrounds = {},
                const content::ImageFileReader& read = {}) {
  return Required(content::EncodeMpdFile(
      Required(content::EncodeRoom(room, nullptr, backgrounds, read))));
}

// MAP001 in the zone's first slot, MAP002 (a placeholder) in no zone, then
// the zone.
std::vector<extract::SourceFile> Sources(const content::ZndFile& zone) {
  const Bytes room = RoomBytes(SampleRoom());
  REQUIRE(room.size() <= static_cast<std::size_t>(kSector));
  return {{.path = "MAP/MAP001.MPD", .bytes = room},
          {.path = "MAP/MAP002.MPD", .bytes = RoomBytes({})},
          {.path = "MAP/ZONE001.ZND",
           .bytes = Required(content::EncodeZndFile(zone))}};
}

// Slot zero is empty. Two effects in one room exercise the local numbering
// independently of the number of entry pairs within each sound.
std::vector<extract::SourceFile> SoundSources() {
  auto sources = Sources(SampleZone());
  auto file = Required(content::DecodeMpdFile(sources.front().bytes));
  auto& section =
      VS::test_support::RoomSection(file, content::MpdRoomSection::kSoundData);
  const auto first = VS::test_support::RoomSoundBlob(200);
  const auto second = VS::test_support::RoomSoundBlob(201, 2);
  constexpr std::uint32_t kFirst = 16;
  content::mpd::AppendU32(section, 3);
  content::mpd::AppendU32(section, 0);
  content::mpd::AppendU32(section, kFirst);
  content::mpd::AppendU32(section,
                          kFirst + static_cast<std::uint32_t>(first.size()));
  section.insert(section.end(), first.begin(), first.end());
  section.insert(section.end(), second.begin(), second.end());
  sources.front().bytes = Required(content::EncodeMpdFile(file));
  return sources;
}

// Sources() with a trap of kind 1 (action 7, action.rend) on MAP001's first
// tile, and the action table's source the trap's action id depends on.
std::vector<extract::SourceFile> TrapSources() {
  content::RoomDefinition room = SampleRoom();
  room.navigation = VS::test_support::CollisionRoom(
                        VS::test_support::FlatCollision(2, 1, 0, 0, 0),
                        {{.room_trigger = true}, {}})
                        .navigation;
  room.navigation.floor_triggers = {
      {.tile = {.x = 0, .z = 0},
       .layer = 0,
       .kind = content::RoomFloorTriggerKind::kTrap,
       .trap_kind = 1,
       .ai_mark = content::RoomTrapAiMark::kNone,
       .disabled = false,
       .save_point_id = 0}};
  std::vector<extract::SourceFile> sources = Sources(SampleZone());
  sources.at(0).bytes = RoomBytes(room);
  REQUIRE(sources.at(0).bytes.size() <= static_cast<std::size_t>(kSector));
  const std::string executable = VS::test_support::SyntheticActionExecutable();
  const auto bytes = std::as_bytes(std::span(executable));
  sources.push_back({.path = std::string(content::kActionSource),
                     .bytes = {bytes.begin(), bytes.end()}});
  return sources;
}

// Sources() with MAP001 placing an enemy of its zone's template 0.
std::vector<extract::SourceFile> EnemySources() {
  content::RoomDefinition room = SampleRoom();
  room.gameplay.placements.emplace_back(
      content::RoomEnemyPlacement{.enemy = 0});
  std::vector<extract::SourceFile> sources = Sources(SampleZone());
  sources.at(0).bytes = RoomBytes(room);
  REQUIRE(sources.at(0).bytes.size() <= static_cast<std::size_t>(kSector));
  return sources;
}

// The zone tables the rooms name, as VS.Extract tables writes them.
void ConvertZones(const ModelRoot& root, bool force = false) {
  VS::test_support::WriteTestFile(root.Root(), content::kActionsPath,
                                  VS::test_support::SyntheticActionsText());
  static_cast<void>(Required(extract::ConvertDiscZones(root.Root(), force)));
}

extract::RoomConversionReport Convert(const ModelRoot& root,
                                      bool force = false) {
  return Required(extract::ConvertDiscRooms(root.Root(), force));
}

// The zones, then the rooms.
void ConvertAll(const ModelRoot& root) {
  ConvertZones(root);
  static_cast<void>(Convert(root));
}

// The root as the data store; the caller holds a ScopedOverride.
const content::DataStore& OpenStore(const ModelRoot& root) {
  REQUIRE(content::DataStore::Open(root.Root()).has_value());
  const content::DataStore* const store = content::DataStore::Get();
  REQUIRE(store != nullptr);
  return *store;
}

content::ConversionManifest Manifest(const ModelRoot& root) {
  return Required(extract::StartRun(root.Root())).previous;
}

// Every file the room outputs list, by path.
std::map<std::string, std::string> RoomFiles(const ModelRoot& root) {
  std::map<std::string, std::string> files;
  for (const content::ConversionOutput& output : Manifest(root).outputs) {
    if (output.converter != content::kRoomConverterName) continue;
    for (const std::string& file : output.files) {
      files.emplace(file, ReadTestFile(root.Root() / fs::path(file)));
    }
  }
  return files;
}

content::JsonDocument ReadJson(const ModelRoot& root, std::string_view path) {
  return Required(
      content::ParseJsonText(ReadModel(root.Root() / fs::path(path)), path));
}

void Write(const ModelRoot& root, std::string_view path,
           std::span<const std::byte> bytes) {
  const std::string text(reinterpret_cast<const char*>(bytes.data()),
                         bytes.size());
  VS::test_support::WriteTestFile(root.Root(), path, text);
}

// The decoded PNG's palette and packed 4-bit rows.
struct IndexedImage {
  unsigned width = 0;
  unsigned height = 0;
  std::vector<content::ImageColor> palette;
  std::vector<unsigned char> rows;
};

IndexedImage DecodeIndexed(std::span<const std::byte> png) {
  lodepng::State state;
  state.decoder.color_convert = 0;
  IndexedImage image;
  const unsigned error = lodepng::decode(
      image.rows, image.width, image.height, state,
      reinterpret_cast<const unsigned char*>(png.data()), png.size());
  INFO(lodepng_error_text(error));
  REQUIRE(error == 0);
  const LodePNGColorMode& color = state.info_png.color;
  CHECK(color.colortype == LCT_PALETTE);
  CHECK(color.bitdepth == 4);
  for (std::size_t entry = 0; entry < color.palettesize; ++entry) {
    const unsigned char* rgba = &color.palette[entry * 4];
    image.palette.push_back(
        {.red = rgba[0], .green = rgba[1], .blue = rgba[2], .alpha = rgba[3]});
  }
  return image;
}

// `room` without its enemies' definition names, which the MPD form lacks; each
// templated enemy of a converted room must have one.
content::RoomDefinition Unbound(content::RoomDefinition room) {
  for (auto& placement : room.gameplay.placements) {
    auto* const enemy = std::get_if<content::RoomEnemyPlacement>(&placement);
    if (enemy == nullptr) continue;
    CHECK((enemy->enemy == content::kRoomUntemplatedEnemy) ==
          enemy->enemy_id.empty());
    enemy->enemy_id.clear();
  }
  return room;
}

// The disc file's records, which encode back to a room file holding them.
void CheckExtractedRoom(const content::DataStore& store,
                        const VS::test_support::ExtractedRoom& extracted) {
  CAPTURE(extracted.name);
  const std::string source = "MAP/" + extracted.name + ".MPD";
  const content::DataStore::Entry* const entry = store.Find(source);
  REQUIRE(entry != nullptr);
  const auto id = content::LiveConvertedRoomId(
      {.sector = static_cast<std::int32_t>(entry->lba),
       .bytes = static_cast<std::int32_t>(entry->size),
       .asset = {}});
  REQUIRE(id.has_value());
  if (!id) return;
  const content::ConversionOutput* const output =
      store.Conversions()->Find(*id);
  REQUIRE(output != nullptr);
  const auto room = Required(content::LoadConvertedRoom(store, *id));
  // Only a room no zone holds loads without textures.
  CHECK(room->zone.empty() == output->unreferenced);
  const auto& backgrounds = VS::test_support::ExtractedBackgroundIds();
  const content::RoomDefinition unbound = Unbound(room->room);
  const auto decoded =
      Required(content::DecodeRoom(extracted.file, backgrounds, *id));
  REQUIRE(unbound == decoded.room);
  for (std::size_t i = 0; i < unbound.gameplay.sound_effects.size(); ++i) {
    CHECK(*unbound.gameplay.sound_effects[i].sequence ==
          *decoded.room.gameplay.sound_effects[i].sequence);
  }
  const auto read = content::DirectoryFileReader(
      store.Root() / Required(content::RoomDirectoryOf(*id)));
  const auto file = Required(
      content::DecodeMpdFile(RoomBytes(room->room, backgrounds, read)));
  CHECK(Required(content::DecodeRoom(file, backgrounds, *id)).room == unbound);
}

}  // namespace

TEST_CASE("Room bound images show their page through the palette",
          "[content-tables][mpd][room]") {
  const IndexedImage image = DecodeIndexed(
      Required(content::RoomBoundImagePng(SampleZone(), 0, kClut)));
  CHECK(image.width == kPageWords * 4U);
  CHECK(image.height == kPageRows);
  std::vector<content::ImageColor> expected;
  for (const std::uint16_t word : PaletteWords()) {
    expected.push_back(content::ColorOfWord(word));
  }
  CHECK(image.palette == expected);
  CHECK(image.palette.at(0).alpha == 0);
  CHECK(image.palette.at(1).alpha == 255);
}

TEST_CASE("Room bound images pack two texels to a byte",
          "[content-tables][mpd][room]") {
  const IndexedImage image = DecodeIndexed(
      Required(content::RoomBoundImagePng(SampleZone(), 0, kClut)));
  // The first texel in the high bits: texel x of row y is (x + y) % 16.
  REQUIRE(image.rows.size() == std::size_t{kPageWords} * 2 * kPageRows);
  CHECK(image.rows.at(0) == 0x01);
  CHECK(image.rows.at(7) == 0xEF);
  CHECK(image.rows.at(8) == 0x12);
  CHECK(image.rows.at(15) == 0xF0);
}

TEST_CASE("Room bound images refuse a palette or texture the zone lacks",
          "[content-tables][mpd][room]") {
  const content::ZndFile zone = SampleZone();
  // A palette word no palette TIM holds and a texture the zone lacks.
  CHECK_THAT(ErrorOf(content::RoomBoundImagePng(zone, 0, 0x0001)),
             ContainsSubstring("00-0001.png"));
  CHECK(ErrorOf(content::RoomBoundImagePng(zone, 5, kClut)) ==
        "05-3830.png: the zone has no texture 5");
}

TEST_CASE("Rooms convert under the room converter's version",
          "[content-tables][mpd][room]") {
  const ModelRoot root(Sources(SampleZone()));
  ConvertZones(root);
  const auto first = Convert(root);
  CHECK(first.converted == 2);
  CHECK(first.unchanged == 0);
  const content::ConversionManifest manifest = Manifest(root);
  REQUIRE(manifest.converters.contains(content::kRoomConverterName));
  CHECK(manifest.converters.at(std::string(content::kRoomConverterName)) ==
        content::kRoomConverterVersion);
}

TEST_CASE("A converted room lists its files and its zone",
          "[content-tables][mpd][room]") {
  const ModelRoot root(Sources(SampleZone()));
  ConvertAll(root);
  const content::ConversionManifest manifest = Manifest(root);
  const content::ConversionOutput* room = manifest.Find(kRoomId);
  REQUIRE(room != nullptr);
  CHECK(room->source == "MAP/MAP001.MPD");
  CHECK_FALSE(room->unreferenced);
  CHECK(room->files ==
        std::vector<std::string>{"rooms/untitled-001/geometry.bin",
                                 "rooms/untitled-001/geometry.gltf",
                                 "rooms/untitled-001/import/room.json",
                                 "rooms/untitled-001/room.json",
                                 std::string(kBound)});
  REQUIRE(room->dependencies.size() == 1);
  CHECK(room->dependencies.at(0).source == "MAP/ZONE001.ZND");
}

TEST_CASE("A room no zone holds converts as an unreferenced placeholder",
          "[content-tables][mpd][room]") {
  const ModelRoot root(Sources(SampleZone()));
  ConvertAll(root);
  const content::ConversionManifest manifest = Manifest(root);
  const content::ConversionOutput* placeholder = manifest.Find(kPlaceholderId);
  REQUIRE(placeholder != nullptr);
  CHECK(placeholder->unreferenced);
  CHECK(placeholder->dependencies.empty());
  CHECK(placeholder->files ==
        std::vector<std::string>{"rooms/untitled-002/import/room.json",
                                 "rooms/untitled-002/room.json"});
}

TEST_CASE("A converted room names its id and shows the zone's page",
          "[content-tables][mpd][room]") {
  const ModelRoot root(Sources(SampleZone()));
  ConvertAll(root);
  const content::JsonDocument json =
      ReadJson(root, std::string(kRoomDirectory) + "/room.json");
  CHECK(json.at("id").get<std::string>() == kRoomId);
  const content::JsonDocument gltf =
      ReadJson(root, std::string(kRoomDirectory) + "/geometry.gltf");
  CHECK(gltf.at("images").at(0).at("uri") ==
        "../../textures/zone/ZONE001/bound/00-3830.png");
  CHECK(DecodeIndexed(ReadModel(root.Root() / fs::path(kBound))).width ==
        kPageWords * 4U);
}

TEST_CASE("Room previews localize only the registered shared PNGs",
          "[asset-pipeline][room]") {
  const ModelRoot root(Sources(SampleZone()));
  ConvertAll(root);
  const VS::test_support::ScratchDataRoot destination("portable-room");
  const auto target = destination.Root() / "scene";
  const auto gltf = std::string(kRoomDirectory) + "/geometry.gltf";
  const auto original = ReadJson(root, gltf);
  SECTION("unregistered image") {
    auto invalid = original;
    invalid.at("images").at(0).at("uri") =
        "../../textures/zone/ZONE001/bound/missing.png";
    VS::test_support::WriteTestFile(root.Root(), gltf, invalid.dump());
    CHECK_FALSE(extract::ExportRoomPreview(root.Root(), kRoomId, target));
    CHECK_FALSE(fs::exists(target));
    return;
  }
  REQUIRE(extract::ExportRoomPreview(root.Root(), kRoomId, target));
  const auto preview = Required(
      content::ParseJsonText(ReadModel(target / "geometry.gltf"), "preview"));
  CHECK(preview.at("images").at(0).at("uri") == "image-0.png");
  CHECK(preview.at("materials") == original.at("materials"));
  CHECK(ReadModel(target / "image-0.png") == ReadModel(root.Root() / kBound));
  CHECK(ReadJson(root, gltf) == original);
  CHECK_FALSE(extract::ExportRoomPreview(root.Root(), kRoomId, target));
}

TEST_CASE("Converting rooms again keeps edits until forced",
          "[content-tables][mpd][room]") {
  const ModelRoot root(Sources(SampleZone()));
  ConvertAll(root);
  // A second run is unchanged and writes nothing, so edits survive it.
  const auto files = RoomFiles(root);
  const auto second = Convert(root);
  CHECK(second.converted == 0);
  CHECK(second.unchanged == 2);
  CHECK(RoomFiles(root) == files);
  const std::string gltf_path = std::string(kRoomDirectory) + "/geometry.gltf";
  const std::string edited = VS::test_support::ReplacedOnce(
      files.at(gltf_path), "bound/00-3830.png", "bound/edited.png");
  VS::test_support::WriteTestFile(root.Root(), gltf_path, edited);
  CHECK(Convert(root).unchanged == 2);
  CHECK(ReadTestFile(root.Root() / fs::path(gltf_path)) == edited);
  // --force converts again, over the edit, to the same files.
  CHECK(Convert(root, true).converted == 2);
  CHECK(RoomFiles(root) == files);
}

namespace {
constexpr auto kRoomSoundId = "sequence.sfx.room.untitled-001.sound-1";
constexpr auto kFirstRoomPath = "rooms/untitled-001/room.json";
constexpr std::string_view kSecondRoomPath = "rooms/untitled-002/room.json";

std::vector<extract::SourceFile> SharedPageSources() {
  auto zone = SampleZone();
  zone.rooms.push_back({.sector = kRoomSector + 1, .bytes = kSector});
  auto sources = Sources(zone);
  sources.at(1).bytes = sources.front().bytes;
  return sources;
}

auto RoomTree(const ModelRoot& root) {
  std::map<fs::path, std::string> files;
  for (const auto& entry : fs::recursive_directory_iterator(root.Root())) {
    if (entry.is_regular_file()) {
      files.emplace(entry.path(), ReadTestFile(entry.path()));
    }
  }
  return files;
}

std::vector<std::string> RoomSiblings(const ModelRoot& root,
                                      std::string_view edited) {
  std::vector<std::string> siblings;
  for (const auto& file : RoomFiles(root)) {
    if (file.first != edited) siblings.push_back(file.first);
  }
  return siblings;
}

void EditRoomFile(const ModelRoot& root, std::string_view path) {
  if (path == kBound) {
    Write(root, path,
          Required(content::RoomBoundImagePng(SampleZone(1), 0, kClut)));
  } else {
    auto room = ReadJson(root, path);
    room["display_name"] = "Authored room";
    VS::test_support::WriteTestFile(root.Root(), path,
                                    content::FormatJsonText(room));
  }
}

void CheckRoomRepeat(const ModelRoot& root,
                     const std::map<fs::path, std::string>& expected) {
  CHECK((RoomTree(root) == expected));
  CHECK(Convert(root).unchanged == 2);
  CHECK((RoomTree(root) == expected));
}
}  // namespace

TEST_CASE(
    "Incomplete rooms protect edits across rooms and the shared bound PNG",
    "[content-tables][mpd][room][repair-confirmed]") {
  const auto edited =
      GENERATE(std::string_view(kFirstRoomPath), kSecondRoomPath, kBound);
  const ModelRoot root(SharedPageSources());
  ConvertAll(root);
  const auto siblings = RoomSiblings(root, edited);
  const auto missing = GENERATE_COPY(from_range(siblings));
  CAPTURE(edited, missing);
  const auto pristine = RoomTree(root);
  EditRoomFile(root, edited);
  REQUIRE(fs::remove(root.Root() / missing));
  const auto before = RoomTree(root);

  const auto error = ErrorOf(extract::ConvertDiscRooms(root.Root(), false));
  CHECK(error.contains(edited));
  CHECK(error.contains("--force"));
  CHECK((RoomTree(root) == before));
  CHECK(Convert(root, true).converted == 2);
  CheckRoomRepeat(root, pristine);
}

TEST_CASE("Room repair restores a missing file when both rooms are pristine",
          "[content-tables][mpd][room][repair-confirmed]") {
  const ModelRoot root(SharedPageSources());
  ConvertAll(root);
  const auto siblings = RoomSiblings(root, {});
  const auto missing = GENERATE_COPY(from_range(siblings));
  CAPTURE(missing);
  const auto pristine = RoomTree(root);
  const auto retained =
      root.Root() / (missing == kBound ? kSecondRoomPath : kBound);
  const auto stamp = fs::last_write_time(retained);
  REQUIRE(fs::remove(root.Root() / missing));
  static_cast<void>(Convert(root));
  CheckRoomRepeat(root, pristine);
  CHECK(fs::last_write_time(retained) == stamp);
}

namespace {
auto PrepareLegacyRoomSounds(const ModelRoot& root) {
  auto legacy = Manifest(root);
  legacy.converters[std::string(content::kRoomConverterName)] = 15;
  REQUIRE(extract::WriteConversionManifest(root.Root(), legacy));
  const auto blob = VS::test_support::RoomSoundBlob(204);
  for (const auto path : {kFirstRoomPath, "rooms/untitled-002/room.json"}) {
    auto json = ReadJson(root, path);
    json["schema_version"] = 10;
    json["display_name"] = "Edited name";
    if (json.at("id") == std::string(kRoomId)) {
      json["gameplay"]["sound_effects"].push_back(
          {{"sample_bank", 204},
           {"entries", 1},
           {"programs",
            content::source_bytes::Hex(std::span(blob).subspan(16))}});
    }
    VS::test_support::WriteTestFile(root.Root(), path,
                                    content::FormatJsonText(json));
  }
  return legacy;
}

void CheckUpgradedFiles(const ModelRoot& root,
                        const std::map<std::string, std::string>& before,
                        const std::string& sequence,
                        const std::string& provenance) {
  CHECK(Convert(root).converted == 2);
  const auto files = RoomFiles(root);
  for (const auto& [path, contents] : before) {
    if (!path.ends_with("/room.json") || path.ends_with("/import/room.json")) {
      CHECK(files.at(path) == contents);
    }
  }
  CHECK(files.contains(sequence));
  CHECK(files.contains(provenance));
  CHECK(Convert(root).unchanged == 2);
  CHECK(RoomFiles(root) == files);
}

void CheckUpgradedSound(const ModelRoot& root) {
  const auto json = ReadJson(root, kFirstRoomPath);
  CHECK(json.at("schema_version") == content::kRoomSchemaVersion);
  CHECK(json.at("display_name") == "Edited name");
  CHECK(json.at("gameplay").at("sound_effects") ==
        content::JsonDocument::array({kRoomSoundId}));
  const auto reader =
      content::DirectoryFileReader(root.Root() / kRoomDirectory);
  const auto sound = Required(content::ReadEmbeddedAudio(reader, kRoomSoundId));
  CHECK(Required(content::RebuildEmbeddedAudio(reader, sound)) ==
        VS::test_support::RoomSoundBlob(204));
}

void CheckSoundDependencies(const ModelRoot& root,
                            const content::DataStore& store,
                            const content::RoomDefinition& room,
                            const std::string& path,
                            content::JsonDocument& json) {
  const auto directory = root.Root() / kRoomDirectory;
  REQUIRE(
      fs::remove(directory / content::EmbeddedAudioImportPath(kRoomSoundId)));
  CHECK(content::LoadConvertedRoom(store, kRoomId).has_value());
  CHECK_FALSE(content::EncodeRoom(room, nullptr, {},
                                  content::DirectoryFileReader(directory)));
  json.at("sounds").push_back(nullptr);
  VS::test_support::WriteTestFile(root.Root(), path,
                                  content::FormatJsonText(json));
  CHECK_THAT(ErrorOf(content::LoadConvertedRoom(store, kRoomId)),
             ContainsSubstring("expected one sound"));
  REQUIRE(fs::remove(root.Root() / path));
  CHECK_THAT(ErrorOf(content::LoadConvertedRoom(store, kRoomId)),
             ContainsSubstring("missing sound sequence"));
}
}  // namespace

TEST_CASE(
    "Named v15 rooms upgrade their authored sounds without overwriting edits",
    "[content-tables][mpd][room][audio-sequence-embedded]") {
  const ModelRoot root(Sources(SampleZone()));
  ConvertAll(root);
  const auto legacy = PrepareLegacyRoomSounds(root);
  const auto sequence = std::string(kRoomDirectory) + "/" +
                        content::EmbeddedAudioPath(kRoomSoundId);
  const auto provenance = std::string(kRoomDirectory) + "/" +
                          content::EmbeddedAudioImportPath(kRoomSoundId);
  const auto before = RoomFiles(root);
  SECTION("The previous room and manifest survive an unowned sidecar") {
    VS::test_support::WriteTestFile(root.Root(), sequence, "mine");
    CHECK_THAT(ErrorOf(extract::ConvertDiscRooms(root.Root(), false)),
               ContainsSubstring("foreign authoring file"));
    CHECK(ReadTestFile(root.Root() / sequence) == "mine");
    CHECK_FALSE(fs::exists(root.Root() / provenance));
    CHECK(RoomFiles(root) == before);
    CHECK(Manifest(root) == legacy);
  }
  SECTION("The unforced upgrade writes only sound files and room documents") {
    CheckUpgradedFiles(root, before, sequence, provenance);
    CheckUpgradedSound(root);
  }
}

TEST_CASE("Room sound snapshots retain typed edits independently of provenance",
          "[mpd][room][room-input-snapshot][audio-sequence-embedded]") {
  const ModelRoot root(SoundSources());
  ConvertAll(root);
  content::DataStore::ScopedOverride restore;
  const auto& store = OpenStore(root);
  auto original = Required(content::RoomRecordsReader::Open(store));
  const auto fingerprint = Required(original.Capture());
  const auto path = std::string(kRoomDirectory) + "/" +
                    content::EmbeddedAudioPath(kRoomSoundId);
  auto json = ReadJson(root, path);
  json.at("sounds").at(0).at("sample_bank") = 203;
  auto& pairs = json.at("sounds").at(0).at("pairs");
  const auto pair = pairs.at(0);
  while (pairs.size() < 5) pairs.push_back(pair);
  VS::test_support::WriteTestFile(root.Root(), path,
                                  content::FormatJsonText(json));
  CHECK(Convert(root).unchanged == 2);
  auto current = Required(content::RoomRecordsReader::Open(store));
  CHECK(Required(current.Capture()) != fingerprint);
  const auto loaded = Required(content::LoadConvertedRoom(store, kRoomId));
  const auto& edited = loaded->room.gameplay.sound_effects.at(0);
  const auto& sound =
      VS::test_support::Engaged(edited.sequence->program.sounds.at(0));
  CHECK(sound.sample_bank == 203);
  CHECK(sound.pairs.size() == 5);
  const auto old = Required(original.Load(kRoomId));
  CHECK(*old.gameplay.sound_effects.at(0).sequence != *edited.sequence);
  const auto updated = Required(current.Load(kRoomId));
  CHECK(*updated.gameplay.sound_effects.at(0).sequence == *edited.sequence);

  CheckSoundDependencies(root, store, loaded->room, path, json);
  CHECK(current.Load(kRoomId).has_value());
}

TEST_CASE("A changed zone converts its rooms again",
          "[content-tables][mpd][room]") {
  const ModelRoot root(Sources(SampleZone()));
  ConvertAll(root);
  const Bytes image = ReadModel(root.Root() / fs::path(kBound));
  const std::string hash =
      Manifest(root).Find(kRoomId)->dependencies.at(0).source_sha256;

  // New palette colours, the same size.
  Write(root, "disc/MAP/ZONE001.ZND",
        Required(content::EncodeZndFile(SampleZone(1))));
  ConvertZones(root, true);
  const auto report = Convert(root);
  CHECK(report.converted == 2);
  CHECK(report.unchanged == 0);
  CHECK(ReadModel(root.Root() / fs::path(kBound)) != image);
  CHECK(Manifest(root).Find(kRoomId)->dependencies.at(0).source_sha256 != hash);
  CHECK(Convert(root).unchanged == 2);
}

TEST_CASE("A deleted dependency refuses its rooms and keeps the last ones",
          "[content-tables][mpd][room]") {
  const ModelRoot root(TrapSources());
  ConvertAll(root);
  const auto files = RoomFiles(root);
  const auto manifest = Manifest(root);
  const fs::path table =
      root.Root() / "disc" / fs::path(content::kActionSource);
  const std::string executable = ReadTestFile(table);
  fs::remove(table);
  CHECK_THAT(ErrorOf(extract::ConvertDiscRooms(root.Root(), false)),
             ContainsSubstring(std::string(content::kActionSource)));
  CHECK(RoomFiles(root) == files);
  CHECK(Manifest(root) == manifest);
  VS::test_support::WriteTestFile(
      root.Root(), "disc/" + std::string(content::kActionSource), executable);
  CHECK(Convert(root).unchanged == 2);
}

TEST_CASE("Room conversion reads each room back with its enemies bound",
          "[content-tables][mpd][room]") {
  const ModelRoot root(EnemySources());
  ConvertZones(root);
  // Until the enemies convert, no enemy-imports row names the template.
  CHECK_THAT(ErrorOf(extract::ConvertDiscRooms(root.Root(), false)),
             ContainsSubstring("run VS.Extract enemies first"));
  CHECK(RoomFiles(root).empty());
  const std::vector<std::vector<std::string>> rows{
      {"enemy-import.map.zone001.0", "enemy.test-enemy", "MAP/ZONE001.ZND",
       std::string(64, 'a'), "1", "0", "0", "1", "1", "0"}};
  VS::test_support::WriteTestFile(
      root.Root(), content::kEnemyImportsPath,
      content::FormatTable(content::EnemyImportTableSpec(), rows));
  // room.json names the enemy the template imports as, and the read-back
  // check compares it with the bound room (#589).
  CHECK(Convert(root).converted == 2);
  const content::JsonDocument json =
      ReadJson(root, std::format("{}/{}", kRoomDirectory, content::kRoomFile));
  const content::JsonDocument& placed =
      json.at("gameplay").at("placements").at(0);
  CHECK(placed.at("enemy") == "enemy.test-enemy");
  CHECK(placed.at("template") == "enemy-import.map.zone001.0");
  // Without the enemy catalog that holds the template's row, both loaders
  // refuse the room for the catalog; a room placing no enemy still loads.
  content::DataStore::ScopedOverride restore;
  const content::DataStore& store = OpenStore(root);
  REQUIRE(store.Enemies() == nullptr);
  constexpr std::string_view kNoCatalog =
      "placements record 0 places enemy.test-enemy, but the data has no enemy "
      "catalog (run VS.Extract enemies <dir> <bindings.csv>)";
  CHECK_THAT(ErrorOf(content::LoadConvertedRoom(store, kRoomId)),
             ContainsSubstring(std::string(kNoCatalog)));
  auto records = Required(content::RoomRecordsReader::Open(store));
  CHECK_THAT(ErrorOf(records.Load(kRoomId)),
             ContainsSubstring(std::string(kNoCatalog)));
  CHECK(content::LoadConvertedRoom(store, kPlaceholderId).has_value());
}

namespace {

// Writes enemy-imports.csv with zone 1's template naming `enemy`, and with
// `other_zone` a zone 2 row no room binds.
void WriteEnemyImports(const ModelRoot& root, std::string_view enemy,
                       bool other_zone) {
  std::vector<std::vector<std::string>> rows{
      {"enemy-import.map.zone001.0", std::string(enemy), "MAP/ZONE001.ZND",
       std::string(64, 'a'), "1", "0", "0", "1", "1", "0"}};
  if (other_zone) {
    rows.push_back({"enemy-import.map.zone002.0", "enemy.other",
                    "MAP/ZONE002.ZND", std::string(64, 'b'), "2", "0", "0", "1",
                    "1", "0"});
  }
  VS::test_support::WriteTestFile(
      root.Root(), content::kEnemyImportsPath,
      content::FormatTable(content::EnemyImportTableSpec(), rows));
}

// The enemy the room's first placement names.
std::string PlacedEnemy(const ModelRoot& root) {
  return ReadJson(root,
                  std::format("{}/{}", kRoomDirectory, content::kRoomFile))
      .at("gameplay")
      .at("placements")
      .at(0)
      .at("enemy")
      .get<std::string>();
}

// The enemy-imports rows the room's import records.
content::JsonDocument RecordedEnemyImports(const ModelRoot& root) {
  return ReadJson(root, std::format("{}/{}", kRoomDirectory,
                                    content::kRoomImportFile))
      .at("enemy_imports");
}

}  // namespace

TEST_CASE("A changed enemy-imports row converts its rooms again",
          "[content-tables][mpd][room]") {
  const ModelRoot root(EnemySources());
  ConvertZones(root);
  WriteEnemyImports(root, "enemy.test-enemy", false);
  REQUIRE(Convert(root).converted == 2);
  CHECK(RecordedEnemyImports(root) ==
        content::JsonDocument{
            {"enemy-import.map.zone001.0", "enemy.test-enemy"}});
  // A row the room did not bind leaves it unchanged.
  WriteEnemyImports(root, "enemy.test-enemy", true);
  CHECK(Convert(root).unchanged == 2);
  // Its row naming another enemy binds the room again without --force.
  WriteEnemyImports(root, "enemy.renamed", true);
  const auto rebound = Convert(root);
  CHECK(rebound.converted == 2);
  CHECK(rebound.unchanged == 0);
  CHECK(PlacedEnemy(root) == "enemy.renamed");
  CHECK(RecordedEnemyImports(root) ==
        content::JsonDocument{{"enemy-import.map.zone001.0", "enemy.renamed"}});
  CHECK(Convert(root).unchanged == 2);
}

TEST_CASE("Rooms refuse a run without the enemy-imports row they bound",
          "[content-tables][mpd][room]") {
  const ModelRoot root(EnemySources());
  ConvertZones(root);
  WriteEnemyImports(root, "enemy.test-enemy", false);
  REQUIRE(Convert(root).converted == 2);
  // The run is refused and the last conversion stays.
  const auto files = RoomFiles(root);
  const auto manifest = Manifest(root);
  fs::remove(root.Root() / fs::path(content::kEnemyImportsPath));
  CHECK_THAT(ErrorOf(extract::ConvertDiscRooms(root.Root(), false)),
             ContainsSubstring("run VS.Extract enemies first"));
  CHECK(RoomFiles(root) == files);
  CHECK(Manifest(root) == manifest);
  CHECK(PlacedEnemy(root) == "enemy.test-enemy");
}

TEST_CASE("Converted rooms load in place of their room files",
          "[content-tables][mpd][room]") {
  const ModelRoot root(Sources(SampleZone()));
  ConvertAll(root);
  content::DataStore::ScopedOverride restore;
  const content::DataStore& store = OpenStore(root);
  // Each room reads back and encodes the file it came from.
  const auto room = Required(content::LoadConvertedRoom(store, kRoomId));
  CHECK(room->id == kRoomId);
  CHECK(room->zone == "zone.untitled-001");
  CHECK(RoomBytes(room->room) == RoomBytes(SampleRoom()));
  const auto placeholder =
      Required(content::LoadConvertedRoom(store, kPlaceholderId));
  CHECK(placeholder->zone.empty());
  CHECK(RoomBytes(placeholder->room) == RoomBytes({}));
}

TEST_CASE("A read starting at a room file names its converted room",
          "[content-tables][mpd][room]") {
  const ModelRoot root(Sources(SampleZone()));
  ConvertAll(root);
  content::DataStore::ScopedOverride restore;
  static_cast<void>(OpenStore(root));
  const auto read = [](std::int32_t sector) {
    return content::LiveConvertedRoomId(
        {.sector = sector, .bytes = kSector, .asset = {}});
  };
  CHECK(read(kRoomSector) == kRoomId);
  CHECK(read(kRoomSector + 1) == kPlaceholderId);
  CHECK_FALSE(read(kRoomSector + 2).has_value());  // the zone
  CHECK_FALSE(read(0).has_value());
}

// The room loader's read of the room file at `sector`.
std::expected<content::SharedRoom, std::string> ReadRoomAt(
    std::int32_t sector) {
  return content::ReadLiveConvertedRoom(
      {.sector = sector, .bytes = kSector, .asset = {}});
}

TEST_CASE("A queued room read retains its source across a store replacement",
          "[content-tables][mpd][prefetch]") {
  const ModelRoot root(Sources(SampleZone()));
  ConvertAll(root);
  content::DataStore::ScopedOverride restore;
  static_cast<void>(OpenStore(root));
  const auto retained = content::DataStore::Retain();
  restore.Restore();
  const auto room = content::ReadConvertedRoom(
      retained.get(), {.sector = kRoomSector, .bytes = kSector, .asset = {}});
  CHECK(Required(room)->id == kRoomId);
  fs::remove(root.Root() /
             fs::path(std::string(kRoomDirectory) + "/room.json"));
  CHECK_FALSE(content::ReadConvertedRoom(
      retained.get(), {.sector = kRoomSector, .bytes = kSector, .asset = {}}));
}

TEST_CASE("The room loader's read loads the converted room it starts",
          "[content-tables][mpd][room]") {
  const ModelRoot root(Sources(SampleZone()));
  ConvertAll(root);
  content::DataStore::ScopedOverride restore;
  CHECK(ErrorOf(ReadRoomAt(kRoomSector)) ==
        "the read of sector 100 (2048 bytes) starts no extracted room file "
        "(run VS.Extract rooms <dir>)");
  const content::DataStore& store = OpenStore(root);
  const auto room = Required(ReadRoomAt(kRoomSector));
  CHECK(*room == *Required(content::LoadConvertedRoom(store, kRoomId)));
  CHECK(Required(ReadRoomAt(kRoomSector + 1))->id == kPlaceholderId);
  CHECK(ErrorOf(ReadRoomAt(kRoomSector + 2)) ==
        "the read of sector 102 (2048 bytes) starts no extracted room file "
        "(run VS.Extract rooms <dir>)");
  CHECK(ErrorOf(ReadRoomAt(0)) ==
        "the read of sector 0 (2048 bytes) starts no extracted room file "
        "(run VS.Extract rooms <dir>)");
  fs::remove(root.Root() /
             fs::path(std::string(kRoomDirectory) + "/room.json"));
  CHECK(ErrorOf(ReadRoomAt(kRoomSector)) ==
        "cannot read rooms/untitled-001/room.json (run VS.Extract rooms "
        "<dir>)");
}

TEST_CASE("A room edited past the room file's tables loads",
          "[content-tables][mpd][room]") {
  const ModelRoot root(Sources(SampleZone()));
  ConvertAll(root);
  // 17 triggers: the runtime holds them; the MPD table holds 16.
  const std::string json_path = std::string(kRoomDirectory) + "/room.json";
  content::JsonDocument json = ReadJson(root, json_path);
  const content::JsonDocument trigger = {
      {"on", {"room-entry"}},
      {"run", {{"event", 5}}},
      {"when", content::JsonDocument::array()}};
  content::JsonDocument& triggers = json["gameplay"]["triggers"];
  triggers = content::JsonDocument::array();
  for (int index = 0; index < 17; ++index) triggers.push_back(trigger);
  VS::test_support::WriteTestFile(root.Root(), json_path,
                                  content::FormatJsonText(json));
  content::DataStore::ScopedOverride restore;
  static_cast<void>(OpenStore(root));
  const auto room = Required(ReadRoomAt(kRoomSector));
  REQUIRE(room->room.gameplay.triggers.size() == 17);
  CHECK(room->room.gameplay.triggers.at(16) ==
        content::RoomTrigger{.requests = content::kTriggerOnRoomEntry,
                             .run = content::RoomTriggerRun::kEventFile,
                             .target = 5,
                             .conditions = {}});
  CHECK(ErrorOf(content::EncodeRoom(room->room, nullptr)) ==
        "triggers: 17 records do not fit the 16-entry table");
}

TEST_CASE("A trap names its action by id and depends on the action table",
          "[content-tables][mpd][room]") {
  const ModelRoot root(TrapSources());
  ConvertAll(root);
  const content::ConversionManifest manifest = Manifest(root);
  const content::ConversionOutput* output = manifest.Find(kRoomId);
  REQUIRE(output != nullptr);
  std::vector<std::string> dependencies;
  for (const content::SourceDependency& dependency : output->dependencies) {
    dependencies.push_back(dependency.source);
  }
  CHECK(dependencies ==
        std::vector<std::string>{"MAP/ZONE001.ZND",
                                 std::string(content::kActionSource)});
  const std::string json_path = std::string(kRoomDirectory) + "/room.json";
  content::JsonDocument json = ReadJson(root, json_path);
  content::JsonDocument& trap = json["navigation"]["floor_triggers"][0]["trap"];
  CHECK(trap.at("action") == "action.rend");

  // An author naming another trap action changes the trap's kind.
  trap["action"] = "action.move-ag";
  VS::test_support::WriteTestFile(root.Root(), json_path,
                                  content::FormatJsonText(json));
  content::DataStore::ScopedOverride restore;
  const content::DataStore& store = OpenStore(root);
  const auto edited = Required(content::LoadConvertedRoom(store, kRoomId));
  REQUIRE(edited->room.navigation.floor_triggers.size() == 1);
  CHECK(edited->room.navigation.floor_triggers.at(0).trap_kind == 0);
  // A room may not name an action no trap runs.
  trap["action"] = "action.move-ab";
  VS::test_support::WriteTestFile(root.Root(), json_path,
                                  content::FormatJsonText(json));
  CHECK_THAT(ErrorOf(content::LoadConvertedRoom(store, kRoomId)),
             ContainsSubstring("action.move-ab is action 1, not one of the "
                               "trap actions 6 to 21"));
}

TEST_CASE("Room action snapshots notice same-size same-timestamp edits",
          "[content-tables][mpd][room][room-action-cache]") {
  const ModelRoot root(TrapSources());
  ConvertAll(root);
  content::DataStore::ScopedOverride restore;
  const auto& store = OpenStore(root);
  auto original = Required(content::RoomRecordsReader::Open(store));
  REQUIRE(original.Load(kRoomId).has_value());
  const auto path = root.Root() / content::kActionsPath;
  const auto written = fs::last_write_time(path);
  std::string text = ReadTestFile(path);
  const auto at = text.find("action.rend");
  if (at == std::string::npos) FAIL("missing fixture trap action");
  text.replace(at, std::string_view("action.rend").size(), "action.bend");
  VS::test_support::WriteTestFile(root.Root(), content::kActionsPath, text);
  fs::last_write_time(path, written);
  auto changed = Required(content::RoomRecordsReader::Open(store));
  const auto refused = changed.Load(kRoomId);
  CHECK_FALSE(refused.has_value());
  if (!refused) {
    CHECK_THAT(refused.error(), ContainsSubstring("action.rend"));
  }
  CHECK_THAT(ErrorOf(content::LoadConvertedRoom(store, kRoomId)),
             ContainsSubstring("action.rend"));
  CHECK(original.Load(kRoomId).has_value());
}

TEST_CASE("Room action snapshots refuse invalid reloads and recover",
          "[content-tables][mpd][room][room-action-cache]") {
  const ModelRoot root(TrapSources());
  ConvertAll(root);
  content::DataStore::ScopedOverride restore;
  const auto& store = OpenStore(root);
  auto original = Required(content::RoomRecordsReader::Open(store));
  const auto path = root.Root() / content::kActionsPath;
  const auto written = fs::last_write_time(path);
  const std::string text = ReadTestFile(path);
  SECTION("Malformed same-size same-timestamp table") {
    std::string edited = text;
    edited.at(0) = '?';
    VS::test_support::WriteTestFile(root.Root(), content::kActionsPath, edited);
    fs::last_write_time(path, written);
    CHECK_FALSE(content::RoomRecordsReader::Open(store).has_value());
  }
  SECTION("Missing table cannot resolve a trap") {
    fs::remove(path);
    auto empty = Required(content::RoomRecordsReader::Open(store));
    CHECK_FALSE(empty.Load(kRoomId).has_value());
  }
  VS::test_support::WriteTestFile(root.Root(), content::kActionsPath, text);
  fs::last_write_time(path, written);
  auto recovered = Required(content::RoomRecordsReader::Open(store));
  CHECK(recovered.Load(kRoomId).has_value());
  CHECK(original.Load(kRoomId).has_value());
}

TEST_CASE("Captured room inputs are immutable and fingerprint current bytes",
          "[content-tables][mpd][room][room-input-snapshot]") {
  const ModelRoot root(TrapSources());
  ConvertAll(root);
  content::DataStore::ScopedOverride restore;
  const auto& store = OpenStore(root);
  auto original = Required(content::RoomRecordsReader::Open(store));
  const auto first = Required(original.Capture());
  REQUIRE(original.Load(kRoomId).has_value());
  auto same = Required(content::RoomRecordsReader::Open(store));
  CHECK(Required(same.Capture()) == first);
  std::string name;
  SECTION("Room JSON") { name = "room.json"; }
  SECTION("Collision image") { name = "collision.floor.png"; }
  const std::string relative = std::string(kRoomDirectory) + "/" + name;
  const auto path = root.Root() / relative;
  const auto written = fs::last_write_time(path);
  std::string text = ReadTestFile(path);
  text.at(0) = '?';
  VS::test_support::WriteTestFile(root.Root(), relative, text);
  fs::last_write_time(path, written);
  auto changed = Required(content::RoomRecordsReader::Open(store));
  CHECK(Required(changed.Capture()) != first);
  CHECK_FALSE(changed.Load(kRoomId).has_value());
  CHECK(original.Load(kRoomId).has_value());
}

TEST_CASE("Captured room identity includes its effective action references",
          "[content-tables][mpd][room][room-input-snapshot]") {
  const ModelRoot root(TrapSources());
  ConvertAll(root);
  content::DataStore::ScopedOverride restore;
  const auto& store = OpenStore(root);
  auto original = Required(content::RoomRecordsReader::Open(store));
  const auto first = Required(original.Capture());
  const auto path = root.Root() / content::kActionsPath;
  const auto written = fs::last_write_time(path);
  std::string text = ReadTestFile(path);
  const auto at = text.find("action.rend");
  if (at == std::string::npos) FAIL("missing fixture trap action");
  text.replace(at, std::string_view("action.rend").size(), "action.bend");
  VS::test_support::WriteTestFile(root.Root(), content::kActionsPath, text);
  fs::last_write_time(path, written);
  auto changed = Required(content::RoomRecordsReader::Open(store));
  CHECK(Required(changed.Capture()) != first);
  CHECK_FALSE(changed.Load(kRoomId).has_value());
  CHECK(original.Load(kRoomId).has_value());
}

TEST_CASE("A missing captured room does not reuse previous contents",
          "[content-tables][mpd][room][room-input-snapshot]") {
  const ModelRoot root(Sources(SampleZone()));
  ConvertAll(root);
  content::DataStore::ScopedOverride restore;
  const auto& store = OpenStore(root);
  auto original = Required(content::RoomRecordsReader::Open(store));
  const auto first = Required(original.Capture());
  fs::remove(root.Root() / kRoomDirectory / content::kRoomFile);
  auto changed = Required(content::RoomRecordsReader::Open(store));
  CHECK(Required(changed.Capture()) != first);
  CHECK_FALSE(changed.Load(kRoomId).has_value());
  CHECK(original.Load(kRoomId).has_value());
}

namespace {
void CheckEncounterInputEdit(const ModelRoot& root, std::string_view relative,
                             const std::optional<std::string>& edited) {
  const auto first = Required(VS::Game::ReadEncounterCatalog(true));
  CHECK(first.at(0).rooms.at(0).unavailable_reason.empty());
  CHECK(Required(VS::Game::ReadEncounterCatalog(true)) == first);
  const auto path = root.Root() / relative;
  const auto written = fs::last_write_time(path);
  const auto original = ReadTestFile(path);
  if (edited) {
    VS::test_support::WriteTestFile(root.Root(), relative, *edited);
    fs::last_write_time(path, written);
  } else {
    fs::remove(path);
  }
  const auto changed = Required(VS::Game::ReadEncounterCatalog(true));
  CHECK_FALSE(changed.at(0).rooms.at(0).unavailable_reason.empty());
  CHECK(changed != first);
  VS::test_support::WriteTestFile(root.Root(), relative, original);
  fs::last_write_time(path, written);
  CHECK(Required(VS::Game::ReadEncounterCatalog(true)) == first);
}
}  // namespace

TEST_CASE("Warm encounter catalogs refuse changed native inputs and recover",
          "[combat-lab][encounter-cache]") {
  const ModelRoot root(TrapSources());
  ConvertAll(root);
  content::DataStore::ScopedOverride restore;
  OpenStore(root);
  std::string relative;
  bool action = false;
  bool missing = false;
  SECTION("Room JSON") {
    relative = std::string(kRoomDirectory) + "/room.json";
  }
  SECTION("Collision PNG") {
    relative = std::string(kRoomDirectory) + "/collision.floor.png";
  }
  SECTION("Effective action references") {
    relative = content::kActionsPath;
    action = true;
  }
  SECTION("Missing room") {
    relative = std::string(kRoomDirectory) + "/room.json";
    missing = true;
  }
  std::string edited = ReadTestFile(root.Root() / relative);
  if (action) {
    edited =
        VS::test_support::ReplacedOnce(edited, "action.rend", "action.bend");
  } else {
    edited.at(0) = '?';
  }
  if (missing) {
    CheckEncounterInputEdit(root, relative, std::nullopt);
  } else {
    CheckEncounterInputEdit(root, relative, edited);
  }
}

TEST_CASE("Encounter catalogs refresh changed ZND bytes without MPD payloads",
          "[combat-lab][encounter-cache]") {
  const ModelRoot root(TrapSources());
  ConvertAll(root);
  content::DataStore::ScopedOverride restore;
  OpenStore(root);
  const auto first = Required(VS::Game::ReadEncounterCatalog(true));
  const auto path = root.Root() / "disc/MAP/ZONE001.ZND";
  const auto written = fs::last_write_time(path);
  auto zone = Required(content::DecodeZndFile(ReadModel(path)));
  zone.music_id = 9;
  Write(root, "disc/MAP/ZONE001.ZND", Required(content::EncodeZndFile(zone)));
  fs::last_write_time(path, written);
  fs::remove(root.Root() / "disc/MAP/MAP001.MPD");
  const auto changed = Required(VS::Game::ReadEncounterCatalog(true));
  CHECK(changed.at(0).music == 9);
  CHECK(changed.at(0).rooms == first.at(0).rooms);
  CHECK(Required(VS::Game::ReadEncounterCatalog(true)) == changed);
}

TEST_CASE(
    "Encounter catalogs rebuild damaged caches and tolerate write failures",
    "[combat-lab][encounter-cache]") {
  const ModelRoot root(TrapSources());
  ConvertAll(root);
  content::DataStore::ScopedOverride restore;
  OpenStore(root);
  const auto first = Required(VS::Game::ReadEncounterCatalog(true));
  const auto path = root.Root() / ".cache/encounter-catalog.bin";
  SECTION("Damaged payload") {
    auto bytes = ReadTestFile(path);
    bytes.back() ^= 1;
    VS::test_support::WriteTestFile(root.Root(), ".cache/encounter-catalog.bin",
                                    bytes);
    CHECK(Required(VS::Game::ReadEncounterCatalog(true)) == first);
    CHECK(ReadTestFile(path) != bytes);
  }
  SECTION("Cache path is not writable as a file") {
    fs::remove(path);
    fs::create_directory(path);
    CHECK(Required(VS::Game::ReadEncounterCatalog(true)) == first);
    fs::remove(path);
  }
  CHECK(Required(VS::Game::ReadEncounterCatalog(true)) == first);
}

TEST_CASE("Failed zones do not replace a complete encounter cache",
          "[combat-lab][encounter-cache]") {
  auto sources = TrapSources();
  sources.push_back({.path = "MAP/ZONE002.ZND",
                     .bytes = Required(content::EncodeZndFile({}))});
  const ModelRoot root(sources);
  ConvertAll(root);
  content::DataStore::ScopedOverride restore;
  OpenStore(root);
  const auto first = Required(VS::Game::ReadEncounterCatalog(true));
  REQUIRE(first.size() == 2);
  const auto cache = root.Root() / ".cache/encounter-catalog.bin";
  const auto before = ReadTestFile(cache);
  const auto zone = root.Root() / "disc/MAP/ZONE002.ZND";
  const auto original = ReadTestFile(zone);
  SECTION("Missing source") { fs::remove(zone); }
  SECTION("Invalid source sections") {
    std::string broken = original;
    broken.at(4) = '\x7f';
    VS::test_support::WriteTestFile(root.Root(), "disc/MAP/ZONE002.ZND",
                                    broken);
  }
  CHECK(Required(VS::Game::ReadEncounterCatalog(false)).size() == 1);
  CHECK_FALSE(VS::Game::ReadEncounterCatalog(true).has_value());
  CHECK(ReadTestFile(cache) == before);
  VS::test_support::WriteTestFile(root.Root(), "disc/MAP/ZONE002.ZND",
                                  original);
  CHECK(Required(VS::Game::ReadEncounterCatalog(true)) == first);
}

namespace {
struct EncounterCatalogLog {
  std::vector<std::string> messages;
  VS::Core::LogObserver previous;

  EncounterCatalogLog()
      : previous(
            VS::Core::SetLogObserver([this](const VS::Core::LogRecord& record) {
              if (record.channel == "encounter.catalog") {
                messages.emplace_back(record.message);
              }
            })) {}
  EncounterCatalogLog(const EncounterCatalogLog&) = delete;
  EncounterCatalogLog& operator=(const EncounterCatalogLog&) = delete;
  EncounterCatalogLog(EncounterCatalogLog&&) = delete;
  EncounterCatalogLog& operator=(EncounterCatalogLog&&) = delete;
  ~EncounterCatalogLog() { VS::Core::SetLogObserver(std::move(previous)); }
};
}  // namespace

TEST_CASE("Encounter catalogs reread only the zones an edit changes",
          "[combat-lab][encounter-cache]") {
  auto sources = TrapSources();
  sources.push_back({.path = "MAP/ZONE002.ZND",
                     .bytes = Required(content::EncodeZndFile({}))});
  const ModelRoot root(sources);
  ConvertAll(root);
  content::DataStore::ScopedOverride restore;
  OpenStore(root);
  const auto first = Required(VS::Game::ReadEncounterCatalog(true));
  REQUIRE(first.size() == 2);
  SECTION("A room of the first zone") {
    const std::string relative = std::string(kRoomDirectory) + "/room.json";
    std::string edited = ReadTestFile(root.Root() / relative);
    edited.at(0) = '?';
    VS::test_support::WriteTestFile(root.Root(), relative, edited);
  }
  SECTION("The second zone's file") {
    const auto path = root.Root() / "disc/MAP/ZONE002.ZND";
    auto zone = Required(content::DecodeZndFile(ReadModel(path)));
    zone.music_id = 9;
    Write(root, "disc/MAP/ZONE002.ZND", Required(content::EncodeZndFile(zone)));
  }
  std::vector<VS::Game::EncounterZone> changed;
  {
    const EncounterCatalogLog log;
    changed = Required(VS::Game::ReadEncounterCatalog(true));
    CHECK(std::ranges::count(log.messages,
                             "content cache rebuilt (1 of 2 zones reused)") ==
          1);
  }
  CHECK(changed != first);
  // A reused zone is the one a read without any cache gives.
  fs::remove(root.Root() / ".cache/encounter-catalog.bin");
  CHECK(Required(VS::Game::ReadEncounterCatalog(true)) == changed);
}

TEST_CASE("Encounter cache identity follows runtime secondary-body policy",
          "[combat-lab][encounter-cache]") {
  struct PolicyScope {
    decltype(VS::Actors::usesSecondaryBodyModel) saved =
        VS::Actors::usesSecondaryBodyModel;
    ~PolicyScope() { VS::Actors::usesSecondaryBodyModel = saved; }
  } policy;
  const ModelRoot root(TrapSources());
  ConvertAll(root);
  content::DataStore::ScopedOverride restore;
  OpenStore(root);
  const auto first = Required(VS::Game::ReadEncounterCatalog(true));
  const auto path = root.Root() / ".cache/encounter-catalog.bin";
  const auto original = ReadTestFile(path);
  VS::Actors::usesSecondaryBodyModel.at(0) ^= 1;
  CHECK(Required(VS::Game::ReadEncounterCatalog(true)) == first);
  CHECK(ReadTestFile(path) != original);
  VS::Actors::usesSecondaryBodyModel = policy.saved;
  CHECK(Required(VS::Game::ReadEncounterCatalog(true)) == first);
  CHECK(ReadTestFile(path) == original);
}

TEST_CASE("Converted room loads refuse missing or mismatched room files",
          "[content-tables][mpd][room]") {
  const ModelRoot root(Sources(SampleZone()));
  ConvertAll(root);
  content::DataStore::ScopedOverride restore;
  const content::DataStore& store = OpenStore(root);
  CHECK(ErrorOf(content::LoadConvertedRoom(store, "room.untitled-999")) ==
        "no mpd-room output is room.untitled-999 (run VS.Extract rooms "
        "<dir>)");
  // The id the disc file suggests is no room id; the manifest keeps it only
  // as an alias of the room's output.
  CHECK(ErrorOf(content::LoadConvertedRoom(store, "room.map.map001")) ==
        "'room.map.map001' is not a room id");
  const std::string json_path = std::string(kRoomDirectory) + "/room.json";
  const fs::path json_file = root.Root() / fs::path(json_path);
  const std::string json = ReadTestFile(json_file);
  fs::remove(json_file);
  CHECK(ErrorOf(content::LoadConvertedRoom(store, kRoomId)) ==
        "cannot read rooms/untitled-001/room.json (run VS.Extract rooms "
        "<dir>)");
  VS::test_support::WriteTestFile(root.Root(), json_path, "{");
  CHECK_THAT(ErrorOf(content::LoadConvertedRoom(store, kRoomId)),
             ContainsSubstring("rooms/untitled-001/room.json"));
  VS::test_support::WriteTestFile(
      root.Root(), json_path,
      VS::test_support::ReplacedOnce(json, std::format("\"{}\"", kRoomId),
                                     std::format("\"{}\"", kPlaceholderId)));
  CHECK_THAT(ErrorOf(content::LoadConvertedRoom(store, kRoomId)),
             ContainsSubstring(std::string(kPlaceholderId)));
  VS::test_support::WriteTestFile(root.Root(), json_path, json);
  CHECK(content::LoadConvertedRoom(store, kRoomId).has_value());
}

namespace {
// An area map room record: zone `zone`'s map `map` (room slot + 1) with a
// `payload`-byte geometry payload and the 32 name bytes `name`.
struct AreaMapRoom {
  std::int16_t zone = 0;
  std::int16_t map = 0;
  Bytes name;
  std::uint32_t payload = 0;
};

void PutLittle(Bytes& bytes, std::uint32_t value, std::size_t size) {
  for (std::size_t index = 0; index < size; ++index) {
    bytes.push_back(static_cast<std::byte>((value >> (8U * index)) & 0xFFU));
  }
}

// The area map of `rooms`, with its room-name table when `names`.
Bytes AreaMap(std::span<const AreaMapRoom> rooms, bool names = true) {
  Bytes bytes;
  PutLittle(bytes, static_cast<std::uint32_t>(rooms.size()), 4);
  for (const AreaMapRoom& room : rooms) {
    PutLittle(bytes, 0, 4);
    PutLittle(bytes, room.payload, 4);
    PutLittle(bytes, static_cast<std::uint16_t>(room.zone), 2);
    PutLittle(bytes, static_cast<std::uint16_t>(room.map), 2);
  }
  for (const AreaMapRoom& room : rooms) {
    bytes.insert(bytes.end(), room.payload, std::byte{});
  }
  if (!names) return bytes;
  for (const AreaMapRoom& room : rooms) {
    Bytes name = room.name;
    REQUIRE(name.size() <= 32);
    name.resize(32);
    bytes.insert(bytes.end(), name.begin(), name.end());
    PutLittle(bytes, 0xFFFF, 2);  // no previous room
    PutLittle(bytes, 0xFFFF, 2);  // no next room
  }
  return bytes;
}

// `text` as an area map writes a room name: a chunk-size control, then the
// game text.
Bytes RoomName(std::string_view text) {
  Bytes name{std::byte{0xF8}, std::byte{0}};
  const Bytes encoded =
      Required(content::EncodeGameText(text, "test.room-name"));
  name.insert(name.end(), encoded.begin(), encoded.end());
  return name;
}

// Sources() with an area map naming zone 1's room slot 0 (MAP001) `name`.
std::vector<extract::SourceFile> NamedSources(std::string_view name) {
  std::vector<extract::SourceFile> sources = Sources(SampleZone());
  const std::array rooms{
      AreaMapRoom{.zone = 1, .map = 1, .name = RoomName(name), .payload = 24}};
  sources.push_back({.path = "SMALL/SCEN001.ARM", .bytes = AreaMap(rooms)});
  return sources;
}
}  // namespace

TEST_CASE("Area maps name the rooms of their zone room slots",
          "[content-tables][mpd][room]") {
  const std::array rooms{
      AreaMapRoom{.zone = 1, .map = 1, .name = RoomName("Wine Cellar")},
      // No name, no room slot, a name that ends at once: placeholders.
      AreaMapRoom{.zone = 1, .map = 2, .name = {}},
      AreaMapRoom{.zone = 1, .map = 0, .name = RoomName("No Slot")},
      AreaMapRoom{.zone = 2, .map = 1, .name = {std::byte{0xE7}}}};
  CHECK(Required(extract::DecodeAreaRoomNames(AreaMap(rooms))) ==
        std::vector<extract::AreaRoomName>{
            {.zone = 1, .slot = 0, .name = "Wine Cellar"}});
  // An area map with nothing after its payloads names nothing.
  CHECK(Required(extract::DecodeAreaRoomNames(AreaMap(rooms, false))).empty());
  Bytes short_table = AreaMap(rooms);
  short_table.resize(short_table.size() - 36);
  CHECK(ErrorOf(extract::DecodeAreaRoomNames(short_table)) ==
        "the room-name table holds fewer than 4 names");
  // Room 0 claims a payload past the end of the file.
  Bytes long_payload = AreaMap(rooms);
  for (std::size_t at = 8; at < 12; ++at) long_payload.at(at) = std::byte{0xFF};
  CHECK(ErrorOf(extract::DecodeAreaRoomNames(long_payload)) ==
        "room 0's 4294967295-byte payload does not fit");
}

TEST_CASE("Rooms take the first name of their placements, numbered if repeated",
          "[content-tables][mpd][room]") {
  const std::vector<std::string> files{"MAP/MAP003.MPD", "MAP/MAP001.MPD",
                                       "MAP/MAP002.MPD", "MAP/MAP004.MPD"};
  const std::vector<extract::RoomPlacement> placements{
      {.room = "MAP/MAP001.MPD", .zone = 3, .slot = 0},
      {.room = "MAP/MAP002.MPD", .zone = 2, .slot = 0},
      {.room = "MAP/MAP001.MPD", .zone = 1, .slot = 0},
      {.room = "MAP/MAP004.MPD", .zone = 2, .slot = 1}};
  const std::vector<extract::AreaRoomName> names{
      {.zone = 2, .slot = 0, .name = "Wine Cellar"},
      {.zone = 1, .slot = 0, .name = "Wine Cellar"},
      {.zone = 1, .slot = 0, .name = "A Later Entry"},
      {.zone = 3, .slot = 0, .name = "A Later Placement"}};
  const extract::RoomIdentities identities =
      Required(extract::NameRooms(files, placements, names));
  CHECK(
      identities ==
      extract::RoomIdentities{
          {"MAP/MAP001.MPD",
           {.id = "room.wine-cellar", .display_name = "Wine Cellar"}},
          {"MAP/MAP002.MPD",
           {.id = "room.wine-cellar-2", .display_name = "Wine Cellar"}},
          {"MAP/MAP003.MPD", {.id = "room.untitled-003", .display_name = {}}},
          {"MAP/MAP004.MPD", {.id = "room.untitled-004", .display_name = {}}}});
  const std::string* const file =
      extract::RoomFileOf(identities, "room.wine-cellar-2");
  REQUIRE(file != nullptr);
  CHECK(*file == "MAP/MAP002.MPD");
  CHECK(extract::RoomFileOf(identities, "room.map.map002") == nullptr);
}

namespace {
// mapNames' layout: a halfword offset per scene, the first also the scene
// count, then each name as terminated game text on a halfword boundary.
Bytes AreaNames(std::span<const std::string_view> names) {
  std::vector<Bytes> texts;
  for (const std::string_view name : names) {
    Bytes text =
        name.empty()
            ? Bytes{}
            : Required(content::EncodeGameText(name, "test.area-name"));
    if (text.empty() || text.back() != std::byte{0xE7}) {
      text.push_back(std::byte{0xE7});
    }
    if (text.size() % 2 != 0) text.push_back(std::byte{});
    texts.push_back(std::move(text));
  }
  Bytes bytes;
  std::size_t offset = names.size();
  for (const Bytes& text : texts) {
    PutLittle(bytes, static_cast<std::uint32_t>(offset), 2);
    offset += text.size() / 2;
  }
  for (const Bytes& text : texts) {
    bytes.insert(bytes.end(), text.begin(), text.end());
  }
  return bytes;
}
}  // namespace

TEST_CASE("Area names decode by scene, empty where a scene has none",
          "[content-tables][mpd][room]") {
  const std::array<std::string_view, 3> names{"", "Wine Cellar", "Catacombs"};
  const Bytes table = AreaNames(names);
  CHECK(Required(extract::DecodeAreaNames(table)) ==
        std::vector<std::string>{"", "Wine Cellar", "Catacombs"});
  Bytes outside = table;
  outside.at(2) = std::byte{99};
  CHECK(ErrorOf(extract::DecodeAreaNames(outside)) ==
        "scene 1's name offset 99 is outside the names");
  CHECK(ErrorOf(extract::DecodeAreaNames({})) == "no area names");
}

TEST_CASE("Zones take the area name most of their rooms show",
          "[content-tables][mpd][room]") {
  const std::vector<extract::ZoneRooms> zones{
      {.zone = 6, .has_rooms = true},  {.zone = 1, .has_rooms = true},
      {.zone = 2, .has_rooms = true},  {.zone = 3, .has_rooms = true},
      {.zone = 4, .has_rooms = false}, {.zone = 5, .has_rooms = true}};
  const std::vector<std::string> area_names{"", "Wine Cellar", "Catacombs", ""};
  const auto room = [](std::uint32_t zone, std::uint32_t slot) {
    return extract::AreaRoomName{.zone = zone, .slot = slot, .name = "Room"};
  };
  const std::vector<extract::SceneRoomNames> scenes{
      {.scene = 1, .rooms = {room(1, 0), room(1, 1), room(2, 0)}},
      // Zone 2 ties scenes 1 and 2 and takes the lower.
      {.scene = 2, .rooms = {room(1, 2), room(2, 1), room(3, 0), room(5, 3)}},
      // Scene 3 has no name: its rooms name no zone.
      {.scene = 3, .rooms = {room(5, 0), room(5, 1), room(5, 2), room(6, 0)}}};
  const auto named = Required(extract::NameZones(zones, area_names, scenes));
  using Identity = extract::ZoneIdentity;
  CHECK(named ==
        extract::ZoneIdentities{
            {1, Identity{"zone.wine-cellar", "Wine Cellar", 1, false}},
            {2, Identity{"zone.wine-cellar-2", "Wine Cellar", 2, false}},
            {3, Identity{"zone.catacombs", "Catacombs", 3, false}},
            {4, Identity{"zone.unused-004", "", 4, true}},
            {5, Identity{"zone.catacombs-2", "Catacombs", 5, false}},
            {6, Identity{"zone.untitled-006", "", 6, false}}});
}

TEST_CASE("A room an area map names converts under its name",
          "[content-tables][mpd][room]") {
  const ModelRoot root(NamedSources("Wine Cellar"));
  ConvertAll(root);
  const content::ConversionManifest manifest = Manifest(root);
  const content::ConversionOutput* room = manifest.Find("room.wine-cellar");
  REQUIRE(room != nullptr);
  CHECK(room->source == "MAP/MAP001.MPD");
  CHECK(room->files.at(0) == "rooms/wine-cellar/geometry.bin");
  // The id the disc file suggests stays an alias of the room's output.
  const content::ConversionOutput* alias = manifest.Find("room.map.map001");
  REQUIRE(alias != nullptr);
  CHECK(alias->alias_of == "room.wine-cellar");
  CHECK(alias->files.empty());
  content::DataStore::ScopedOverride restore;
  const content::DataStore& store = OpenStore(root);
  CHECK(content::ZoneSlotRoomId(store, 1, 0) == "room.wine-cellar");
  CHECK(Required(content::LoadConvertedRoom(store, "room.wine-cellar"))->id ==
        "room.wine-cellar");
  CHECK(Required(ReadRoomAt(kRoomSector))->id == "room.wine-cellar");
}

TEST_CASE("Zones and rooms refuse an area map they cannot read",
          "[content-tables][mpd][room]") {
  std::vector<extract::SourceFile> sources = Sources(SampleZone());
  const std::array rooms{AreaMapRoom{
      .zone = 1, .map = 1, .name = RoomName("Wine Cellar"), .payload = 99}};
  Bytes arm = AreaMap(rooms);
  arm.resize(20);  // into the payload
  sources.push_back({.path = "SMALL/SCEN001.ARM", .bytes = arm});
  const ModelRoot root(sources);
  VS::test_support::WriteTestFile(root.Root(), content::kActionsPath,
                                  VS::test_support::SyntheticActionsText());
  CHECK_THAT(ErrorOf(extract::ConvertDiscZones(root.Root(), false)),
             ContainsSubstring(
                 "SMALL/SCEN001.ARM: room 0's 99-byte payload does not fit"));
}

namespace {
// Rewrites `root`'s converted rooms as version 3 recorded them: no aliases,
// each under the id and in the directory its disc file suggests.
void RecordDiscFileRoomIds(const ModelRoot& root) {
  content::ConversionManifest manifest = Manifest(root);
  std::erase_if(manifest.outputs, [](const content::ConversionOutput& output) {
    return !output.alias_of.empty();
  });
  for (content::ConversionOutput& output : manifest.outputs) {
    if (output.converter != content::kRoomConverterName) continue;
    const std::string directory = Required(content::RoomDirectoryOf(output.id));
    const std::string legacy =
        std::format("{}/{}", content::kRoomDirectory,
                    fs::path(output.source).stem().string());
    for (std::string& file : output.files) {
      if (file.starts_with(directory + "/")) {
        file.replace(0, directory.size(), legacy);
      }
    }
    output.id =
        Required(content::DiscFileId(content::kRoomIdKind, output.source));
    fs::rename(root.Root() / fs::path(directory),
               root.Root() / fs::path(legacy));
  }
  manifest.converters[std::string(content::kRoomConverterName)] = 3;
  REQUIRE(extract::WriteConversionManifest(root.Root(), manifest).has_value());
}
}  // namespace

TEST_CASE("Rooms converted under their disc file ids move to their names",
          "[content-tables][mpd][room]") {
  const ModelRoot root(Sources(SampleZone()));
  ConvertAll(root);
  RecordDiscFileRoomIds(root);
  // The new version converts again and removes the old files with their
  // directories; the zone texture both versions list stays.
  const auto report = Convert(root);
  CHECK(report.converted == 2);
  CHECK(report.removed == 6);
  CHECK_FALSE(fs::exists(root.Root() / "rooms" / "MAP001"));
  CHECK_FALSE(fs::exists(root.Root() / "rooms" / "MAP002"));
  CHECK(fs::exists(root.Root() / fs::path(kRoomDirectory) / "room.json"));
  CHECK(fs::exists(root.Root() / fs::path(kBound)));
  const content::ConversionManifest upgraded = Manifest(root);
  const content::ConversionOutput* alias = upgraded.Find("room.map.map001");
  REQUIRE(alias != nullptr);
  CHECK(alias->alias_of == kRoomId);
}

TEST_CASE("A room's instance is the game's own copy of its records",
          "[content-tables][mpd][room]") {
  content::ConvertedRoom converted;
  converted.id = "room.entrance-to-darkness";
  converted.room.gameplay.containers.push_back({.tile_x = 3});
  const auto definition =
      std::make_shared<const content::ConvertedRoom>(converted);
  VS::Field::SetCurrentRoomDefinition(definition);
  CHECK(VS::Field::CurrentRoomDefinition() == definition.get());
  VS::Field::RoomInstance* instance = VS::Field::CurrentRoomInstance();
  REQUIRE(instance != nullptr);
  if (instance != nullptr) {
    CHECK(instance->room == definition->room);
    instance->room.gameplay.containers.front().tile_x = 9;
  }
  CHECK(definition->room.gameplay.containers.front().tile_x == 3);

  // The next load starts from the records again.
  VS::Field::SetCurrentRoomDefinition(definition);
  instance = VS::Field::CurrentRoomInstance();
  REQUIRE(instance != nullptr);
  if (instance != nullptr) {
    CHECK(instance->room.gameplay.containers.front().tile_x == 3);
  }
  VS::Field::ClearCurrentRoom();
}

namespace {
// Every polygon's texture page, group by group, triangles before quads.
std::vector<std::uint16_t> TexturePages(const content::RoomGeometry& geometry) {
  std::vector<std::uint16_t> pages;
  for (const content::RoomGeometryGroup& group : geometry.groups) {
    for (const auto* polygons : {&group.triangles, &group.quads}) {
      for (const content::RoomPolygon& polygon : *polygons) {
        pages.push_back(polygon.texture_page);
      }
    }
  }
  return pages;
}
}  // namespace

TEST_CASE("A room's instance moves every polygon's texture page as loads did",
          "[content-tables][mpd][room]") {
  // Relocation now occurs at image binding, never on the instance's records.
  constexpr std::uint16_t kPage = 0x0005;
  constexpr std::uint16_t kLastPages = 0xFFF8;
  content::ConvertedRoom converted;
  converted.id = "room.entrance-to-darkness";
  content::RoomGeometryGroup first;
  first.triangles.push_back({.texture_page = kPage});
  first.quads.push_back({.texture_page = kLastPages});
  content::RoomGeometryGroup second;
  second.quads.push_back({.texture_page = 0});
  converted.room.geometry.groups = {first, second};
  const auto definition =
      std::make_shared<const content::ConvertedRoom>(converted);
  VS::Field::SetCurrentRoomDefinition(definition);
  const VS::Field::RoomInstance* instance = VS::Field::CurrentRoomInstance();
  REQUIRE(instance != nullptr);
  if (instance != nullptr) {
    CHECK(TexturePages(instance->room.geometry) ==
          std::vector<std::uint16_t>{kPage, kLastPages, 0});
    CHECK(instance->group_states.size() == 2);
  }
  // The definition keeps the room file's pages.
  CHECK(TexturePages(definition->room.geometry) ==
        std::vector<std::uint16_t>{kPage, kLastPages, 0});

  // A test's room installs its records as given.
  VS::Field::InstallCurrentRoom(converted.room);
  instance = VS::Field::CurrentRoomInstance();
  REQUIRE(instance != nullptr);
  if (instance != nullptr) {
    CHECK(instance->room.geometry == converted.room.geometry);
  }
  VS::Field::ClearCurrentRoom();
}

TEST_CASE("Clearing the room drops its instance and a test room has none",
          "[content-tables][mpd][room]") {
  content::ConvertedRoom converted;
  converted.id = "room.entrance-to-darkness";
  VS::Field::SetCurrentRoomDefinition(
      std::make_shared<const content::ConvertedRoom>(converted));
  VS::Field::ClearCurrentRoom();
  CHECK(VS::Field::CurrentRoomInstance() == nullptr);
  CHECK(VS::Field::CurrentRoomDefinition() == nullptr);

  // A test's room has no definition.
  VS::Field::InstallCurrentRoom(converted.room);
  CHECK(VS::Field::CurrentRoomInstance() != nullptr);
  CHECK(VS::Field::CurrentRoomDefinition() == nullptr);
  VS::Field::SetCurrentRoomDefinition(nullptr);
  CHECK(VS::Field::CurrentRoomInstance() == nullptr);
}

namespace {
void CheckRoomSound(const VS::Audio::SequenceSoundBinding& binding,
                    const content::RoomGameplay& gameplay, std::size_t slot) {
  REQUIRE(binding.owner != nullptr);
  CHECK(binding.owner == gameplay.sound_effects.at(slot - 1).sequence);
  CHECK(binding.owner->id ==
        std::format("sequence.sfx.{}.sound-{}", kRoomId, slot));
  REQUIRE(binding.owner->program.sounds.size() == 1);
  CHECK(binding.sound ==
        &VS::test_support::Engaged(binding.owner->program.sounds.front()));
  REQUIRE(binding.sound != nullptr);
  CHECK(binding.sound->sample_bank == 199 + slot);
  CHECK(binding.sound->pairs.size() == slot);
}

auto CheckInstalledSounds(const content::RoomGameplay& gameplay) {
  const auto* instance = VS::Field::CurrentRoomInstance();
  REQUIRE(instance != nullptr);
  const auto* bank = instance->sound_bank.get();
  REQUIRE(bank != nullptr);
  CHECK(bank->SoundCount() == 3);
  CHECK(bank->Sound(0).sound == nullptr);
  CheckRoomSound(bank->Sound(1), gameplay, 1);
  const auto second = bank->Sound(2);
  CheckRoomSound(second, gameplay, 2);
  return second;
}
}  // namespace

TEST_CASE("A room's sound bank holds its sound effects as the room file did",
          "[content-tables][mpd][room][sound-effect-bank]") {
  const auto sources = SoundSources();
  const ModelRoot root(sources);
  ConvertAll(root);
  content::DataStore::ScopedOverride restore;
  const auto& store = OpenStore(root);
  auto converted = Required(content::LoadConvertedRoom(store, kRoomId));
  const auto read = content::DirectoryFileReader(root.Root() / kRoomDirectory);
  CHECK(RoomBytes(converted->room, {}, read) == sources.front().bytes);
  VS::Field::SetCurrentRoomDefinition(converted);
  const auto second = CheckInstalledSounds(converted->room.gameplay);
  // A room without sound effects has no bank, as its file had no section.
  converted.reset();
  VS::Field::InstallCurrentRoom({});
  const auto* instance = VS::Field::CurrentRoomInstance();
  REQUIRE(instance != nullptr);
  if (instance != nullptr) {
    CHECK(instance->sound_bank == nullptr);
  }
  VS::Field::ClearCurrentRoom();
  // An in-flight binding still owns its track after the room was freed.
  CHECK(second.sound->sample_bank == 201);
  CHECK(second.owner->program.events.size() == 1);
}

TEST_CASE("Every extracted room loads from its conversion",
          "[content-tables][mpd][room][extract]") {
  const auto directory = VS::test_support::ExtractedRoomFiles();
  if (!directory || VS::test_support::ExtractedRooms().empty()) {
    SKIP("Extracted Native/data is unavailable");
  }
  const fs::path data = directory->parent_path().parent_path();
  content::DataStore::ScopedOverride restore;
  const auto opened = content::DataStore::OpenShared(data);
  INFO(ErrorOf(opened));
  REQUIRE(opened.has_value());
  const content::DataStore* const store = content::DataStore::Get();
  REQUIRE(store != nullptr);
  REQUIRE(store->Conversions() != nullptr);
  for (const auto& extracted : VS::test_support::ExtractedRooms()) {
    CheckExtractedRoom(*store, extracted);
  }
}

TEST_CASE("The room converter refuses bad input before writing",
          "[content-tables][mpd][room]") {
  const ModelRoot root(Sources(SampleZone()));
  // The zone tables come first.
  CHECK_THAT(ErrorOf(extract::ConvertDiscRooms(root.Root(), false)),
             ContainsSubstring("convert the zones first"));
  CHECK_FALSE(fs::exists(root.Root() / "rooms"));

  ConvertZones(root);
  static_cast<void>(Convert(root));
  const auto files = RoomFiles(root);
  const auto manifest = Manifest(root);
  // A room file the codec refuses fails the run and leaves the last one.
  Write(root, "disc/MAP/MAP002.MPD", Bytes(64, std::byte{0xFF}));
  CHECK_THAT(ErrorOf(extract::ConvertDiscRooms(root.Root(), true)),
             ContainsSubstring("MAP/MAP002.MPD"));
  CHECK(RoomFiles(root) == files);
  CHECK(Manifest(root) == manifest);
}
