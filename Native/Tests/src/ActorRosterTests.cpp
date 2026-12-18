#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Actors/ActorInstances.hpp"
#include "Actors/ActorModelSlot.hpp"
#include "Actors/ActorRecord.hpp"
#include "Actors/ActorRoster.hpp"
#include "Actors/ActorRosterLive.hpp"
#include "Actors/ActorSpawningLive.hpp"
#include "Actors/RoomActorCache.hpp"
#include "Actors/RoomEnemyMemory.hpp"
#include "Actors/RoomEnemyMemoryLive.hpp"
#include "Actors/SkeletonLiveState.hpp"
#include "Actors/Spawning.hpp"
#include "Battle/AbilityState.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/ActorState.hpp"
#include "Battle/Damage.hpp"
#include "Battle/Feedback.hpp"
#include "Content/ActorAssets.hpp"
#include "Content/ActorAssetsLive.hpp"
#include "Content/SeqFile.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Legacy/Psx.hpp"
#include "State/RoomCache.hpp"
#include "State/RoomMemory.hpp"
#include "TestSupport/ChannelWarnings.hpp"

namespace {
namespace actors = VS::Actors;
using VS::test_support::ChannelWarnings;
using VS::test_support::Refused;

template <typename T>
const T& Required(const std::optional<T>& value) {
  REQUIRE(value);
  if (!value) {
    throw std::logic_error("REQUIRE did not stop the test");
  }
  return *value;
}

actors::RememberedEnemy Tagged(std::uint8_t tag) {
  actors::RememberedEnemy enemy;
  enemy.spawn_tag = tag;
  return enemy;
}

actors::EnemyStanding Standing(std::uint8_t spawn_index) {
  actors::EnemyStanding standing;
  standing.spawn_index = spawn_index;
  standing.ai_flags = 0x0123;
  standing.current_hp = 40;
  standing.max_hp = 90;
  standing.current_mp = 11;
  standing.max_mp = 20;
  standing.strength = 33;
  standing.intelligence = 44;
  standing.agility = 55;
  standing.limb_hp = {10, 11, 12, 13, 14, 15};
  standing.statuses = 0x12345;
  standing.placement = {
      .tile_x = 7, .tile_layer = 10, .tile_z = 3, .facing = 0x34};
  return standing;
}

// The record remembering Standing() writes over a record whose reserved
// half-word was 0x1234.
actors::RememberedEnemy RememberedStanding(std::uint8_t spawn_tag,
                                           std::uint8_t hidden) {
  actors::RememberedEnemy record;
  record.spawn_tag = spawn_tag;
  record.hidden = hidden;
  record.ai_flags = 0x0123;
  record.current_hp = 40;
  record.max_hp = 90;
  record.current_mp = 11;
  record.max_mp = 20;
  record.strength = 33;
  record.intelligence = 44;
  record.agility = 55;
  record.limb_hp = {10, 11, 12, 13, 14, 15};
  record.reserved = 0x1234;
  record.statuses = 0x12345;
  record.placement = {
      .tile_x = 7, .tile_layer = 10, .tile_z = 3, .facing = 0x34};
  return record;
}

struct Acquisition {
  int spawn_index = 0;
  std::size_t record = 0;
  std::uint32_t next_slot = 0;
};

// Acquires a record of `room` (the current room) and checks which record it
// gave and where the room's next slot moved.
void CheckAcquired(actors::RoomEnemyMemory& memory,
                   const actors::RememberedRoom& room,
                   const Acquisition& acquisition) {
  CHECK(actors::AcquireRememberedEnemy(memory, acquisition.spawn_index) ==
        &room.enemies.at(acquisition.record));
  CHECK(room.next_slot == acquisition.next_slot);
}

// A forgotten room keeps its recency, place and next slot but no enemies.
void CheckForgotten(const actors::RememberedRoom& room, std::size_t recency) {
  CHECK(room.recency == recency);
  CHECK(room.zone == 3);
  CHECK(room.map == 12);
  CHECK(room.next_slot == 5);
  CHECK(std::ranges::all_of(room.enemies, [](const auto& enemy) {
    return enemy == actors::RememberedEnemy{};
  }));
}
}  // namespace

TEST_CASE("Room enemy memory finds the last record of a spawn",
          "[actors-room-memory]") {
  actors::RoomEnemyMemory memory;
  memory.current_room = 1;
  auto& enemies = memory.rooms[1].enemies;
  enemies[2] = Tagged(6);
  enemies[5] = Tagged(6);
  memory.rooms[0].enemies[0] = Tagged(5);

  CHECK(actors::FindRememberedEnemy(memory, 5) == &enemies[5]);
  CHECK(actors::FindRememberedEnemy(memory, 4) == nullptr);

  memory.current_room = 4;
  CHECK(actors::FindRememberedEnemy(memory, 5) == nullptr);
  memory.current_room = -1;
  CHECK(actors::FindRememberedEnemy(memory, 5) == nullptr);
}

TEST_CASE("Room enemy memory acquires the first match or the next record",
          "[actors-room-memory]") {
  actors::RoomEnemyMemory memory;
  memory.current_room = 2;
  actors::RememberedRoom& room = memory.rooms[2];
  room.enemies[3] = Tagged(10);
  room.enemies[6] = Tagged(10);

  CheckAcquired(memory, room, {.spawn_index = 9, .record = 3, .next_slot = 0});
  CheckAcquired(memory, room, {.spawn_index = 1, .record = 0, .next_slot = 1});

  room.next_slot = 7;
  CheckAcquired(memory, room, {.spawn_index = 2, .record = 7, .next_slot = 0});

  // The original wrote past the eight records here.
  room.next_slot = 8;
  const actors::RoomEnemyMemory before = memory;
  CHECK(actors::AcquireRememberedEnemy(memory, 2) == nullptr);
  CHECK(memory == before);

  memory.current_room = 4;
  CHECK(actors::AcquireRememberedEnemy(memory, 2) == nullptr);
}

TEST_CASE("Remembering an enemy records its standing", "[actors-room-memory]") {
  actors::RoomEnemyMemory memory;
  memory.current_room = 0;
  actors::RememberedRoom& room = memory.rooms[0];
  room.enemies[0].reserved = 0x1234;

  REQUIRE(actors::RememberEnemy(memory, Standing(5), 1));
  CHECK(room.enemies[0] == RememberedStanding(6, 1));
  CHECK(room.next_slot == 1);

  // A fading enemy is remembered shown, at 1 HP.
  actors::EnemyStanding fading = Standing(5);
  fading.fading = true;
  fading.current_hp = 0;
  REQUIRE(actors::RememberEnemy(memory, fading, 0));
  actors::RememberedEnemy faded = RememberedStanding(6, 0);
  faded.current_hp = 1;
  CHECK(room.enemies[0] == faded);
  CHECK(room.next_slot == 1);
}

TEST_CASE("Remembering wraps spawn 255 and stops at a full room",
          "[actors-room-memory]") {
  actors::RoomEnemyMemory memory;
  memory.current_room = 0;
  actors::RememberedRoom& room = memory.rooms[0];
  // Spawn index 255 wraps to the unused tag, as the original's byte store did.
  REQUIRE(actors::RememberEnemy(memory, Standing(255), 0));
  CHECK(room.enemies[0].spawn_tag == 0);

  room.next_slot = 8;
  const actors::RoomEnemyMemory before = memory;
  CHECK_FALSE(actors::RememberEnemy(memory, Standing(9), 0));
  CHECK(memory == before);
}

TEST_CASE("Forgetting room enemies keeps each room's place",
          "[actors-room-memory]") {
  actors::RoomEnemyMemory memory;
  for (std::size_t index = 0; index < memory.rooms.size(); ++index) {
    actors::RememberedRoom& room = memory.rooms[index];
    room.recency = static_cast<std::uint8_t>(index + 1);
    room.zone = 3;
    room.map = 12;
    room.next_slot = 5;
    room.enemies.fill(Tagged(4));
  }
  memory.rooms[1].zone = 4;
  memory.rooms[3].map = 13;

  actors::ForgetRoomEnemies(memory, 12, 3);
  for (const std::size_t index : {std::size_t{0}, std::size_t{2}}) {
    CheckForgotten(memory.rooms[index], index + 1);
  }
  CHECK(memory.rooms[1].enemies[0] == Tagged(4));
  CHECK(memory.rooms[3].enemies[7] == Tagged(4));

  memory.current_room = 3;
  actors::ClearRoomEnemyMemory(memory);
  CHECK(memory == actors::RoomEnemyMemory{});
}

TEST_CASE("The current remembered room is matched by zone and map",
          "[actors-room-memory]") {
  actors::RoomEnemyMemory memory;
  memory.current_room = 1;
  memory.rooms[1].zone = 3;
  memory.rooms[1].map = 12;
  CHECK(actors::IsCurrentRememberedRoom(memory, 3, 12));
  CHECK_FALSE(actors::IsCurrentRememberedRoom(memory, 3, 13));
  CHECK_FALSE(actors::IsCurrentRememberedRoom(memory, 4, 12));
  memory.current_room = 4;
  CHECK_FALSE(actors::IsCurrentRememberedRoom(memory, 3, 12));
  CHECK(actors::CurrentRememberedRoom(std::as_const(memory)) == nullptr);
}

TEST_CASE("Linking an actor after Ashley", "[actors-room-memory]") {
  actors::RosterView view{};
  view[0].occupied = true;
  view[4].occupied = true;
  const actors::RosterCandidate enemy{.linkable_kind = true, .leader = false};

  CHECK(actors::LinkActorAfterAshley(view, enemy) ==
        actors::RosterDecision{.edit = actors::RosterEdit::kInsertAfterLeader,
                               .slot = 0});
  CHECK(actors::LinkActorAfterAshley(view, {.linkable_kind = false}) ==
        actors::RosterDecision{});
  CHECK(actors::LinkActorAfterAshley(view,
                                     {.linkable_kind = true, .leader = true}) ==
        actors::RosterDecision{});

  view[4].links_to_actor = true;
  CHECK(actors::LinkActorAfterAshley(view, enemy) == actors::RosterDecision{});

  view[4].links_to_actor = false;
  view[0].occupied = false;
  CHECK(actors::LinkActorAfterAshley(view, enemy) ==
        actors::RosterDecision{.edit = actors::RosterEdit::kRefusedNoLeader,
                               .slot = 0});
}

TEST_CASE("Unlinking an actor bypasses its first predecessor",
          "[actors-room-memory]") {
  actors::RosterView view{};
  view[2].links_to_actor = true;  // An empty slot never links.
  view[5] = {.occupied = true, .links_to_actor = true};
  view[9] = {.occupied = true, .links_to_actor = true};
  const actors::RosterCandidate enemy{.linkable_kind = true, .leader = false};

  CHECK(actors::UnlinkActorFromRoomList(view, enemy) ==
        actors::RosterDecision{.edit = actors::RosterEdit::kBypass, .slot = 5});
  CHECK(actors::UnlinkActorFromRoomList(view, {.leader = true}) ==
        actors::RosterDecision{});
  CHECK(actors::UnlinkActorFromRoomList(actors::RosterView{}, enemy) ==
        actors::RosterDecision{});
}

namespace {
class RecordingRemovalHost final : public actors::ActorRemovalHost {
 public:
  // Each slot's unclaimed resources; a claim hands them over once.
  std::array<std::optional<actors::ActorResources>, actors::kRosterSlots>
      owned{};
  actors::RosterView links{};
  std::vector<std::string> calls;
  bool cancel_assets = true;

  [[nodiscard]] std::optional<actors::ActorResources> Claim(
      std::size_t slot) override {
    return std::exchange(owned.at(slot), std::nullopt);
  }
  void Remember(std::size_t slot, int hidden) override {
    calls.push_back("remember " + std::to_string(slot) + " " +
                    std::to_string(hidden));
  }
  [[nodiscard]] bool CancelAssets(std::size_t slot) override {
    calls.push_back("cancel " + std::to_string(slot));
    return cancel_assets;
  }
  void FinishAssets(std::size_t slot) override {
    calls.push_back("finish " + std::to_string(slot));
  }
  void ReleaseGimmick(std::size_t slot) override {
    calls.push_back("gimmick " + std::to_string(slot));
  }
  void ReleaseModel(std::size_t model_slot) override {
    calls.push_back("model " + std::to_string(model_slot));
  }
  void FreeAiState(std::size_t slot) override {
    calls.push_back("ai " + std::to_string(slot));
  }
  [[nodiscard]] actors::RosterView Links(std::size_t /*slot*/) const override {
    return links;
  }
  void Bypass(std::size_t predecessor, std::size_t slot) override {
    calls.push_back("bypass " + std::to_string(predecessor) + " " +
                    std::to_string(slot));
  }
  void Free(std::size_t slot) override {
    calls.push_back("free " + std::to_string(slot));
  }
  // The calls since the last take.
  std::vector<std::string> TakeCalls() { return std::exchange(calls, {}); }
};
}  // namespace

TEST_CASE("Removing an actor releases it in the original order",
          "[actors-room-memory]") {
  RecordingRemovalHost host;
  host.owned[3] = actors::ActorResources{.model = true, .second_model = true};
  host.owned[7] = actors::ActorResources{.gimmick = true};
  host.owned[9] = actors::ActorResources{.model = true};
  host.links[0] = {.occupied = true, .links_to_actor = true};

  CHECK(actors::RemoveActorAtSlot(host, 3, 1) ==
        actors::RemovalResult::kRemoved);
  CHECK(host.TakeCalls() ==
        std::vector<std::string>{"remember 3 1", "cancel 3", "model 3",
                                 "model 7", "ai 3", "bypass 0 3", "free 3"});

  CHECK(actors::RemoveActorAtSlot(host, 7, 0) ==
        actors::RemovalResult::kRemoved);
  CHECK(host.TakeCalls() == std::vector<std::string>{"remember 7 0", "cancel 7",
                                                     "gimmick 7", "ai 7",
                                                     "bypass 0 7", "free 7"});

  host.links = {};
  CHECK(actors::RemoveActorAtSlot(host, 9, 0) ==
        actors::RemovalResult::kRemoved);
  CHECK(host.TakeCalls() == std::vector<std::string>{"remember 9 0", "cancel 9",
                                                     "model 9", "ai 9",
                                                     "free 9"});

  CHECK(actors::RemoveActorAtSlot(host, 4, 0) == actors::RemovalResult::kEmpty);
  CHECK(actors::RemoveActorAtSlot(host, 16, 0) ==
        actors::RemovalResult::kOutOfRange);
  CHECK(host.calls.empty());
}

TEST_CASE("Removing an actor releases only what its definition owns, once",
          "[actors-room-memory]") {
  // #55: what removal releases comes from the actor's definition, not from
  // its kind, which scripts rewrite; a second removal releases nothing.
  RecordingRemovalHost host;
  host.owned[2] = actors::ActorResources{.gimmick = true};
  host.owned[6] = actors::ActorResources{};

  CHECK(actors::RemoveActorAtSlot(host, 2, 0) ==
        actors::RemovalResult::kRemoved);
  CHECK(host.TakeCalls() == std::vector<std::string>{"remember 2 0", "cancel 2",
                                                     "gimmick 2", "ai 2",
                                                     "free 2"});
  CHECK(actors::RemoveActorAtSlot(host, 2, 0) == actors::RemovalResult::kEmpty);
  CHECK(host.calls.empty());

  // An actor without a definition still leaves its slot, but owns no gimmick
  // or model to release.
  CHECK(actors::RemoveActorAtSlot(host, 6, 0) ==
        actors::RemovalResult::kRemoved);
  CHECK(host.TakeCalls() ==
        std::vector<std::string>{"remember 6 0", "cancel 6", "ai 6", "free 6"});
}

TEST_CASE("Removing an actor finishes the asset requests it cannot cancel",
          "[actors-room-memory]") {
  // #48: no request the actor owns outlives it to write into its storage.
  RecordingRemovalHost host;
  host.owned[5] = actors::ActorResources{.model = true};
  host.cancel_assets = false;

  CHECK(actors::RemoveActorAtSlot(host, 5, 0) ==
        actors::RemovalResult::kRemoved);
  CHECK(host.TakeCalls() == std::vector<std::string>{"remember 5 0", "cancel 5",
                                                     "finish 5", "model 5",
                                                     "ai 5", "free 5"});
}

namespace {
class RecordingDisplayFlagsHost final : public actors::DisplayFlagsHost {
 public:
  std::array<std::uint32_t, actors::kRosterSlots> flags{};
  std::vector<std::size_t> written;

  [[nodiscard]] std::uint32_t StateFlags(std::size_t slot) const override {
    return flags.at(slot);
  }
  void SetDisplayFlags(std::size_t slot, std::uint32_t value) override {
    written.push_back(slot);
    flags.at(slot) = value;
  }
};
}  // namespace

TEST_CASE("Freezing and resuming every actor's animation",
          "[actors-room-memory]") {
  RecordingDisplayFlagsHost host;
  host.flags[1] = 0x8001;
  host.flags[2] = 0x8005;
  host.flags[15] = 0x40;

  actors::FreezeAllActorAnimations(host);
  CHECK(std::to_array({host.flags[1], host.flags[2], host.flags[15]}) ==
        std::array<std::uint32_t, 3>{0x8005, 0x8005, 0x44});
  CHECK(host.written.size() == actors::kRosterSlots - 1);
  CHECK(std::ranges::find(host.written, std::size_t{2}) == host.written.end());

  host.written.clear();
  host.flags[6] = 0;
  actors::UnfreezeAllActorAnimations(host);
  CHECK(std::to_array(
            {host.flags[1], host.flags[2], host.flags[15], host.flags[6]}) ==
        std::array<std::uint32_t, 4>{0x8001, 0x8001, 0x40, 0});
  CHECK(host.written.size() == actors::kRosterSlots - 1);
}

namespace {
// The marks BuildPlaceholderActorStats gives auxiliary id 0x101.
void CheckPlaceholderMarks(const actors::PlaceholderActorStats& marked) {
  CHECK(marked.cancels_hit_results);
  CHECK(Required(marked.marker_flags) == actors::kPlaceholderMarkerFlags);
  CHECK(marked.room_spawn_index == actors::kNoRoomSpawn);
  CHECK(marked.actor_id == actors::kNoRoomSpawn);
  CHECK_FALSE(marked.kill_counted);
  CHECK_FALSE(marked.defeated);
}

// Auxiliary ids without the marker flags; only some cancel hit results.
void CheckUnmarked(
    int auxiliary, bool cancels,
    const std::array<std::uint8_t, actors::kActorNameBytes>& name) {
  const actors::PlaceholderActorStats stats =
      actors::BuildPlaceholderActorStats(auxiliary, name);
  CHECK(stats.cancels_hit_results == cancels);
  CHECK_FALSE(stats.marker_flags.has_value());
}
}  // namespace

TEST_CASE("A placeholder actor's stats follow its auxiliary id",
          "[actors-room-memory]") {
  std::array<std::uint8_t, actors::kActorNameBytes> name{};
  for (std::size_t index = 0; index < name.size(); ++index) {
    name[index] = static_cast<std::uint8_t>(0xA0 + index);
  }

  const actors::PlaceholderActorStats marked =
      actors::BuildPlaceholderActorStats(0x101, name);
  CHECK(marked.name == name);
  CHECK(marked.current_hp == 1);
  CHECK(marked.max_hp == 1);
  CheckPlaceholderMarks(marked);

  for (const int auxiliary : {2, 4, 0x302}) {
    CheckUnmarked(auxiliary, false, name);
  }
  for (const int auxiliary : {0, 3, 5, -1}) {
    CheckUnmarked(auxiliary, true, name);
  }
}

TEST_CASE("Combat limb indices are range checked", "[actors-room-memory]") {
  CHECK(actors::CombatLimbIndex(-1) == std::nullopt);
  CHECK(Required(actors::CombatLimbIndex(0)) == 0);
  CHECK(Required(actors::CombatLimbIndex(5)) == 5);
  CHECK(actors::CombatLimbIndex(6) == std::nullopt);
}

namespace {
// Saves the live tables the roster and room enemy memory bindings touch and
// restores them afterwards.
struct LiveRosterFixture {
  decltype(VS::Battle::actors) saved_actors = VS::Battle::actors;
  VS::Battle::Actor* saved_selected = VS::Battle::characterState;
  decltype(VS::Actors::actorRecords) saved_records = VS::Actors::actorRecords;
  decltype(std::to_array(VS::Actors::weaponModels)) saved_weapons =
      std::to_array(VS::Actors::weaponModels);
  decltype(VS::Battle::actorMarkers) saved_markers = VS::Battle::actorMarkers;
  decltype(std::to_array(VS::State::recentRoomEnemyStates)) saved_rooms =
      std::to_array(VS::State::recentRoomEnemyStates);
  int saved_room_slot = VS::State::currentRoomStateSlot;

  LiveRosterFixture() {
    actors::ResetLiveActorHandles();
    VS::Battle::characterState = nullptr;
    std::fill_n(VS::Battle::actors.begin(), saved_actors.size(), nullptr);
    std::fill_n(VS::Actors::actorRecords.begin(), saved_records.size(),
                nullptr);
    std::fill_n(VS::Actors::weaponModels, saved_weapons.size(), nullptr);
    std::fill_n(VS::Battle::actorMarkers.begin(), saved_markers.size(), 0);
    std::fill_n(VS::State::recentRoomEnemyStates, saved_rooms.size(),
                VS::State::RoomEnemyStates{});
    VS::State::currentRoomStateSlot = 0;
  }
  LiveRosterFixture(const LiveRosterFixture&) = delete;
  LiveRosterFixture& operator=(const LiveRosterFixture&) = delete;
  LiveRosterFixture(LiveRosterFixture&&) = delete;
  LiveRosterFixture& operator=(LiveRosterFixture&&) = delete;
  ~LiveRosterFixture() {
    actors::ResetLiveActorHandles();
    VS::Battle::characterState = saved_selected;
    std::ranges::copy(saved_actors, VS::Battle::actors.begin());
    std::ranges::copy(saved_records, VS::Actors::actorRecords.begin());
    std::ranges::copy(saved_weapons, VS::Actors::weaponModels);
    std::ranges::copy(saved_markers, VS::Battle::actorMarkers.begin());
    std::ranges::copy(saved_rooms, VS::State::recentRoomEnemyStates);
    VS::State::currentRoomStateSlot = saved_room_slot;
  }
};

TEST_CASE(
    "Removing a borrowed actor leaves allocation ownership with its caller",
    "[actors-room-memory][actor-identity]") {
  LiveRosterFixture fixture;
  actors::ResetLiveActorHandles();
  VS::Battle::Actor actor{};
  actor.id = 2;
  actor.room_spawn_index = actors::kNoRoomSpawn;
  const auto identity = actors::InstallLiveActorInstance(
      2, &actor, actors::ActorShape::kEquipped);
  REQUIRE(identity != actors::SpawnedActor::kNone);
  const auto refused = VS::Core::Memory::RefusedLiveHeapRequestCount();
  CHECK(actors::RemoveLiveActorAtSlot(2, 0) == 1);
  CHECK(VS::Core::Memory::RefusedLiveHeapRequestCount() == refused);
  CHECK(VS::Battle::actors[2] == nullptr);
  CHECK(actors::ResolveLiveActorInstance(identity) == nullptr);
  actors::ResetLiveActorHandles();
}

// Installs `actor` in roster slot 2 with an equipped shape.
void InstallEquippedActor(VS::Battle::Actor& actor) {
  REQUIRE(actors::InstallLiveActorInstance(2, &actor,
                                           actors::ActorShape::kEquipped) !=
          actors::SpawnedActor::kNone);
}

TEST_CASE("Removing the selected actor invalidates its retained selection",
          "[actors-room-memory][actor-resource-identity]") {
  LiveRosterFixture fixture;
  VS::Battle::Actor actor{};
  actor.id = 2;
  actor.room_spawn_index = actors::kNoRoomSpawn;
  InstallEquippedActor(actor);
  VS::Battle::characterState = &actor;
  CHECK(actors::RemoveLiveActorAtSlot(2, 0) == 1);
  CHECK(VS::Battle::characterState == nullptr);
}

TEST_CASE("Actor removal preserves a foreign body in its model slot",
          "[actors-room-memory][actor-resource-identity]") {
  const bool previously_bound = GENERATE(false, true);
  std::vector<std::byte> arena(8192);
  VS::Core::Memory::ScopedLiveGameHeap heap{arena};
  LiveRosterFixture fixture;
  VS::Battle::Actor actor{};
  actors::ActorRecord owned{}, foreign{};
  owned.model_id = foreign.model_id = 8;
  foreign.sequence_model_id = 43;
  actor.id = 2;
  actor.room_spawn_index = actors::kNoRoomSpawn;
  actor.model = &owned.instance;
  InstallEquippedActor(actor);
  const auto bank = std::make_shared<const VS::Content::SeqBank>();
  if (previously_bound) {
    actors::actorRecords[2] = &owned;
    REQUIRE(VS::Content::BindLiveActorSequenceResources(
        2, {.native_common = bank}));
    REQUIRE(bank.use_count() > 1);
  }
  actors::actorRecords[2] = &foreign;
  CHECK(actors::RemoveLiveActorAtSlot(2, 0) == 1);
  CHECK(actors::actorRecords[2] == &foreign);
  CHECK(foreign.sequence_model_id == 43);
  CHECK(bank.use_count() == 1);
  CHECK(VS::Core::Memory::GameHeap().Empty());
}

TEST_CASE("Actor removal clears owned partial equipment without a bound body",
          "[actors-room-memory][actor-resource-identity]") {
  std::vector<std::byte> arena(8192);
  VS::Core::Memory::ScopedLiveGameHeap heap{arena};
  LiveRosterFixture fixture;
  VS::Battle::Actor actor{};
  actors::ActorModelSlot equipment{};
  equipment.weapon.texture_slot = VS::Content::kNoAssetTextureSlot;
  actor.id = 2;
  actor.room_spawn_index = actors::kNoRoomSpawn;
  actor.equipment_models[0] = &equipment;
  InstallEquippedActor(actor);
  actors::weaponModels[4] = &equipment.weapon;
  CHECK(actors::RemoveLiveActorAtSlot(2, 0) == 1);
  CHECK(actors::weaponModels[4] == nullptr);
  CHECK(VS::Core::Memory::GameHeap().Empty());
  const auto refused = VS::Core::Memory::RefusedLiveHeapRequestCount();
  CHECK(actors::RemoveLiveActorAtSlot(2, 0) == 1);
  CHECK(VS::Core::Memory::RefusedLiveHeapRequestCount() == refused);
}

using SavedRooms = decltype(std::to_array(VS::State::recentRoomEnemyStates));

SavedRooms SavedRoomStates() {
  return std::to_array(VS::State::recentRoomEnemyStates);
}

VS::Actors::RoomActorRecord SavedRecord(std::size_t room, std::size_t slot) {
  return VS::State::recentRoomEnemyStates[room].actor_states[slot];
}

// An enemy in actor slot 3 from room spawn 5, standing on tile (7, 3) of
// layer 10 and facing 0x340.
struct LiveEnemy {
  std::unique_ptr<VS::Battle::ActorStats> stats =
      std::make_unique<VS::Battle::ActorStats>();
  std::unique_ptr<VS::Actors::ActorRecord> record =
      std::make_unique<VS::Actors::ActorRecord>();
  VS::Battle::Actor actor{};

  LiveEnemy() {
    actor.id = 3;
    actor.kind = 1;
    actor.room_spawn_index = 5;
    actor.stats = stats.get();
    actor.model = &record->instance;
    stats->current_hp = 40;
    stats->max_hp = 90;
    stats->current_mp = 11;
    stats->max_mp = 20;
    stats->total_strength = 33;
    stats->total_intelligence = 44;
    stats->total_agility = 55;
    for (std::size_t limb = 0; limb < 6; ++limb) {
      stats->limbs[limb].hp = static_cast<std::int16_t>(10 + limb);
    }
    stats->statuses = 0x12345;
    record->instance.slot = 3;
    record->instance.attach_parent = 0xFF;
    record->instance.facing = 0x340;
    record->saved_placement = 0x00030A07;
    REQUIRE(actors::InstallLiveActorInstance(3, &actor,
                                             actors::ActorShape::kEquipped) !=
            actors::SpawnedActor::kNone);
    VS::Actors::actorRecords[3] = record.get();
  }

  void Rebind() {
    actors::InvalidateLiveActorHandle(3, &actor);
    VS::Battle::actors[3] = nullptr;
    REQUIRE(actors::InstallLiveActorInstance(3, &actor,
                                             actors::ActorShape::kEquipped) !=
            actors::SpawnedActor::kNone);
  }
};

TEST_CASE("Room persistence reads the departing actor's owned components",
          "[actors-room-memory][actor-ownership-final]") {
  LiveRosterFixture fixture;
  LiveEnemy enemy;
  VS::Battle::ActorStats foreign_stats{};
  actors::ActorRecord foreign_model{};
  foreign_model.model_id = VS::Content::kModellessActorId;
  enemy.actor.stats = &foreign_stats;
  enemy.actor.model = &foreign_model.instance;
  actors::actorRecords[3] = &foreign_model;

  CHECK(actors::RemoveLiveActorAtSlot(3, 1) == 1);
  const auto saved = SavedRecord(0, 0);
  CHECK(saved.current_hp == 40);
  CHECK(saved.max_hp == 90);
  CHECK(saved.tile_x == 7);
  CHECK(saved.tile_z == 3);
  CHECK(saved.facing == 0x34);
  CHECK(actors::actorRecords[3] == &foreign_model);
}

// The saved record StoreLiveRoomActorState writes for a hidden LiveEnemy.
VS::Actors::RoomActorRecord StoredLiveEnemy() {
  VS::Actors::RoomActorRecord record{};
  record.spawn_slot = 6;
  record.hidden = 1;
  record.ai_flags = -1;  // No AI state.
  record.current_hp = 40;
  record.max_hp = 90;
  record.current_mp = 11;
  record.max_mp = 20;
  record.strength = 33;
  record.intelligence = 44;
  record.agility = 55;
  for (std::size_t limb = 0; limb < 6; ++limb) {
    record.limb_hp[limb] = static_cast<std::int32_t>(10 + limb);
  }
  record.statuses = 0x12345;
  record.tile_x = 7;
  record.surface = 10;
  record.tile_z = 3;
  record.facing = 0x34;
  return record;
}

SavedRooms PatternedSavedRooms() {
  SavedRooms rooms{};
  for (std::size_t room_index = 0; room_index < rooms.size(); ++room_index) {
    auto& room = rooms[room_index];
    room.recency = static_cast<std::uint8_t>(room_index + 1);
    room.zone_id = static_cast<std::uint8_t>(10 + room_index);
    room.map_id = static_cast<std::uint16_t>(20 + room_index);
    room.next_slot = 0xDEADBEEF + static_cast<std::uint32_t>(room_index);
    for (std::size_t slot = 0; slot < room.actor_states.size(); ++slot) {
      auto& actor = room.actor_states[slot];
      actor = StoredLiveEnemy();
      actor.spawn_slot = static_cast<std::uint8_t>(slot + 1);
      actor.current_hp =
          40000 + static_cast<std::int32_t>(room_index * 100 + slot);
      actor.max_hp = 50000;
      actor.reserved_1e = 0x1234;
      actor.limb_hp.resize(7 + slot);
      for (std::size_t limb = 0; limb < actor.limb_hp.size(); ++limb) {
        actor.limb_hp[limb] =
            static_cast<std::int32_t>(1000 + slot * 100 + limb);
      }
    }
  }
  return rooms;
}

// Forgetting map 12 in zone 3 cleared saved room 1's enemies and kept its
// recency and next slot; room 0 kept the pattern.
void CheckLiveRoomForgotten(const VS::State::RoomEnemyStates& before,
                            const SavedRooms& pattern) {
  CHECK(VS::State::recentRoomEnemyStates[1].recency == before.recency);
  CHECK(VS::State::recentRoomEnemyStates[1].next_slot == before.next_slot);
  CHECK(std::ranges::all_of(VS::State::recentRoomEnemyStates[1].actor_states,
                            [](const VS::Actors::RoomActorRecord& record) {
                              return record == VS::Actors::RoomActorRecord{};
                            }));
  CHECK(VS::State::recentRoomEnemyStates[0] == pattern[0]);
}

// Copying the remembered spawn 5 gives its saved record; spawn 4 has none.
void CheckLiveRememberedCopy(const VS::Actors::RoomActorRecord& saved) {
  VS::Actors::RoomActorRecord copy{};
  CHECK(VS::Actors::CopyLiveRememberedEnemy(5, &copy) == &copy);
  CHECK(copy == saved);
  CHECK(VS::Actors::CopyLiveRememberedEnemy(4, &copy) == nullptr);
}

// Spawn 5's hidden flag round-trips; spawn 4 answers the fallback and setting
// it remembers nothing.
void CheckLiveRememberedHidden() {
  CHECK(VS::Actors::LiveRememberedEnemyHidden(5, 9) == 0);
  VS::Actors::SetLiveRememberedEnemyHidden(5, 1);
  CHECK(VS::Actors::LiveRememberedEnemyHidden(5, 9) == 1);
  CHECK(VS::Actors::LiveRememberedEnemyHidden(4, 9) == 9);
  VS::Actors::SetLiveRememberedEnemyHidden(4, 1);
  CHECK(SavedRecord(1, 1).spawn_slot == 0);
}
}  // namespace

TEST_CASE("The live room enemy memory round-trips the saved rooms",
          "[actors-room-memory]") {
  const LiveRosterFixture fixture;
  const SavedRooms pattern = PatternedSavedRooms();
  std::ranges::copy(pattern, std::begin(VS::State::recentRoomEnemyStates));
  VS::State::currentRoomStateSlot = 2;

  ChannelWarnings warnings("actors");
  VS::Actors::ForgetLiveRoomEnemies(-1, -1);
  CHECK(SavedRoomStates() == pattern);
  CHECK(VS::State::currentRoomStateSlot == 2);
  CHECK(warnings.messages.empty());

  VS::State::recentRoomEnemyStates[1].zone_id = 3;
  VS::State::recentRoomEnemyStates[1].map_id = 12;
  const VS::State::RoomEnemyStates before = VS::State::recentRoomEnemyStates[1];
  VS::Actors::ForgetLiveRoomEnemies(12, 3);
  CheckLiveRoomForgotten(before, pattern);

  VS::Actors::ClearLiveRoomEnemyMemory();
  CHECK(SavedRoomStates() == SavedRooms{});
  CHECK(VS::State::currentRoomStateSlot == 0);
}

TEST_CASE("Storing a live enemy remembers it in the current saved room",
          "[actors-room-memory]") {
  const LiveRosterFixture fixture;
  LiveEnemy enemy;
  VS::State::currentRoomStateSlot = 1;
  VS::State::recentRoomEnemyStates[1].zone_id = 3;
  VS::State::recentRoomEnemyStates[1].map_id = 12;
  ChannelWarnings warnings("actors");

  VS::Actors::StoreLiveRoomActorState(3, 1);
  CHECK(SavedRecord(1, 0) == StoredLiveEnemy());
  CHECK(VS::State::recentRoomEnemyStates[1].next_slot == 1);

  // A fading enemy keeps 1 HP and reuses its record.
  enemy.record->instance.action_animation_state = 2;
  VS::Actors::StoreLiveRoomActorState(3, 0);
  VS::Actors::RoomActorRecord faded = StoredLiveEnemy();
  faded.hidden = 0;
  faded.current_hp = 1;
  CHECK(SavedRecord(1, 0) == faded);
  CHECK(VS::State::recentRoomEnemyStates[1].next_slot == 1);

  CheckLiveRememberedCopy(faded);
  CheckLiveRememberedHidden();

  CHECK(VS::Actors::IsLiveRememberedRoom(3, 12));
  CHECK_FALSE(VS::Actors::IsLiveRememberedRoom(3, 13));
  CHECK(warnings.messages.empty());
}

TEST_CASE("Storing a live enemy refuses what the original indexed past",
          "[actors-room-memory]") {
  const LiveRosterFixture fixture;
  LiveEnemy enemy;
  ChannelWarnings warnings("actors");
  const SavedRooms empty = SavedRoomStates();

  VS::Actors::StoreLiveRoomActorState(17, 0);
  enemy.actor.room_spawn_index = actors::kNoRoomSpawn;
  VS::Actors::StoreLiveRoomActorState(3, 0);
  VS::Actors::StoreLiveRoomActorState(4, 0);
  enemy.actor.room_spawn_index = 5;
  enemy.actor.stats = nullptr;
  enemy.Rebind();
  VS::Actors::StoreLiveRoomActorState(3, 0);
  enemy.actor.stats = enemy.stats.get();
  enemy.Rebind();
  VS::State::currentRoomStateSlot = 4;
  VS::Actors::StoreLiveRoomActorState(3, 0);
  CHECK_FALSE(VS::Actors::IsLiveRememberedRoom(0, 0));
  VS::Actors::RoomActorRecord copy{};
  CHECK(VS::Actors::CopyLiveRememberedEnemy(5, &copy) == nullptr);
  CHECK(VS::Actors::CopyLiveRememberedEnemy(5, nullptr) == nullptr);
  VS::State::currentRoomStateSlot = 0;
  VS::State::recentRoomEnemyStates[0].next_slot = 9;
  VS::Actors::StoreLiveRoomActorState(3, 0);
  VS::State::recentRoomEnemyStates[0].next_slot = 0;

  CHECK(SavedRoomStates() == empty);
  const std::string store = "StoreLiveRoomActorState";
  const std::string outside = "the current saved room is outside the four";
  CHECK(warnings.messages ==
        std::vector<std::string>{
            Refused(store, "the actor id is outside the actor record table"),
            Refused(store, "the actor has no owned stats"),
            Refused(store, outside), Refused("IsLiveRememberedRoom", outside),
            Refused("CopyLiveRememberedEnemy", outside),
            Refused("CopyLiveRememberedEnemy", "no output record"),
            Refused(store, "the saved room's next record is outside it")});
}

namespace {
using LiveRoster = std::array<VS::Battle::Actor, 4>;

// Actors 1 and 2 join after Ashley, the newest first; a member, Ashley and a
// gimmick do not.
void CheckLiveLinks(LiveRoster& roster) {
  CHECK(VS::Actors::LinkLiveActorAfterAshley(&roster[1]) == 1);
  CHECK(VS::Actors::LinkLiveActorAfterAshley(&roster[2]) == 1);
  CHECK(
      std::to_array({roster[0].next, roster[2].next, roster[1].next}) ==
      std::array<actors::SpawnedActor, 3>{actors::LiveActorIdentity(&roster[2]),
                                          actors::LiveActorIdentity(&roster[1]),
                                          actors::SpawnedActor::kNone});
  CHECK(VS::Actors::LinkLiveActorAfterAshley(&roster[2]) == 0);
  CHECK(VS::Actors::LinkLiveActorAfterAshley(&roster[0]) == 0);
  CHECK(VS::Actors::LinkLiveActorAfterAshley(&roster[3]) == 0);
  CHECK(roster[0].next == actors::LiveActorIdentity(&roster[2]));
}

// Leaving bypasses the actor's predecessor; a non-member and Ashley stay.
void CheckLiveUnlinks(LiveRoster& roster) {
  CHECK(VS::Actors::UnlinkLiveActorFromRoomList(&roster[1]) == 1);
  CHECK(roster[2].next == actors::SpawnedActor::kNone);
  CHECK(VS::Actors::UnlinkLiveActorFromRoomList(&roster[1]) == 0);
  CHECK(VS::Actors::UnlinkLiveActorFromRoomList(&roster[0]) == 0);
  roster[2].next = actors::LiveActorIdentity(&roster[3]);
  CHECK(VS::Actors::UnlinkLiveActorFromRoomList(&roster[2]) == 1);
  CHECK(roster[0].next == actors::LiveActorIdentity(&roster[3]));
  CHECK(roster[2].next == actors::SpawnedActor::kNone);
}
}  // namespace

TEST_CASE("Live actors join and leave the list after Ashley",
          "[actors-room-memory]") {
  const LiveRosterFixture fixture;
  LiveRoster roster{};
  for (std::size_t index = 0; index < roster.size(); ++index) {
    roster[index].id = static_cast<int>(index);
    roster[index].kind = 1;
    REQUIRE(actors::InstallLiveActorInstance(index, &roster[index],
                                             actors::ActorShape::kEquipped) !=
            actors::SpawnedActor::kNone);
  }
  roster[3].kind = 0x10;  // A gimmick never joins.
  ChannelWarnings warnings("actors");

  CheckLiveLinks(roster);
  CheckLiveUnlinks(roster);
  CHECK(warnings.messages.empty());

  VS::Battle::actors[0] = nullptr;
  CHECK(VS::Actors::LinkLiveActorAfterAshley(&roster[1]) == 0);
  CHECK(VS::Actors::LinkLiveActorAfterAshley(nullptr) == 0);
  CHECK(VS::Actors::UnlinkLiveActorFromRoomList(nullptr) == 0);
  CHECK(warnings.messages ==
        std::vector<std::string>{
            Refused("LinkLiveActorAfterAshley", "Ashley's actor slot is empty"),
            Refused("LinkLiveActorAfterAshley", "no actor"),
            Refused("UnlinkLiveActorFromRoomList", "no actor")});
}

namespace {
// The stats InitializeLivePlaceholderActor writes for auxiliary id 0x101.
void CheckLivePlaceholderStats(const VS::Battle::ActorStats& stats) {
  CHECK(stats.current_hp == 1);
  CHECK(stats.max_hp == 1);
  CHECK(stats.statuses == 0);
  CHECK(stats.cancels_hit_results == 1);
  CHECK(stats.actor_id == actors::kNoRoomSpawn);
  CHECK(stats.limbs.size() == actors::kActorLimbs);
  constexpr std::size_t kNameBytes = sizeof VS::Actors::placeholderActorName;
  CHECK(std::memcmp(stats.name.data(), VS::Actors::placeholderActorName.data(),
                    kNameBytes) == 0);
  CHECK(std::ranges::all_of(std::span(stats.name).subspan(kNameBytes),
                            [](auto byte) { return byte == 0; }));
}
}  // namespace

TEST_CASE("A live placeholder actor gets the placeholder stats",
          "[actors-room-memory]") {
  const LiveRosterFixture fixture;
  auto stats = std::make_unique<VS::Battle::ActorStats>();
  stats->current_hp = stats->max_hp = -1;
  stats->statuses = -1;
  stats->actor_id = 0xFF;
  stats->name.fill(static_cast<char>(-1));
  stats->ResizeBodyParts(9);
  stats->limbs.back().hp = 1234;
  stats->limbs.back().display_name = "discarded part";
  VS::Battle::Actor actor{};
  actor.stats = stats.get();
  actor.room_spawn_index = 2;
  actor.kill_counted = 1;
  actor.defeated = 1;
  VS::Battle::actors[5] = &actor;
  VS::Battle::actorMarkers[5] = static_cast<char>(0x83);
  ChannelWarnings warnings("actors");

  VS::Actors::InitializeLivePlaceholderActor(5, 0x101);
  CheckLivePlaceholderStats(*stats);
  // The actor forgets its spawn, kill count and defeat.
  CHECK(std::to_array<int>(
            {actor.room_spawn_index, actor.kill_counted, actor.defeated}) ==
        std::array<int, 3>{actors::kNoRoomSpawn, 0, 0});
  CHECK(static_cast<unsigned char>(VS::Battle::actorMarkers[5]) == 0x88);

  VS::Battle::actorMarkers[5] = 0;
  VS::Actors::InitializeLivePlaceholderActor(5, 2);
  CHECK(stats->cancels_hit_results == 0);
  CHECK(VS::Battle::actorMarkers[5] == 0);
  CHECK(warnings.messages.empty());

  VS::Actors::InitializeLivePlaceholderActor(42, 1);
  VS::Actors::InitializeLivePlaceholderActor(6, 1);
  actor.stats = nullptr;
  VS::Actors::InitializeLivePlaceholderActor(5, 1);
  const std::string operation = "InitializeLivePlaceholderActor";
  const std::string no_stats = "the actor slot has no actor stats";
  CHECK(warnings.messages ==
        std::vector<std::string>{
            Refused(operation, "the actor id is outside VS::Battle::actors"),
            Refused(operation, no_stats), Refused(operation, no_stats)});
}
