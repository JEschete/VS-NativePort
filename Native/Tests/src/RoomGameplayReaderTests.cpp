#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <type_traits>
#include <variant>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/DataStore.hpp"
#include "Content/MpdFile.hpp"
#include "Content/RoomGameplay.hpp"
#include "Event/RoomTriggers.hpp"
#include "Field/MinimapScene.hpp"
#include "Field/Mpd.hpp"
#include "Items/ChestLoot.hpp"
#include "Items/InventoryModel.hpp"
#include "Items/ItemRecords.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/MpdRooms.hpp"

// The gameplay records against the native readers' field records and the
// explicit loot import offsets of the same bytes (#198).
namespace {

namespace content = VS::Content;
using VS::test_support::ExtractedRoom;
using VS::test_support::ExtractedRooms;
using VS::test_support::Required;

constexpr std::int16_t kNoFallRoom = -1;
constexpr std::int32_t kNoFreezeEffect = -1;

template <typename Record>
Record RecordAt(std::span<const std::byte> bytes, std::size_t index) {
  static_assert(std::is_trivially_copyable_v<Record>);
  Record record{};
  std::memcpy(&record, bytes.data() + index * sizeof(Record), sizeof(Record));
  return record;
}

content::RoomGameplay Records(const ExtractedRoom& room) {
  CAPTURE(room.name);
  return Required(content::DecodeRoomGameplay(
                      room.file, VS::test_support::ExtractedBackgroundIds()))
      .records;
}

void CheckDoorTarget(const content::RoomDoor& door,
                     const VS::Field::MpdDoorRecord& native) {
  CHECK(door.target.zone == native.destination_zone_id);
  CHECK(door.target.slot == native.destination_room_id);
  CHECK(door.required_flag == native.required_flag_id);
  CHECK(door.required_flag_value == native.required_flag_value);
  CHECK(door.minimap_door == native.door_id);
}

void CheckDoorTiles(const content::RoomDoor& door,
                    const VS::Field::MpdDoorRecord& native) {
  CHECK(door.tile_x == native.tile_location.tile_x);
  CHECK(door.tile_z == native.tile_location.tile_z);
  CHECK(door.floor_layer == native.tile_location.floor_layer);
  CHECK(door.entry_surface == native.tile_location.entry_surface);
  CHECK(door.entry_tile_x == native.entry_tile_x);
  CHECK(door.entry_tile_z == native.entry_tile_z);
}

void CheckDoorEntry(const content::RoomDoor& door,
                    const VS::Field::MpdDoorRecord& native) {
  CHECK(door.entry_facing == native.entry_facing);
  CHECK(door.entry_step == (native.has_entry_step != 0));
  CHECK(door.walks_in == (native.walks_in != 0));
}

void CheckDoors(const ExtractedRoom& room,
                const content::RoomGameplay& records) {
  const auto bytes =
      content::MpdSection(room.file, content::MpdRoomSection::kDoors);
  REQUIRE(records.doors.size() * sizeof(VS::Field::MpdDoorRecord) ==
          bytes.size());
  for (std::size_t index = 0; index < records.doors.size(); ++index) {
    const auto native = RecordAt<VS::Field::MpdDoorRecord>(bytes, index);
    CheckDoorTarget(records.doors[index], native);
    CheckDoorTiles(records.doors[index], native);
    CheckDoorEntry(records.doors[index], native);
  }
}

void CheckFall(const content::RoomEnvironment& environment,
               const VS::Field::MpdEnvironment& native) {
  const bool falls =
      native.fall_destination_room != kNoFallRoom &&
      (native.fall_destination_zone != 0 || native.fall_destination_room != 0);
  REQUIRE(environment.fall_to.has_value() == falls);
  if (!environment.fall_to) return;
  CHECK(environment.fall_to->zone ==
        static_cast<std::uint32_t>(native.fall_destination_zone));
  CHECK(environment.fall_to->slot ==
        static_cast<std::uint32_t>(native.fall_destination_room));
}

void CheckEnvironment(const ExtractedRoom& room,
                      const content::RoomGameplay& records) {
  const auto bytes =
      content::MpdSection(room.file, content::MpdRoomSection::kEnvironment);
  REQUIRE(records.environment.has_value() == !bytes.empty());
  if (!records.environment) return;
  const auto native = RecordAt<VS::Field::MpdEnvironment>(bytes, 0);
  const content::RoomEnvironment& environment = *records.environment;
  CHECK(static_cast<int>(environment.weather) == native.weather_kind);
  CHECK(environment.trap_level ==
        static_cast<unsigned char>(native.trap_level));
  CHECK(environment.area_map_scene == native.scene_id);
  CHECK(environment.freeze_effect.has_value() ==
        (native.freeze_effect_id > kNoFreezeEffect));
  CheckFall(environment, native);
  CHECK(environment.intensity.base == native.weather_intensity);
  CHECK(environment.wind_elevation.limit == native.wind_strength_limit);
}

}  // namespace

TEST_CASE("Gameplay doors and environments read as Field/Mpd.hpp lays them",
          "[content-tables][mpd][room-play][extract]") {
  if (ExtractedRooms().empty()) SKIP("Extracted Native/data is unavailable");
  for (const ExtractedRoom& room : ExtractedRooms()) {
    CAPTURE(room.name);
    if (!room.file.room) continue;
    const content::RoomGameplay records = Records(room);
    CheckDoors(room, records);
    CheckEnvironment(room, records);
  }
}

namespace {

// The placement's tests; codes past the known tests read as none.
void CheckEnemyTests(const content::RoomEnemyPlacement& enemy,
                     const VS::Field::MpdEnemySpawn& native) {
  CHECK(enemy.flag_value == native.flag_value);
  if (native.flag_test <= static_cast<int>(content::RoomFlagTest::kAtLeast)) {
    CHECK(static_cast<int>(enemy.flag_test) == native.flag_test);
  } else {
    CHECK(enemy.flag_test == content::RoomFlagTest::kNone);
  }
  if (native.scene_test <=
      static_cast<int>(content::RoomSceneTest::kFlag2Set)) {
    CHECK(static_cast<int>(enemy.scene_test) == native.scene_test);
  } else {
    CHECK(enemy.scene_test == content::RoomSceneTest::kNone);
  }
  if (native.stat_test <=
      static_cast<int>(content::RoomStatTest::kFlagAtLeast)) {
    CHECK(static_cast<int>(enemy.stat_test) == native.stat_test);
  } else {
    CHECK(enemy.stat_test == content::RoomStatTest::kNone);
  }
}

void CheckEnemyDrop(const content::RoomEnemyPlacement& enemy,
                    const VS::Field::MpdEnemySpawn& native) {
  CHECK(enemy.drop.has_value() ==
        (native.item_id != 0 || native.item_count != 0));
  if (enemy.drop) {
    CHECK(enemy.drop->item == native.item_id);
    CHECK(enemy.drop->amount == native.item_count);
  }
}

void CheckEnemyPosition(const content::RoomEnemyPlacement& enemy,
                        const VS::Field::MpdEnemySpawn& native) {
  CHECK(enemy.tile_x == native.tile_x);
  CHECK(enemy.tile_z == native.tile_z);
  // Templated enemies read the layer bit; untemplated ones the whole byte.
  const bool untemplated = native.enemy_id == content::kRoomUntemplatedEnemy;
  const std::uint32_t surface = native.surface;
  CHECK(enemy.surface == (untemplated ? surface : surface & 1U));
  CHECK(enemy.facing_quadrant == native.facing_quadrant);
}

void CheckEnemy(const content::RoomEnemyPlacement& enemy,
                const VS::Field::MpdEnemySpawn& native) {
  CHECK(native.is_hidden == 0);
  CHECK(enemy.enemy == native.enemy_id);
  CHECK(enemy.slot == native.slot);
  CHECK(enemy.retain_after_defeat == (native.retain_after_defeat != 0));
  CHECK(enemy.variant == (native.variant & 1U));
  CHECK(enemy.combat_pose == native.combat_pose);
  CheckEnemyPosition(enemy, native);
  CheckEnemyDrop(enemy, native);
  CheckEnemyTests(enemy, native);
}

// The model halfword: the gimmick kind in bits 12-15 and, for a breakable
// gimmick, its durability in bits 8-11.
void CheckGimmick(const content::RoomObjectPlacement& object,
                  const VS::Field::MpdObjectSpawn& native) {
  constexpr unsigned kGimmickShift = 12;
  constexpr unsigned kDurabilityShift = 8;
  constexpr std::uint32_t kNibble = 0xF;
  CHECK(static_cast<std::uint32_t>(object.gimmick) ==
        static_cast<std::uint32_t>(native.model >> kGimmickShift));
  CHECK(object.durability ==
        (object.gimmick == content::RoomGimmickKind::kBreakable
             ? (native.model >> kDurabilityShift) & kNibble
             : 0U));
}

void CheckObject(const content::RoomObjectPlacement& object,
                 const VS::Field::MpdObjectSpawn& native) {
  constexpr std::uint32_t kFlagMask = 0x3FF;
  constexpr std::uint8_t kAnySlot = 0xFF;
  CHECK(object.flag == (native.flag & kFlagMask));
  CHECK(object.flag_min == native.flag_min);
  CHECK(object.flag_max == native.flag_max);
  CHECK(object.slot.has_value() == (native.slot != kAnySlot));
  if (object.slot) CHECK(*object.slot == native.slot);
  CHECK(object.tile_x == native.tile_x);
  CHECK(object.tile_z == native.tile_z);
  CHECK(object.surface == (native.surface & content::kRoomObjectSurfaceBits));
  CHECK(object.facing_quadrant == native.facing_quadrant);
  CheckGimmick(object, native);
}

}  // namespace

TEST_CASE("Gameplay placements read as Field/Mpd.hpp lays them",
          "[content-tables][mpd][room-play][extract]") {
  if (ExtractedRooms().empty()) SKIP("Extracted Native/data is unavailable");
  constexpr std::uint8_t kEnemyKind = 0;
  for (const ExtractedRoom& room : ExtractedRooms()) {
    CAPTURE(room.name);
    const content::RoomGameplay records = Records(room);
    const std::span<const std::byte> bytes = room.file.placements;
    REQUIRE(records.placements.size() * VS::Field::kMpdEnemySpawnBytes ==
            bytes.size());
    for (std::size_t index = 0; index < records.placements.size(); ++index) {
      CAPTURE(index);
      const auto& placement = records.placements[index];
      const auto enemy_view = RecordAt<VS::Field::MpdEnemySpawn>(bytes, index);
      CHECK(enemy_view.index == index);
      REQUIRE(std::holds_alternative<content::RoomEnemyPlacement>(placement) ==
              (enemy_view.kind == kEnemyKind));
      if (const auto* enemy =
              std::get_if<content::RoomEnemyPlacement>(&placement)) {
        CheckEnemy(*enemy, enemy_view);
      } else {
        CheckObject(std::get<content::RoomObjectPlacement>(placement),
                    RecordAt<VS::Field::MpdObjectSpawn>(bytes, index));
      }
    }
  }
}

namespace {

// A slot is present when a difficulty the game sets offers it.
bool Offered(std::uint32_t flags) {
  return (flags & content::kRoomLootDifficulties) != 0;
}

std::uint8_t LootByte(std::span<const std::byte> bytes, std::size_t offset) {
  if (offset >= bytes.size()) FAIL("loot import offset is outside its bytes");
  return std::to_integer<std::uint8_t>(bytes[offset]);
}

std::uint16_t LootWord(std::span<const std::byte> bytes, std::size_t offset) {
  return static_cast<std::uint16_t>(LootByte(bytes, offset) |
                                    (LootByte(bytes, offset + 1) << 8));
}

std::int16_t ChestHalfword(std::span<const std::byte> bytes,
                           std::size_t offset) {
  return std::bit_cast<std::int16_t>(LootWord(bytes, offset));
}

void CheckLootParts(const content::RoomLoot& loot,
                    std::span<const std::byte> bytes) {
  constexpr std::size_t kLootHeaderBytes = 4;
  constexpr auto kShield = VS::Items::layout::kBattleLootShieldOffset;
  REQUIRE(loot.weapon.has_value() == Offered(LootByte(bytes, 0)));
  if (loot.weapon) {
    CHECK(loot.weapon->blade.item == LootByte(bytes, kLootHeaderBytes));
    CHECK(loot.weapon->blade.max_dp == LootWord(bytes, kLootHeaderBytes + 4));
  }
  REQUIRE(loot.shield.has_value() == Offered(LootByte(bytes, kShield)));
  if (loot.shield) {
    CHECK(loot.shield->shield.item ==
          LootByte(bytes, kShield + kLootHeaderBytes));
  }
}

void CheckLootItems(const content::RoomLoot& loot,
                    std::span<const std::byte> bytes) {
  for (std::size_t slot = 0; slot < VS::Items::kLootItemSlots; ++slot) {
    const auto offset = VS::Items::layout::kBattleLootMiscOffset +
                        slot * VS::Items::layout::kLootedItemBytes;
    const std::optional<content::RoomLootItem> held =
        slot < loot.items.size() ? loot.items[slot] : std::nullopt;
    REQUIRE(held.has_value() == Offered(LootByte(bytes, offset + 2)));
    if (!held) continue;
    CHECK(held->item == LootWord(bytes, offset));
    CHECK(held->count == LootByte(bytes, offset + 3));
  }
}

void CheckCanonicalChestLoot(
    const content::RoomGameplayDecoded& source,
    const VS::Items::InventoryModel::Catalog& catalog) {
  const auto& records = source.records;
  if (!records.loot) {
    FAIL("original loot missing");
  }
  content::MpdFile canonical;
  REQUIRE(
      content::EncodeRoomGameplay(records, nullptr, canonical,
                                  VS::test_support::ExtractedBackgroundIds(),
                                  content::FileListReader(source.sound_files))
          .has_value());
  REQUIRE(canonical.loot.size() == VS::Items::layout::kBattleLootBytes);
  const auto decoded = Required(content::DecodeRoomGameplay(
      canonical, VS::test_support::ExtractedBackgroundIds()));
  if (!decoded.records.loot) {
    FAIL("canonical loot missing");
  }
  CHECK(Required(VS::Items::ChestLoot(*records.loot, catalog)) ==
        Required(VS::Items::ChestLoot(*decoded.records.loot, catalog)));
}

}  // namespace

TEST_CASE("Gameplay loot matches its fixed import fields",
          "[content-tables][mpd][room-play][extract]") {
  if (ExtractedRooms().empty()) SKIP("Extracted Native/data is unavailable");
  for (const ExtractedRoom& room : ExtractedRooms()) {
    CAPTURE(room.name);
    const content::RoomGameplay records = Records(room);
    REQUIRE(records.loot.has_value() == !room.file.loot.empty());
    if (!records.loot) continue;
    REQUIRE(room.file.loot.size() == VS::Items::layout::kBattleLootBytes);
    CheckLootParts(*records.loot, room.file.loot);
    CheckLootItems(*records.loot, room.file.loot);
  }
}

TEST_CASE("Gameplay loot converts to the chest loot its canonical bytes hold",
          "[content-tables][mpd][room-play][extract]") {
  if (ExtractedRooms().empty()) SKIP("Extracted Native/data is unavailable");
  const auto directory = VS::test_support::ExtractedRoomFiles();
  if (!directory) SKIP("Extracted Native/data is unavailable");
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::OpenShared(directory->parent_path().parent_path())
              .has_value());
  const auto* store = content::DataStore::Get();
  if (store == nullptr || !store->ItemsShared()) {
    FAIL("item catalog unavailable");
  }
  const auto catalog = store->ItemsShared();
  // The rooms whose files carry a loot section.
  constexpr std::size_t kLootRooms = 144;
  std::size_t loot_rooms = 0;
  for (const ExtractedRoom& room : ExtractedRooms()) {
    CAPTURE(room.name);
    const auto decoded = Required(content::DecodeRoomGameplay(
        room.file, VS::test_support::ExtractedBackgroundIds()));
    if (!decoded.records.loot) continue;
    ++loot_rooms;
    CheckCanonicalChestLoot(decoded, catalog);
  }
  CHECK(loot_rooms == kLootRooms);
}

namespace {

void CheckContainers(const ExtractedRoom& room,
                     const content::RoomGameplay& records) {
  const auto bytes =
      content::MpdSection(room.file, content::MpdRoomSection::kContainers);
  REQUIRE(records.containers.size() * VS::Items::layout::kTreasureChestBytes ==
          bytes.size());
  for (std::size_t index = 0; index < records.containers.size(); ++index) {
    const auto native =
        bytes.subspan(index * VS::Items::layout::kTreasureChestBytes,
                      VS::Items::layout::kTreasureChestBytes);
    const content::RoomContainer& container = records.containers[index];
    CHECK(container.tile_x == ChestHalfword(native, 0));
    CHECK(container.tile_z == ChestHalfword(native, 2));
    CHECK(container.layer == ChestHalfword(native, 4));
    CHECK(container.lid_rotation ==
          static_cast<std::uint32_t>(ChestHalfword(native, 6)));
    CHECK(static_cast<int>(container.lock) == ChestHalfword(native, 12));
    CHECK(container.required_item ==
          static_cast<std::uint32_t>(ChestHalfword(native, 14)));
    CHECK(container.opened_flag ==
          static_cast<std::uint32_t>(ChestHalfword(native, 16)));
    CHECK(container.facing == ChestHalfword(native, 18));
  }
}

void CheckMinimap(const ExtractedRoom& room,
                  const content::RoomGameplay& records) {
  const auto scene =
      content::MpdSection(room.file, content::MpdRoomSection::kMinimapScene);
  if (scene.empty()) {
    CHECK(records.minimap.empty());
    return;
  }
  REQUIRE_FALSE(records.minimap.empty());
  // The first room record's zone and map number, after the room count and
  // its visited and payload size words.
  constexpr std::size_t kFirstZoneAt = 12;
  REQUIRE(scene.size() >= kFirstZoneAt + (2 * sizeof(std::int16_t)));
  std::int16_t zone = 0;
  std::int16_t map = 0;
  std::memcpy(&zone, scene.subspan(kFirstZoneAt).data(), sizeof zone);
  std::memcpy(&map, scene.subspan(kFirstZoneAt + sizeof zone).data(),
              sizeof map);
  const auto address = VS::Field::CurrentSceneRoomAddress(records.minimap);
  REQUIRE(address.has_value());
  const VS::Field::SceneRoomAddress found =
      address.value_or(VS::Field::SceneRoomAddress{});
  CHECK(found.zone_id == zone);
  CHECK(found.map_id == map);
}

}  // namespace

TEST_CASE("Gameplay containers and minimaps read as the Game readers do",
          "[content-tables][mpd][room-play][extract]") {
  if (ExtractedRooms().empty()) SKIP("Extracted Native/data is unavailable");
  for (const ExtractedRoom& room : ExtractedRooms()) {
    CAPTURE(room.name);
    if (!room.file.room) continue;
    const content::RoomGameplay records = Records(room);
    CheckContainers(room, records);
    CheckMinimap(room, records);
  }
}

TEST_CASE("Gameplay trigger requests are Event RoomTriggerRequest bits",
          "[content-tables][mpd][room-play]") {
  using VS::Event::RoomTriggerRequest;
  const auto bits = [](RoomTriggerRequest request) {
    return static_cast<std::uint32_t>(request);
  };
  CHECK(content::kTriggerOnRoomEntry == bits(RoomTriggerRequest::kRoomEntry));
  CHECK(content::kTriggerOnPlayerTile == bits(RoomTriggerRequest::kPlayerTile));
  CHECK(content::kTriggerOnInteraction ==
        bits(RoomTriggerRequest::kInteraction));
  CHECK(content::kTriggerOnActorState == bits(RoomTriggerRequest::kActorState));
  CHECK(content::kTriggerOnSceneTimer == bits(RoomTriggerRequest::kSceneTimer));
}
