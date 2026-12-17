#include <algorithm>
#include <array>
#include <cstddef>

#include <catch2/catch_test_macros.hpp>

#include "Actors/RoomActorCache.hpp"
#include "Event/ScriptControlOpcodes.hpp"
#include "Legacy/Psx.hpp"
#include "State/RoomMemory.hpp"
#include "TestSupport/ScriptOpcodes.hpp"

namespace {
// A remembered enemy whose HP exceeds a halfword (#593).
constexpr VS::Actors::RoomActorRecord RememberedActor() {
  return {.spawn_slot = 3, .hidden = 1, .current_hp = 40000, .max_hp = 40000};
}

struct RoomActorCacheFixture {
  decltype(std::to_array(VS::State::recentRoomEnemyStates)) saved =
      std::to_array(VS::State::recentRoomEnemyStates);
  int saved_slot = VS::State::currentRoomStateSlot;

  RoomActorCacheFixture() {
    constexpr std::array<decltype(VS::State::recentRoomEnemyStates[0].map_id),
                         4>
        kRooms{7, 7, 8, 7};
    constexpr std::array<decltype(VS::State::recentRoomEnemyStates[0].zone_id),
                         4>
        kZones{31, 32, 31, 31};
    for (std::size_t index = 0; index < kRooms.size(); ++index) {
      auto& record = VS::State::recentRoomEnemyStates[index];
      record.map_id = kRooms[index];
      record.zone_id = kZones[index];
      record.actor_states.fill(RememberedActor());
    }
    VS::State::currentRoomStateSlot = 1;
  }

  ~RoomActorCacheFixture() {
    std::copy(saved.begin(), saved.end(), VS::State::recentRoomEnemyStates);
    VS::State::currentRoomStateSlot = saved_slot;
  }
};

void CheckRoomActorCache(std::size_t index, int room, int zone,
                         const VS::Actors::RoomActorRecord& expected) {
  const auto& record = VS::State::recentRoomEnemyStates[index];
  CHECK(record.map_id == room);
  CHECK(record.zone_id == zone);
  CHECK(std::ranges::all_of(
      record.actor_states,
      [&expected](const auto& actor) { return actor == expected; }));
}
}  // namespace

int Tests_EventScriptNativeBranches(int skip);
int Tests_EventScriptBranchHandlers(void);
int Tests_NativeSessionTransitions(void);
int Tests_AudioModesWithoutSavedMusic(void);

TEST_CASE("Audio voice modes support playback without a saved music layer",
          "[event][audio]") {
  REQUIRE(Tests_AudioModesWithoutSavedMusic() == 1);
}

TEST_CASE(
    "Native session transitions re-enter title and battle without "
    "stack-pointer emulation",
    "[boot][lifecycle]") {
  REQUIRE(Tests_NativeSessionTransitions() == 1);
}

TEST_CASE("Event interpreter preserves native branch addresses",
          "[event][script]") {
  SECTION("normal dispatch") {
    REQUIRE(Tests_EventScriptNativeBranches(0) == 1);
  }
  SECTION("skip dispatch") { REQUIRE(Tests_EventScriptNativeBranches(1) == 1); }
}

TEST_CASE("Event branch handlers return complete native addresses",
          "[event][script]") {
  REQUIRE(Tests_EventScriptBranchHandlers() == 1);
}

TEST_CASE("Room cache opcode clears matching room and zone without loading",
          "[event][room-cache]") {
  RoomActorCacheFixture fixture;
  std::array<std::uint8_t, 3> command{0x53, 31, 7};
  CHECK(VS::test_support::RunLiveOpcode(
            VS::Event::ScriptClearRoomActorCacheOpcode, command, 2) == 0);
  CheckRoomActorCache(0, 7, 31, {});
  CheckRoomActorCache(1, 7, 32, RememberedActor());
  CheckRoomActorCache(2, 8, 31, RememberedActor());
  CheckRoomActorCache(3, 7, 31, {});
  CHECK(VS::State::currentRoomStateSlot == 1);
  CHECK(VS::test_support::RunLiveOpcode(
            VS::Event::ScriptClearRoomActorCacheOpcode, command, 0) == 0);
  command = {0x53, 255, 255};
  CHECK(VS::test_support::RunLiveOpcode(
            VS::Event::ScriptClearRoomActorCacheOpcode, command, 3) == 0);
  CheckRoomActorCache(0, 7, 31, {});
  CheckRoomActorCache(1, 7, 32, RememberedActor());
}
