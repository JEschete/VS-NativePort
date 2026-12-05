#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Content/ModuleData.hpp"
#include "Content/RoomDefinition.hpp"
#include "Field/ChestInteractionsLive.hpp"
#include "Field/Doors.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/MinimapScene.hpp"
#include "Field/MinimapSceneLive.hpp"
#include "Field/Room.hpp"
#include "Field/Transitions.hpp"
#include "Render/Display.hpp"
#include "Render/Frame.hpp"
#include "Render/Render.hpp"
#include "Render/RoomDrawLive.hpp"
#include "Render/UiPrimitives.hpp"
#include "State/StateFlags.hpp"
#include "TestSupport/RoomInstances.hpp"

using VS::Core::Gte::SetGeomOffset;
using VS::Core::Gte::SetGeomScreen;

using VS::Legacy::ClearOTagR;
using VS::Legacy::isendprim;
using VS::Legacy::nextPrim;
using VS::Legacy::P_TAG;
using VS::Legacy::POLY_F4;

namespace {
std::span<const std::byte> SceneBytes(const void* data, size_t size) {
  return {static_cast<const std::byte*>(data), size};
}

std::size_t SceneRoomOffset(std::size_t room) {
  return VS::Field::kMapSceneHeaderBytes +
         (room * VS::Field::kMapSceneRoomRecordBytes);
}

VS::Field::MapRoomRecord SceneRoom(const std::vector<std::uint32_t>& words,
                                   std::size_t room) {
  VS::Field::MapRoomRecord record{};
  std::memcpy(&record,
              reinterpret_cast<const unsigned char*>(words.data()) +
                  SceneRoomOffset(room),
              sizeof(record));
  return record;
}

std::vector<std::uint32_t> Scene() {
  return {2,
          1,
          76,
          9 | (1 << 16),
          1,
          60,
          9 | (2 << 16),
          4,
          0xFFF0FFF0,
          0,
          0xFFF00010,
          0,
          0x00100010,
          0,
          0x0010FFF0,
          0,
          1,
          0x00020100,
          1,
          0x03020100,
          1,
          0x00000100,
          1,
          0x00000302,
          1,
          0,
          4,
          0xFFF0FFF0,
          0,
          0xFFF00010,
          0,
          0x00100010,
          0,
          0x0010FFF0,
          0,
          0,
          0,
          1,
          0x00000100,
          0,
          0};
}

std::uint32_t FileWord(const std::vector<unsigned char>& data, size_t offset) {
  REQUIRE(offset <= data.size());
  REQUIRE(data.size() - offset >= sizeof(std::uint32_t));
  std::uint32_t value;
  std::memcpy(&value, data.data() + offset, sizeof value);
  return value;
}

std::vector<unsigned char> FileBytes(const std::filesystem::path& path) {
  std::ifstream file(path, std::ios::binary);
  REQUIRE(file.is_open());
  return {std::istreambuf_iterator<char>(file),
          std::istreambuf_iterator<char>()};
}

std::filesystem::path ExtractedRoot() {
  auto root = std::filesystem::current_path();
  while (!std::filesystem::exists(root / "Native" / "data" / "disc") &&
         root != root.parent_path()) {
    root = root.parent_path();
  }
  root /= std::filesystem::path("Native") / "data" / "disc";
  if (!std::filesystem::exists(root)) {
    SKIP("Extracted game data is not configured");
  }
  return root;
}

struct SceneDoorFixture {
  decltype(VS::Field::roomData) saved_room = VS::Field::roomData;
  decltype(VS::Field::enteredDoorId) saved_id = VS::Field::enteredDoorId;
  decltype(VS::Field::entranceDoorRecord) saved_entrance =
      VS::Field::entranceDoorRecord;
  std::vector<std::uint32_t> words = Scene();

  SceneDoorFixture() {
    VS::Field::roomData = {};
    VS::Field::roomData.minimap_scene =
        reinterpret_cast<VS::Field::MapScene*>(words.data());
    VS::Field::roomData.header.minimap_scene_length =
        static_cast<std::uint32_t>(words.size() * sizeof(std::uint32_t));
  }

  ~SceneDoorFixture() {
    VS::Field::roomData = saved_room;
    VS::Field::enteredDoorId = saved_id;
    VS::Field::entranceDoorRecord = saved_entrance;
  }
};

struct RecordingEntranceDoorHost final : VS::Field::EntranceDoorHost {
  std::optional<std::uint8_t> scene_id;
  std::optional<std::uint8_t> requested_id;

  std::optional<std::uint8_t> SceneDoorId(std::uint8_t door_id) override {
    requested_id = door_id;
    return scene_id;
  }
};

struct RenderFixture {
  VS::Render::FrameScratch saved_frame = VS::Render::FrameScratchpad();
  std::array<void*, 2> saved_buffers{VS::Render::legacyPrimitiveBuffers[0],
                                     VS::Render::legacyPrimitiveBuffers[1]};
  int saved_framebuffer = VS::Render::frameBuf;
  std::uint16_t saved_ticks = VS::Field::roomAnimationTicks;
  VS::State::StateFlags saved_flags = VS::State::stateFlags;
  std::vector<std::uint32_t> packets =
      std::vector<std::uint32_t>(0x20000 / sizeof(std::uint32_t) + 1);
  std::array<std::uint32_t, 16> ordering{};

  explicit RenderFixture(int framebuffer = 0) {
    VS::Core::Gte::Reset();
    SetGeomScreen(256);
    SetGeomOffset(264, 196);
    VS::Render::frameBuf = framebuffer;
    VS::Render::legacyPrimitiveBuffers[framebuffer] = packets.data();
    VS::Render::FrameScratchpad().primitive_cursor = packets.data();
    VS::Render::FrameScratchpad().ordering_table = ordering.data();
    VS::Field::roomAnimationTicks = 0;
    std::memset(&VS::State::stateFlags, 0, sizeof VS::State::stateFlags);
    ClearOTagR(ordering.data(), static_cast<int>(ordering.size()));
    packets.back() = 0xDEADBEEF;
  }

  ~RenderFixture() {
    VS::Render::FrameScratchpad() = saved_frame;
    VS::Render::legacyPrimitiveBuffers[0] = saved_buffers[0];
    VS::Render::legacyPrimitiveBuffers[1] = saved_buffers[1];
    VS::Render::frameBuf = saved_framebuffer;
    VS::Field::roomAnimationTicks = saved_ticks;
    VS::State::stateFlags = saved_flags;
    VS::Core::Gte::Reset();
  }

  std::vector<const P_TAG*> Commands() {
    std::vector<const P_TAG*> result;
    const void* packet = &ordering.back();
    for (size_t count = 0; packet != nullptr && count < 64; ++count) {
      const auto* tag = static_cast<const P_TAG*>(packet);
      if (tag->len != 0) result.push_back(tag);
      packet = isendprim(packet) ? nullptr : nextPrim(packet);
    }
    REQUIRE(packet == nullptr);
    return result;
  }
};
}  // namespace

TEST_CASE(
    "Map scenes retain packed records and resolve bounded relative offsets",
    "[content][minimap][layout]") {
  auto bytes = Scene();
  REQUIRE(VS::Field::IsValidMapScene(
      SceneBytes(bytes.data(), bytes.size() * sizeof(std::uint32_t))));
  auto* end = VS::Field::ResolveLiveSceneRoomData(
      bytes.data(), bytes.size() * sizeof(std::uint32_t));
  CHECK(reinterpret_cast<void*>(end) ==
        reinterpret_cast<unsigned char*>(bytes.data()) +
            bytes.size() * sizeof(std::uint32_t));
  CHECK(bytes[2] == 24);
  CHECK(bytes[5] == 88);
  const auto first = SceneRoom(bytes, 0);
  const auto second = SceneRoom(bytes, 1);
  CHECK(first.zone_id == 9);
  CHECK(second.map_id == 2);
  // Each resolved offset counts from its own record.
  CHECK(SceneRoomOffset(0) + first.data_offset == 7 * sizeof(std::uint32_t));
  CHECK(SceneRoomOffset(1) + second.data_offset == 26 * sizeof(std::uint32_t));
}

TEST_CASE("Malformed map counts, payloads and indices fail without mutation",
          "[content][minimap][bounds]") {
  const auto valid = Scene();
  for (size_t length = 0; length < valid.size() * sizeof(std::uint32_t);
       ++length) {
    CHECK_FALSE(VS::Field::IsValidMapScene(SceneBytes(valid.data(), length)));
  }
  for (const size_t index : {0, 2, 7, 16, 17}) {
    auto bad = valid;
    bad[index] = UINT32_MAX;
    const auto saved = bad;
    CHECK_FALSE(VS::Field::IsValidMapScene(
        SceneBytes(bad.data(), bad.size() * sizeof(std::uint32_t))));
    CHECK(bad == saved);
    CHECK_THROWS_AS(VS::Field::ResolveLiveSceneRoomData(
                        bad.data(), bad.size() * sizeof(std::uint32_t)),
                    std::runtime_error);
    CHECK(bad == saved);
  }
  CHECK_FALSE(VS::Field::IsValidMapScene({}));
}

TEST_CASE("Current scene room address preserves every signed halfword",
          "[scene-room-address][minimap]") {
  std::array<std::uint32_t, 4> scene{1, 0, 0, 0};
  for (std::uint32_t value = 0; value <= UINT16_MAX; ++value) {
    const auto other = UINT16_MAX - value;
    scene[3] = value | (other << 16);
    const auto room =
        VS::Field::CurrentSceneRoomAddress(std::as_bytes(std::span(scene)));
    REQUIRE(room);
    if (!room) throw std::bad_optional_access();
    CHECK(room->zone_id ==
          std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(value)));
    CHECK(room->map_id ==
          std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(other)));
  }
}

TEST_CASE(
    "Current scene room address rejects missing and malformed record extents",
    "[scene-room-address][minimap][bounds]") {
  std::array<std::uint32_t, 4> scene{1, 0, 0, 0x8000FFFF};
  const auto bytes = std::as_bytes(std::span(scene));
  for (std::size_t length = 0; length < bytes.size(); ++length) {
    CHECK_FALSE(VS::Field::CurrentSceneRoomAddress(bytes.first(length)));
  }
  CHECK(VS::Field::CurrentSceneRoomAddress(bytes) ==
        VS::Field::SceneRoomAddress{-1, INT16_MIN});
  scene[0] = 0;
  CHECK_FALSE(VS::Field::CurrentSceneRoomAddress(bytes));
  scene[0] = 2;
  CHECK_FALSE(VS::Field::CurrentSceneRoomAddress(bytes));
  scene[0] = UINT32_MAX;
  CHECK_FALSE(VS::Field::CurrentSceneRoomAddress(bytes));
}

TEST_CASE("Scene door identifiers preserve every unsigned byte",
          "[scene-door-core][minimap]") {
  auto words = Scene();
  auto bytes = std::as_writable_bytes(std::span(words));
  VS::Field::ResolveSceneRoomData(bytes);
  for (std::uint32_t id = 0; id <= UINT8_MAX; ++id) {
    words[25] = id << 8;
    CHECK(VS::Field::SceneDoorId(bytes, 0) == id);
  }
  CHECK_FALSE(VS::Field::SceneDoorId(bytes, -1));
  CHECK_FALSE(VS::Field::SceneDoorId(bytes, 1));
  CHECK_FALSE(VS::Field::SceneDoorId(bytes, INT32_MAX));
}

TEST_CASE("Scene door bounds reject truncated and overflowing tables",
          "[scene-door-core][minimap][bounds]") {
  const auto words = Scene();
  const auto bytes = std::as_bytes(std::span(words));
  for (std::size_t length = 0; length < 26 * sizeof(std::uint32_t); ++length) {
    CHECK_FALSE(VS::Field::SceneDoorId(bytes.first(length), 0));
  }
  for (const std::size_t count : {0, 7, 16, 18, 20, 22, 24}) {
    auto bad = words;
    bad[count] = UINT32_MAX;
    auto mutable_bytes = std::as_writable_bytes(std::span(bad));
    const auto saved = bad;
    CHECK_FALSE(VS::Field::SceneDoorId(mutable_bytes, 0));
    CHECK_FALSE(VS::Field::MarkEntranceDoorOnSceneMap(mutable_bytes, 0));
    CHECK(bad == saved);
  }
}

TEST_CASE("Scene entrance marking changes only the selected flag byte",
          "[scene-door-core][minimap]") {
  auto words = Scene();
  auto bytes = std::as_writable_bytes(std::span(words));
  VS::Field::ResolveSceneRoomData(bytes);
  words[25] = 0xAB04FE00;
  auto expected = words;
  expected[25] |= 0x00100000;
  CHECK(VS::Field::MarkEntranceDoorOnSceneMap(bytes, 0));
  CHECK(words == expected);
  CHECK(VS::Field::SceneDoorId(bytes, 0) == 254);
  CHECK(VS::Field::MarkEntranceDoorOnSceneMap(bytes, 0));
  CHECK(words == expected);
  CHECK_FALSE(VS::Field::MarkEntranceDoorOnSceneMap(bytes, -1));
  CHECK_FALSE(VS::Field::MarkEntranceDoorOnSceneMap(bytes, 1));
  CHECK(words == expected);
}

TEST_CASE("Scene room address reads bounded signed original halfwords",
          "[sigil-door-live][minimap]") {
  const std::array<std::uint32_t, 4> words{1, 1, 0, 0x8000FFFF};
  const auto bytes = std::as_bytes(std::span(words));
  const auto room = VS::Field::CurrentSceneRoomAddress(bytes);
  REQUIRE(room);
  if (!room) return;
  CHECK(room->zone_id == -1);
  CHECK(room->map_id == -32768);
  for (std::size_t length = 0; length < bytes.size(); ++length) {
    CHECK_FALSE(VS::Field::CurrentSceneRoomAddress(bytes.first(length)));
  }
  auto bad = words;
  bad[0] = 0;
  CHECK_FALSE(
      VS::Field::CurrentSceneRoomAddress(std::as_bytes(std::span(bad))));
  bad[0] = UINT32_MAX;
  CHECK_FALSE(
      VS::Field::CurrentSceneRoomAddress(std::as_bytes(std::span(bad))));
}

TEST_CASE("Entrance state copies complete door and unsigned scene identifier",
          "[entrance-door-core][field]") {
  RecordingEntranceDoorHost host;
  host.scene_id = 254;
  VS::Field::EntranceDoorState state;
  const VS::Field::DoorRecord door{.destination_zone_id = 9,
                                   .destination_room_id = 3,
                                   .required_flag_value = 7,
                                   .required_flag_id = 321,
                                   .door_id = 128,
                                   .reserved = {1, 2, 3}};
  VS::Field::SetEntranceDoorRecord(state, door, host);
  CHECK(state.door == door);
  CHECK(state.entered_door_id == 254);
  CHECK(host.requested_id == 128);
}

TEST_CASE("Entrance state clears absent records without scene lookup",
          "[entrance-door-core][field]") {
  RecordingEntranceDoorHost host;
  VS::Field::EntranceDoorState state;
  state.door.door_id = 128;
  state.entered_door_id = 254;
  VS::Field::SetEntranceDoorRecord(state, std::nullopt, host);
  CHECK(state.door == VS::Field::DoorRecord{});
  CHECK(state.entered_door_id == -1);
  CHECK_FALSE(host.requested_id);
}

TEST_CASE("Entrance state preserves record when scene mapping is absent",
          "[entrance-door-core][field]") {
  RecordingEntranceDoorHost host;
  VS::Field::EntranceDoorState state;
  const VS::Field::DoorRecord door{.door_id = 128};
  VS::Field::SetEntranceDoorRecord(state, door, host);
  CHECK(state.door == door);
  CHECK(state.entered_door_id == -1);
  CHECK(host.requested_id == 128);
}

TEST_CASE("Entrance lookup preserves file order and one-tile boundaries",
          "[entrance-door-core][field]") {
  const std::array<VS::Field::DoorRecord, 3> doors{
      VS::Field::DoorRecord{.tile_x = 3, .tile_z = 3, .floor_layer = 1},
      VS::Field::DoorRecord{.tile_x = 2, .tile_z = 3},
      VS::Field::DoorRecord{.tile_x = 3, .tile_z = 3}};
  CHECK(VS::Field::FindEntranceDoorNearTile(doors, 3, 3, 0) == doors[1]);
  CHECK_FALSE(VS::Field::FindEntranceDoorNearTile(doors, 5, 3, 0));
  CHECK(VS::Field::FindEntranceDoorNearTile(doors, 4, 4, 0) == doors[2]);
  CHECK_FALSE(VS::Field::FindEntranceDoorNearTile({}, 3, 3, 0));
  CHECK_FALSE(VS::Field::FindEntranceDoorNearTile(doors, 3, 3, -1));
  CHECK_FALSE(VS::Field::FindEntranceDoorNearTile(
      doors, std::numeric_limits<std::int32_t>::min(), 3, 0));
  CHECK_FALSE(VS::Field::FindEntranceDoorNearTile(
      doors, std::numeric_limits<std::int32_t>::max(), 3, 0));
}

TEST_CASE("Entrance lookup upper layers ignore coordinates but keep layer",
          "[entrance-door-core][field]") {
  const std::array<VS::Field::DoorRecord, 2> doors{
      VS::Field::DoorRecord{.tile_x = 3, .tile_z = 3, .floor_layer = 3},
      VS::Field::DoorRecord{.tile_x = 7, .tile_z = 7, .floor_layer = 2}};
  CHECK(VS::Field::FindEntranceDoorNearTile(doors, 100, 100, 2) == doors[1]);
  CHECK(VS::Field::FindEntranceDoorNearTile(doors, -100, -100, 3) == doors[0]);
  CHECK_FALSE(VS::Field::FindEntranceDoorNearTile(doors, 3, 3, 4));
}

TEST_CASE("Native entrance lookup accepts bounded scene index 128",
          "[entrance-door-live][scene-door-live][field]") {
  SceneDoorFixture fixture;
  fixture.words.assign(141, 0);
  fixture.words[0] = 1;
  fixture.words[1] = 1;
  fixture.words[2] = (141 - 4) * sizeof(std::uint32_t);
  fixture.words[4] = 1;
  fixture.words[11] = 129;
  fixture.words[140] = 0xFE00;
  VS::Field::roomData.minimap_scene =
      reinterpret_cast<VS::Field::MapScene*>(fixture.words.data());
  VS::Field::roomData.header.minimap_scene_length =
      static_cast<std::uint32_t>(fixture.words.size() * sizeof(std::uint32_t));
  CHECK(VS::Field::IsValidMapScene(std::as_bytes(std::span(fixture.words))));
  CHECK(VS::Field::SceneDoorIdEntry(128) == 254);
  VS::Field::MpdDoorRecord door{};
  door.door_id = 128;
  VS::Field::SetEntranceDoorRecordEntry(reinterpret_cast<char (*)[12]>(&door));
  CHECK(VS::Field::enteredDoorId == 254);
  CHECK(VS::Field::entranceDoorRecord.door_id == 128);
  CHECK(VS::Field::SceneDoorIdEntry(129) == -1);
}

TEST_CASE("Typed entrance live lookup keeps order and upper layers",
          "[entrance-door-live][field]") {
  SceneDoorFixture fixture;
  fixture.words[25] = 0xFE00;
  {
    VS::Content::RoomDefinition room;
    room.gameplay.doors.resize(2);
    room.gameplay.doors[0].tile_x = 2;
    room.gameplay.doors[0].tile_z = 3;
    room.gameplay.doors[1].tile_x = 7;
    room.gameplay.doors[1].tile_z = 7;
    room.gameplay.doors[1].floor_layer = 2;
    const VS::test_support::ScopedRoomInstance instance(std::move(room));
    VS::Field::FindEntranceDoorNearTileEntry(3, 3, 0);
    CHECK(VS::Field::enteredDoorId == 254);
    CHECK(VS::Field::entranceDoorRecord.tile_location.tile_x == 2);
    VS::Field::FindEntranceDoorNearTileEntry(50, 50, 2);
    CHECK(VS::Field::enteredDoorId == 254);
    CHECK(VS::Field::entranceDoorRecord.tile_location.tile_x == 7);
  }
  VS::Field::FindEntranceDoorNearTileEntry(3, 3, 0);
  CHECK(VS::Field::enteredDoorId == -1);
  CHECK(VS::Field::entranceDoorRecord.door_id == 0);
}

TEST_CASE("Reload door native store writes only its packed state byte",
          "[entrance-reload-live][field]") {
  SceneDoorFixture fixture;
  const auto saved = VS::State::stateFlags;
  struct RestoreFlags {
    decltype(VS::State::stateFlags) value;
    ~RestoreFlags() { VS::State::stateFlags = value; }
  } restore{saved};
  auto expected = saved;
  VS::Field::enteredDoorId = 254;
  expected.door_entered = std::bit_cast<char>(std::uint8_t{255});
  VS::Field::StoreEntranceDoorForReloadEntry();
  using FlagBytes = std::array<std::byte, sizeof(expected)>;
  CHECK(std::bit_cast<FlagBytes>(VS::State::stateFlags) ==
        std::bit_cast<FlagBytes>(expected));
  CHECK(VS::Field::enteredDoorId == 254);
  VS::Field::enteredDoorId = -1;
  VS::Field::StoreEntranceDoorForReloadEntry();
  CHECK(std::bit_cast<std::uint8_t>(VS::State::stateFlags.door_entered) == 0);
}

TEST_CASE("Entrance native entries retain original module addresses",
          "[entrance-door-live][entrance-reload-live][field]") {
  const auto symbols = VS::Content::ModuleSymbols();
  CHECK(VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                          0x8008B8F8) ==
        reinterpret_cast<const void*>(&VS::Field::SetEntranceDoorRecordEntry));
  CHECK(
      VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                        0x8008B960) ==
      reinterpret_cast<const void*>(&VS::Field::FindEntranceDoorNearTileEntry));
  CHECK(VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                          0x8008AB68) ==
        reinterpret_cast<const void*>(
            &VS::Field::StoreEntranceDoorForReloadEntry));
}

TEST_CASE("Scene door native entries retain original module addresses",
          "[scene-door-live][minimap]") {
  const auto symbols = VS::Content::ModuleSymbols();
  CHECK(VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                          0x8008D880) ==
        reinterpret_cast<const void*>(&VS::Field::SceneDoorIdEntry));
  CHECK(VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                          0x8008D948) ==
        reinterpret_cast<const void*>(
            &VS::Field::MarkEntranceDoorOnSceneMapEntry));
}

TEST_CASE("Native entrance lookup uses bounded unsigned scene bytes",
          "[scene-door-live][minimap]") {
  SceneDoorFixture fixture;
  VS::Field::MpdDoorRecord door{};
  door.required_flag_id = 321;
  for (std::uint32_t id = 0; id <= UINT8_MAX; ++id) {
    fixture.words[25] = id << 8;
    CHECK(VS::Field::SceneDoorIdEntry(0) == id);
    VS::Field::SetEntranceDoorRecordEntry(
        reinterpret_cast<char (*)[12]>(&door));
    CHECK(VS::Field::enteredDoorId == id);
    CHECK(VS::Field::entranceDoorRecord.required_flag_id == 321);
  }
  VS::Field::roomData.header.minimap_scene_length =
      26 * sizeof(std::uint32_t) - 1;
  CHECK(VS::Field::SceneDoorIdEntry(0) == -1);
  VS::Field::SetEntranceDoorRecordEntry(reinterpret_cast<char (*)[12]>(&door));
  CHECK(VS::Field::enteredDoorId == -1);
  VS::Field::SetEntranceDoorRecordEntry(nullptr);
  CHECK(VS::Field::enteredDoorId == -1);
  CHECK(VS::Field::entranceDoorRecord.required_flag_id == 0);
}

TEST_CASE("Scene native marking preserves scene and halfword store semantics",
          "[scene-door-live][minimap]") {
  SceneDoorFixture fixture;
  fixture.words[25] = 0xAB04FE00;
  auto expected = fixture.words;
  expected[25] |= 0x00100000;
  VS::Field::MarkEntranceDoorOnSceneMapEntry(0);
  CHECK(VS::Field::enteredDoorId == 0);
  CHECK(fixture.words == expected);
  VS::Field::MarkEntranceDoorOnSceneMapEntry(-1);
  CHECK(VS::Field::enteredDoorId == -1);
  CHECK(fixture.words == expected);
  VS::Field::roomData.minimap_scene = nullptr;
  CHECK(VS::Field::SceneDoorIdEntry(0) == -1);
  for (std::uint32_t bits = 0; bits <= UINT16_MAX; ++bits) {
    VS::Field::MarkEntranceDoorOnSceneMapEntry(static_cast<std::int32_t>(bits));
    CHECK(std::bit_cast<std::uint16_t>(VS::Field::enteredDoorId) == bits);
    CHECK(VS::Field::EnteredDoorReloadByte(VS::Field::enteredDoorId) ==
          static_cast<std::uint8_t>((bits & UINT8_MAX) + 1));
  }
  CHECK(fixture.words == expected);
}

TEST_CASE("Minimap geometry, visited connections and markers use native links",
          "[render][minimap]") {
  RenderFixture fixture(GENERATE(0, 1));
  auto bytes = Scene();
  VS::Field::ResolveLiveSceneRoomData(bytes.data(),
                                      bytes.size() * sizeof(std::uint32_t));
  VS::Field::DrawLiveMinimapScene(bytes.data(),
                                  bytes.size() * sizeof(std::uint32_t));
  const auto packets = fixture.Commands();
  REQUIRE(packets.size() == 9);
  const std::array<int, 9> commands{0xE1, 0x42, 0x42, 0x42, 0x2A,
                                    0x22, 0xE1, 0x60, 0x60};
  for (size_t index = 0; index < packets.size(); ++index) {
    CAPTURE(index);
    CHECK(packets[index]->code == commands[index]);
  }
  const auto* quad = reinterpret_cast<const POLY_F4*>(packets[4]);
  const std::array<int16_t, 6> coordinates{quad->x0, quad->y0, quad->x2,
                                           quad->y2, quad->x3, quad->y3};
  const std::array<int16_t, 6> expected{248, 180, 248, 212, 280, 212};
  const std::array<unsigned char, 3> color{quad->r0, quad->g0, quad->b0};
  const std::array<unsigned char, 3> expected_color{0, 127, 63};
  CHECK(coordinates == expected);
  CHECK(color == expected_color);
  CHECK(fixture.packets.back() == 0xDEADBEEF);
}

TEST_CASE(
    "Minimap door gates, entry blinking and visited rooms retain semantics",
    "[render][minimap][doors]") {
  const auto door = GENERATE(0u, 0x00100000u, 0x01000000u);
  const auto ticks = GENERATE(std::uint16_t{0}, std::uint16_t{32});
  const auto gate = GENERATE(char{0}, char{1});
  RenderFixture fixture;
  auto bytes = Scene();
  bytes[4] = 0;
  bytes[25] = door;
  VS::Field::roomAnimationTicks = ticks;
  VS::State::stateFlags.door_lock_states[1] = gate;
  VS::Field::ResolveLiveSceneRoomData(bytes.data(),
                                      bytes.size() * sizeof(std::uint32_t));
  VS::Field::DrawLiveMinimapScene(bytes.data(),
                                  bytes.size() * sizeof(std::uint32_t));
  const auto packets = fixture.Commands();
  const bool locked = door == 0x01000000u && gate == 0;
  const bool hidden = door == 0x00100000u && ticks == 0;
  CAPTURE(door, ticks, gate);
  REQUIRE(packets.size() == (hidden ? 6 : locked ? 7 : 8));
  if (!hidden) CHECK(packets.back()->code == (locked ? 0x74 : 0x60));
}

TEST_CASE("Minimap capacity errors do not overwrite packets or ordering links",
          "[render][minimap][bounds]") {
  RenderFixture fixture;
  auto bytes = Scene();
  VS::Field::ResolveLiveSceneRoomData(bytes.data(),
                                      bytes.size() * sizeof(std::uint32_t));
  VS::Render::FrameScratchpad().primitive_cursor =
      fixture.packets.data() + 0x20000 / 4 - 1;
  const auto saved = fixture.ordering;
  CHECK_THROWS_AS(VS::Field::DrawLiveMinimapScene(
                      bytes.data(), bytes.size() * sizeof(std::uint32_t)),
                  std::runtime_error);
  CHECK(fixture.ordering == saved);
  CHECK(fixture.packets.back() == 0xDEADBEEF);
}

TEST_CASE(
    "Projection offsets restore the original center for independent draws",
    "[render][minimap][projection]") {
  const VS::Render::ScreenOffset original{160, 112};
  const VS::Render::ScreenOffset map{264, 196};
  VS::Render::SetLiveProjectionScreenOffset(original);
  VS::Render::ScreenOffset observed =
      VS::Render::GetLiveProjectionScreenOffset();
  CHECK(observed.x == 160);
  CHECK(observed.y == 112);
  VS::Render::SetLiveProjectionScreenOffset(map);
  observed = VS::Render::GetLiveProjectionScreenOffset();
  CHECK(observed.x == 264);
  CHECK(observed.y == 196);
  VS::Render::SetLiveProjectionScreenOffset(original);
  observed = VS::Render::GetLiveProjectionScreenOffset();
  CHECK(observed.x == 160);
  CHECK(observed.y == 112);
  VS::Core::Gte::Reset();
}

TEST_CASE("Projection centers preserve the original high-halfword semantics",
          "[render][minimap][projection]") {
  const int x = GENERATE(-32768, -1, 0, 32767, 65535);
  const VS::Render::ScreenOffset offset{x, 1 - x};
  VS::Render::SetLiveProjectionScreenOffset(offset);
  const VS::Render::ScreenOffset observed =
      VS::Render::GetLiveProjectionScreenOffset();
  CHECK(observed.x == static_cast<std::uint16_t>(offset.x));
  CHECK(observed.y == static_cast<std::uint16_t>(offset.y));
  VS::Core::Gte::Reset();
}

TEST_CASE("Every extracted ARM scene decodes packed rooms and its name table",
          "[content][minimap][disc]") {
  const auto root = ExtractedRoot();
  size_t arm_count = 0;
  for (const auto& entry :
       std::filesystem::directory_iterator(root / "SMALL")) {
    if (entry.path().extension() != ".ARM" ||
        !entry.path().stem().string().starts_with("SCEN")) {
      continue;
    }
    auto bytes = FileBytes(entry.path());
    CAPTURE(entry.path().filename().string());
    REQUIRE(VS::Field::IsValidMapScene(SceneBytes(bytes.data(), bytes.size())));
    auto* names =
        VS::Field::ResolveLiveSceneRoomData(bytes.data(), bytes.size());
    const auto name_offset = static_cast<size_t>(
        reinterpret_cast<const unsigned char*>(names) - bytes.data());
    REQUIRE(name_offset <= bytes.size());
    if (entry.path().filename() == "SCEN031.ARM") {
      CHECK(name_offset == bytes.size());
    } else {
      CHECK(FileWord(bytes, 0) <=
            (bytes.size() - name_offset) / sizeof(VS::Field::MapRoomName));
    }
    ++arm_count;
  }
  CHECK(arm_count == 31);
}

TEST_CASE("Every extracted MPD minimap decodes and draws within packet bounds",
          "[content][minimap][disc]") {
  const auto root = ExtractedRoot();
  size_t scene_count = 0;
  for (const auto& entry : std::filesystem::directory_iterator(root / "MAP")) {
    if (entry.path().extension() != ".MPD") continue;
    auto bytes = FileBytes(entry.path());
    if (bytes.empty()) continue;
    const size_t header = FileWord(bytes, 0);
    const size_t size = FileWord(bytes, header + 14 * sizeof(std::uint32_t));
    if (size == 0) continue;
    size_t offset = header + 24 * sizeof(std::uint32_t);
    for (size_t section = 0; section < 14; ++section) {
      offset += FileWord(bytes, header + section * sizeof(std::uint32_t));
    }
    CAPTURE(entry.path().filename().string(), offset, size);
    REQUIRE(offset <= bytes.size());
    REQUIRE(size <= bytes.size() - offset);
    REQUIRE(
        VS::Field::IsValidMapScene(SceneBytes(bytes.data() + offset, size)));
    VS::Field::ResolveLiveSceneRoomData(bytes.data() + offset, size);
    RenderFixture fixture;
    auto* scene = bytes.data() + offset;
    const std::int32_t visited = 1;
    std::memcpy(scene + SceneRoomOffset(0) +
                    offsetof(VS::Field::MapRoomRecord, visited),
                &visited, sizeof(visited));
    VS::Field::DrawLiveMinimapScene(scene, size);
    CHECK(fixture.packets.back() == 0xDEADBEEF);
    ++scene_count;
  }
  CHECK(scene_count > 0);
}

namespace {
using VS::Field::MinimapColor;
using VS::Field::MinimapPrimitiveCounts;
using VS::Field::MinimapScreenPoint;
using VS::Field::MinimapVertex;

struct RecordingMinimapRenderer final : VS::Field::MinimapRenderer {
  MinimapPrimitiveCounts counts;
  std::vector<std::string> calls;
  std::vector<MinimapColor> colors;
  std::vector<std::array<MinimapScreenPoint, 4>> quads;
  std::vector<MinimapScreenPoint> markers;
  bool locked = false;
  int begins = 0;

  void Begin(const MinimapPrimitiveCounts& reserved) override {
    counts = reserved;
    ++begins;
  }
  MinimapScreenPoint Project(const MinimapVertex& vertex) override {
    return {vertex.x, vertex.y};
  }
  bool IsDoorGateLocked(std::uint8_t /*gate*/) override { return locked; }
  void DrawTriangle(const std::array<MinimapScreenPoint, 3>& /*corners*/,
                    MinimapColor color) override {
    calls.emplace_back("triangle");
    colors.push_back(color);
  }
  void DrawQuad(const std::array<MinimapScreenPoint, 4>& corners,
                MinimapColor color) override {
    calls.emplace_back("quad");
    colors.push_back(color);
    quads.push_back(corners);
  }
  void DrawLine(MinimapScreenPoint /*from*/, MinimapScreenPoint /*to*/,
                MinimapColor color) override {
    calls.emplace_back("line");
    colors.push_back(color);
  }
  void DrawLockedDoor(MinimapScreenPoint position) override {
    calls.emplace_back("locked");
    markers.push_back(position);
  }
  void DrawDoorCross(MinimapScreenPoint position, MinimapColor color) override {
    calls.emplace_back("cross");
    colors.push_back(color);
    markers.push_back(position);
  }
  void Finish() override { calls.emplace_back("finish"); }
};

std::vector<std::byte> ResolvedScene(std::vector<std::uint32_t> words) {
  const auto view = std::as_bytes(std::span(words));
  std::vector<std::byte> bytes(view.begin(), view.end());
  CHECK(VS::Field::ResolveSceneRoomData(bytes) == bytes.size());
  return bytes;
}
}  // namespace

TEST_CASE("Typed minimap scenes draw rooms in order through a renderer",
          "[render][minimap][typed]") {
  const auto bytes = ResolvedScene(Scene());
  RecordingMinimapRenderer renderer;
  VS::Field::DrawMinimapScene(bytes, false, renderer);
  CHECK(renderer.begins == 1);
  CHECK(renderer.counts == MinimapPrimitiveCounts{1, 1, 3, 1});
  const std::vector<std::string> calls{"triangle", "quad", "line",  "line",
                                       "cross",    "line", "finish"};
  CHECK(renderer.calls == calls);
  const std::vector<MinimapColor> colors{{0, 127, 63},    {0, 127, 63},
                                         {0, 127, 255},   {0, 95, 47},
                                         {127, 127, 127}, {0, 127, 255}};
  CHECK(renderer.colors == colors);
  REQUIRE(renderer.quads.size() == 1);
  const std::array<MinimapScreenPoint, 4> strip{
      {{-16, -16}, {16, -16}, {-16, 16}, {16, 16}}};
  CHECK(renderer.quads[0] == strip);
}

TEST_CASE("Typed minimap doors follow gates, entry pulses and special flags",
          "[render][minimap][typed][doors]") {
  auto words = Scene();
  words[25] = 0x01000000u;
  auto bytes = ResolvedScene(words);
  RecordingMinimapRenderer locked;
  locked.locked = true;
  VS::Field::DrawMinimapScene(bytes, false, locked);
  REQUIRE(locked.markers.size() == 1);
  CHECK(locked.markers[0] == MinimapScreenPoint{-16 - 3, -16 - 4});

  words[25] = 0x00100000u;
  bytes = ResolvedScene(words);
  RecordingMinimapRenderer hidden;
  VS::Field::DrawMinimapScene(bytes, false, hidden);
  CHECK(hidden.markers.empty());
  RecordingMinimapRenderer pulsing;
  VS::Field::DrawMinimapScene(bytes, true, pulsing);
  REQUIRE(pulsing.markers.size() == 1);
  CHECK(pulsing.colors[4] == MinimapColor{255, 0, 127});

  words[25] = 0x00040000u;
  bytes = ResolvedScene(words);
  RecordingMinimapRenderer special;
  VS::Field::DrawMinimapScene(bytes, false, special);
  CHECK(special.colors[4] == MinimapColor{0, 127, 255});

  words[25] = 0x00010000u;
  bytes = ResolvedScene(words);
  RecordingMinimapRenderer other;
  VS::Field::DrawMinimapScene(bytes, false, other);
  CHECK(other.markers.empty());
}

TEST_CASE("Typed minimap draws reject unresolved scenes before rendering",
          "[render][minimap][typed][bounds]") {
  const auto words = Scene();
  RecordingMinimapRenderer renderer;
  CHECK_THROWS_AS(VS::Field::DrawMinimapScene(std::as_bytes(std::span(words)),
                                              false, renderer),
                  std::runtime_error);
  CHECK(renderer.begins == 0);
  CHECK(renderer.calls.empty());
}
