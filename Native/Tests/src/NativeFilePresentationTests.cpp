#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iterator>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "Content/ActionCatalog.hpp"
#include "Content/AreaMap.hpp"
#include "Content/DataStore.hpp"
#include "Content/GameTextCodec.hpp"
#include "Content/MpdFile.hpp"
#include "Content/NativeText.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/RoomNavigation.hpp"
#include "Content/ZndFile.hpp"
#include "Core/Text/TextCode.hpp"
#include "Extract/AreaMapConversion.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/EffectPackageConversion.hpp"
#include "Extract/RoomConversion.hpp"
#include "Extract/ZndConversion.hpp"
#include "Menu/FilesLive.hpp"
#include "Menu/FilesLiveState.hpp"
#include "Save/MenuAssetsLive.hpp"
#include "Save/NativeFilePresentation.hpp"
#include "TestSupport/ActionRoot.hpp"
#include "TestSupport/AreaScenes.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/RoomInstances.hpp"
#include "TestSupport/ScratchDataRoot.hpp"
#include "Title/SaveFiles.hpp"
#include "nlohmann/json.hpp"

// The save summary's room name, from the scene's converted area map (#201), and
// its artwork, from the save point of the converted room the saved zone slot
// holds (#198).
namespace {
namespace fs = std::filesystem;
namespace Save = VS::Game::Save;
namespace content = VS::Content;
using Catch::Matchers::ContainsSubstring;
using VS::test_support::ModelRoot;
using VS::test_support::Required;

constexpr std::uint16_t kZone = 9;
constexpr std::uint16_t kRoomSlot = 5;
constexpr std::size_t kZoneSlots = 6;
constexpr std::uint32_t kSaveId = 2;
constexpr int kSaveArtwork = 1;  // kSaveId - 1
constexpr std::string_view kRoomFile = "MAP/MAP014.MPD";
constexpr std::string_view kArmFile = "SMALL/SCEN001.ARM";
constexpr std::string_view kNamesFile = "MENU/MENU5.PRG";

content::RoomFloorTrigger SavePoint(std::uint32_t id, std::int32_t x = 0) {
  content::RoomFloorTrigger trigger;
  trigger.tile.x = x;
  trigger.kind = content::RoomFloorTriggerKind::kSavePoint;
  trigger.save_point_id = id;
  return trigger;
}

// A two-tile room with save point kSaveId on its first tile; both tiles are
// trigger cells.
content::RoomDefinition SavePointRoom() {
  content::RoomDefinition room = VS::test_support::CollisionRoom(
      VS::test_support::FlatCollision(2, 1, 0, 0, 0),
      {{.room_trigger = true}, {.room_trigger = true}});
  room.navigation.floor_triggers = {SavePoint(kSaveId)};
  return room;
}

// Zone 9's room slot 5 holds MAP014, converted from `room`, as the save's
// location; scene 1's area map, converted from its ARM, names it.
struct ContentFixture {
  static constexpr std::size_t kArmNameBytes = 32;
  std::optional<ModelRoot> root;
  content::DataStore::ScopedOverride restore;
  Save::Document document;
  content::NativeText name;
  // The ARM room's name slot; none leaves the ARM without a name table.
  std::optional<std::vector<std::byte>> arm_name;
  // A name authored in the converted area map in place of the ARM's.
  std::optional<std::string> authored_name;
  std::uint16_t arm_zone = kZone;
  std::uint16_t arm_slot = kRoomSlot;
  content::RoomDefinition room = SavePointRoom();

  ContentFixture() {
    document.state.location.zone = kZone;
    document.state.location.room = kRoomSlot;
    document.state.location.scene = 1;
    // Real ARM text framing, embedded zero digit, spacing and high-bit glyph.
    constexpr std::array<unsigned char, 14> kEncoded{
        0xF8, 0, 0xFB, 4, 0xFB, 6, 0x20, 0xFA, 3, 0, 0x8F, 0x53, 0x28, 0xE7};
    arm_name.emplace(kArmNameBytes);
    std::ranges::transform(
        kEncoded, arm_name->begin(),
        [](unsigned char value) { return static_cast<std::byte>(value); });
    const auto accent = content::GameGlyphIdentity(0x53);
    if (!accent) FAIL("missing test glyph");
    name = {{content::TextTokenKind::kGlyph, "W"},
            {content::TextTokenKind::kSpacing, {}, 3},
            {content::TextTokenKind::kGlyph, "0"},
            {content::TextTokenKind::kGlyph, " "},
            {content::TextTokenKind::kGlyph, *accent},
            {content::TextTokenKind::kGlyph, "e"}};
  }

  std::vector<std::byte>& ArmName() {
    if (!arm_name) throw std::logic_error("the ARM room has no name slot");
    return *arm_name;
  }

  // The save, and the ARM record naming it, at `zone`'s room slot `slot`.
  void MoveTo(std::uint16_t zone, std::uint16_t slot) {
    document.state.location.zone = zone;
    document.state.location.room = slot;
    arm_zone = zone;
    arm_slot = slot;
  }

  // Converts the zone and the room, then opens the root as the data store.
  void Open() {
    const auto mpd = Required(
        content::EncodeMpdFile(Required(content::EncodeRoom(room, nullptr))));
    const auto sectors =
        (mpd.size() + ModelRoot::kSectorBytes - 1) / ModelRoot::kSectorBytes;
    content::ZndFile zone;
    zone.rooms.resize(kZoneSlots);
    zone.rooms.at(kRoomSlot) = {
        .sector = static_cast<std::int32_t>(ModelRoot::kFirstLba),
        .bytes = static_cast<std::int32_t>(sectors * ModelRoot::kSectorBytes)};
    std::optional<std::span<const std::byte>> arm_slot_name;
    if (arm_name) arm_slot_name = *arm_name;
    const auto arm = VS::test_support::OneRoomAreaFile(
        static_cast<std::int16_t>(arm_zone),
        static_cast<std::int16_t>(arm_slot), arm_slot_name);
    // The action table's source, which a trap's action id depends on.
    const std::string executable =
        VS::test_support::SyntheticActionExecutable();
    const auto executable_bytes = std::as_bytes(std::span(executable));
    const fs::path& data_root =
        root
            .emplace(std::vector<VS::Extract::SourceFile>{
                {.path = std::string(kRoomFile), .bytes = mpd},
                {.path = std::string(kArmFile), .bytes = arm},
                {.path = std::string(kNamesFile),
                 .bytes = VS::test_support::AreaNamesProgram()},
                {.path = "MAP/ZONE009.ZND",
                 .bytes = Required(content::EncodeZndFile(zone))},
                {.path = std::string(content::kActionSource),
                 .bytes = {executable_bytes.begin(), executable_bytes.end()}}})
            .Root();
    VS::test_support::WriteTestFile(data_root, content::kActionsPath,
                                    VS::test_support::SyntheticActionsText());
    static_cast<void>(
        Required(VS::Extract::ConvertDiscZones(data_root, false)));
    static_cast<void>(
        Required(VS::Extract::ConvertDiscRooms(data_root, false)));
    static_cast<void>(
        Required(VS::Extract::ConvertDiscAreaMaps(data_root, false)));
    static_cast<void>(
        Required(VS::Extract::ConvertDiscEffects(data_root, false)));
    if (authored_name) Author(data_root, *authored_name);
    REQUIRE(content::DataStore::Open(data_root).has_value());
    REQUIRE(content::DataStore::Get() != nullptr);
  }

  // Renames the converted area map's room, as a modder edits its JSON, and
  // takes the native label as the expected summary name.
  void Author(const fs::path& data_root, const std::string& markup) {
    const std::string path = content::AreaMapPath("area.unused-001");
    auto area =
        nlohmann::json::parse(VS::test_support::ReadTestFile(data_root / path));
    REQUIRE(area.at("rooms").size() == 1);
    area.at("rooms").at(0).at("name") = markup;
    VS::test_support::WriteTestFile(data_root, path, area.dump(1));
    name = Required(content::ParseNativeText(markup, "authored name"));
  }
};
}  // namespace

TEST_CASE("Native file summary keeps the area map's glyph bytes and artwork",
          "[save-presentation]") {
  ContentFixture fixture;
  fixture.Open();
  const auto described = Save::DescribeNativeFile(fixture.document);
  INFO("DescribeNativeFile: " << (described ? "success" : described.error()));
  REQUIRE(described.has_value());
  CHECK(described->room_name == fixture.name);
  CHECK(described->location_artwork == kSaveArtwork);
  CHECK(fixture.document.state.location.zone == kZone);
  CHECK(fixture.document.state.location.room == kRoomSlot);
  CHECK(fixture.document.state.location.scene == 1);
  const auto repeated = Save::DescribeNativeFile(fixture.document);
  INFO("Repeated DescribeNativeFile: " << (repeated ? "success"
                                                    : repeated.error()));
  REQUIRE(repeated.has_value());
  CHECK(repeated->room_name == described->room_name);
  CHECK(repeated->location_artwork == described->location_artwork);
}

TEST_CASE("Native file summary names a room past the disc's 32 name bytes",
          "[save-presentation]") {
  ContentFixture fixture;
  fixture.authored_name =
      "Worker's Breakroom{spacing:256}by the Wine Guild Hall";
  fixture.Open();
  REQUIRE(fixture.name.size() > ContentFixture::kArmNameBytes);
  const auto described = Save::DescribeNativeFile(fixture.document);
  INFO("DescribeNativeFile: " << (described ? "success" : described.error()));
  REQUIRE(described.has_value());
  CHECK(described->room_name == fixture.name);
  CHECK(described->location_artwork == kSaveArtwork);
}

TEST_CASE("Native file summary does not invent artwork for arbitrary rooms",
          "[save-presentation]") {
  ContentFixture fixture;
  auto& triggers = fixture.room.navigation.floor_triggers;
  SECTION("A trap is not a save point") {
    triggers.at(0).kind = content::RoomFloorTriggerKind::kTrap;
    triggers.at(0).save_point_id = 0;
    triggers.at(0).trap_kind = 2;
  }
  SECTION("Save points naming different artwork name none") {
    triggers.push_back(SavePoint(kSaveId + 1, 1));
  }
  SECTION("A save point past the artwork has none") {
    triggers.at(0).save_point_id = 49;
  }
  fixture.Open();
  const auto described = Save::DescribeNativeFile(fixture.document);
  INFO("DescribeNativeFile: " << (described ? "success" : described.error()));
  REQUIRE(described.has_value());
  CHECK(described->room_name == fixture.name);
  CHECK(described->location_artwork == -1);
}

TEST_CASE("Native file summary rejects missing or inconsistent names",
          "[save-presentation]") {
  ContentFixture fixture;
  // The area converter keeps a name the text codec cannot read as the ARM's
  // bytes in its import, leaving the room unnamed.
  bool remove_area = false;
  SECTION("The selected room must occur in its scene") {
    fixture.document.state.location.room = 4;
  }
  SECTION("Names must terminate inside their own 32 bytes") {
    std::ranges::fill(fixture.ArmName(), std::byte{10});
  }
  SECTION("A name table must be present") { fixture.arm_name.reset(); }
  SECTION("Control operands may not escape the name record") {
    std::ranges::fill(fixture.ArmName(), std::byte{10});
    fixture.ArmName().back() =
        static_cast<std::byte>(VS::Core::TextCode::kSpacing);
  }
  SECTION("A different scene must not use a stale current-room name") {
    fixture.document.state.location.scene = 2;
  }
  SECTION("The area map must read from its conversion") { remove_area = true; }
  fixture.Open();
  REQUIRE(fixture.root.has_value());
  if (remove_area && fixture.root) {
    REQUIRE(fs::remove(fixture.root->Root() /
                       content::AreaMapPath("area.unused-001")));
  }
  const auto described = Save::DescribeNativeFile(fixture.document);
  INFO("DescribeNativeFile: " << (described ? "success" : described.error()));
  REQUIRE_FALSE(described.has_value());
  CHECK_FALSE(described.error().empty());
}

TEST_CASE("Native file summary refuses a location without a converted room",
          "[save-presentation]") {
  ContentFixture fixture;
  bool remove_room = false;
  std::string error;
  SECTION("The zone tables must hold the saved zone") {
    fixture.MoveTo(kZone + 1U, kRoomSlot);
    error = "the zone tables hold no zone 10";
  }
  SECTION("The saved zone must have the saved slot") {
    fixture.MoveTo(kZone, static_cast<std::uint16_t>(kZoneSlots));
    error = "zone.untitled-009 has no room slot 6";
  }
  SECTION("The saved slot must hold a room") {
    fixture.MoveTo(kZone, kRoomSlot - 1U);
    error = "zone.untitled-009 room slot 4 is empty";
  }
  SECTION("The room must read from its conversion") { remove_room = true; }
  fixture.Open();
  REQUIRE(fixture.root.has_value());
  if (remove_room && fixture.root) {
    const std::string room_json =
        VS::test_support::NamedRoomJson(fixture.root->Root(), kRoomFile);
    REQUIRE(fs::remove(fixture.root->Root() / fs::path(room_json)));
    error = "cannot read " + room_json;
  }
  const auto described = Save::DescribeNativeFile(fixture.document);
  REQUIRE_FALSE(described.has_value());
  CHECK_THAT(described.error(), ContainsSubstring("save summary: "));
  CHECK_THAT(described.error(), ContainsSubstring(error));
}

TEST_CASE("Native file drawing is inert outside the original asset lifetime",
          "[save-presentation]") {
  REQUIRE(VS::Save::MemoryCard::LiveSaveScreenAssets() == nullptr);
  const auto before_menu = VS::Menu::Files::LiveFilesState().elements[0];
  const auto before_title = VS::Title::fileMenuElements[0];
  const int menu_cursor = VS::Menu::Files::selectCursorXy;
  const int title_cursor = VS::Title::selectionCursorPosition;
  Save::DrawNativeFileScreen({});
  Save::NativeFileScreen title;
  title.title = true;
  title.confirmation = true;
  Save::DrawNativeFileScreen(title);
  CHECK(VS::Menu::Files::LiveFilesState().elements[0] == before_menu);
  CHECK(VS::Title::fileMenuElements[0] == before_title);
  CHECK(VS::Menu::Files::selectCursorXy == menu_cursor);
  CHECK(VS::Title::selectionCursorPosition == title_cursor);
}
