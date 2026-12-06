#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "Content/ActionCatalog.hpp"
#include "Content/DataStore.hpp"
#include "Content/MpdFile.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/RoomNavigation.hpp"
#include "Content/ZndFile.hpp"
#include "Core/Text/TextCode.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/RoomConversion.hpp"
#include "Extract/ZndConversion.hpp"
#include "Field/MinimapScene.hpp"
#include "Menu/FilesLive.hpp"
#include "Menu/FilesLiveState.hpp"
#include "Save/MenuAssetsLive.hpp"
#include "Save/NativeFilePresentation.hpp"
#include "TestSupport/ActionRoot.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/RoomInstances.hpp"
#include "TestSupport/ScratchDataRoot.hpp"
#include "Title/SaveFiles.hpp"

// The save summary's room name, from the scene's ARM, and its artwork, from
// the save point of the converted room the saved zone slot holds (#198).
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
// The first ARM room record's zone and map (slot + 1) fields.
constexpr std::size_t kArmZoneAt = 12;
constexpr std::size_t kArmMapAt = 14;

template <typename T>
void Append(std::vector<std::uint8_t>& bytes, const T& value) {
  const auto* start = reinterpret_cast<const std::uint8_t*>(&value);
  bytes.insert(bytes.end(), start, start + sizeof(value));
}

template <typename T>
void Replace(std::vector<std::uint8_t>& bytes, std::size_t offset,
             const T& value) {
  REQUIRE(offset <= bytes.size());
  REQUIRE(sizeof(value) <= bytes.size() - offset);
  std::memcpy(bytes.data() + offset, &value, sizeof(value));
}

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
// location; scene 1's ARM names it.
struct ContentFixture {
  std::optional<ModelRoot> root;
  content::DataStore::ScopedOverride restore;
  Save::Document document;
  std::array<char, 32> name{};
  std::vector<std::uint8_t> arm;
  content::RoomDefinition room = SavePointRoom();

  ContentFixture() {
    document.state.location.zone = kZone;
    document.state.location.room = kRoomSlot;
    document.state.location.scene = 1;
    // Real ARM text framing, embedded zero digit, spacing and high-bit glyph.
    const std::array<unsigned char, 14> encoded{
        0xF8, 0, 0xFB, 4, 0xFB, 6, 0x20, 0xFA, 3, 0, 0x8F, 0x53, 0x28, 0xE7};
    std::transform(
        encoded.begin(), encoded.end(), name.begin(),
        [](unsigned char value) { return static_cast<char>(value); });
    Append(arm, std::uint32_t{1});
    // Empty room geometry: vertex count and five primitive counts.
    Append(arm, VS::Field::MapRoomRecord{0, 24, kZone, kRoomSlot + 1});
    for (int index = 0; index < 6; ++index) Append(arm, std::uint32_t{0});
    VS::Field::MapRoomName room_name{};
    std::copy(name.begin(), name.end(), room_name.name.begin());
    room_name.previous = -1;
    room_name.next = -1;
    Append(arm, room_name);
  }

  // The save, and the ARM record naming it, at `zone`'s room slot `slot`.
  void MoveTo(std::uint16_t zone, std::uint16_t slot) {
    document.state.location.zone = zone;
    document.state.location.room = slot;
    Replace(arm, kArmZoneAt, static_cast<std::int16_t>(zone));
    Replace(arm, kArmMapAt, static_cast<std::int16_t>(slot + 1));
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
    const auto arm_bytes = std::as_bytes(std::span(arm));
    // The action table's source, which a trap's action id depends on.
    const std::string executable =
        VS::test_support::SyntheticActionExecutable();
    const auto executable_bytes = std::as_bytes(std::span(executable));
    root.emplace(std::vector<VS::Extract::SourceFile>{
        {.path = std::string(kRoomFile), .bytes = mpd},
        {.path = std::string(kArmFile),
         .bytes = {arm_bytes.begin(), arm_bytes.end()}},
        {.path = "MAP/ZONE009.ZND",
         .bytes = Required(content::EncodeZndFile(zone))},
        {.path = std::string(content::kActionSource),
         .bytes = {executable_bytes.begin(), executable_bytes.end()}}});
    VS::test_support::WriteTestFile(root->Root(), content::kActionsPath,
                                    VS::test_support::SyntheticActionsText());
    static_cast<void>(
        Required(VS::Extract::ConvertDiscZones(root->Root(), false)));
    static_cast<void>(
        Required(VS::Extract::ConvertDiscRooms(root->Root(), false)));
    REQUIRE(content::DataStore::Open(root->Root()).has_value());
    REQUIRE(content::DataStore::Get() != nullptr);
  }

  // Rewrites the extracted ARM from `arm` after Open, past room naming,
  // which reads it at conversion; the same size keeps files.tsv valid.
  void RewriteArm() const {
    REQUIRE(root.has_value());
    if (!root) return;
    std::ofstream output(root->Root() / "disc" / fs::path(kArmFile),
                         std::ios::binary | std::ios::trunc);
    output.write(reinterpret_cast<const char*>(arm.data()),
                 static_cast<std::streamsize>(arm.size()));
    REQUIRE(output.good());
  }
};
}  // namespace

TEST_CASE("Native file summary owns original ARM glyph bytes and artwork",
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
  // Room naming refuses a malformed ARM at conversion, so a defect the save
  // summary must catch on its own is written after it.
  bool corrupt_after_open = false;
  SECTION("The selected room must occur in its scene") {
    fixture.document.state.location.room = 4;
  }
  SECTION("Names must terminate inside their own 32 bytes") {
    std::fill(fixture.arm.end() - sizeof(VS::Field::MapRoomName),
              fixture.arm.end() - 4, std::uint8_t{10});
  }
  SECTION("A name table must be present") {
    fixture.arm.resize(fixture.arm.size() - sizeof(VS::Field::MapRoomName));
  }
  SECTION("Control operands may not escape the name record") {
    const auto offset = fixture.arm.size() - sizeof(VS::Field::MapRoomName);
    auto name = std::span(fixture.arm).subspan(offset, 32);
    std::fill(name.begin(), name.end(), std::uint8_t{10});
    fixture.arm[offset + 31] = VS::Core::TextCode::kSpacing;
  }
  SECTION("A different scene must not use a stale current-room name") {
    fixture.document.state.location.scene = 2;
  }
  SECTION("Malformed room payloads are rejected by the existing ARM parser") {
    corrupt_after_open = true;
  }
  fixture.Open();
  if (corrupt_after_open) {
    Replace(fixture.arm, 8, std::uint32_t{0xFFFFFFFF});
    fixture.RewriteArm();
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
    error = "the zone tables hold no zone.map.zone010";
  }
  SECTION("The saved zone must have the saved slot") {
    fixture.MoveTo(kZone, static_cast<std::uint16_t>(kZoneSlots));
    error = "zone.map.zone009 has no room slot 6";
  }
  SECTION("The saved slot must hold a room") {
    fixture.MoveTo(kZone, kRoomSlot - 1U);
    error = "zone.map.zone009 room slot 4 is empty";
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
  CHECK(std::memcmp(&before_title, &VS::Title::fileMenuElements[0],
                    sizeof(before_title)) == 0);
  CHECK(VS::Menu::Files::selectCursorXy == menu_cursor);
  CHECK(VS::Title::selectionCursorPosition == title_cursor);
}
