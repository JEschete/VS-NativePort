#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "Audio/SoundEffectBank.hpp"
#include "Content/ConvertedRooms.hpp"
#include "Content/ConvertedZones.hpp"
#include "Content/DataStore.hpp"
#include "Content/EmbeddedAudio.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"
#include "Content/MpdFile.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/RoomGeometry.hpp"
#include "Content/RoomNavigation.hpp"
#include "Field/LoadedRoom.hpp"
#include "Field/PlatformPlacement.hpp"
#include "Items/ItemRecords.hpp"
#include "Render/RoomDraw.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/MpdRooms.hpp"

// The seeded room cold read (#198, Docs/pipeline/ROOMS_COLD_READ.md): each
// sampled record of the extracted rooms takes the authoring edit its reading
// names, in room.json or geometry.gltf, and the edited room reads as the game
// loads it, writes back to the same files, fits the room file and loads,
// resets and loads again as the instance the game plays. An edit naming an
// enemy the enemy catalog lacks is refused (#199).
namespace {

namespace content = VS::Content;
using JsonPointer = content::JsonDocument::json_pointer;
using Catch::Matchers::ContainsSubstring;
using VS::test_support::ErrorOf;
using VS::test_support::Required;

constexpr std::string_view kExtras = "/extras/vs";

// Applies `edit` to `document` once its value there is the one the cold read
// recorded: {pointer, from, to} sets the value.
void ApplyEdit(content::JsonDocument& document,
               const content::JsonDocument& edit) {
  const JsonPointer pointer(edit.at("pointer").get<std::string>());
  CAPTURE(pointer.to_string());
  REQUIRE(document.contains(pointer));
  content::JsonDocument& value = document.at(pointer);
  REQUIRE(edit.at("to") != edit.at("from"));
  REQUIRE(value == edit.at("from"));
  value = edit.at("to");
}

// Applies the record's edits to `document`, the file holding the record. Each
// edit changes the sampled record: a member under the object whose extras the
// record names, or under the record itself.
void EditRecord(content::JsonDocument& document,
                const content::JsonDocument& record) {
  const auto pointer = record.at("record").get<std::string>();
  REQUIRE(document.contains(JsonPointer(pointer)));
  std::string_view owner = pointer;
  if (owner.ends_with(kExtras)) owner.remove_suffix(kExtras.size());
  REQUIRE(!record.at("edits").empty());
  for (const content::JsonDocument& edit : record.at("edits")) {
    CHECK(edit.at("pointer").get<std::string>().starts_with(owner));
    ApplyEdit(document, edit);
  }
}

// `read`, serving `bytes` as file `name`.
content::ImageFileReader Serving(content::ImageFileReader read,
                                 std::string name,
                                 std::vector<std::byte> bytes) {
  return [read = std::move(read), name = std::move(name),
          bytes = std::move(bytes)](
             const std::string& file) -> content::ImageFileBytes {
    if (file == name) return bytes;
    return read(file);
  };
}

// The room source with the record's edits made to the file holding it.
content::ConvertedRoomSource EditedSource(content::ConvertedRoomSource source,
                                          const content::JsonDocument& record) {
  const auto file = record.at("file").get<std::string>();
  if (file == content::kRoomFile) {
    EditRecord(source.json, record);
    return source;
  }
  REQUIRE(file == content::kRoomGeometryGltf);
  const content::ImageFileBytes bytes = source.read(file);
  if (!bytes) {
    FAIL("cannot read " << file);
    return source;
  }
  content::JsonDocument gltf = Required(content::ParseJsonText(*bytes, file));
  EditRecord(gltf, record);
  const std::string text = content::FormatJsonText(gltf);
  const auto edited = std::as_bytes(std::span(text));
  source.read = Serving(std::move(source.read), file,
                        std::vector<std::byte>(edited.begin(), edited.end()));
  return source;
}

// The edited room writes back to the room.json its author wrote, and its
// files read back to the room.
void CheckWritesBack(const content::ConvertedRoomSource& source,
                     const content::ConvertedRoom& room) {
  const std::string display_name(content::kDisplayName);
  const content::JsonDocument* const name = source.json.contains(display_name)
                                                ? &source.json.at(display_name)
                                                : nullptr;
  const auto json = Required(content::RoomJson(
      source.id, room.room, source.references,
      name != nullptr ? name->get<std::string>() : std::string{}));
  CHECK(json == source.json);
  content::RoomGeometryGltfSpec spec;
  spec.textures = source.textures;
  auto files = Required(content::RoomFiles(room.room, source.references, spec));
  for (const auto& effect : room.room.gameplay.sound_effects) {
    const auto text = Required(content::FormatAudioSequence(*effect.sequence));
    const auto bytes = std::as_bytes(std::span(text));
    files.push_back(
        {content::EmbeddedAudioPath(effect.id), {bytes.begin(), bytes.end()}});
  }
  const auto read = Required(content::RoomOf(json, source.references,
                                             content::FileListReader(files),
                                             source.textures, source.where));
  CHECK(read.id == source.id);
  CHECK(read.room == room.room);
}

// The edited room fits the room file it was converted from: its canonical
// encoding decodes to it.
void CheckFitsRoomFile(const content::RoomDefinition& room,
                       const content::ConvertedRoomSource& source) {
  const auto& backgrounds = VS::test_support::ExtractedBackgroundIds();
  const auto file =
      Required(content::EncodeRoom(room, nullptr, backgrounds, source.read));
  const auto bytes = Required(content::EncodeMpdFile(file));
  const auto decoded = Required(content::DecodeRoom(
      Required(content::DecodeMpdFile(bytes)), backgrounds, source.id));
  auto decoded_records = room;
  for (auto& placement : decoded_records.gameplay.placements) {
    if (auto* enemy = std::get_if<content::RoomEnemyPlacement>(&placement)) {
      enemy->enemy_id.clear();
    }
  }
  CHECK(decoded.room == decoded_records);
}

struct PlatformState {
  content::RoomMovingPlatform record;
  decltype(VS::Field::MovingPlatform::waypoints) waypoints{};
  decltype(VS::Field::MovingPlatform::segments) segments{};
  VS::Field::MovingPlatformWaypointState path;
  content::RoomTileCell deck_cell;
  bool operator==(const PlatformState&) const = default;
};

// What a load builds that play changes.
struct LoadedState {
  content::RoomDefinition room;
  std::vector<VS::Render::RoomGroupState> group_states;
  bool heights = false;
  std::vector<content::AudioSequence> sound_bank;
  std::vector<VS::Items::TreasureChest> chests;
  std::vector<std::pair<content::RoomFloorTrigger, std::uint8_t>> triggers;
  std::vector<std::pair<content::RoomLockTrigger, content::RoomLockKind>> locks;
  std::vector<PlatformState> platforms;
  std::vector<bool> minimap_visited;
  std::vector<std::uint8_t> placement_hidden;
  bool operator==(const LoadedState&) const = default;
};

LoadedState StateOf(const VS::Field::RoomInstance& instance) {
  LoadedState state{.room = instance.room,
                    .group_states = instance.group_states,
                    .heights = instance.heights.has_value(),
                    .sound_bank = {},
                    .chests = instance.chests,
                    .triggers = {},
                    .locks = {},
                    .platforms = {},
                    .minimap_visited = instance.minimap_visited,
                    .placement_hidden = instance.placement_hidden};
  const auto& effects = instance.room.gameplay.sound_effects;
  REQUIRE((instance.sound_bank == nullptr) == effects.empty());
  if (instance.sound_bank != nullptr) {
    CHECK(instance.sound_bank->Sound(0).sound == nullptr);
    for (std::size_t i = 0; i < effects.size(); ++i) {
      const auto binding = instance.sound_bank->Sound(i + 1);
      REQUIRE(binding.owner != nullptr);
      CHECK(binding.owner == effects[i].sequence);
      CHECK(binding.sound ==
            &VS::test_support::Engaged(binding.owner->program.sounds.at(0)));
      state.sound_bank.push_back(*binding.owner);
    }
  }
  for (const VS::Field::FloorTrigger& trigger : instance.floor_triggers) {
    state.triggers.emplace_back(trigger.record, trigger.activation);
  }
  for (const VS::Field::LockTrigger& lock : instance.lock_triggers) {
    state.locks.emplace_back(lock.record, lock.lock);
  }
  for (const VS::Field::MovingPlatform& platform : instance.moving_platforms) {
    state.platforms.push_back({.record = platform.record,
                               .waypoints = platform.waypoints,
                               .segments = platform.segments,
                               .path = platform.path,
                               .deck_cell = platform.deck_cell});
  }
  return state;
}

// The current room's state, failing the test when no room is loaded.
LoadedState CurrentState() {
  const VS::Field::RoomInstance* const instance =
      VS::Field::CurrentRoomInstance();
  if (instance == nullptr) {
    FAIL("no room is loaded");
    return {};
  }
  return StateOf(*instance);
}

// The edited room loads as the game's instance of it, the edit reaching the
// instance; a load after play changed the instance, and after the room was
// freed, starts from the edited records again; and the original room loads as
// it did, untouched by the edit.
void CheckLoads(const content::SharedRoom& original,
                const content::SharedRoom& edited) {
  VS::Field::SetCurrentRoomDefinition(original);
  const LoadedState unedited = CurrentState();
  CHECK(unedited.room == original->room);

  VS::Field::SetCurrentRoomDefinition(edited);
  CHECK(VS::Field::CurrentRoomDefinition() == edited.get());
  const LoadedState loaded = CurrentState();
  CHECK(loaded.room == edited->room);

  // Play changes the instance; the next load starts from the records.
  if (VS::Field::RoomInstance* const instance =
          VS::Field::CurrentRoomInstance()) {
    instance->room = {};
    instance->group_states.clear();
    instance->chests.clear();
    instance->floor_triggers.clear();
    instance->moving_platforms.clear();
  }
  VS::Field::SetCurrentRoomDefinition(edited);
  CHECK(CurrentState() == loaded);

  VS::Field::SetCurrentRoomDefinition(nullptr);
  CHECK(VS::Field::CurrentRoomInstance() == nullptr);
  VS::Field::SetCurrentRoomDefinition(edited);
  CHECK(CurrentState() == loaded);

  VS::Field::SetCurrentRoomDefinition(original);
  CHECK(CurrentState() == unedited);
  VS::Field::ClearCurrentRoom();
}

void CheckColdReadEdit(const content::DataStore& store,
                       const content::JsonDocument& record) {
  const auto room_id = record.at("room").get<std::string>();
  CAPTURE(room_id, record.at("record").get<std::string>());
  const content::ConvertedRoomSource source =
      Required(content::ReadConvertedRoomSource(store, room_id));
  const content::SharedRoom original =
      Required(content::ConvertedRoomOf(source));

  const content::ConvertedRoomSource edited_source =
      EditedSource(source, record);
  const content::SharedRoom edited =
      Required(content::ConvertedRoomOf(edited_source));
  CHECK(edited->room != original->room);
  CheckWritesBack(edited_source, *edited);
  CheckFitsRoomFile(edited->room, edited_source);
  CheckLoads(original, edited);
}

// The extracted data as the shared store, skipping the test without it; the
// caller holds a ScopedOverride.
const content::DataStore& ExtractedStore() {
  const auto directory = VS::test_support::ExtractedRoomFiles();
  if (!directory) SKIP("Extracted Native/data is unavailable");
  const std::filesystem::path data = directory->parent_path().parent_path();
  const auto opened = content::DataStore::OpenShared(data);
  INFO(ErrorOf(opened));
  REQUIRE(opened.has_value());
  const content::DataStore* const store = content::DataStore::Get();
  REQUIRE(store != nullptr);
  return *store;
}

}  // namespace

TEST_CASE("Scene roles preserve saved slots without merging empty rooms",
          "[room][world-roles][extract]") {
  content::DataStore::ScopedOverride restore;
  const auto& store = ExtractedStore();
  const auto* manifest = store.Conversions();
  if (!manifest) FAIL("missing world registrations");
  const auto target = [manifest](std::string_view alias) {
    const auto* entry = manifest->Find(alias);
    REQUIRE(entry != nullptr);
    return entry->alias_of;
  };
  constexpr int kEpilogueZone = 67;
  const auto id = Required(content::ZoneSlotRoomId(store, kEpilogueZone, 0));
  CHECK(id == "room.scene-secondary-residence-one-week-later");
  CHECK(target("room.untitled-138") == id);
  CHECK(target("room.map.map138") == id);
  CHECK(target("zone.untitled-067") ==
        "zone.scene-secondary-residence-one-week-later");
  CHECK(target("room.untitled-418") != target("room.untitled-419"));
  CHECK_FALSE(content::LoadConvertedRoom(store, "room.untitled-138"));
}

TEST_CASE("Each seeded room cold-read edit reads back and loads",
          "[content-tables][mpd][room][extract]") {
  content::DataStore::ScopedOverride restore;
  const content::DataStore& store = ExtractedStore();
  const content::JsonDocument fixture =
      VS::test_support::JsonFixture("rooms/cold-read-edits.json");
  const content::JsonDocument& records = fixture.at("records");
  // Five records from each family.
  CHECK(records.size() == 20);
  for (const content::JsonDocument& record : records) {
    CheckColdReadEdit(store, record);
  }
}

TEST_CASE("Seeded trigger edits round trip through the live room instance",
          "[room-play][scene-authoring][extract]") {
  content::DataStore::ScopedOverride restore;
  const auto& store = ExtractedStore();
  const auto fixture =
      VS::test_support::JsonFixture("rooms/cold-read-edits.json");
  REQUIRE(fixture.at("conditions").size() == 5);
  for (const auto& record : fixture.at("conditions")) {
    CheckColdReadEdit(store, record);
  }
}

TEST_CASE("A converted room refuses an enemy the enemy catalog lacks",
          "[content-tables][mpd][room][extract]") {
  content::DataStore::ScopedOverride restore;
  const content::ConvertedRoomSource source =
      Required(content::ReadConvertedRoomSource(
          ExtractedStore(), "room.passage-of-the-refugees-alternate"));
  REQUIRE(source.enemies != nullptr);
  // A placement an author points at an enemy the catalog does not define.
  content::ConvertedRoomSource misnamed = source;
  content::JsonDocument& enemy =
      misnamed.json.at("gameplay").at("placements").at(0).at("enemy");
  REQUIRE(enemy == "enemy.bat");
  enemy = "enemy.no-such-enemy";
  CHECK_THAT(ErrorOf(content::ConvertedRoomOf(misnamed)),
             ContainsSubstring(
                 "placements record 0 places enemy.no-such-enemy, which "
                 "catalogs/enemies/enemies.csv does not define (name an enemy "
                 "it defines, or have its "
                 "catalogs/enemies/enemy-imports.csv row name one and rerun "
                 "VS.Extract rooms <dir>, replacing the rooms' edits)"));
  // Without the catalog, the room is refused for it, not for the templates
  // whose enemy-imports rows only the catalog holds.
  content::ConvertedRoomSource uncataloged = source;
  uncataloged.enemies = nullptr;
  CHECK_THAT(ErrorOf(content::ConvertedRoomOf(uncataloged)),
             ContainsSubstring("placements record 0 places enemy.bat, but the "
                               "data has no enemy catalog (run VS.Extract "
                               "enemies <dir> <bindings.csv>)"));
}
