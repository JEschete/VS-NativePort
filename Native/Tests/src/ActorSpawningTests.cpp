#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Actors/ActorInstances.hpp"
#include "Actors/ActorLoads.hpp"
#include "Actors/ActorModelSlot.hpp"
#include "Actors/ActorRecord.hpp"
#include "Actors/ActorSpawning.hpp"
#include "Actors/ActorSpawningLive.hpp"
#include "Actors/AnimationControlLive.hpp"
#include "Actors/CharacterInit.hpp"
#include "Actors/RoomActorCache.hpp"
#include "Battle/AbilityState.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/ActionExecutionLive.hpp"
#include "Battle/Ai/ActorPerceptionLive.hpp"
#include "Battle/Ai/ActorState.hpp"
#include "Battle/Ai/ActorStateStore.hpp"
#include "Battle/Ai/AiViews.hpp"
#include "Battle/Ai/FrameUpdateLive.hpp"
#include "Battle/Ai/Perception.hpp"
#include "Battle/Damage.hpp"
#include "Battle/Feedback.hpp"
#include "Boot/SessionLive.hpp"
#include "Content/ActorArchetype.hpp"
#include "Content/ActorAssets.hpp"
#include "Content/ActorAssetsLive.hpp"
#include "Content/RoomGameplay.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Content/WepModelFiles.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Field/ActorCollisionLive.hpp"
#include "Items/EquipmentLive.hpp"
#include "Legacy/Psx.hpp"
#include "TestSupport/ChannelWarnings.hpp"
#include "TestSupport/Inventory.hpp"

namespace {
namespace actors = VS::Actors;
namespace ai = VS::Battle::Ai;
namespace content = VS::Content;
namespace items = VS::Items;
using actors::ActorDefinition;
using actors::ActorResources;
using actors::ActorShape;
using actors::EquipmentHand;
using actors::SpawnedActor;
using actors::SpawnRefusal;
using content::ActorAssetKind;
using content::ActorAssetRequest;
using content::AssetAddress;
using VS::test_support::ChannelWarnings;
using VS::test_support::Refused;

constexpr std::uintptr_t kFirstHandle = 0x1000;
constexpr std::uintptr_t kHandleStride = 0x100;

SpawnedActor Handle(std::uintptr_t value) {
  // A handle names any allocation, not only kNone.
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
  return static_cast<SpawnedActor>(value);
}

AssetAddress At(std::uintptr_t value) {
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
  return static_cast<AssetAddress>(value);
}

std::uintptr_t Raw(SpawnedActor actor) {
  return static_cast<std::uintptr_t>(actor);
}

std::string Opt(std::optional<VS::Items::ItemHandle> value) {
  return value ? std::to_string(value->slot) : std::string("-");
}

std::uint8_t Kind(ActorAssetKind kind) {
  return static_cast<std::uint8_t>(kind);
}

// Catch2's REQUIRE throws, but clang-tidy cannot see that; the explicit throw
// lets bugprone-unchecked-optional-access prove the accesses through it.
template <typename T>
T& Required(std::optional<T>& value) {
  REQUIRE(value.has_value());
  if (!value) {
    throw std::logic_error("REQUIRE did not stop the test");
  }
  return *value;
}

template <typename T>
const T& Required(const std::optional<T>& value) {
  REQUIRE(value.has_value());
  if (!value) {
    throw std::logic_error("REQUIRE did not stop the test");
  }
  return *value;
}

constexpr ActorDefinition kEquippedActor{.shape = ActorShape::kEquipped};
constexpr ActorDefinition kGimmickActor{.shape = ActorShape::kAuxiliary};
constexpr ActorDefinition kTwoBodyActor{.shape = ActorShape::kSecondaryBody};

void RegisterBorrowedSpawnActor(std::size_t slot, VS::Battle::Actor& actor) {
  VS::Battle::actors[slot] = nullptr;
  REQUIRE(actors::InstallLiveActorInstance(
              slot, &actor, ActorShape::kEquipped) != SpawnedActor::kNone);
}

TEST_CASE("Actor handles validate and retire published identities",
          "[actors][actors-spawning]") {
  actors::ActorInstanceTable handles;
  const SpawnedActor actor = handles.Begin(3, 0x1000, kEquippedActor);

  CHECK(actor != SpawnedActor::kNone);
  CHECK(handles.Resolve(actor) == 0x1000);
  CHECK(handles.Publish(3, actor));
  CHECK(handles.At(3) == actor);
  CHECK(handles.Remove(3, actor));
  CHECK(handles.Resolve(actor) == 0);
}

TEST_CASE("Room enemy identity is copied into the actor handle",
          "[actors][actors-spawning]") {
  actors::ActorInstanceTable handles;
  std::string source_id = "enemy.training";
  const SpawnedActor actor =
      handles.Begin(3, 0x1000, kEquippedActor, false, {}, source_id);
  REQUIRE(actor != SpawnedActor::kNone);
  source_id = "enemy.changed";

  const auto pending_identity = handles.EnemyIdentity(actor);
  REQUIRE(pending_identity.has_value());
  CHECK(*pending_identity == "enemy.training");
  REQUIRE(handles.Publish(3, actor));
  const auto published_identity = handles.EnemyIdentity(actor);
  REQUIRE(published_identity.has_value());
  CHECK(*published_identity == "enemy.training");
}

TEST_CASE("Actor drop chances follow the actor instance lifetime",
          "[actors][actors-spawning]") {
  actors::ActorInstanceTable handles;
  const SpawnedActor actor = handles.Begin(3, 0x1000, kEquippedActor);
  items::EquipmentDropChances chances{};
  chances.weapon = {513, 1024};
  chances.armor[0] = {257, 512};
  REQUIRE(handles.SetDropChances(actor, chances));
  CHECK(handles.DropChancesFor(actor) == chances);
  REQUIRE(handles.Publish(3, actor));
  REQUIRE(handles.Remove(3, actor));
  CHECK_FALSE(handles.DropChancesFor(actor).has_value());

  const SpawnedActor replacement = handles.Begin(3, 0x1000, kEquippedActor);
  REQUIRE(replacement != SpawnedActor::kNone);
  CHECK(handles.DropChancesFor(replacement) == items::EquipmentDropChances{});
}

TEST_CASE("Actor display names follow the actor instance lifetime",
          "[actors][actors-spawning]") {
  actors::ActorInstanceTable handles;
  const SpawnedActor actor = handles.Begin(3, 0x1000, kEquippedActor);
  const std::string name(30, 'A');
  REQUIRE(handles.SetDisplayName(actor, name));
  CHECK(handles.DisplayNameFor(actor) == name);
  REQUIRE(handles.Publish(3, actor));
  REQUIRE(handles.Remove(3, actor));
  CHECK_FALSE(handles.DisplayNameFor(actor).has_value());
  CHECK(handles.DisplayNameData(actor) == nullptr);

  const SpawnedActor replacement = handles.Begin(3, 0x1000, kEquippedActor);
  REQUIRE(replacement != SpawnedActor::kNone);
  CHECK_FALSE(handles.DisplayNameFor(replacement).has_value());
}

TEST_CASE("Actor display name buffers retain every encoded byte",
          "[actors][actors-spawning]") {
  actors::ActorInstanceTable handles;
  const SpawnedActor actor = handles.Begin(3, 0x1000, kEquippedActor);
  const std::string name(30, 'A');
  REQUIRE(handles.SetDisplayName(actor, name));
  const char* const data = handles.DisplayNameData(actor);
  REQUIRE(data != nullptr);
  CHECK(std::string_view(data) == name);
}

namespace {
struct ActorActionsFixture {
  actors::ActorInstanceTable handles;
  SpawnedActor actor = handles.Begin(3, 0x1000, kEquippedActor);

  ActorActionsFixture() {
    std::array<std::vector<actors::ActorLimbAction>, actors::kActorLimbs>
        action_lists{};
    for (std::size_t index = 0; index < 5; ++index) {
      const int action_id =
          index == 4 ? 0x10000 : static_cast<int>(0x40 + index);
      action_lists[2].push_back(
          {.action_id = action_id,
           .index = index,
           .effect_model = static_cast<std::uint8_t>(index)});
    }
    REQUIRE(handles.SetLimbActions(actor, action_lists));
  }

  void Retire() {
    REQUIRE(handles.Publish(3, actor));
    REQUIRE(handles.Remove(3, actor));
  }
};
}  // namespace

TEST_CASE("Actor limb actions preserve dynamic lists across instance life",
          "[actors][actors-spawning]") {
  ActorActionsFixture fixture;
  auto& handles = fixture.handles;
  const auto actor = fixture.actor;
  const auto actions = Required(handles.LimbActionsFor(actor, 2));
  REQUIRE(actions.size() == 5);
  CHECK(actions[4] == actors::ActorLimbAction{
                          .action_id = 0x10000, .index = 4, .effect_model = 4});
  CHECK(Required(handles.LimbActionsFor(actor, 1)).empty());
  fixture.Retire();
  CHECK_FALSE(handles.LimbActionsFor(actor, 2).has_value());
  const SpawnedActor replacement = handles.Begin(3, 0x1000, kEquippedActor);
  REQUIRE(replacement != SpawnedActor::kNone);
  CHECK_FALSE(handles.LimbActionsFor(replacement, 2).has_value());
}

TEST_CASE("Dynamic action metadata retires with its actor",
          "[actors][actors-spawning]") {
  ActorActionsFixture fixture;
  auto& handles = fixture.handles;
  const auto actor = fixture.actor;
  const actors::ActorLimbActionMetadata metadata{.usable = true,
                                                 .excludes_self = true,
                                                 .kind = 3,
                                                 .long_range = true,
                                                 .radius = 12,
                                                 .range_squared = 144};
  REQUIRE(handles.SetLimbActionMetadata(actor, 2, 4, metadata));
  CHECK(handles.LimbActionMetadataFor(actor, 2, 4) == metadata);
  fixture.Retire();
  CHECK_FALSE(handles.LimbActionMetadataFor(actor, 2, 4).has_value());
  const SpawnedActor replacement = handles.Begin(3, 0x1000, kEquippedActor);
  REQUIRE(replacement != SpawnedActor::kNone);
  CHECK_FALSE(handles.LimbActionMetadataFor(replacement, 2, 4).has_value());
}

TEST_CASE("Dynamic action selections clear and retire with their actor",
          "[actors][actors-spawning]") {
  ActorActionsFixture fixture;
  auto& handles = fixture.handles;
  const auto actor = fixture.actor;
  VS::Battle::Ai::ActionCandidateRecord candidate{};
  const actors::ActorActionSlotSelection selection{2, 4};
  REQUIRE(handles.SetCandidateActionSlot(actor, &candidate, selection));
  CHECK(handles.CandidateActionSlot(actor, &candidate) == selection);
  REQUIRE(handles.SetCommandActionSlot(actor, 2, 4));
  CHECK(handles.CommandActionSlot(actor) ==
        actors::ActorActionSlotSelection{2, 4});
  handles.ClearCommandActionSlot(actor);
  CHECK_FALSE(handles.CommandActionSlot(actor).has_value());
  REQUIRE(handles.SetCommandActionSlot(actor, 2, 4));
  fixture.Retire();
  CHECK_FALSE(handles.CandidateActionSlot(actor, &candidate).has_value());
  CHECK_FALSE(handles.CommandActionSlot(actor).has_value());
}

TEST_CASE("Live actor action lookup resolves slots beyond the legacy record",
          "[actors][actors-spawning]") {
  struct RestoreLiveActors {
    decltype(VS::Battle::actors) actors = VS::Battle::actors;
    decltype(VS::Battle::actorMarkers) markers = VS::Battle::actorMarkers;
    decltype(VS::Battle::actorMarkersHidden) hidden =
        VS::Battle::actorMarkersHidden;

    ~RestoreLiveActors() {
      VS::Actors::ResetLiveActorHandles();
      VS::Battle::actors = actors;
      VS::Battle::actorMarkers = markers;
      VS::Battle::actorMarkersHidden = hidden;
    }
  };
  VS::Battle::ActorStats stats{};
  VS::Battle::Actor actor{};
  actor.stats = &stats;
  const RestoreLiveActors restore;
  actors::ResetLiveActorHandles();
  std::ranges::fill(VS::Battle::actors, nullptr);
  const SpawnedActor handle =
      actors::InstallLiveActorInstance(3, &actor, ActorShape::kEquipped);
  REQUIRE(handle != SpawnedActor::kNone);

  std::array<std::vector<actors::ActorLimbAction>, actors::kActorLimbs>
      action_lists{};
  for (std::size_t index = 0; index < 5; ++index) {
    action_lists[2].push_back(
        {.action_id = static_cast<std::uint16_t>(0x40 + index),
         .index = index,
         .effect_model = static_cast<std::uint8_t>(index)});
  }
  REQUIRE(actors::SetLiveActorLimbActions(handle, action_lists));
  const auto fifth = actors::LiveActorLimbAction(&actor, 2, 4);
  CHECK(Required(fifth).action_id == 0x44);
  CHECK(Required(fifth).index == 4);
  CHECK_FALSE(actors::LiveActorLimbAction(&actor, 2, 5).has_value());
}

TEST_CASE("Retiring a room enemy actor clears its identity",
          "[actors][actors-spawning]") {
  actors::ActorInstanceTable handles;
  const SpawnedActor actor =
      handles.Begin(3, 0x1000, kEquippedActor, false, {}, "enemy.training");
  REQUIRE(handles.Publish(3, actor));
  REQUIRE(handles.Remove(3, actor));
  CHECK_FALSE(handles.EnemyIdentity(actor).has_value());

  const SpawnedActor replacement =
      handles.Begin(3, 0x1000, kEquippedActor, false, {}, "enemy.replacement");
  REQUIRE(replacement != SpawnedActor::kNone);
  CHECK_FALSE(handles.EnemyIdentity(actor).has_value());
  const auto replacement_identity = handles.EnemyIdentity(replacement);
  REQUIRE(replacement_identity.has_value());
  CHECK(*replacement_identity == "enemy.replacement");
}

// #200: room enemies from one archetype share its definition, keep their own
// identities, and the archetype lives until the last of them retires.
SpawnedActor PublishRoomEnemy(
    actors::ActorInstanceTable& handles, std::size_t slot, const char* enemy,
    const std::shared_ptr<content::ActorArchetypeDefinition>& archetype) {
  const SpawnedActor actor =
      handles.Begin(slot, std::uintptr_t{0x1000} * slot, kEquippedActor, false,
                    {}, enemy, archetype);
  REQUIRE(handles.Publish(slot, actor));
  return actor;
}

// `retired` holds no archetype; `survivor` holds `archetype` as `enemy`.
void CheckArchetypeSurvivor(
    const actors::ActorInstanceTable& handles, SpawnedActor retired,
    SpawnedActor survivor, const char* enemy,
    const std::shared_ptr<content::ActorArchetypeDefinition>& archetype) {
  CHECK(handles.EnemyArchetype(retired) == nullptr);
  CHECK(handles.EnemyArchetype(survivor) == archetype);
  CHECK(Required(handles.EnemyIdentity(survivor)) == enemy);
}

TEST_CASE("Room enemies sharing an archetype release it with the last owner",
          "[actors][actors-spawning]") {
  actors::ActorInstanceTable handles;
  auto shared = std::make_shared<content::ActorArchetypeDefinition>();
  shared->id = "archetype.shared";
  const SpawnedActor first = PublishRoomEnemy(handles, 3, "enemy.a", shared);
  const SpawnedActor second = PublishRoomEnemy(handles, 4, "enemy.b", shared);
  CHECK(handles.EnemyArchetype(first) == shared);
  CHECK(handles.EnemyArchetype(second) == shared);
  CHECK(shared.use_count() == 3);

  REQUIRE(handles.Remove(3, first));
  CheckArchetypeSurvivor(handles, first, second, "enemy.b", shared);
  CHECK(shared.use_count() == 2);

  handles.Reset();
  CHECK(handles.EnemyArchetype(second) == nullptr);
  CHECK(shared.use_count() == 1);
}

TEST_CASE("Re-entering a room enemy slot leaves a survivor's archetype alone",
          "[actors][actors-spawning]") {
  actors::ActorInstanceTable handles;
  auto shared = std::make_shared<content::ActorArchetypeDefinition>();
  shared->id = "archetype.shared";
  auto other = std::make_shared<content::ActorArchetypeDefinition>();
  other->id = "archetype.other";
  const SpawnedActor first = PublishRoomEnemy(handles, 3, "enemy.a", shared);
  const SpawnedActor second = PublishRoomEnemy(handles, 4, "enemy.b", shared);
  REQUIRE(handles.Remove(3, first));
  const SpawnedActor again = PublishRoomEnemy(handles, 3, "enemy.c", other);
  CHECK(handles.EnemyArchetype(again) == other);
  CHECK(handles.EnemyArchetype(second) == shared);

  handles.Reset();
  CHECK(handles.EnemyArchetype(again) == nullptr);
  CHECK(shared.use_count() == 1);
  CHECK(other.use_count() == 1);
}

TEST_CASE("Reused actor slots issue a new generation for the same address",
          "[actors][actors-spawning]") {
  actors::ActorInstanceTable handles;
  const SpawnedActor first = handles.Begin(3, 0x1000, kEquippedActor);
  REQUIRE(handles.Publish(3, first));
  REQUIRE(handles.Remove(3, first));

  const SpawnedActor replacement = handles.Begin(3, 0x1000, kEquippedActor);
  CHECK(replacement != SpawnedActor::kNone);
  CHECK(replacement != first);
  CHECK(handles.Resolve(first) == 0);
  CHECK(handles.Resolve(replacement) == 0x1000);
  CHECK(handles.Publish(3, replacement));
  CHECK_FALSE(handles.Remove(3, first));
}

TEST_CASE("Discarding an unpublished actor invalidates its handle",
          "[actors][actors-spawning]") {
  actors::ActorInstanceTable handles;
  const SpawnedActor actor = handles.Begin(7, 0x2000, kEquippedActor);

  CHECK(actor != SpawnedActor::kNone);
  CHECK_FALSE(handles.Publish(6, actor));
  CHECK_FALSE(handles.Remove(7, actor));
  CHECK(handles.Discard(actor));
  CHECK(handles.Resolve(actor) == 0);
  CHECK_FALSE(handles.Definition(actor).has_value());
  CHECK_FALSE(handles.Discard(actor));
}

TEST_CASE("Resetting the actor table invalidates published handles",
          "[actors][actors-spawning]") {
  actors::ActorInstanceTable handles;
  const SpawnedActor actor = handles.Begin(4, 0x3000, kEquippedActor);
  REQUIRE(handles.Publish(4, actor));

  handles.Reset();

  CHECK(handles.Resolve(actor) == 0);
  CHECK(handles.At(4) == SpawnedActor::kNone);
  const SpawnedActor replacement = handles.Begin(4, 0x3000, kGimmickActor);
  CHECK(replacement != SpawnedActor::kNone);
  CHECK(replacement != actor);
  CHECK(handles.Resolve(replacement) == 0x3000);
  CHECK_FALSE(handles.Definition(actor).has_value());
  CHECK(handles.Definition(replacement) == kGimmickActor);
}

TEST_CASE("Actor definitions fix the slot resources an actor owns",
          "[actors][actors-spawning]") {
  CHECK(kGimmickActor.Resources() == ActorResources{.gimmick = true});
  CHECK(kEquippedActor.Resources() == ActorResources{.model = true});
  CHECK(kTwoBodyActor.Resources() ==
        ActorResources{.model = true, .second_model = true});
}

TEST_CASE("An occupied actor slot refuses a different definition",
          "[actors][actors-spawning]") {
  actors::ActorInstanceTable handles;
  const SpawnedActor gimmick = handles.Begin(5, 0x4000, kGimmickActor);
  CHECK(handles.Definition(gimmick) == kGimmickActor);
  REQUIRE(handles.Publish(5, gimmick));
  CHECK(handles.At(5) == gimmick);
  CHECK(handles.Definition(gimmick) == kGimmickActor);
  CHECK(handles.Begin(5, 0x5000, kEquippedActor) == SpawnedActor::kNone);
  CHECK(handles.At(5) == gimmick);
  CHECK(handles.Definition(gimmick) == kGimmickActor);
}

TEST_CASE("Removal claims an actor's resources exactly once",
          "[actors][actors-spawning]") {
  actors::ActorInstanceTable handles;
  const SpawnedActor actor = handles.Begin(6, 0x6000, kTwoBodyActor);

  // An unpublished allocation (a failed creation) has nothing to remove.
  CHECK_FALSE(handles.ClaimRemoval(6, actor).has_value());
  REQUIRE(handles.Publish(6, actor));
  CHECK_FALSE(handles.ClaimRemoval(5, actor).has_value());
  CHECK(handles.ClaimRemoval(6, actor) ==
        ActorResources{.model = true, .second_model = true});
  // A second removal of the same instance, even before it is retired, claims
  // nothing, so nothing is released twice.
  CHECK_FALSE(handles.ClaimRemoval(6, actor).has_value());
  CHECK(handles.Remove(6, actor));
  CHECK_FALSE(handles.ClaimRemoval(6, actor).has_value());
}

TEST_CASE("A slot's replacement actor claims only its own resources",
          "[actors][actors-spawning]") {
  actors::ActorInstanceTable handles;
  const SpawnedActor first = handles.Begin(6, 0x6000, kTwoBodyActor);
  REQUIRE(handles.Publish(6, first));
  REQUIRE(handles.Remove(6, first));

  const SpawnedActor replacement = handles.Begin(6, 0x6000, kGimmickActor);
  REQUIRE(handles.Publish(6, replacement));
  CHECK_FALSE(handles.ClaimRemoval(6, first).has_value());
  CHECK(handles.ClaimRemoval(6, replacement) ==
        ActorResources{.gimmick = true});
}

TEST_CASE(
    "An empty actor slot cannot claim resources or publish a pending actor",
    "[actors][actors-spawning]") {
  actors::ActorInstanceTable handles;
  CHECK(handles.At(6) == SpawnedActor::kNone);
  CHECK_FALSE(handles.ClaimRemoval(6, handles.At(6)).has_value());
  const SpawnedActor pending = handles.Begin(6, 0x7000, kEquippedActor);
  CHECK(handles.At(6) == SpawnedActor::kNone);
  CHECK(handles.Resolve(pending) == 0x7000);
  CHECK_FALSE(handles.Installed(pending));
}

TEST_CASE("A pending allocation is found by its address until published",
          "[actors][actors-spawning]") {
  actors::ActorInstanceTable handles;
  CHECK(handles.Pending(0x1000) == SpawnedActor::kNone);
  const SpawnedActor actor = handles.Begin(3, 0x1000, kEquippedActor);
  CHECK(handles.Pending(0) == SpawnedActor::kNone);
  CHECK(handles.Pending(0x1000) == actor);
  REQUIRE(handles.Publish(3, actor));
  CHECK(handles.Pending(0x1000) == SpawnedActor::kNone);
  // The lookup did not install or re-key anything.
  CHECK(handles.At(3) == actor);
}

using actors::ActorRecordPart;
using content::ActorRecordTable;

TEST_CASE("An equipped actor's owned records bind only into its own parts",
          "[actors][actors-spawning][asset-ownership]") {
  // #48: an owned request names no memory; the actor its owner names
  // provides it, so a record of another slot binds nowhere.
  actors::ActorInstanceTable handles;
  const SpawnedActor actor = handles.Begin(3, 0x1000, kEquippedActor);
  CHECK(actors::OwnedActorRecordPart(handles, actor, ActorRecordTable::kActor,
                                     3) == ActorRecordPart::kBody);
  CHECK(actors::OwnedActorRecordPart(handles, actor, ActorRecordTable::kWeapon,
                                     6) == ActorRecordPart::kWeapon);
  CHECK(actors::OwnedActorRecordPart(handles, actor, ActorRecordTable::kWeapon,
                                     7) == ActorRecordPart::kShield);
  // Slot 7 is a second body's record, which an equipped actor lacks.
  CHECK_FALSE(
      actors::OwnedActorRecordPart(handles, actor, ActorRecordTable::kActor, 7)
          .has_value());
  CHECK_FALSE(
      actors::OwnedActorRecordPart(handles, actor, ActorRecordTable::kWeapon, 8)
          .has_value());
  CHECK_FALSE(
      actors::OwnedActorRecordPart(handles, actor, ActorRecordTable::kActor, -1)
          .has_value());
  REQUIRE(handles.Publish(3, actor));
  REQUIRE(handles.Remove(3, actor));
  CHECK_FALSE(
      actors::OwnedActorRecordPart(handles, actor, ActorRecordTable::kActor, 3)
          .has_value());
}

TEST_CASE("Second bodies and gimmicks bind only their own record tables",
          "[actors][actors-spawning][asset-ownership]") {
  actors::ActorInstanceTable handles;
  const SpawnedActor two_body = handles.Begin(2, 0x2000, kTwoBodyActor);
  CHECK(actors::OwnedActorRecordPart(handles, two_body,
                                     ActorRecordTable::kActor,
                                     2) == ActorRecordPart::kBody);
  CHECK(actors::OwnedActorRecordPart(handles, two_body,
                                     ActorRecordTable::kActor,
                                     6) == ActorRecordPart::kSecondBody);
  CHECK_FALSE(actors::OwnedActorRecordPart(handles, two_body,
                                           ActorRecordTable::kWeapon, 4)
                  .has_value());
  const SpawnedActor gimmick = handles.Begin(5, 0x3000, kGimmickActor);
  CHECK(actors::OwnedActorRecordPart(handles, gimmick,
                                     ActorRecordTable::kGimmick,
                                     5) == ActorRecordPart::kGimmick);
  CHECK_FALSE(actors::OwnedActorRecordPart(handles, gimmick,
                                           ActorRecordTable::kActor, 5)
                  .has_value());
  const SpawnedActor stranger = handles.At(6);
  CHECK_FALSE(actors::OwnedActorRecordPart(handles, stranger,
                                           ActorRecordTable::kActor, 6)
                  .has_value());
  CHECK_FALSE(actors::OwnedActorRecordPart(handles, SpawnedActor::kNone,
                                           ActorRecordTable::kActor, 0)
                  .has_value());
}

using content::ActorAssetOutcome;
using content::ActorAssetTicket;
using SettledLoad = std::pair<SpawnedActor, ActorAssetOutcome>;

// An actor load host over a real ticket table, recording each settled load.
struct FakeLoadHost final : actors::ActorLoadHost {
  content::ActorAssetCompletions tickets;
  std::vector<SettledLoad> settled;

  content::ActorAssetCompletion Completion(ActorAssetTicket ticket) override {
    return tickets.Find(ticket);
  }
  void Forget(ActorAssetTicket ticket) override { tickets.Forget(ticket); }
  void Settled(SpawnedActor actor,
               const content::ActorAssetCompletion& completion) override {
    settled.emplace_back(actor, completion.outcome);
  }
  ActorAssetTicket Issue(SpawnedActor actor) {
    const std::optional<ActorAssetTicket> ticket =
        tickets.Issue({.value = Raw(actor)});
    return Required(ticket);
  }
};

// Tracks a load of `actor` that has ended with `outcome`, or is pending.
ActorAssetTicket TrackLoad(FakeLoadHost& host, actors::ActorLoadTable& loads,
                           SpawnedActor actor, ActorAssetOutcome outcome) {
  const ActorAssetTicket ticket = host.Issue(actor);
  REQUIRE(loads.Track(actor, ticket));
  if (outcome != ActorAssetOutcome::kPending) {
    REQUIRE(host.tickets.Complete(ticket, outcome, 0));
  }
  return ticket;
}

TEST_CASE("An actor load table reports each ended load once",
          "[actors][actors-spawning][asset-ownership]") {
  FakeLoadHost host;
  actors::ActorLoadTable loads;
  const SpawnedActor actor = Handle(kFirstHandle);
  TrackLoad(host, loads, actor, ActorAssetOutcome::kLoaded);
  TrackLoad(host, loads, actor, ActorAssetOutcome::kFailed);
  TrackLoad(host, loads, actor, ActorAssetOutcome::kPending);

  loads.Settle(host);
  CHECK(host.settled ==
        std::vector<SettledLoad>{{actor, ActorAssetOutcome::kLoaded},
                                 {actor, ActorAssetOutcome::kFailed}});
  CHECK(loads.Tracked(actor) == 1);
  loads.Settle(host);
  CHECK(host.settled.size() == 2);
}

TEST_CASE("Settled actor loads forget their tickets, pending ones do not",
          "[actors][actors-spawning][asset-ownership]") {
  FakeLoadHost host;
  actors::ActorLoadTable loads;
  const SpawnedActor actor = Handle(kFirstHandle);
  const ActorAssetTicket ended =
      TrackLoad(host, loads, actor, ActorAssetOutcome::kFailed);
  const ActorAssetTicket pending =
      TrackLoad(host, loads, actor, ActorAssetOutcome::kPending);
  loads.Settle(host);
  CHECK(host.tickets.Find(ended).outcome == ActorAssetOutcome::kUnknown);
  CHECK(host.tickets.Find(pending).outcome == ActorAssetOutcome::kPending);
}

TEST_CASE("Releasing an actor's loads settles only that actor's tickets",
          "[actors][actors-spawning][asset-ownership]") {
  FakeLoadHost host;
  actors::ActorLoadTable loads;
  const SpawnedActor first = Handle(kFirstHandle);
  const SpawnedActor second = Handle(kFirstHandle + kHandleStride);
  const ActorAssetTicket cancelled = host.Issue(first);
  const ActorAssetTicket other = host.Issue(second);
  REQUIRE(loads.Track(first, cancelled));
  REQUIRE(loads.Track(second, other));
  REQUIRE(host.tickets.Complete(cancelled, ActorAssetOutcome::kCancelled, -2));

  loads.Release(host, first);
  CHECK(host.settled ==
        std::vector<SettledLoad>{{first, ActorAssetOutcome::kCancelled}});
  CHECK(loads.Tracked(first) == 0);
  CHECK(host.tickets.Find(other).outcome == ActorAssetOutcome::kPending);
  // A load released before it ends is reported pending and forgotten.
  loads.Release(host, second);
  CHECK(host.settled.back() ==
        SettledLoad{second, ActorAssetOutcome::kPending});
  CHECK(host.tickets.Find(other).outcome == ActorAssetOutcome::kUnknown);
  CHECK(loads.Tracked(second) == 0);
}

TEST_CASE("An actor load table refuses no actor, no ticket and overflow",
          "[actors][actors-spawning][asset-ownership]") {
  FakeLoadHost host;
  actors::ActorLoadTable loads;
  const SpawnedActor actor = Handle(kFirstHandle);
  const ActorAssetTicket ticket = host.Issue(actor);
  CHECK_FALSE(loads.Track(SpawnedActor::kNone, ticket));
  CHECK_FALSE(loads.Track(actor, ActorAssetTicket::kNone));
  for (std::size_t i = 0; i < actors::ActorLoadTable::kCapacity; ++i) {
    REQUIRE(loads.Track(actor, host.Issue(actor)));
  }
  CHECK_FALSE(loads.Track(actor, ticket));
  CHECK(loads.Tracked(actor) == actors::ActorLoadTable::kCapacity);
}

// A recording host: the actor table, the asset queue, the zone's ZUD cache
// and Ashley's state, with every edit logged in call order.
struct FakeSpawnHost final : actors::ActorSpawnHost {
  struct OwnedRequest {
    SpawnedActor actor = SpawnedActor::kNone;
    content::ActorAssetTicket ticket = content::ActorAssetTicket::kNone;
  };

  std::vector<std::string> log;
  std::string allocated_room_enemy_id;
  std::shared_ptr<const content::ActorArchetypeDefinition>
      allocated_room_archetype;
  std::vector<SpawnRefusal> refusals;
  std::array<SpawnedActor, actors::kBattleActorSlots> table{};
  std::array<actors::SpawnedState, actors::kBattleActorSlots> states{};
  std::vector<ActorAssetRequest> requests;
  std::vector<OwnedRequest> owned_requests;
  std::vector<SpawnedActor> queued_owners;
  std::vector<content::ActorAssetTicket> forgotten_assets;
  std::vector<content::ActorAssetOutcome> forgotten_outcomes;
  std::vector<content::ActorAssetTicket> checked_assets;
  std::vector<SpawnedActor> discarded;
  std::vector<SpawnedActor> cancelled_owners;
  std::vector<int> released_actor_models;
  std::vector<SpawnedActor> released_actor_owners;
  std::vector<int> released_weapon_models;
  bool refuse_allocation = false;
  bool refuse_install = false;
  bool allow_owned_cancel = true;
  std::uintptr_t next_handle = kFirstHandle;
  int queue_index = 4;
  int owned_submit_attempts = 0;
  int refuse_owned_submit_at = -1;
  int fail_owned_completion_at = -1;
  int pending_owned_completion_at = -1;
  content::ActorAssetCompletions owned_completions;
  int ai_result = 0;
  int roll = 10;
  int rolls = 0;
  int bone = -1;
  std::optional<actors::AuxiliaryIdentity> auxiliary;
  std::optional<actors::ActorDefaults> defaults;
  std::optional<actors::TemplateIdentity> identity;
  std::optional<actors::InitialStats> initial;
  std::optional<actors::TemplateEquipment> built_equipment;
  std::optional<actors::AttackReach> reach;
  std::optional<actors::SpawnDetails> details;
  std::optional<actors::RememberedSpawn> restored;
  actors::WeaponRange weapon_range{
      .range = 3, .range_y = 4, .range_z = 5, .attack_shape_angle = 0x21};
  std::optional<actors::EquippedModels> equipped;
  std::optional<actors::RememberedSpawn> remembered;
  bool busy = false;
  actors::AshleySnapshot snapshot;
  SpawnedActor character = SpawnedActor::kNone;
  VS::Items::InventoryModel inventory = VS::test_support::EmptyInventory();
  actors::CharacterTemplate ashley;
  actors::WeaponRange ashley_range{
      .range = 6, .range_y = 7, .range_z = 8, .attack_shape_angle = 2};

  void Refuse(SpawnRefusal refusal) override { refusals.push_back(refusal); }
  void Diagnostic(int code) override {
    Log(std::format("Diagnostic {:#x}", code));
  }
  int RandomAveraged(int range) override {
    CHECK(range == actors::kStatRollRange);
    ++rolls;
    return roll;
  }

  SpawnedActor ActorAt(std::size_t slot) const override {
    return slot < table.size() ? table.at(slot) : SpawnedActor::kNone;
  }
  bool SlotIsEmpty(std::size_t slot) const override {
    return ActorAt(slot) == SpawnedActor::kNone;
  }
  SpawnedActor Allocate(ActorDefinition definition,
                        std::size_t /*slot*/) override {
    Log(std::format("Allocate {}", static_cast<int>(definition.shape)));
    if (refuse_allocation) {
      return SpawnedActor::kNone;
    }
    const SpawnedActor actor = Handle(next_handle);
    next_handle += kHandleStride;
    return actor;
  }
  SpawnedActor AllocateRoomEnemy(
      ActorDefinition definition, std::size_t slot, std::string_view enemy_id,
      std::shared_ptr<const content::ActorArchetypeDefinition> archetype)
      override {
    allocated_room_enemy_id = enemy_id;
    allocated_room_archetype = std::move(archetype);
    return Allocate(definition, slot);
  }
  void DiscardUninstalled(SpawnedActor actor) override {
    discarded.push_back(actor);
    Log("DiscardUninstalled");
  }
  void Install(std::size_t slot, SpawnedActor actor) override {
    Log(std::format("Install {}", slot));
    if (!refuse_install) {
      table.at(slot) = actor;
    }
  }
  bool InstallIfEmpty(std::size_t slot, SpawnedActor actor) override {
    Log(std::format("InstallIfEmpty {}", slot));
    if (refuse_install || table.at(slot) != SpawnedActor::kNone) {
      return false;
    }
    table.at(slot) = actor;
    return true;
  }
  void SetEquippedWeaponCategory(SpawnedActor /*actor*/,
                                 std::uint8_t category) override {
    Log(std::format("Category {}", category));
  }
  void WriteAuxiliaryIdentity(
      SpawnedActor /*actor*/,
      const actors::AuxiliaryIdentity& written) override {
    auxiliary = written;
    Log("AuxiliaryIdentity");
  }
  std::array<std::uint8_t, actors::kWeaponCategoryBounds> WeaponCategoryBounds()
      const override {
    return {0, 10, 20, 30, 40, 50, 60, 70, 80, 90, 100};
  }

  void WriteDefaults(std::size_t slot,
                     const actors::ActorDefaults& written) override {
    defaults = written;
    states.at(slot) = {.kind = written.disposition.kind,
                       .weapon_drawn = written.disposition.weapon_drawn ? 1 : 0,
                       .walk_speed = actors::kDefaultWalkSpeed,
                       .run_speed = actors::kDefaultRunSpeed};
    Log(std::format("Defaults {}", slot));
  }
  void WriteTemplateIdentity(std::size_t slot,
                             const actors::TemplateIdentity& written) override {
    identity = written;
    states.at(slot).kind = written.disposition.kind;
    states.at(slot).weapon_drawn = written.disposition.weapon_drawn ? 1 : 0;
    Log(std::format("TemplateIdentity {}", slot));
  }
  void WriteInitialStats(std::size_t slot,
                         const actors::InitialStats& written) override {
    initial = written;
    states.at(slot).walk_speed = written.walk_speed;
    states.at(slot).run_speed = written.run_speed;
    Log(std::format("InitialStats {}", slot));
  }
  actors::WeaponRange BuildTemplateEquipment(
      std::size_t slot,
      const std::optional<actors::TemplateEquipment>& equipment) override {
    built_equipment = equipment;
    Log(std::format("BuildEquipment {}", slot));
    return weapon_range;
  }
  void WriteAttackReach(std::size_t slot,
                        const actors::AttackReach& written) override {
    reach = written;
    Log(std::format("AttackReach {}", slot));
  }
  actors::SpawnedState State(std::size_t slot) const override {
    return states.at(slot);
  }
  void WriteSpawnDetails(std::size_t slot,
                         const actors::SpawnDetails& written) override {
    details = written;
    Log(std::format("SpawnDetails {}", slot));
  }
  void SetTemplateWord(std::size_t slot, std::int32_t word) override {
    Log(std::format("TemplateWord {} {}", slot, word));
  }
  void RestoreRemembered(std::size_t slot,
                         const actors::RememberedSpawn& written) override {
    restored = written;
    Log(std::format("RestoreRemembered {}", slot));
  }
  void InflictStatuses(std::size_t slot, std::int32_t statuses) override {
    Log(std::format("InflictStatuses {} {:#x}", slot, statuses));
  }
  void LinkAfterLeader(std::size_t slot) override {
    Log(std::format("LinkAfterLeader {}", slot));
  }
  void ClearNext(std::size_t slot) override {
    Log(std::format("ClearNext {}", slot));
  }
  int FindBoneTag(std::size_t /*slot*/, int tag, int /*kind*/) const override {
    return bone < 0 ? -1 : bone + tag;
  }
  int BoneTag(std::size_t /*slot*/, int tagged, int /*kind*/) const override {
    return tagged + 0x40;
  }
  std::optional<actors::EquippedModels> Equipped(
      std::size_t /*slot*/) const override {
    return equipped;
  }

  void DrawWeapon(std::size_t slot, int mode) override {
    Log(std::format("DrawWeapon {} {}", slot, mode));
  }
  void SetDisplayFlags(std::size_t slot, std::uint32_t flags) override {
    Log(std::format("Display {} {:#x}", slot, flags));
  }
  void PlayAnimation(std::size_t slot, int animation) override {
    Log(std::format("Animation {} {}", slot, animation));
  }
  void SetWalkRunSpeeds(std::size_t slot, std::uint64_t walk_speed_fixed,
                        std::uint64_t run_speed_fixed) override {
    Log(std::format("Speeds {} {:#x} {:#x}", slot, walk_speed_fixed,
                    run_speed_fixed));
  }
  void SetCombatPose(std::size_t slot, int pose) override {
    Log(std::format("CombatPose {} {}", slot, pose));
  }
  int CreateAiState(std::size_t slot, int flags) override {
    Log(std::format("AiState {} {}", slot, flags));
    return ai_result;
  }
  void InitializePlaceholder(std::size_t slot, int actor_id) override {
    Log(std::format("Placeholder {} {}", slot, actor_id));
  }
  void QueueBaseSequence(SpawnedActor /*actor*/, std::size_t slot) override {
    Log(std::format("BaseSequence {}", slot));
  }
  void QueueWeaponSequence(SpawnedActor /*actor*/, std::size_t slot,
                           std::uint8_t category, int flags) override {
    Log(std::format("WeaponSequence {} {} {}", slot, category, flags));
  }

  int QueueAsset(const ActorAssetRequest& request) override {
    requests.push_back(request);
    busy = true;
    Log("QueueAsset");
    return queue_index;
  }
  std::optional<content::ActorAssetTicket> SubmitOwnedAsset(
      const ActorAssetRequest& request, SpawnedActor actor) override {
    const int attempt = owned_submit_attempts++;
    if (attempt == refuse_owned_submit_at) {
      return std::nullopt;
    }
    const content::ActorAssetOwner owner{.value =
                                             static_cast<std::uint64_t>(actor)};
    const std::optional<content::ActorAssetTicket> ticket =
        owned_completions.Issue(owner);
    if (!ticket) {
      return std::nullopt;
    }
    if (QueueAsset(request) < 0) {
      owned_completions.Forget(*ticket);
      return std::nullopt;
    }
    owned_requests.push_back({.actor = actor, .ticket = *ticket});
    return ticket;
  }
  int QueueOwnedAsset(const ActorAssetRequest& request,
                      SpawnedActor actor) override {
    Log("QueueOwnedAsset");
    if (queue_index < 0) {
      return queue_index;
    }
    const content::ActorAssetOwner owner{.value =
                                             static_cast<std::uint64_t>(actor)};
    const std::optional<content::ActorAssetTicket> ticket =
        owned_completions.Issue(owner);
    if (!ticket) {
      return -1;
    }
    requests.push_back(request);
    queued_owners.push_back(actor);
    owned_requests.push_back({.actor = actor, .ticket = *ticket});
    busy = true;
    return queue_index;
  }
  content::ActorAssetCompletion AssetCompletion(
      content::ActorAssetTicket ticket) override {
    checked_assets.push_back(ticket);
    return owned_completions.Find(ticket);
  }
  void ForgetAsset(content::ActorAssetTicket ticket) override {
    forgotten_assets.push_back(ticket);
    forgotten_outcomes.push_back(owned_completions.Find(ticket).outcome);
    owned_completions.Forget(ticket);
  }
  bool CancelOwnedAssets(SpawnedActor actor) override {
    if (!allow_owned_cancel) {
      return false;
    }
    cancelled_owners.push_back(actor);
    for (const OwnedRequest& request : owned_requests) {
      if (request.actor == actor) {
        static_cast<void>(owned_completions.Complete(
            request.ticket, content::ActorAssetOutcome::kCancelled,
            content::kAssetRefused));
      }
    }
    busy = false;
    return true;
  }
  bool AssetQueueIdle() const override { return !busy; }
  void UpdateAssetQueue() override {
    busy = false;
    for (std::size_t i = 0; i < owned_requests.size(); ++i) {
      if (static_cast<int>(i) == pending_owned_completion_at) continue;
      const content::ActorAssetOutcome outcome =
          static_cast<int>(i) == fail_owned_completion_at
              ? content::ActorAssetOutcome::kFailed
              : content::ActorAssetOutcome::kLoaded;
      static_cast<void>(owned_completions.Complete(
          owned_requests.at(i).ticket, outcome,
          outcome == content::ActorAssetOutcome::kLoaded
              ? content::kAssetDone
              : content::kAssetRefused));
    }
    Log("UpdateQueue");
  }
  void PumpLoading() override { Log("Pump"); }
  void ReleaseActorModel(SpawnedActor owner, int slot) override {
    released_actor_models.push_back(slot);
    released_actor_owners.push_back(owner);
    Log(std::format("ReleaseActorModel {}", slot));
  }
  void ReleaseWeaponModel(SpawnedActor /*owner*/, int slot) override {
    released_weapon_models.push_back(slot);
    Log(std::format("Release {}", slot));
  }

  std::optional<actors::RememberedSpawn> Remembered(
      std::uint8_t /*spawn_index*/) const override {
    return remembered;
  }

  actors::AshleySnapshot ReadAshleySnapshot() const override {
    return snapshot;
  }
  SpawnedActor Character() const override { return character; }
  void SetCharacter(SpawnedActor actor) override {
    character = actor;
    Log("SetCharacter");
  }
  void RestoreAshleyVitals(const actors::AshleySnapshot& /*saved*/) override {
    Log("RestoreVitals");
  }
  void InflictCharacterStatuses(std::int32_t statuses) override {
    Log(std::format("CharacterStatuses {:#x}", statuses));
  }
  void RestoreAshleyConditions(
      const actors::AshleySnapshot& /*saved*/) override {
    Log("RestoreConditions");
  }
  void SetCharacterWeaponDrawn(std::int32_t weapon_drawn) override {
    Log(std::format("CharacterDrawn {}", weapon_drawn));
  }
  void SetHudBattleMode(int mode) override {
    Log(std::format("HudMode {}", mode));
  }
  void ClearAshleySnapshotPending() override {
    snapshot.pending = false;
    Log("ClearPending");
  }
  void RestoreCamera(std::int32_t pitch, std::int32_t distance) override {
    Log(std::format("Camera {} {}", pitch, distance));
  }
  const VS::Items::InventoryModel& ReadAshleyInventory() const override {
    return inventory;
  }
  actors::CharacterTemplate AshleyTemplate() const override { return ashley; }
  actors::WeaponRange LoadAshleyWeapon(
      std::optional<VS::Items::ItemHandle> weapon) override {
    Log("AshleyWeapon " + Opt(weapon));
    return ashley_range;
  }
  void LoadAshleyShield(std::optional<VS::Items::ItemHandle> shield) override {
    Log("AshleyShield " + Opt(shield));
  }
  void LoadAshleyArmor(std::size_t limb,
                       std::optional<VS::Items::ItemHandle> armor) override {
    Log(std::format("AshleyArmor {} ", limb) + Opt(armor));
  }
  void LoadAshleyAccessory(
      std::optional<VS::Items::ItemHandle> armor) override {
    Log("AshleyAccessory " + Opt(armor));
  }

  void Log(std::string entry) { log.push_back(std::move(entry)); }
};

void CompleteOwnedScriptedActorLoad(FakeSpawnHost& host,
                                    actors::ScriptedActorSpawnTable& pending) {
  host.UpdateAssetQueue();
  const content::ActorAssetTicket ticket = host.owned_requests.at(0).ticket;
  actors::CompleteScriptedActorSpawn(host, pending, Handle(kFirstHandle),
                                     host.AssetCompletion(ticket).outcome);
}

actors::CharacterTemplate EnemyTemplate() {
  actors::CharacterTemplate character;
  character.sub_type = 0x0102;
  character.model_id = 0x30;
  character.reach = 0x23;
  character.hp = 120;
  character.strength = 30;
  character.intelligence = 31;
  character.agility = 32;
  character.material = 3;
  character.walk_speed = 10;
  character.run_speed = 20;
  character.blade_model = 5;
  character.blade_category = 4;
  character.weapon_material = 2;
  character.shield_model = 6;
  character.shield_material = 1;
  character.archetype = "archetype.zud";
  character.ai_settings = 0x1234;
  auto archetype = std::make_shared<content::ActorArchetypeDefinition>();
  archetype->body = std::make_shared<content::ShpModelDocument>();
  archetype->weapon = std::make_shared<content::WepModelDocument>();
  archetype->shield = std::make_shared<content::WepModelDocument>();
  archetype->common_animation = std::make_shared<content::SeqFile>();
  archetype->battle_animation = std::make_shared<content::SeqFile>();
  character.native_assets =
      actors::NativeRoomEnemyAssets{.archetype = std::move(archetype)};
  return character;
}

actors::RoomSpawn EnemySpawn() {
  actors::RoomSpawn spawn;
  spawn.index = 7;
  spawn.placement = {.tile_x = 5, .surface = 3, .tile_z = 6, .facing = 2};
  spawn.ai = {.group = 0xB,
              .decision = 4,
              .linked_group = 6,
              .patrol_row = 3,
              .wander_radius = 0x2F,
              .wander_x = 0x11,
              .wander_z = 0x1E,
              .settings_override = 0x7FF,
              .special_mode = true,
              .allow_fallback = false,
              .patrol_rate = true};
  spawn.guaranteed_items = {{.id = 0x101, .count = 1},
                            {.id = 0x102, .count = 2},
                            {.count = 3, .definition = "consumable.tonic"}};
  spawn.random_drop = {.id = 0x103, .count = 30};
  spawn.facing = 9;
  spawn.variant = 3;
  spawn.combat_pose = 4;
  return spawn;
}

// Ashley's actor is in slot 0.
void PrepareRoom(FakeSpawnHost& host) {
  host.table.at(actors::kAshleySlot) = Handle(0x10);
}

// The table is as before the call and nothing was queued or installed.
void CheckNothingSpawned(
    const FakeSpawnHost& host,
    const std::array<SpawnedActor, actors::kBattleActorSlots>& table) {
  CHECK(host.table == table);
  CHECK(host.requests.empty());
  CHECK(std::ranges::none_of(host.log, [](const std::string& entry) {
    return entry.starts_with("Install");
  }));
}
}  // namespace

TEST_CASE("Spawn dispositions, gaits and weapon categories follow the original",
          "[actors][actors-spawning]") {
  using actors::SpawnDisposition;
  struct DispositionCase {
    std::size_t slot;
    int flags;
    SpawnDisposition expected;
  };
  const std::array<DispositionCase, 7> dispositions{{
      {.slot = 0, .flags = 1, .expected = {.kind = 1}},
      {.slot = 1, .flags = 1, .expected = {.kind = 2}},
      {.slot = 5, .flags = 1, .expected = {.kind = 4, .weapon_drawn = true}},
      {.slot = 5, .flags = 5, .expected = {.kind = 4, .weapon_drawn = true}},
      {.slot = 5, .flags = 2, .expected = {.kind = 8}},
      {.slot = 5, .flags = 3, .expected = {.kind = 8}},
      {.slot = 5, .flags = 0x1C, .expected = {.kind = 2}},
  }};
  for (const DispositionCase& entry : dispositions) {
    CAPTURE(entry.slot, entry.flags);
    CHECK(actors::DispositionFor(entry.slot, entry.flags) == entry.expected);
  }

  struct GaitCase {
    int model;
    actors::MovementGait expected;
  };
  const std::array<GaitCase, 3> gaits{{
      {.model = 41, .expected = {.movement_class = 16, .gait_class = 32}},
      {.model = 48, .expected = {.movement_class = 2, .gait_class = 8}},
      {.model = 7, .expected = {.movement_class = 2, .gait_class = 4}},
  }};
  for (const GaitCase& entry : gaits) {
    CAPTURE(entry.model);
    CHECK(actors::DefaultMovementGait(entry.model) == entry.expected);
  }

  const std::array<std::uint8_t, actors::kWeaponCategoryBounds> bounds{
      0, 10, 20, 30, 40, 50, 60, 70, 80, 90, 100};
  const std::array<std::pair<int, std::uint8_t>, 5> categories{{
      {0, 10},
      {5, 1},
      {10, 1},
      {11, 2},
      {101, 11},
  }};
  for (const auto& [blade, category] : categories) {
    CAPTURE(blade);
    CHECK(actors::EquippedWeaponCategory(blade, bounds) == category);
  }
}

TEST_CASE("Spawn stat, speed and reach rules follow the original",
          "[actors][actors-spawning]") {
  // A stat authored within 0-999 clamps its roll to that range as the original
  // did; one authored above 999 keeps its rolled value (#593), saturated to 32
  // bits instead of wrapping as the original's short sum did.
  struct Clamp {
    std::int32_t base;
    std::int32_t roll;
    std::int32_t clamped;
  };
  constexpr auto kMax = std::numeric_limits<std::int32_t>::max();
  const std::array<Clamp, 9> clamps{{
      {5, -10, 0},
      {-32765, 0, 0},
      {500, 0, 500},
      {500, 7, 507},
      {995, 10, 999},
      {1200, -10, 1190},
      {0x7FFF, 10, 0x7FFF + 10},
      {40000, 0, 40000},
      {kMax, 10, kMax},
  }};
  for (const auto& [base, roll, clamped] : clamps) {
    CAPTURE(base, roll);
    CHECK(actors::ClampInitialStat(base, roll) == clamped);
  }
  CHECK(actors::ScaledSpeed(18) == 16);
  CHECK(actors::ScaledSpeed(255) == 229);
  CHECK(actors::ScaledSpeed(300) == 270);
  CHECK(actors::ScaledSpeed(400) == 360);
  CHECK(actors::InitialStatuses(-1) == static_cast<std::int32_t>(0x80000000U));
  CHECK(actors::InitialStatuses(5) == 0);

  CHECK(
      actors::AttackReachFor(
          {.range = 3, .range_y = 4, .range_z = 5, .attack_shape_angle = 0x3F},
          0xE2) ==
      actors::AttackReach{
          .range = 229, .range_y = 230, .range_z = 231, .shape_angle = 0x1F});
  CHECK_FALSE(actors::AttackReachFor({.range_z = 200}, 56));
}

TEST_CASE("Gimmick texture slots and room enemy placements follow the original",
          "[actors][actors-spawning]") {
  const std::array<std::pair<int, std::uint8_t>, 3> slots{{
      {0x1234, 0x12},
      {-0x100, 0xFF},
      {-0xFF, 0},
  }};
  for (const auto& [actor_id, slot] : slots) {
    CAPTURE(actor_id);
    CHECK(actors::AuxiliaryTextureSlot(actor_id) == slot);
  }

  actors::RoomSpawn spawn;
  spawn.placement = {.tile_x = 1, .surface = 3, .tile_z = 2, .facing = 5};
  CHECK(actors::RoomEnemyPlacement(spawn, std::nullopt) ==
        actors::SpawnPlacement{
            .tile_x = 1, .surface = 1, .tile_z = 2, .facing = 0x40});
  actors::RememberedSpawn remembered;
  remembered.placement = {
      .tile_x = 9, .surface = 0xFE, .tile_z = 8, .facing = 77};
  CHECK(actors::RoomEnemyPlacement(spawn, remembered) ==
        actors::SpawnPlacement{
            .tile_x = 9, .surface = 0, .tile_z = 8, .facing = 77});
  CHECK(actors::PackPlacement(
            {.tile_x = 1, .surface = 2, .tile_z = 3, .facing = 4}) ==
        0x04030201U);
}

TEST_CASE("A room spawn keeps the low bytes of its placement's fields",
          "[actors][actors-spawning]") {
  // A placement's fields past the actor's bytes keep their low bytes.
  VS::Content::RoomEnemyPlacement wide;
  wide.tile_x = 0x1F1;
  wide.surface = 0x102;
  wide.tile_z = 0x2F3;
  wide.facing_quadrant = 0x103;
  wide.drop = VS::Content::RoomItemDrop{.item = 0x1'0101, .amount = 0x1FF};
  wide.variant = 0x1AB;
  wide.combat_pose = 0x1CD;
  wide.enemy_id = "enemy.native_training";
  const actors::RoomSpawn narrowed = actors::RoomSpawnOf(0x7F, wide);
  CHECK(narrowed.index == 0x7F);
  CHECK(narrowed.placement ==
        actors::SpawnPlacement{
            .tile_x = 0xF1, .surface = 2, .tile_z = 0xF3, .facing = 3});
  CHECK(narrowed.guaranteed_items.at(0) ==
        actors::ItemDrop{.id = 0x101, .count = 0xFF});
  CHECK(narrowed.variant == 0xAB);
  CHECK(narrowed.combat_pose == 0xCD);
  CHECK(narrowed.enemy_id == "enemy.native_training");
}

TEST_CASE("Ashley selects native equipment beyond byte-sized slots",
          "[actors][actors-spawning]") {
  namespace support = VS::test_support;
  namespace items = VS::Items;
  auto policy = items::kCarriedPolicy;
  policy.capacities.fill(300);
  items::InventoryState state;
  auto blade = support::InventoryBlade();
  blade.model = 9;
  auto shield = support::InventoryArmor(127);
  shield.model = 5;
  state.blades.push_back({270, blade});
  state.grips.push_back({269, support::InventoryGrip()});
  state.weapons.push_back({260, {.blade = 270, .grip = 269, .equipped = true}});
  state.shields.push_back({259, {.base = shield, .equipped = true}});
  auto inventory = support::InventoryValue(items::InventoryModel::FromState(
      support::InventoryCatalog(), policy, state));
  CHECK(actors::ChooseAshleyEquipment(inventory) ==
        actors::AshleyEquipment{
            .weapon = support::InventoryHandle(
                inventory, items::InventoryTable::kWeapon, 260),
            .blade_model = 9,
            .blade_material = 3,
            .shield = support::InventoryHandle(
                inventory, items::InventoryTable::kShield, 259),
            .shield_model = 5,
            .shield_material = 4});
  state.weapons.front().item.blade = 271;
  CHECK_FALSE(items::InventoryModel::FromState(support::InventoryCatalog(),
                                               policy, state));
  auto unarmed = support::EmptyInventory();
  CHECK(actors::ChooseAshleyEquipment(unarmed) == actors::AshleyEquipment{});
}

TEST_CASE("Ashley selects named parts without any equipment model number",
          "[actors][actors-spawning][native-item-appearance]") {
  namespace support = VS::test_support;
  namespace items = VS::Items;
  const auto catalog = std::make_shared<const content::ItemCatalog>(
      support::InventoryValue(content::ItemCatalog::Create({
          {.id = "blade.practice",
           .kind = content::ItemKind::kBlade,
           .model = "model.weapon.practice"},
          {.id = "grip.practice", .kind = content::ItemKind::kGrip},
          {.id = "shield.practice",
           .kind = content::ItemKind::kShield,
           .model = "model.weapon.buckler"},
      })));
  auto blade = support::InventoryBlade();
  blade.definition = "blade.practice";
  blade.model = 0;
  blade.category = 3;
  auto grip = support::InventoryGrip();
  grip.definition = "grip.practice";
  auto shield = support::InventoryArmor(127);
  shield.definition = "shield.practice";
  shield.model = 0;
  items::InventoryState state;
  state.blades.push_back({0, blade});
  state.grips.push_back({0, grip});
  state.weapons.push_back({0, {.blade = 0, .grip = 0, .equipped = true}});
  state.shields.push_back({0, {.base = shield, .equipped = true}});
  const auto inventory =
      support::InventoryValue(items::InventoryModel::FromState(
          catalog, items::kCarriedPolicy, std::move(state)));
  const auto chosen = actors::ChooseAshleyEquipment(inventory);
  if (!chosen) FAIL("could not select the named weapon");
  CHECK(chosen->blade_category == 3);
  CHECK(
      chosen->blade_appearance ==
      content::EquipmentAppearance{"model.weapon.practice", "material.bronze"});
  CHECK(chosen->shield_appearance ==
        content::EquipmentAppearance{"model.weapon.buckler", "material.iron"});
}

TEST_CASE("A gimmick actor takes the first free slot and queues its model",
          "[actors][actors-spawning]") {
  FakeSpawnHost host;
  host.table.at(2) = Handle(0x20);
  const SpawnedActor actor = actors::CreateAuxiliaryActor(
      host, actors::kAnyAuxiliarySlot, 0x1234,
      {.tile_x = 1, .surface = 0x53, .tile_z = 2, .facing = 3}, 7);
  REQUIRE(actor == Handle(kFirstHandle));
  CHECK(host.table.at(3) == actor);
  CHECK(host.auxiliary == actors::AuxiliaryIdentity{.id = 3});
  ActorAssetRequest expected{};
  expected.kind = Kind(ActorAssetKind::kGimmick);
  expected.target_slot = 3;
  expected.placement = actors::PackPlacement(
      {.tile_x = 1, .surface = 1, .tile_z = 2, .facing = 3});
  expected.sub_kind = 0x34;
  expected.texture_slot = 0x12;
  expected.material = 7;
  expected.variant = 5;
  CHECK(host.requests == std::vector<ActorAssetRequest>{expected});
  CHECK(host.log ==
        std::vector<std::string>{"Allocate 0", "AuxiliaryIdentity",
                                 "QueueAsset", "UpdateQueue", "Pump",
                                 "Install 3", "Placeholder 3 4660",
                                 "AiState 3 -1", "Display 3 0x1846"});
  CHECK(host.refusals.empty());
  CHECK(host.owned_requests.size() == 1);
  CHECK(host.forgotten_outcomes ==
        std::vector{content::ActorAssetOutcome::kLoaded});
}

TEST_CASE("A gimmick actor is refused without a slot or an allocation",
          "[actors][actors-spawning]") {
  FakeSpawnHost full;
  for (std::size_t slot = actors::kFirstAuxiliarySlot;
       slot < actors::kSpawnActorSlots; ++slot) {
    full.table.at(slot) = Handle(0x20 + slot);
  }
  const auto full_table = full.table;
  CHECK(actors::CreateAuxiliaryActor(full, actors::kAnyAuxiliarySlot, 1, {},
                                     0) == SpawnedActor::kNone);
  CHECK(full.log == std::vector<std::string>{"Diagnostic 0x86"});
  CheckNothingSpawned(full, full_table);

  FakeSpawnHost refused;
  refused.refuse_allocation = true;
  const auto empty_table = refused.table;
  CHECK(actors::CreateAuxiliaryActor(refused, 5, 1, {}, 0) ==
        SpawnedActor::kNone);
  CHECK(refused.refusals == std::vector{SpawnRefusal::kAllocation});
  CHECK(refused.log == std::vector<std::string>{"Allocate 0"});
  CheckNothingSpawned(refused, empty_table);
}

TEST_CASE("A gimmick actor is refused in an occupied slot or outside the table",
          "[actors][actors-spawning]") {
  FakeSpawnHost occupied;
  occupied.table.at(4) = Handle(0x20);
  CHECK(actors::CreateAuxiliaryActor(occupied, 4, 1, {}, 0) ==
        SpawnedActor::kNone);
  CHECK(occupied.refusals.empty());
  CHECK(occupied.log.empty());

  FakeSpawnHost outside;
  CHECK(actors::CreateAuxiliaryActor(outside, 42, 1, {}, 0) ==
        SpawnedActor::kNone);
  CHECK(outside.refusals == std::vector{SpawnRefusal::kActorSlot});
  CHECK(outside.log.empty());
}

TEST_CASE("Auxiliary actors require a loaded request before publication",
          "[actors][actors-spawning][auxiliary-ownership]") {
  for (const bool submission : {true, false}) {
    FakeSpawnHost host;
    if (submission) {
      host.refuse_owned_submit_at = 0;
    } else {
      host.fail_owned_completion_at = 0;
    }
    CHECK(actors::CreateAuxiliaryActor(host, 2, 1, {}, 0) ==
          SpawnedActor::kNone);
    CHECK(host.table.at(2) == SpawnedActor::kNone);
    CHECK(host.discarded == std::vector{Handle(kFirstHandle)});
    CHECK(host.cancelled_owners == std::vector{Handle(kFirstHandle)});
    CHECK(host.refusals == std::vector{SpawnRefusal::kAssetQueue});
    CHECK(std::ranges::none_of(host.log, [](const std::string& entry) {
      return entry.starts_with("Placeholder ") || entry.starts_with("AiState ");
    }));
  }
}

TEST_CASE("Auxiliary actors discard a loaded model if publication is refused",
          "[actors][actors-spawning][auxiliary-ownership]") {
  FakeSpawnHost host;
  host.refuse_install = true;
  CHECK(actors::CreateAuxiliaryActor(host, 2, 1, {}, 0) == SpawnedActor::kNone);
  CHECK(host.table.at(2) == SpawnedActor::kNone);
  CHECK(host.discarded == std::vector{Handle(kFirstHandle)});
  CHECK(host.forgotten_assets.size() == 1);
  CHECK(std::ranges::none_of(host.log, [](const std::string& entry) {
    return entry.starts_with("Placeholder ") || entry.starts_with("AiState ");
  }));
}

TEST_CASE("Auxiliary actors cancel pending tickets before forgetting them",
          "[actors][actors-spawning][auxiliary-ownership]") {
  FakeSpawnHost host;
  host.pending_owned_completion_at = 0;
  CHECK(actors::CreateAuxiliaryActor(host, 2, 1, {}, 0) == SpawnedActor::kNone);
  CHECK(host.table.at(2) == SpawnedActor::kNone);
  CHECK(host.discarded == std::vector{Handle(kFirstHandle)});
  CHECK(host.forgotten_outcomes ==
        std::vector{content::ActorAssetOutcome::kCancelled});
}

namespace {
constexpr actors::SpawnPlacement EquippedPlacement() {
  return {.tile_x = 4, .surface = 1, .tile_z = 5, .facing = 6};
}

// Actor 3 with model 0x22, blade 15 (material 2) and shield 6 (material 1).
SpawnedActor CreateEquippedActor(FakeSpawnHost& host) {
  host.table.at(actors::kAshleySlot) = Handle(0x10);
  return actors::CreateActorWithEquipment(host, 3, 0x22, 15, 2, 6, 1,
                                          EquippedPlacement(), 1);
}
}  // namespace

TEST_CASE("An equipped actor queues its models and joins the list after Ashley",
          "[actors][actors-spawning]") {
  FakeSpawnHost host;
  const SpawnedActor actor = CreateEquippedActor(host);
  REQUIRE(actor == Handle(kFirstHandle));
  CHECK(host.table.at(3) == actor);
  CHECK(host.log == std::vector<std::string>{"Allocate 1",
                                             "Category 2",
                                             "QueueAsset",
                                             "BaseSequence 3",
                                             "Release 6",
                                             "QueueAsset",
                                             "Release 7",
                                             "QueueAsset",
                                             "WeaponSequence 3 2 1",
                                             "UpdateQueue",
                                             "Pump",
                                             "Animation 3 0",
                                             "Display 3 0x1847",
                                             "Install 3",
                                             "Defaults 3",
                                             "DrawWeapon 3 0",
                                             "Speeds 3 0x9000 0x12000",
                                             "CombatPose 3 0",
                                             "LinkAfterLeader 3",
                                             "Display 3 0x1846",
                                             "TemplateWord 3 0",
                                             "AiState 3 -1"});
  CHECK(host.defaults ==
        actors::ActorDefaults{.id = 3,
                              .model_id = 0x22,
                              .blade_id = 15,
                              .shield_id = 6,
                              .disposition = {.kind = 4, .weapon_drawn = true},
                              .interaction_flags = 0,
                              .gait = {.movement_class = 2, .gait_class = 4}});
}

TEST_CASE("An equipped actor's requests load its slots and it owns its parts",
          "[actors][actors-spawning]") {
  FakeSpawnHost host;
  const SpawnedActor actor = CreateEquippedActor(host);
  REQUIRE(host.requests.size() == 3);
  ActorAssetRequest model{};
  model.kind = Kind(ActorAssetKind::kActorModelLoad);
  model.target_slot = 3;
  model.model_id = 0x22;
  model.placement = actors::PackPlacement(EquippedPlacement());
  model.sub_kind = actors::kDefaultSubKind;
  model.material = actors::kModelLoadMaterial;
  CHECK(host.requests.at(0) == model);
  ActorAssetRequest shield{};
  shield.kind = Kind(ActorAssetKind::kWeaponModelLoad);
  shield.target_slot = 7;
  shield.model_id = 6;
  shield.sub_kind = 3;
  shield.texture_slot = actors::kShieldTextureSlot;
  shield.material = 1;
  CHECK(host.requests.at(2) == shield);
  // Each initial model request is submitted under the allocated actor owner.
  REQUIRE(host.owned_requests.size() == 3);
  CHECK(std::ranges::all_of(
      host.owned_requests, [actor](const FakeSpawnHost::OwnedRequest& request) {
        return request.actor == actor;
      }));
}

TEST_CASE("Equipped actor stays unpublished when a model load fails",
          "[actors][actors-spawning]") {
  FakeSpawnHost host;
  host.table.at(actors::kAshleySlot) = Handle(0x10);
  host.fail_owned_completion_at = 1;

  CHECK(CreateEquippedActor(host) == SpawnedActor::kNone);
  CHECK(host.table.at(3) == SpawnedActor::kNone);
  CHECK(host.discarded == std::vector{Handle(kFirstHandle)});
  CHECK(host.refusals == std::vector{SpawnRefusal::kAssetQueue});
  CHECK(host.forgotten_outcomes ==
        std::vector{content::ActorAssetOutcome::kLoaded,
                    content::ActorAssetOutcome::kFailed,
                    content::ActorAssetOutcome::kLoaded});
  CHECK(host.released_actor_models == std::vector{3});
  CHECK(host.released_weapon_models == std::vector{6, 7, 6, 7});
}

TEST_CASE("Equipped actor cleans up when a model request is refused",
          "[actors][actors-spawning]") {
  FakeSpawnHost host;
  host.table.at(actors::kAshleySlot) = Handle(0x10);
  host.refuse_owned_submit_at = 1;

  CHECK(CreateEquippedActor(host) == SpawnedActor::kNone);
  CHECK(host.table.at(3) == SpawnedActor::kNone);
  CHECK(host.discarded == std::vector{Handle(kFirstHandle)});
  CHECK(host.refusals == std::vector{SpawnRefusal::kAssetQueue});
  CHECK(host.forgotten_outcomes ==
        std::vector{content::ActorAssetOutcome::kCancelled});
  CHECK(host.released_actor_models == std::vector{3});
  CHECK(host.released_weapon_models == std::vector{6, 6, 7});
}

TEST_CASE("Ashley's slot ends the list and a bare model queues no parts",
          "[actors][actors-spawning]") {
  FakeSpawnHost host;
  const SpawnedActor actor = actors::CreateActorWithEquipment(
      host, 0, actors::kBareModel, 15, 2, 6, 1, {}, 0);
  REQUIRE(actor != SpawnedActor::kNone);
  CHECK(host.log == std::vector<std::string>{
                        "Allocate 1", "Category 2", "QueueAsset", "UpdateQueue",
                        "Pump", "Animation 0 0", "Display 0 0x1847",
                        "Install 0", "Defaults 0", "Speeds 0 0x9000 0x12000",
                        "CombatPose 0 0", "ClearNext 0", "Display 0 0x46",
                        "TemplateWord 0 0", "AiState 0 -1"});
  CHECK(host.requests.size() == 1);
  REQUIRE(host.owned_requests.size() == 1);
  CHECK(host.owned_requests.front().actor == actor);
}

TEST_CASE("An equipped actor is refused before anything is allocated",
          "[actors][actors-spawning]") {
  // #302: a listed actor linked after an empty slot 0.
  FakeSpawnHost leaderless;
  const auto table = leaderless.table;
  CHECK(actors::CreateActorWithEquipment(leaderless, 3, 1, 0, 0, 0, 0, {}, 1) ==
        SpawnedActor::kNone);
  CHECK(leaderless.refusals == std::vector{SpawnRefusal::kNoLeader});
  CHECK(leaderless.log.empty());
  CheckNothingSpawned(leaderless, table);

  FakeSpawnHost refused;
  refused.table.at(actors::kAshleySlot) = Handle(0x10);
  refused.refuse_allocation = true;
  const auto led_table = refused.table;
  CHECK(actors::CreateActorWithEquipment(refused, 4, 1, 0, 0, 0, 0, {}, 0) ==
        SpawnedActor::kNone);
  CHECK(refused.refusals == std::vector{SpawnRefusal::kAllocation});
  CHECK(refused.log == std::vector<std::string>{"Allocate 1"});
  CheckNothingSpawned(refused, led_table);
}

TEST_CASE("An equipped actor is refused outside the equipped slots",
          "[actors][actors-spawning]") {
  FakeSpawnHost beyond;
  CHECK(actors::CreateActorWithEquipment(beyond, 10, 1, 0, 0, 0, 0, {}, 0) ==
        SpawnedActor::kNone);
  CHECK(beyond.refusals.empty());
  CHECK(beyond.log.empty());

  FakeSpawnHost outside;
  CHECK(actors::CreateActorWithEquipment(outside, -1, 1, 0, 0, 0, 0, {}, 0) ==
        SpawnedActor::kNone);
  CHECK(outside.refusals == std::vector{SpawnRefusal::kActorSlot});
}

TEST_CASE("Registering a loaded actor checks its slot, actor and leader",
          "[actors][actors-spawning]") {
  FakeSpawnHost host;
  actors::RegisterLoadedActor(host, Handle(0x20), 42, 1, 0, 0, 0);
  actors::RegisterLoadedActor(host, SpawnedActor::kNone, 3, 1, 0, 0, 0);
  actors::RegisterLoadedActor(host, Handle(0x20), 3, 1, 0, 0, 1);
  CHECK(host.refusals == std::vector{SpawnRefusal::kActorSlot,
                                     SpawnRefusal::kNoActor,
                                     SpawnRefusal::kNoLeader});
  CHECK(host.log.empty());

  actors::RegisterLoadedActor(host, Handle(0x20), 3, 1, 0, 0, 2);
  CHECK(host.table.at(3) == Handle(0x20));
  CHECK(host.states.at(3).kind == 8);
  CHECK(std::ranges::find(host.log, "LinkAfterLeader 3") == host.log.end());
}

TEST_CASE("Equipment model loads stay inside the weapon model slots",
          "[actors][actors-spawning]") {
  FakeSpawnHost host;
  const SpawnedActor actor = Handle(0x2000);
  // #302: actor 10's weapon slot is 20, past the 20 weapon model slots.
  actors::QueueEquipmentModelLoad(host, actor, 10, 5, EquipmentHand::kWeapon,
                                  0);
  actors::QueueEquipmentModelLoad(host, actor, -1, 5, EquipmentHand::kShield,
                                  0);
  CHECK(host.refusals == std::vector{SpawnRefusal::kEquipmentSlot,
                                     SpawnRefusal::kEquipmentSlot});
  CHECK(host.log.empty());

  actors::QueueEquipmentModelLoad(host, actor, 4, actors::kUnchangedEquipment,
                                  EquipmentHand::kWeapon, 0);
  CHECK(host.log.empty());
  actors::QueueEquipmentModelLoad(host, actor, 4, 0, EquipmentHand::kWeapon, 0);
  CHECK(host.log == std::vector<std::string>{"Release 8"});
  CHECK(host.requests.empty());

  actors::QueueEquipmentModelLoad(host, actor, 9, 12, EquipmentHand::kShield,
                                  3);
  ActorAssetRequest expected{};
  expected.kind = Kind(ActorAssetKind::kWeaponModelLoad);
  expected.target_slot = 19;
  expected.model_id = 12;
  expected.sub_kind = 9;
  expected.texture_slot = actors::kShieldTextureSlot;
  expected.material = 3;
  CHECK(host.requests == std::vector<ActorAssetRequest>{expected});

  actors::QueueEquipmentModelLoad(host, SpawnedActor::kNone, 1, 2,
                                  EquipmentHand::kWeapon, 0);
  CHECK(host.refusals.back() == SpawnRefusal::kNoActor);
}

TEST_CASE("Model loads take the texture override from the spawn flags",
          "[actors][actors-spawning]") {
  FakeSpawnHost host;
  const SpawnedActor actor = Handle(0x2000);
  CHECK(actors::QueueActorModelLoad(host, actor, 5, 0x31, {},
                                    0x80 | (3 << 8) | (0xB << 12)) ==
        host.queue_index);
  REQUIRE(host.requests.size() == 1);
  CHECK(host.requests.at(0).sub_kind == 3);
  CHECK(host.requests.at(0).texture_slot == 0xB);

  CHECK(actors::QueueActorModelLoad(host, SpawnedActor::kNone, 5, 1, {}, 0) ==
        -1);
  CHECK(host.refusals == std::vector{SpawnRefusal::kNoActor});
}

TEST_CASE(
    "Model loads without an override keep the default texture and material",
    "[actors][actors-spawning]") {
  FakeSpawnHost host;
  CHECK(actors::QueueActorModelLoad(host, Handle(0x2000), 5, 0x31, {}, 0x300) ==
        host.queue_index);
  REQUIRE(host.requests.size() == 1);
  CHECK(host.requests.at(0).sub_kind == actors::kDefaultSubKind);
  CHECK(host.requests.at(0).texture_slot == 0);
  CHECK(host.requests.at(0).material == actors::kModelLoadMaterial);
  CHECK(host.requests.at(0).variant == 0);
}

namespace {
// The archetype `character`'s native assets name.
std::shared_ptr<const content::ActorArchetypeDefinition> TemplateArchetype(
    const actors::CharacterTemplate& character) {
  if (!character.native_assets || !character.native_assets->archetype) {
    throw std::logic_error("room enemy template without native assets");
  }
  return character.native_assets->archetype;
}

// The five native part requests EnemySpawn and `character` queue into slot 3.
// Each request carries the fields of the one before it.
std::vector<ActorAssetRequest> ExpectedRoomEnemyRequests(
    const actors::CharacterTemplate& character) {
  if (!character.native_assets || !character.native_assets->archetype) {
    throw std::logic_error("room enemy template without native assets");
  }
  const auto& archetype = *character.native_assets->archetype;
  ActorAssetRequest body{};
  body.kind = Kind(ActorAssetKind::kActorModelParse);
  body.target_slot = 3;
  body.native_model = archetype.body;
  body.model_id = 0x30;
  body.placement = actors::PackPlacement(
      {.tile_x = 5, .surface = 1, .tile_z = 6, .facing = 0x80});
  body.sub_kind = actors::kDefaultSubKind;
  body.variant = 1;
  body.material = 3;
  ActorAssetRequest weapon = body;
  weapon.kind = Kind(ActorAssetKind::kWeaponModelParse);
  weapon.target_slot = 6;
  weapon.native_model.reset();
  weapon.native_weapon = archetype.weapon;
  weapon.model_id = 5;
  weapon.sub_kind = 3;
  weapon.texture_slot = actors::kWeaponTextureSlot;
  weapon.material = 2;
  ActorAssetRequest shield = weapon;
  shield.target_slot = 7;
  shield.native_weapon = archetype.shield;
  shield.model_id = 6;
  shield.texture_slot = actors::kShieldTextureSlot;
  shield.material = 1;
  ActorAssetRequest battle = shield;
  battle.kind = Kind(ActorAssetKind::kSequenceParse);
  battle.target_slot = 3;
  battle.native_weapon.reset();
  battle.native_sequence = archetype.battle_animation;
  battle.sub_kind = 0;
  battle.model_id = 4;
  ActorAssetRequest common = battle;
  common.native_sequence = archetype.common_animation;
  common.model_id = 0;
  return {body, weapon, shield, battle, common};
}

}  // namespace

TEST_CASE("Native room secondary bodies use the declared model and texture",
          "[actors-spawning][native-room-assets]") {
  FakeSpawnHost host;
  PrepareRoom(host);
  auto character = EnemyTemplate();
  if (!character.native_assets) FAIL("missing fixture assets");
  auto& assets = *character.native_assets;
  assets.secondary_body = std::make_shared<content::ShpModelDocument>();
  assets.secondary_texture = std::make_shared<content::ShpModelDocument>();
  REQUIRE(actors::SpawnRoomEnemy(host, 3, EnemySpawn(), character, 1) !=
          SpawnedActor::kNone);
  CHECK(host.log.front() == "Allocate 2");
  REQUIRE(host.requests.size() == 4);
  CHECK(host.requests[1].native_model == assets.secondary_body);
  CHECK(host.requests[1].native_texture == assets.secondary_texture);
  CHECK(host.requests[1].data == content::AssetAddress::kNone);
  CHECK((host.requests[2].native_model == nullptr &&
         host.requests[2].native_texture == nullptr));
  CHECK(host.requests[2].native_sequence == assets.archetype->battle_animation);
}

TEST_CASE("Incomplete native room assets refuse the spawn",
          "[actors-spawning][native-room-assets]") {
  FakeSpawnHost host;
  PrepareRoom(host);
  auto character = EnemyTemplate();
  if (!character.native_assets) FAIL("missing fixture assets");
  auto archetype = std::make_shared<content::ActorArchetypeDefinition>(
      *character.native_assets->archetype);
  SECTION("missing body") { archetype->body.reset(); }
  SECTION("missing weapon") { archetype->weapon.reset(); }
  SECTION("missing shield") { archetype->shield.reset(); }
  SECTION("missing archetype") { archetype.reset(); }
  character.native_assets->archetype = std::move(archetype);
  SECTION("missing native assets") { character.native_assets.reset(); }
  CHECK(actors::SpawnRoomEnemy(host, 3, EnemySpawn(), character, 1) ==
        SpawnedActor::kNone);
  CHECK(host.refusals == std::vector{SpawnRefusal::kNativeAssets});
  CHECK(host.requests.empty());
  CHECK(host.log.empty());
}

TEST_CASE("A room enemy queues its native parts in the original's order",
          "[actors][actors-spawning]") {
  FakeSpawnHost host;
  PrepareRoom(host);
  const actors::CharacterTemplate character = EnemyTemplate();
  actors::RoomSpawn spawn = EnemySpawn();
  spawn.enemy_id = "enemy.training";
  const SpawnedActor actor =
      actors::SpawnRoomEnemy(host, 3, spawn, character, 1);
  REQUIRE(actor == Handle(kFirstHandle));
  CHECK(host.allocated_room_enemy_id == "enemy.training");
  CHECK(host.allocated_room_archetype == TemplateArchetype(character));
  CHECK(host.refusals.empty());
  const std::vector<ActorAssetRequest> expected =
      ExpectedRoomEnemyRequests(character);
  REQUIRE(host.requests.size() == expected.size());
  for (std::size_t i = 0; i < expected.size(); ++i) {
    CAPTURE(i);
    CHECK(host.requests.at(i) == expected.at(i));
  }
  CHECK(host.checked_assets.size() == expected.size());
  CHECK(host.forgotten_assets.size() == expected.size());
}

// #200: swapping an archetype's weapon and shield bindings changes only those
// parts; the body and banks queue as before.
namespace {
void CheckSwappedEquipment(const std::vector<ActorAssetRequest>& requests,
                           const content::ActorArchetypeDefinition& original,
                           const content::ActorArchetypeDefinition& swapped) {
  CHECK(requests.at(0).native_model == original.body);
  CHECK((requests.at(1).native_weapon == swapped.weapon &&
         requests.at(1).native_weapon != original.weapon));
  CHECK((requests.at(2).native_weapon == swapped.shield &&
         requests.at(2).native_weapon != original.shield));
  CHECK(requests.at(3).native_sequence == original.battle_animation);
}
}  // namespace

TEST_CASE("A room enemy's equipment parts follow its archetype's bindings",
          "[actors][actors-spawning]") {
  FakeSpawnHost host;
  PrepareRoom(host);
  actors::CharacterTemplate character = EnemyTemplate();
  if (!character.native_assets) FAIL("missing fixture assets");
  const auto original = TemplateArchetype(character);
  auto swapped = std::make_shared<content::ActorArchetypeDefinition>(*original);
  swapped->weapon = std::make_shared<content::WepModelDocument>();
  swapped->shield = std::make_shared<content::WepModelDocument>();
  character.native_assets->archetype = swapped;

  REQUIRE(actors::SpawnRoomEnemy(host, 3, EnemySpawn(), character, 1) !=
          SpawnedActor::kNone);
  CHECK(host.allocated_room_archetype == swapped);
  const std::vector<ActorAssetRequest> expected =
      ExpectedRoomEnemyRequests(character);
  REQUIRE(host.requests.size() == expected.size());
  CHECK(host.requests == expected);
  CheckSwappedEquipment(host.requests, *original, *swapped);
}

TEST_CASE("Room equipment queues named models without leaking them into banks",
          "[actors][actors-spawning][native-item-appearance]") {
  FakeSpawnHost host;
  PrepareRoom(host);
  auto character = EnemyTemplate();
  character.blade_model = 0;
  character.shield_model = 0;
  auto& gear = character.equipment.emplace();
  gear.weapon.blade.appearance =
      content::EquipmentAppearance{"model.weapon.practice", "material.iron"};
  gear.shield.base.appearance =
      content::EquipmentAppearance{"model.weapon.buckler", "material.silver"};
  SECTION("archetype with original equipment") {}
  SECTION("the loadout supplies both models to an unarmed archetype") {
    if (!character.native_assets) FAIL("missing fixture assets");
    auto body = std::make_shared<content::ActorArchetypeDefinition>(
        *TemplateArchetype(character));
    body->weapon.reset();
    body->shield.reset();
    character.native_assets->archetype = std::move(body);
  }
  REQUIRE(actors::SpawnRoomEnemy(host, 3, EnemySpawn(), character, 1) !=
          SpawnedActor::kNone);
  REQUIRE(host.requests.size() >= 4);
  CHECK(host.requests[1].appearance == gear.weapon.blade.appearance);
  CHECK(host.requests[2].appearance == gear.shield.base.appearance);
  CHECK_FALSE(host.requests[3].appearance);
  CHECK_FALSE(host.requests[3].native_weapon);
}

TEST_CASE("A room enemy is discarded when an owned model part fails",
          "[actors][actors-spawning]") {
  FakeSpawnHost host;
  PrepareRoom(host);
  host.fail_owned_completion_at = 1;

  CHECK(actors::SpawnRoomEnemy(host, 3, EnemySpawn(), EnemyTemplate(), 1) ==
        SpawnedActor::kNone);
  CHECK(host.table.at(3) == SpawnedActor::kNone);
  CHECK(host.discarded == std::vector{Handle(kFirstHandle)});
  CHECK(host.released_actor_models == std::vector{3});
  CHECK(host.released_weapon_models == std::vector{6, 7});
  CHECK(host.forgotten_assets.size() == 5);
  CHECK(host.refusals == std::vector{SpawnRefusal::kAssetQueue});
  CHECK(std::ranges::find(host.log, "Install 3") == host.log.end());
  CHECK(std::ranges::none_of(host.log, [](const std::string& entry) {
    return entry.starts_with("AiState ");
  }));
}

TEST_CASE("A room enemy cancels queued owned parts when submission fails",
          "[actors][actors-spawning]") {
  FakeSpawnHost host;
  PrepareRoom(host);
  host.refuse_owned_submit_at = 2;
  const SpawnedActor actor = Handle(kFirstHandle);

  CHECK(actors::SpawnRoomEnemy(host, 3, EnemySpawn(), EnemyTemplate(), 1) ==
        SpawnedActor::kNone);
  CHECK(host.cancelled_owners == std::vector{actor});
  CHECK(host.forgotten_assets.size() == 2);
  CHECK(host.discarded == std::vector{actor});
  CHECK(host.table.at(3) == SpawnedActor::kNone);
  CHECK(host.refusals == std::vector{SpawnRefusal::kAssetQueue});
  CHECK(std::ranges::find(host.log, "Install 3") == host.log.end());
}

TEST_CASE("A room enemy drains its requests if cancellation is refused",
          "[actors][actors-spawning]") {
  FakeSpawnHost host;
  PrepareRoom(host);
  host.refuse_owned_submit_at = 2;
  host.allow_owned_cancel = false;
  const SpawnedActor actor = Handle(kFirstHandle);

  CHECK((actors::SpawnRoomEnemy(host, 3, EnemySpawn(), EnemyTemplate(), 1) ==
             SpawnedActor::kNone &&
         host.table.at(3) == SpawnedActor::kNone));
  CHECK((host.checked_assets.size() == 2 && host.forgotten_assets.size() == 2));
  CHECK(host.discarded == std::vector{actor});
  const std::vector<int> actor_models = {3};
  const std::vector<int> weapon_models = {6, 7};
  CHECK((host.released_actor_models == actor_models &&
         host.released_weapon_models == weapon_models));
  const auto installed = std::ranges::find(host.log, "Install 3");
  const auto updated = std::ranges::find(host.log, "UpdateQueue");
  const auto released = std::ranges::find(host.log, "ReleaseActorModel 3");
  CHECK(installed == host.log.end());
  CHECK(updated < released);
}

TEST_CASE("A room enemy is discarded if its handle cannot be published",
          "[actors][actors-spawning]") {
  FakeSpawnHost host;
  PrepareRoom(host);
  host.refuse_install = true;

  CHECK(actors::SpawnRoomEnemy(host, 3, EnemySpawn(), EnemyTemplate(), 1) ==
        SpawnedActor::kNone);
  CHECK(host.table.at(3) == SpawnedActor::kNone);
  CHECK(host.discarded == std::vector{Handle(kFirstHandle)});
  CHECK(host.released_actor_models == std::vector{3});
  CHECK(host.released_weapon_models == std::vector{6, 7});
  CHECK(host.forgotten_assets.size() == 5);
  CHECK(std::ranges::none_of(host.log, [](const std::string& entry) {
    return entry.starts_with("TemplateIdentity ");
  }));
}

TEST_CASE("A room enemy settles from its template and spawn record",
          "[actors][actors-spawning]") {
  FakeSpawnHost host;
  PrepareRoom(host);
  const actors::RoomSpawn spawn = EnemySpawn();
  REQUIRE(actors::SpawnRoomEnemy(host, 3, spawn, EnemyTemplate(), 1) !=
          SpawnedActor::kNone);
  CHECK(
      host.log ==
      std::vector<std::string>{
          "Allocate 1",        "Category 4",         "QueueAsset",
          "QueueAsset",        "QueueAsset",         "QueueAsset",
          "QueueAsset",        "UpdateQueue",        "Pump",
          "Install 3",         "TemplateIdentity 3", "DrawWeapon 3 0",
          "BuildEquipment 3",  "InitialStats 3",     "AttackReach 3",
          "Display 3 0x1846",  "Animation 3 0",      "Speeds 3 0x9000 0x12000",
          "LinkAfterLeader 3", "SpawnDetails 3",     "AiState 3 -1",
          "CombatPose 3 4"});
  // The template's stats are rolled; MP 0 draws no roll.
  CHECK(host.rolls == 4);
  CHECK(host.details ==
        actors::SpawnDetails{.facing = 9,
                             .spawn_byte = 4,
                             .room_spawn_index = 7,
                             .guaranteed_items = spawn.guaranteed_items,
                             .random_drop = spawn.random_drop,
                             .ai = spawn.ai,
                             .ai_settings = 0x1234});
  const actors::TemplateIdentity& identity = Required(host.identity);
  CHECK_FALSE(identity.retain_after_defeat);
  CHECK(identity.blade_id == 5);
  CHECK(identity.shield_id == 6);
}

TEST_CASE("A remembered room enemy restores its state and AI flags",
          "[actors][actors-spawning]") {
  FakeSpawnHost host;
  PrepareRoom(host);
  actors::RememberedSpawn remembered;
  remembered.ai_flags = 0x21;
  remembered.statuses = 0x400;
  remembered.placement = {.tile_x = 8, .surface = 3, .tile_z = 9, .facing = 10};
  host.remembered = remembered;
  host.ai_result = 1;
  REQUIRE(actors::SpawnRoomEnemy(host, 3, EnemySpawn(), EnemyTemplate(), 2) !=
          SpawnedActor::kNone);
  CHECK(host.restored == remembered);
  CHECK(host.requests.at(0).placement ==
        actors::PackPlacement(
            {.tile_x = 8, .surface = 1, .tile_z = 9, .facing = 10}));
  const std::vector<std::string> tail(host.log.end() - 4, host.log.end());
  CHECK(tail == std::vector<std::string>{"RestoreRemembered 3",
                                         "InflictStatuses 3 0x400",
                                         "AiState 3 33", "CombatPose 3 0"});
  // Flags 2 spawn a peaceful actor without its battle animation.
  CHECK(host.requests.size() == 4);
}

TEST_CASE("A room enemy with a second body loads it in the weapon slot",
          "[actors][actors-spawning]") {
  FakeSpawnHost host;
  PrepareRoom(host);
  auto character = EnemyTemplate();
  if (!character.native_assets) FAIL("missing fixture assets");
  character.native_assets->secondary_body =
      std::make_shared<content::ShpModelDocument>();
  REQUIRE(actors::SpawnRoomEnemy(host, 3, EnemySpawn(), character, 1) !=
          SpawnedActor::kNone);
  CHECK(host.log.at(0) == "Allocate 2");
  REQUIRE(host.requests.size() == 4);
  ActorAssetRequest second = host.requests.at(0);
  second.native_model = character.native_assets->secondary_body;
  second.kind = Kind(ActorAssetKind::kActorModelLoad);
  second.target_slot = 7;
  second.model_id = 0x31;
  second.sub_kind = 3;
  second.texture_slot = actors::kSecondBodyTextureSlot;
  second.variant = 0;
  CHECK(host.requests.at(1) == second);
}

TEST_CASE("A room enemy is refused when its actor cannot be allocated",
          "[actors][actors-spawning]") {
  FakeSpawnHost actor;
  PrepareRoom(actor);
  actor.refuse_allocation = true;
  const auto table = actor.table;
  CHECK(actors::SpawnRoomEnemy(actor, 3, EnemySpawn(), EnemyTemplate(), 1) ==
        SpawnedActor::kNone);
  CHECK(actor.refusals == std::vector{SpawnRefusal::kAllocation});
  CheckNothingSpawned(actor, table);
}

TEST_CASE("A room enemy is refused without a leader to follow",
          "[actors][actors-spawning]") {
  FakeSpawnHost leaderless;
  PrepareRoom(leaderless);
  leaderless.table.at(actors::kAshleySlot) = SpawnedActor::kNone;
  CHECK(actors::SpawnRoomEnemy(leaderless, 3, EnemySpawn(), EnemyTemplate(),
                               1) == SpawnedActor::kNone);
  CHECK(leaderless.refusals == std::vector{SpawnRefusal::kNoLeader});
  CHECK(leaderless.log.empty());

  // #302: a room enemy in slot 0 was linked after itself.
  FakeSpawnHost self;
  PrepareRoom(self);
  self.table.at(actors::kAshleySlot) = SpawnedActor::kNone;
  CHECK(actors::SpawnRoomEnemy(self, 0, EnemySpawn(), EnemyTemplate(), 0) ==
        SpawnedActor::kNone);
  CHECK(self.refusals == std::vector{SpawnRefusal::kSelfLeader});
  CHECK(self.log.empty());
}

TEST_CASE("A room enemy is refused outside the table or in an occupied slot",
          "[actors][actors-spawning]") {
  FakeSpawnHost outside;
  PrepareRoom(outside);
  CHECK(actors::SpawnRoomEnemy(outside, 42, EnemySpawn(), EnemyTemplate(), 0) ==
        SpawnedActor::kNone);
  CHECK(outside.refusals == std::vector{SpawnRefusal::kActorSlot});

  FakeSpawnHost occupied;
  PrepareRoom(occupied);
  occupied.table.at(3) = Handle(0x30);
  CHECK(actors::SpawnRoomEnemy(occupied, 3, EnemySpawn(), EnemyTemplate(), 0) ==
        SpawnedActor::kNone);
  CHECK(occupied.refusals.empty());
  CHECK(occupied.log.empty());
}

namespace {
// A template whose stats saturate and whose limb 1 carries eight affinities
// and a native action whose compatibility view keeps only its low nibbles.
actors::CharacterTemplate StatTemplate() {
  actors::CharacterTemplate character = EnemyTemplate();
  character.hp = 995;
  character.mp = 40;
  character.recovery_delay_bonus = 0xC5;
  character.status_immunities = -2;
  character.limbs.at(1).affinities = {1, 2, 3, 4, 5, 6, 7, 8};
  character.limbs.at(1).actions.resize(4);
  character.limbs.at(1).actions.at(2) = {
      .action_id = 0x55, .effect_model = 0x9A, .index = 0x1B};
  character.limbs.at(1).actions.at(3) = {
      .action_id = 0x56, .effect_model = 0x0C, .index = 3};
  return character;
}

// Applies StatTemplate's stats, rolled, to the actor in slot 4 with a roll
// of 15 and an anchor bone of 3.
void ApplyRolledStats(FakeSpawnHost& host) {
  host.table.at(4) = Handle(0x40);
  host.roll = 15;
  host.bone = 3;
  actors::ApplyActorInitialStats(host, 4, StatTemplate(), true);
}
}  // namespace

TEST_CASE("Initial stats roll and clamp the template's stats",
          "[actors][actors-spawning]") {
  FakeSpawnHost host;
  ApplyRolledStats(host);
  const actors::InitialStats& stats = Required(host.initial);
  CHECK(host.rolls == 5);
  CHECK(stats.hp == 999);
  CHECK(stats.mp == 45);
  CHECK(stats.strength == 35);
  CHECK(stats.walk_speed == 9);
  CHECK(stats.reach == 0x23);
  CHECK(stats.recovery_delay_bonus == 0xC5);
  CHECK(stats.statuses == static_cast<std::int32_t>(0x80000000U));
}

TEST_CASE("Initial stats preserve authored speeds above a byte",
          "[actors][actors-spawning]") {
  FakeSpawnHost host;
  host.table.at(4) = Handle(0x40);
  auto character = EnemyTemplate();
  character.walk_speed = 300;
  character.run_speed = 400;

  actors::ApplyActorInitialStats(host, 4, character, false);

  const actors::InitialStats& stats = Required(host.initial);
  CHECK(stats.walk_speed == 270);
  CHECK(stats.run_speed == 360);
}

TEST_CASE("Initial stats retain dynamic template names",
          "[actors][actors-spawning]") {
  FakeSpawnHost host;
  host.table.at(4) = Handle(0x40);
  auto character = EnemyTemplate();
  character.name = std::string(30, 'A');

  actors::ApplyActorInitialStats(host, 4, character, false);

  CHECK(Required(host.initial).name == character.name);
}

TEST_CASE("Initial stats retain dynamic limb actions and seven affinities",
          "[actors][actors-spawning]") {
  FakeSpawnHost host;
  ApplyRolledStats(host);
  const actors::InitialStats& stats = Required(host.initial);
  CHECK(stats.limbs.at(1).affinities ==
        std::array<std::int16_t, actors::kInitialLimbAffinities>{1, 2, 3, 4, 5,
                                                                 6, 7});
  CHECK(stats.limbs.at(1).anchor_bone == 4);
  CHECK(stats.limbs.at(1).name_index == 0x44);
  REQUIRE(stats.limb_actions.at(1).size() == 4);
  CHECK(stats.limb_actions.at(1).at(2) ==
        actors::LimbActionStats{
            .action_id = 0x55, .index = 0x1B, .effect_model = 0x9A});
  CHECK(stats.limb_actions.at(1).at(3).action_id == 0x56);
  CHECK(host.reach == actors::AttackReachFor(host.weapon_range, 0x23));
}

TEST_CASE("Initial stats retain more than four actions on a limb",
          "[actors][actors-spawning]") {
  FakeSpawnHost host;
  auto character = EnemyTemplate();
  for (std::size_t index = 0; index < 7; ++index) {
    character.limbs.at(1).actions.push_back(
        {.action_id = static_cast<std::uint16_t>(0x40 + index),
         .effect_model = static_cast<std::uint8_t>(index),
         .index = index});
  }

  host.table.at(4) = Handle(0x40);
  actors::ApplyActorInitialStats(host, 4, character, false);

  const auto& actions = Required(host.initial).limb_actions.at(1);
  REQUIRE(actions.size() == 7);
  CHECK(actions.back() == actors::LimbActionStats{.action_id = 0x46,
                                                  .index = 6,
                                                  .effect_model = 6});
}

namespace {
actors::CharacterTemplate ExtraBodyTemplate(const char* name) {
  auto character = EnemyTemplate();
  character.limbs.resize(9);
  auto& extra = character.limbs.back();
  extra.hp = 50000;
  extra.anchor_bone = 3;
  extra.display_name = name;
  extra.actions.push_back({.action_id = 51, .index = 0});
  extra.dp_splash.resize(9);
  extra.dp_splash[8] = 100;
  character.default_target_limb = 8;
  character.mobility_limbs = {1, 8};
  return character;
}
}  // namespace

TEST_CASE("Initial stats preserve authored body parts beyond six",
          "[actors][actors-spawning][dynamic-body-plans]") {
  FakeSpawnHost host;
  host.table.at(4) = Handle(0x40);
  const auto name = GENERATE("", "Tail");
  const auto character = ExtraBodyTemplate(name);

  actors::ApplyActorInitialStats(host, 4, character, false);

  const auto& stats = Required(host.initial);
  REQUIRE(stats.limbs.size() == 9);
  CHECK(stats.limbs.back().hp == 50000);
  CHECK(stats.limbs.back().anchor_bone == 3);
  CHECK(stats.limbs.back().authored_anchor);
  CHECK(stats.limbs.back().display_name == name);
  CHECK(stats.limb_actions.back().front().action_id == 51);
  CHECK(stats.dp_splash.back().back() == 100);
  CHECK(stats.default_target_limb == 8);
  CHECK(stats.mobility_limbs[1] == 8);
}

TEST_CASE("Initial stats without a roll or a bone keep the template's values",
          "[actors][actors-spawning]") {
  FakeSpawnHost boneless;
  boneless.table.at(4) = Handle(0x40);
  actors::ApplyActorInitialStats(boneless, 4, StatTemplate(), false);
  const actors::InitialStats& stats = Required(boneless.initial);
  CHECK(boneless.rolls == 0);
  CHECK(stats.limbs.at(1).anchor_bone == 0);
  CHECK(stats.limbs.at(1).name_index == 0);
  CHECK(stats.hp == 995);
}

TEST_CASE("Rolled HP and MP clamp within 0-999 and keep larger values whole",
          "[actors][actors-spawning]") {
  actors::CharacterTemplate character = EnemyTemplate();
  character.hp = -32765;
  character.mp = 32765;

  // With a roll of 0 the original's short wrapped -32765 - 10 to +32761 (999);
  // the int sum stays negative and clamps to 0. With a roll of 20 the
  // original wrapped 32765 + 10 to -32761 (0); MP authored above 999 now keeps
  // its rolled value (#593).
  struct RollCase {
    int roll;
    bool rolled;
    std::int32_t mp;
  };
  const std::array<RollCase, 3> rolls{{
      {.roll = 0, .rolled = true, .mp = 32755},
      {.roll = 20, .rolled = true, .mp = 32775},
      {.roll = 0, .rolled = false, .mp = 32765},
  }};
  for (const RollCase& entry : rolls) {
    CAPTURE(entry.roll, entry.rolled);
    FakeSpawnHost host;
    host.table.at(4) = Handle(0x40);
    host.roll = entry.roll;
    actors::ApplyActorInitialStats(host, 4, character, entry.rolled);
    const actors::InitialStats& stats = Required(host.initial);
    CHECK(stats.hp == 0);
    CHECK(stats.mp == entry.mp);
  }
}

TEST_CASE("Actor initializers refuse an id outside the table or no actor",
          "[actors][actors-spawning]") {
  FakeSpawnHost host;
  const actors::CharacterTemplate character = EnemyTemplate();
  actors::ApplyActorInitialStats(host, 42, character, false);
  actors::InitializeActorDefaults(host, 42, 1, 0, 0, 0);
  actors::InitializeActorFromTemplate(host, 42, character, 0, 0, 0, false);
  actors::InitializeActorDefaults(host, 5, 1, 0, 0, 0);
  CHECK(host.refusals ==
        std::vector{SpawnRefusal::kActorSlot, SpawnRefusal::kActorSlot,
                    SpawnRefusal::kActorSlot, SpawnRefusal::kNoActor});
  CHECK(host.log.empty());

  host.table.at(5) = Handle(0x50);
  actors::InitializeActorDefaults(host, 5, 41, 7, 8, 0x1D);
  CHECK(host.defaults == actors::ActorDefaults{
                             .id = 5,
                             .model_id = 41,
                             .blade_id = 7,
                             .shield_id = 8,
                             .disposition = {.kind = 4, .weapon_drawn = true},
                             .interaction_flags = 0x1C,
                             .gait = {.movement_class = 16, .gait_class = 32}});
  CHECK(host.log == std::vector<std::string>{"Defaults 5", "DrawWeapon 5 0"});
}

TEST_CASE("Ashley's model request is value-initialized",
          "[actors][actors-spawning]") {
  // #302: the original queued a stack request with only three fields set.
  FakeSpawnHost host;
  host.table.at(actors::kAshleySlot) = Handle(0x10);
  host.queue_index = 6;
  CHECK(actors::QueueAshleyModelLoad(host, 0x12) == 7);
  ActorAssetRequest expected{};
  expected.kind = Kind(ActorAssetKind::kActorModelLoad);
  expected.target_slot = 0;
  expected.model_id = 0x12;
  CHECK(host.requests == std::vector<ActorAssetRequest>{expected});
  CHECK(host.queued_owners == std::vector{Handle(0x10)});
}

TEST_CASE("An installed Ashley owns her model load",
          "[actors][actors-spawning]") {
  // #48: removing Ashley cancels the load into her record.
  FakeSpawnHost host;
  host.table.at(actors::kAshleySlot) = Handle(0x10);
  host.queue_index = 2;
  CHECK(actors::QueueAshleyModelLoad(host, 0x12) == 3);
  CHECK(host.queued_owners == std::vector{Handle(0x10)});
  CHECK(host.log == std::vector<std::string>{"QueueOwnedAsset"});
  REQUIRE(host.requests.size() == 1);
  CHECK(host.requests.at(0).target_slot == 0);
  CHECK(host.requests.at(0).model_id == 0x12);
}

TEST_CASE("Ashley's script model request refuses a missing owner",
          "[actors][actors-spawning][actor-script-load]") {
  FakeSpawnHost host;
  CHECK(actors::QueueAshleyModelLoad(host, 0x12) == 0);
  CHECK(host.requests.empty());
  CHECK(host.refusals == std::vector{SpawnRefusal::kNoActor});
}

TEST_CASE("Ashley's script model request reports a refused submission",
          "[actors][actors-spawning][actor-script-load]") {
  FakeSpawnHost host;
  host.table.at(actors::kAshleySlot) = Handle(0x10);
  host.queue_index = -1;
  CHECK(actors::QueueAshleyModelLoad(host, 0x12) == 0);
  CHECK(host.log == std::vector<std::string>{"QueueOwnedAsset"});
  CHECK(host.refusals == std::vector{SpawnRefusal::kAssetQueue});
}

TEST_CASE("A scripted actor stays unpublished until its model is ready",
          "[actors][actors-spawning]") {
  FakeSpawnHost host;
  actors::ScriptedActorSpawnTable pending;
  const actors::SpawnPlacement placement{
      .tile_x = 2, .surface = 1, .tile_z = 3, .facing = 4};
  CHECK(actors::QueueScriptedActorSpawn(host, pending, 9, 0x33, placement) ==
        host.queue_index + 1);
  CHECK(host.table.at(9) == SpawnedActor::kNone);
  CHECK(pending.ContainsSlot(9));
  CHECK(host.log == std::vector<std::string>{"Allocate 1", "QueueOwnedAsset"});
  CHECK(actors::QueueScriptedActorSpawn(host, pending, 9, 0x34, placement) ==
        0);
  CHECK(host.log == std::vector<std::string>{"Allocate 1", "QueueOwnedAsset"});
  CHECK(host.defaults == std::nullopt);
  REQUIRE(host.owned_requests.size() == 1);
}

TEST_CASE("A scripted actor spawns into a free slot below 16",
          "[actors][actors-spawning]") {
  FakeSpawnHost host;
  actors::ScriptedActorSpawnTable pending;
  CHECK(actors::QueueScriptedActorSpawn(host, pending, 9, 0x33, {}) ==
        host.queue_index + 1);
  REQUIRE(host.owned_requests.size() == 1);
  CompleteOwnedScriptedActorLoad(host, pending);
  CHECK(host.table.at(9) == Handle(kFirstHandle));
  CHECK_FALSE(pending.ContainsSlot(9));
  CHECK(host.queued_owners == std::vector{Handle(kFirstHandle)});
}

TEST_CASE("A loaded scripted actor receives its placement and spawn defaults",
          "[actors][actors-spawning]") {
  FakeSpawnHost host;
  actors::ScriptedActorSpawnTable pending;
  const actors::SpawnPlacement placement{
      .tile_x = 2, .surface = 1, .tile_z = 3, .facing = 4};
  CHECK(actors::QueueScriptedActorSpawn(host, pending, 9, 0x33, placement) ==
        host.queue_index + 1);
  REQUIRE(host.owned_requests.size() == 1);
  CompleteOwnedScriptedActorLoad(host, pending);

  const actors::ActorDefaults& defaults = Required(host.defaults);
  CHECK(defaults.disposition == actors::SpawnDisposition{.kind = 8});
  CHECK(defaults.interaction_flags == 4);
  CHECK(host.requests.at(0).placement == actors::PackPlacement(placement));
  CHECK(host.requests.at(0).target_slot == 9);
}

TEST_CASE("A failed scripted actor model load discards its unpublished actor",
          "[actors][actors-spawning]") {
  FakeSpawnHost host;
  actors::ScriptedActorSpawnTable pending;
  host.fail_owned_completion_at = 0;

  CHECK(actors::QueueScriptedActorSpawn(host, pending, 9, 0x33, {}) ==
        host.queue_index + 1);
  REQUIRE(host.owned_requests.size() == 1);
  CompleteOwnedScriptedActorLoad(host, pending);

  CHECK(host.table.at(9) == SpawnedActor::kNone);
  CHECK_FALSE(pending.ContainsSlot(9));
  CHECK(host.discarded == std::vector{Handle(kFirstHandle)});
  CHECK(host.released_actor_models == std::vector{9});
  CHECK(host.defaults == std::nullopt);
  CHECK(host.refusals == std::vector{SpawnRefusal::kAssetQueue});
}

TEST_CASE("A pending scripted actor is cancelled before discard",
          "[actors][actors-spawning]") {
  FakeSpawnHost host;
  actors::ScriptedActorSpawnTable pending;

  CHECK(actors::QueueScriptedActorSpawn(host, pending, 9, 0x33, {}) ==
        host.queue_index + 1);
  REQUIRE(host.owned_requests.size() == 1);
  const content::ActorAssetTicket ticket = host.owned_requests.at(0).ticket;
  CHECK(actors::CancelScriptedActorSpawn(host, pending, 9));

  CHECK_FALSE(pending.ContainsSlot(9));
  CHECK(host.table.at(9) == SpawnedActor::kNone);
  CHECK(host.discarded == std::vector{Handle(kFirstHandle)});
  CHECK(host.released_actor_models == std::vector{9});
  CHECK(host.owned_completions.Find(ticket).outcome ==
        content::ActorAssetOutcome::kCancelled);
  CHECK(host.cancelled_owners == std::vector{Handle(kFirstHandle)});
}

TEST_CASE("A pending scripted actor drains when cancellation is refused",
          "[actors][actors-spawning]") {
  FakeSpawnHost host;
  actors::ScriptedActorSpawnTable pending;
  host.allow_owned_cancel = false;

  CHECK(actors::QueueScriptedActorSpawn(host, pending, 9, 0x33, {}) ==
        host.queue_index + 1);
  REQUIRE(host.owned_requests.size() == 1);
  const content::ActorAssetTicket ticket = host.owned_requests.at(0).ticket;
  CHECK(actors::CancelScriptedActorSpawn(host, pending, 9));

  CHECK_FALSE(pending.ContainsSlot(9));
  CHECK(host.table.at(9) == SpawnedActor::kNone);
  CHECK(host.discarded == std::vector{Handle(kFirstHandle)});
  CHECK(host.released_actor_models == std::vector{9});
  CHECK(host.owned_completions.Find(ticket).outcome ==
        content::ActorAssetOutcome::kLoaded);
  CHECK(host.cancelled_owners.empty());
}

TEST_CASE("A scripted actor does not replace a slot occupied before completion",
          "[actors][actors-spawning][actor-ownership-final]") {
  FakeSpawnHost host;
  actors::ScriptedActorSpawnTable pending;
  CHECK(actors::QueueScriptedActorSpawn(host, pending, 9, 0x33, {}) ==
        host.queue_index + 1);
  host.table.at(9) = Handle(0x99);
  REQUIRE(host.owned_requests.size() == 1);
  CompleteOwnedScriptedActorLoad(host, pending);

  CHECK(host.table.at(9) == Handle(0x99));
  CHECK_FALSE(pending.ContainsSlot(9));
  CHECK(host.discarded == std::vector{Handle(kFirstHandle)});
  CHECK(host.released_actor_models == std::vector{9});
  CHECK(host.released_actor_owners == std::vector{Handle(kFirstHandle)});
  CHECK(host.defaults == std::nullopt);
  CHECK(host.refusals == std::vector{SpawnRefusal::kAllocation});
}

TEST_CASE("A scripted actor is discarded when its model request cannot queue",
          "[actors][actors-spawning]") {
  FakeSpawnHost host;
  actors::ScriptedActorSpawnTable pending;
  host.queue_index = -1;

  CHECK(actors::QueueScriptedActorSpawn(host, pending, 9, 0x33, {}) == 0);
  CHECK(host.table.at(9) == SpawnedActor::kNone);
  CHECK_FALSE(pending.ContainsSlot(9));
  CHECK(host.discarded == std::vector{Handle(kFirstHandle)});
  CHECK(host.refusals == std::vector{SpawnRefusal::kAssetQueue});
  CHECK(host.defaults == std::nullopt);
  CHECK(host.log == std::vector<std::string>{"Allocate 1", "QueueOwnedAsset",
                                             "DiscardUninstalled"});
}

TEST_CASE(
    "A scripted actor is refused at slot 16, in an occupied slot or without an "
    "allocation",
    "[actors][actors-spawning]") {
  FakeSpawnHost beyond;
  actors::ScriptedActorSpawnTable beyond_pending;
  CHECK(actors::QueueScriptedActorSpawn(beyond, beyond_pending, 16, 1, {}) ==
        0);
  beyond.table.at(4) = Handle(0x40);
  CHECK(actors::QueueScriptedActorSpawn(beyond, beyond_pending, 4, 1, {}) == 0);
  CHECK(beyond.refusals.empty());
  CHECK(beyond.log.empty());

  FakeSpawnHost refused;
  actors::ScriptedActorSpawnTable refused_pending;
  refused.refuse_allocation = true;
  CHECK(actors::QueueScriptedActorSpawn(refused, refused_pending, 4, 1, {}) ==
        0);
  CHECK(refused.refusals == std::vector{SpawnRefusal::kAllocation});
  CHECK(refused.table.at(4) == SpawnedActor::kNone);
}

TEST_CASE("Equipment refreshes keep the original's blade form without a shield",
          "[actors][actors-spawning]") {
  FakeSpawnHost host;
  actors::LoadActorEquipmentModels(host, -1, 1, 1);
  actors::RefreshActorEquipmentModels(host, 42);
  CHECK(host.refusals ==
        std::vector{SpawnRefusal::kActorSlot, SpawnRefusal::kActorSlot});
  actors::LoadActorEquipmentModels(host, 3, 1, 1);
  actors::RefreshActorEquipmentModels(host, 3);
  CHECK(host.log.empty());

  host.table.at(3) = Handle(0x30);
  host.equipped = actors::EquippedModels{};
  actors::RefreshActorEquipmentModels(host, 3);
  // #302: the shield form was meant; the weapon slot is released twice.
  CHECK(host.log == std::vector<std::string>{"Release 6", "Release 6"});

  host.log.clear();
  host.equipped = actors::EquippedModels{.has_blade = true,
                                         .weapon_model = 11,
                                         .blade_material = 2,
                                         .has_shield = true,
                                         .shield_model = 12,
                                         .shield_material = 3};
  actors::RefreshActorEquipmentModels(host, 3);
  CHECK(host.log == std::vector<std::string>{"Release 6", "QueueOwnedAsset",
                                             "Release 7", "QueueOwnedAsset"});
  CHECK(host.queued_owners == std::vector{Handle(0x30), Handle(0x30)});
  CHECK(host.requests.at(0).material == 2);
  CHECK(host.requests.at(1).model_id == 12);

  host.log.clear();
  actors::LoadActorEquipmentModels(host, 3, actors::kUnchangedEquipment, 0);
  CHECK(host.log == std::vector<std::string>{"Release 7"});
}

TEST_CASE("Equipment refresh queues named hands with zero original aliases",
          "[actors][actors-spawning][native-item-appearance]") {
  FakeSpawnHost host;
  host.table.at(3) = Handle(0x30);
  host.equipped = actors::EquippedModels{
      .has_blade = true,
      .has_shield = true,
      .blade_appearance =
          content::EquipmentAppearance{"model.weapon.axe", "material.iron"},
      .shield_appearance =
          content::EquipmentAppearance{"model.weapon.guard", "material.wood"}};
  actors::RefreshActorEquipmentModels(host, 3);
  REQUIRE(host.requests.size() == 2);
  CHECK(host.requests[0].target_slot == 6);
  CHECK(host.requests[1].target_slot == 7);
  CHECK(host.requests[0].appearance == host.equipped->blade_appearance);
  CHECK(host.requests[1].appearance == host.equipped->shield_appearance);
}

TEST_CASE("Ashley's runtime state is restored only onto her actor",
          "[actors][actors-spawning]") {
  FakeSpawnHost absent;
  actors::RestoreAshleyRuntimeState(absent);
  CHECK(absent.refusals == std::vector{SpawnRefusal::kNoCharacter});
  CHECK(absent.log.empty());

  FakeSpawnHost host;
  host.character = Handle(0x10);
  host.snapshot.pending = true;
  host.snapshot.statuses = 0x40;
  host.snapshot.weapon_drawn = 3;
  host.snapshot.camera_pitch = 0x100;
  host.snapshot.camera_distance = 0x2000;
  actors::RestoreAshleyRuntimeState(host);
  CHECK(host.log ==
        std::vector<std::string>{"RestoreVitals", "CharacterStatuses 0x40",
                                 "RestoreConditions", "CharacterDrawn 3",
                                 "DrawWeapon 0 2", "HudMode 1", "ClearPending",
                                 "Camera 256 8192"});
  CHECK_FALSE(host.snapshot.pending);

  host.log.clear();
  host.snapshot.weapon_drawn = 2;
  actors::RestoreAshleyRuntimeState(host);
  CHECK(std::ranges::find(host.log, "HudMode 1") == host.log.end());
}

namespace {
VS::Items::InventoryModel EquippedInventory() {
  namespace support = VS::test_support;
  namespace items = VS::Items;
  items::InventoryState state;
  auto blade = support::InventoryBlade();
  blade.model = 9;
  auto shield = support::InventoryArmor(127);
  shield.model = 4;
  shield.material = "material.leather";
  auto armor = support::InventoryArmor();
  armor.worn_limb = 3;
  auto accessory = support::InventoryArmor(207);
  accessory.worn_limb = actors::kAccessoryLimb;
  state.weapons.push_back({1, {.blade = 1, .grip = 1, .equipped = true}});
  state.blades.push_back({1, blade});
  state.grips.push_back({1, support::InventoryGrip()});
  state.shields.push_back({0, {.base = shield, .equipped = true}});
  state.armor = {{1, support::InventoryArmor()}, {4, accessory}, {9, armor}};
  return support::InventoryValue(items::InventoryModel::FromState(
      support::InventoryCatalog(), items::kCarriedPolicy, std::move(state)));
}
}  // namespace

TEST_CASE("Ashley spawns with her inventory's equipment and armor",
          "[actors][actors-spawning]") {
  FakeSpawnHost host;
  host.inventory = EquippedInventory();
  host.ashley.reach = 2;
  actors::SpawnAshleyWithEquipment(host);
  CHECK(host.refusals.empty());
  const auto set = std::ranges::find(host.log, "SetCharacter");
  REQUIRE(set != host.log.end());
  const std::vector<std::string> tail(set, host.log.end());
  CHECK(tail == std::vector<std::string>{
                    "SetCharacter", "TemplateIdentity 0", "BuildEquipment 0",
                    "InitialStats 0", "AttackReach 0", "AshleyWeapon 1",
                    "AttackReach 0", "AshleyShield 0", "AshleyArmor 0 -",
                    "AshleyArmor 1 -", "AshleyArmor 2 -", "AshleyArmor 2 9",
                    "AshleyArmor 3 -", "AshleyArmor 4 -", "AshleyArmor 5 -",
                    "AshleyAccessory -", "AshleyAccessory 4"});

  FakeSpawnHost pending;
  pending.inventory = host.inventory;
  pending.snapshot.pending = true;
  actors::SpawnAshleyWithEquipment(pending);
  CHECK(pending.log.back() == "Camera 0 0");
}

TEST_CASE("Ashley spawns from her template at her placement",
          "[actors][actors-spawning]") {
  FakeSpawnHost host;
  host.inventory = EquippedInventory();
  host.ashley.reach = 2;
  actors::SpawnAshleyWithEquipment(host);
  CHECK(host.character == Handle(kFirstHandle));
  CHECK(host.rolls == 0);
  const actors::TemplateIdentity& identity = Required(host.identity);
  CHECK(identity.retain_after_defeat);
  CHECK(identity.blade_id == actors::kAshleyTemplateBlade);
  CHECK(host.reach == actors::AttackReachFor(host.ashley_range, 2));
  CHECK(host.requests.at(0).placement ==
        actors::PackPlacement(actors::kAshleyPlacement));
}

TEST_CASE("Ashley's spawn is refused without a blade or her slot",
          "[actors][actors-spawning]") {
  auto invalid = EquippedInventory().State();
  invalid.blades.clear();
  CHECK_FALSE(
      VS::Items::InventoryModel::FromState(VS::test_support::InventoryCatalog(),
                                           VS::Items::kCarriedPolicy, invalid));

  // #302: the original dereferenced the null actor of an occupied slot 0.
  FakeSpawnHost occupied;
  occupied.table.at(actors::kAshleySlot) = Handle(0x10);
  actors::SpawnAshleyWithEquipment(occupied);
  CHECK(occupied.refusals == std::vector{SpawnRefusal::kAshleyActor});
  CHECK(occupied.log.empty());
  CHECK(occupied.character == SpawnedActor::kNone);
}

namespace {
// A character record whose byte fields hold values above 0x7F.
VS::Actors::CharacterInit LegacyCharacterInit() {
  VS::Actors::CharacterInit init{};
  init.sub_type = 0x1234;
  init.model_id = 0xF3;
  init.reach = 0x1F;
  init.enemy_class = 5;
  init.name[0] = 'A';
  init.hp = 300;
  init.mp = 40;
  init.strength = 0xC8;
  init.recovery_delay_bonus = 0x85;
  init.material = 4;
  init.walk_speed = 0x90;
  init.gait_class = 7;
  init.run_speed = 0xA0;
  init.status_immunities = -1;
  init.ai_settings = 0x01020304;
  init.mobility_limbs = {1, 0xFE};
  init.default_target_limb = 3;
  init.weapon.blade.weapon_model_id = -2;
  init.weapon.blade.category = 6;
  init.weapon.material = static_cast<char>(0x81);
  init.shield.base.weapon_model_id = 12;
  init.shield.material = 2;
  init.limbs[2].hp = 77;
  init.limbs[2].types[1] = -4;
  init.limbs[2].affinities[7] = 9;
  init.limbs[2].actions[1].action_id = 0x55;
  init.limbs[2].actions[1].effect_model = 0x9A;
  init.limbs[2].actions[1].index = 0x0B;
  init.limbs[2].dp_splash[5] = 0xEE;
  init.zud_index = 9;
  return init;
}

void CheckDecodedIdentity(const actors::CharacterTemplate& decoded) {
  CHECK(decoded.sub_type == 0x1234);
  CHECK(decoded.model_id == 0xF3);
  CHECK(decoded.reach == 0x1F);
  CHECK(decoded.enemy_class == 5);
  CHECK(decoded.name.at(0) == 'A');
  CHECK(decoded.hp == 300);
  CHECK(decoded.strength == 0xC8);
  CHECK(decoded.recovery_delay_bonus == 0x85);
  CHECK(decoded.walk_speed == 0x90);
}

void CheckDecodedTraitsAndWeapon(const actors::CharacterTemplate& decoded) {
  CHECK(decoded.gait_class == 7);
  CHECK(decoded.run_speed == 0xA0);
  CHECK(decoded.status_immunities == -1);
  CHECK(decoded.ai_settings == 0x01020304);
  CHECK(decoded.mobility_limbs == std::array<std::uint32_t, 2>{1, 0xFE});
  CHECK(decoded.default_target_limb == 3);
  CHECK(decoded.blade_model == 0xFE);
  CHECK(decoded.blade_category == 6);
  CHECK(decoded.weapon_material == 0x81);
}

void CheckDecodedShieldAndLimbs(const actors::CharacterTemplate& decoded) {
  CHECK(decoded.shield_model == 12);
  CHECK(decoded.shield_material == 2);
  CHECK(decoded.limbs.at(2).hp == 77);
  CHECK(decoded.limbs.at(2).types.at(1) == -4);
  CHECK(decoded.limbs.at(2).affinities.at(7) == 9);
  CHECK(decoded.limbs.at(2).actions.at(1) ==
        actors::LimbActionTemplate{
            .action_id = 0x55, .effect_model = 0x9A, .index = 0x0B});
  CHECK(decoded.limbs.at(2).dp_splash.at(5) == 0xEE);
  CHECK(decoded.equipment.has_value());
}

actors::CharacterTemplate OwnedEquipmentTemplate() {
  auto init = LegacyCharacterInit();
  init.weapon.blade.current_dp = 321;
  init.weapon.gems[1].id = 270;
  init.weapon.drop_rate = 77;
  init.weapon.name[0] = 'X';
  init.shield.base.current_dp = 322;
  init.accessory.equipment.strength = 9;
  init.limbs[5].armor.equipment.current_dp = 323;
  init.limbs[5].armor.drop_rate = 123;
  return actors::DecodeCharacterTemplate(init);
}

void CheckSpawnEquipment(FakeSpawnHost& host, std::size_t slot,
                         const actors::CharacterTemplate& character) {
  actors::ApplyActorInitialStats(host, slot, character, false);
  CHECK(host.built_equipment == character.equipment);
  CHECK(Required(host.initial).drop_chances ==
        Required(character.equipment).drop_chances);
}
}  // namespace

TEST_CASE("Decoded spawn equipment outlives its source template",
          "[actors][actors-spawning][spawn-equipment]") {
  const auto character = OwnedEquipmentTemplate();
  const auto& equipment = Required(character.equipment);
  CHECK(equipment.weapon.blade.current_dp == 321);
  CHECK(equipment.weapon.gems[1].id == 270);
  CHECK(equipment.weapon.drop_rate == 77);
  CHECK(equipment.weapon.name[0] == 'X');
  CHECK(equipment.shield.base.current_dp == 322);
  CHECK(equipment.accessory.equipment.strength == 9);
  CHECK(equipment.armor[5].equipment.current_dp == 323);
  CHECK(equipment.armor[5].drop_rate == 123);
}

TEST_CASE("Decoded equipment preserves the original drop chance scale",
          "[actors][actors-spawning][spawn-equipment]") {
  const auto character = OwnedEquipmentTemplate();
  const auto& equipment = Required(character.equipment);
  CHECK(equipment.drop_chances.weapon ==
        items::DropChance{77, items::kLegacyDropChanceDenominator});
  CHECK(equipment.drop_chances.armor[5] ==
        items::DropChance{123, items::kLegacyDropChanceDenominator});
}

TEST_CASE("Spawn initialization receives independent owned equipment values",
          "[actors][actors-spawning][spawn-equipment]") {
  const auto original = OwnedEquipmentTemplate();
  auto changed = original;
  Required(changed.equipment).weapon.blade.current_dp = 12;
  Required(changed.equipment).armor[5].equipment.current_dp = 14;
  const items::DropChance wider_chance{513, 1024};
  Required(changed.equipment).drop_chances.weapon = wider_chance;
  Required(changed.equipment).drop_chances.armor[5] = {257, 512};
  FakeSpawnHost host;
  host.table.at(3) = Handle(0x30);
  host.table.at(4) = Handle(0x40);
  CheckSpawnEquipment(host, 3, original);
  CheckSpawnEquipment(host, 4, changed);
  CHECK(Required(host.initial).drop_chances.weapon == wider_chance);
  CHECK(Required(original.equipment).weapon.blade.current_dp == 321);
  CHECK(Required(original.equipment).armor[5].equipment.current_dp == 323);
  actors::ApplyActorInitialStats(host, 4, actors::CharacterTemplate{}, false);
  CHECK_FALSE(host.built_equipment.has_value());
}

TEST_CASE("Owned spawn equipment builds independent live weapon state",
          "[actors][actors-spawning][spawn-equipment][items]") {
  const auto character = OwnedEquipmentTemplate();
  const auto& equipment = Required(character.equipment);
  VS::Items::WeaponLoadout first;
  VS::Items::WeaponLoadout second;
  VS::Items::BuildLiveWeaponStatsFromParts(&first, &equipment.weapon);
  VS::Items::BuildLiveWeaponStatsFromParts(&second, &equipment.weapon);
  CHECK(first == second);
  CHECK(first.current_dp == 321);
  first.current_dp = 7;
  first.blade.current_dp = 7;
  CHECK(second.current_dp == 321);
  CHECK(second.blade.current_dp == 321);
  CHECK(equipment.weapon.blade.current_dp == 321);
}

TEST_CASE("Live spawn codecs read the legacy records as unsigned bytes",
          "[actors][actors-spawning]") {
  const actors::CharacterTemplate decoded =
      actors::DecodeCharacterTemplate(LegacyCharacterInit());
  CheckDecodedIdentity(decoded);
  CheckDecodedTraitsAndWeapon(decoded);
  CheckDecodedShieldAndLimbs(decoded);
}

namespace {
VS::Content::RoomEnemyPlacement TypedRoomSpawn() {
  VS::Content::RoomEnemyPlacement spawn;
  spawn.enemy = 5;
  spawn.tile_x = 1;
  spawn.surface = 1;
  spawn.tile_z = 3;
  spawn.facing_quadrant = 2;
  spawn.ai = {
      .group = 0xB, .decision = 8, .wander_z = 0x12, .settings_override = 3};
  spawn.drop = VS::Content::RoomItemDrop{.item = 0x101, .amount = 2};
  spawn.random_drop = VS::Content::RoomItemDrop{.item = 0x103, .amount = 40};
  spawn.disposition = VS::Content::RoomDisposition::kNeutral;
  spawn.retain_after_defeat = true;
  spawn.variant = 7;
  spawn.combat_pose = 9;
  spawn.enemy_id = "enemy.training";
  return spawn;
}

void CheckRoomSpawn(const actors::RoomSpawn& room) {
  CHECK(room.index == 6);
  CHECK(room.placement ==
        actors::SpawnPlacement{
            .tile_x = 1, .surface = 1, .tile_z = 3, .facing = 2});
  CHECK(room.ai == VS::Content::RoomEnemyAi{.group = 0xB,
                                            .decision = 8,
                                            .wander_z = 0x12,
                                            .settings_override = 3});
  CHECK(room.guaranteed_items.at(0) ==
        actors::ItemDrop{.id = 0x101, .count = 2});
  // A missing drop is item 0.
  CHECK(room.guaranteed_items.at(1) == actors::ItemDrop{});
  CHECK(room.random_drop == actors::ItemDrop{.id = 0x103, .count = 40});
  // The disposition's code: peaceful 0, neutral 1, hostile 2.
  CHECK(room.facing == 1);
  CHECK(room.variant == 7);
  CHECK(room.combat_pose == 9);
  CHECK(room.enemy_id == "enemy.training");
}

VS::Actors::RoomActorRecord SavedRoomRecord() {
  VS::Actors::RoomActorRecord record{};
  record.ai_flags = -2;
  record.current_hp = 10;
  record.max_hp = 20;
  record.current_mp = 3;
  record.max_mp = 4;
  record.strength = 5;
  record.intelligence = 6;
  record.agility = 7;
  record.limb_hp[5] = 66;
  record.statuses = 0x1000;
  record.tile_x = 8;
  record.surface = 1;
  record.tile_z = 9;
  record.facing = 10;
  return record;
}

void CheckDecodedRememberedStats(const actors::RememberedSpawn& remembered) {
  CHECK(remembered.ai_flags == -2);
  CHECK(remembered.current_hp == 10);
  CHECK(remembered.max_hp == 20);
  CHECK(remembered.current_mp == 3);
  CHECK(remembered.max_mp == 4);
  CHECK(remembered.strength == 5);
  CHECK(remembered.intelligence == 6);
  CHECK(remembered.agility == 7);
}
}  // namespace

TEST_CASE("Room spawning owns added drops and a native random candidate",
          "[actors][actors-spawning][native-item-drops]") {
  auto placement = TypedRoomSpawn();
  placement.additional_drops.push_back(
      {.amount = 4, .definition = "consumable.tonic"});
  placement.random_drop =
      content::RoomItemDrop{.amount = 87, .definition = "consumable.luck"};
  const auto spawn = actors::RoomSpawnOf(6, placement);
  placement.additional_drops.clear();
  placement.random_drop.reset();
  REQUIRE(spawn.guaranteed_items.size() == 3);
  CHECK(spawn.guaranteed_items.at(2) ==
        actors::ItemDrop{.count = 4, .definition = "consumable.tonic"});
  CHECK(spawn.random_drop ==
        actors::ItemDrop{.count = 87, .definition = "consumable.luck"});
}

TEST_CASE("Live spawn codecs decode room spawns, placements and memories",
          "[actors][actors-spawning]") {
  CheckRoomSpawn(actors::RoomSpawnOf(6, TypedRoomSpawn()));

  constexpr std::uint32_t kPlacementWord = 0x80F302F1;
  constexpr actors::SpawnPlacement kPlacement{
      .tile_x = 0xF1, .surface = 2, .tile_z = 0xF3, .facing = 0x80};
  CHECK(actors::UnpackPlacement(kPlacementWord) == kPlacement);
  CHECK(actors::PackPlacement(kPlacement) == kPlacementWord);

  const actors::RememberedSpawn remembered =
      actors::DecodeRemembered(SavedRoomRecord());
  CheckDecodedRememberedStats(remembered);
  CHECK(remembered.limb_hp.at(5) == 66);
  CHECK(remembered.statuses == 0x1000);
  CHECK(remembered.placement ==
        actors::SpawnPlacement{
            .tile_x = 8, .surface = 1, .tile_z = 9, .facing = 10});
}

TEST_CASE("Live spawn adapters report their refusals on the actors channel",
          "[actors][actors-spawning]") {
  VS::Battle::Actor* const saved_actor = VS::Battle::actors[10];
  VS::Battle::Actor* const saved_character = VS::Battle::characterState;
  VS::Battle::Actor actor{};
  actors::ResetLiveActorHandles();
  RegisterBorrowedSpawnActor(10, actor);
  {
    ChannelWarnings warnings("actors");
    CHECK(actors::CreateLiveAuxiliaryActor(2, 1, nullptr, 0, 0) == nullptr);
    CHECK(actors::CreateLiveActorWithEquipment(3, 1, 0, 0, 0, 0, nullptr, 0) ==
          nullptr);
    actors::LoadLiveActorEquipmentModels(-1, 1, 1);
    actors::RefreshLiveActorEquipmentModels(42);
    VS::Battle::characterState = nullptr;
    actors::RestoreLiveAshleyRuntimeState();
    actors::LoadLiveActorEquipmentModels(10, actors::kUnchangedEquipment, 5);
    CHECK(warnings.messages ==
          std::vector<std::string>{
              Refused("CreateAuxiliaryActor", "no placement"),
              Refused("CreateActorWithEquipment", "no placement"),
              Refused("LoadActorEquipmentModels",
                      "actor id outside the actor table"),
              Refused("RefreshActorEquipmentModels",
                      "actor id outside the actor table"),
              Refused("RestoreAshleyRuntimeState",
                      "no character actor to restore"),
              Refused("LoadActorEquipmentModels",
                      "equipment model slot outside the weapon model "
                      "table")});
  }
  actors::ResetLiveActorHandles();
  VS::Battle::actors[10] = saved_actor;
  VS::Battle::characterState = saved_character;
}

TEST_CASE("Resetting actor ownership clears old awareness markers",
          "[actors][actors-spawning][actor-marker-reset]") {
  const auto saved_markers = VS::Battle::actorMarkers;
  const auto saved_hidden = VS::Battle::actorMarkersHidden;
  const auto markers =
      std::span(VS::Battle::actorMarkers).first<actors::kSpawnActorSlots>();
  std::ranges::fill(markers, static_cast<std::int8_t>(0x84));
  VS::Battle::actorMarkers[actors::kSpawnActorSlots] = 77;
  VS::Battle::actorMarkersHidden = -123;
  actors::ResetLiveActorHandles();
  CHECK(std::ranges::all_of(markers, [](auto marker) { return marker == 0; }));
  CHECK(VS::Battle::actorMarkers[actors::kSpawnActorSlots] == 77);
  CHECK(VS::Battle::actorMarkersHidden == -123);

  VS::Battle::actorMarkers[2] = 4;
  actors::ResetLiveActorHandles();
  CHECK(VS::Battle::actorMarkers[2] == 0);
  VS::Battle::actorMarkers = saved_markers;
  VS::Battle::actorMarkersHidden = saved_hidden;
}

TEST_CASE("Removing a live actor cancels only its own queued load",
          "[actors][actors-spawning]") {
  // #48: the equipment menu queues Ashley's reloads through this binding.
  constexpr std::size_t kSlot = 10;
  VS::Battle::Actor* const saved_actor = VS::Battle::actors[kSlot];
  content::ClearLiveActorAssetQueue();
  actors::ResetLiveActorHandles();
  VS::Battle::Actor installed{};
  RegisterBorrowedSpawnActor(kSlot, installed);
  ActorAssetRequest request{};
  request.kind = Kind(ActorAssetKind::kWeaponModelLoad);
  request.target_slot = 0;
  request.model_id = 3;
  CHECK(content::QueueLiveActorAsset(request) == 0);
  CHECK(actors::QueueLiveActorOwnedAsset(&installed, request) == 1);
  CHECK(content::FindLiveFreeActorAssetRequest() == 2);
  CHECK(actors::CancelLiveActorAssets(kSlot, &installed));
  CHECK(content::FindLiveFreeActorAssetRequest() == 1);
  content::ClearLiveActorAssetQueue();
  actors::ResetLiveActorHandles();
  VS::Battle::actors[kSlot] = saved_actor;
}

TEST_CASE("A live slot asset ticket survives until its consumer forgets it",
          "[actors][actors-spawning][asset-ownership]") {
  constexpr std::size_t kSlot = 10;
  VS::Battle::Actor* const saved_actor = VS::Battle::actors[kSlot];
  content::ClearLiveActorAssetQueue();
  actors::ResetLiveActorHandles();
  VS::Battle::Actor installed{};
  RegisterBorrowedSpawnActor(kSlot, installed);
  ActorAssetRequest request{};
  request.kind = Kind(ActorAssetKind::kWeaponModelLoad);
  request.target_slot = 0;
  request.model_id = 3;
  const auto ticket = actors::SubmitLiveSlotActorAsset(kSlot, request);
  CHECK(ticket.has_value());
  if (!ticket) {
    content::ClearLiveActorAssetQueue();
    actors::ResetLiveActorHandles();
    VS::Battle::actors[kSlot] = saved_actor;
    return;
  }
  CHECK(content::FindLiveFreeActorAssetRequest() == 1);
  CHECK(actors::CancelLiveActorAssets(kSlot, &installed));
  CHECK(content::LiveActorAssetCompletion(*ticket).outcome ==
        content::ActorAssetOutcome::kCancelled);
  content::ForgetLiveActorAsset(*ticket);
  content::ClearLiveActorAssetQueue();
  actors::ResetLiveActorHandles();
  VS::Battle::actors[kSlot] = saved_actor;
}

TEST_CASE("A live actor owns the sequence loads its equipped spawn queues",
          "[actors][actors-spawning][asset-ownership]") {
  // #48: removing the actor cancels its own sequences; a shared sequence,
  // which no actor owns, stays queued.
  constexpr int kSlot = 1;
  VS::Battle::Actor* const saved_actor = VS::Battle::actors[kSlot];
  content::ClearLiveActorAssetQueue();
  actors::ResetLiveActorHandles();
  VS::Battle::Actor installed{};
  installed.equipped_weapon_category = 2;
  RegisterBorrowedSpawnActor(kSlot, installed);
  actors::QueueLiveSharedSequenceLoad(0, 1);
  actors::QueueLiveActorBaseSequenceLoad(&installed, kSlot);
  actors::QueueLiveActorWeaponSequenceLoad(reinterpret_cast<char*>(&installed),
                                           kSlot, 1, 0);
  CHECK(content::FindLiveFreeActorAssetRequest() == 3);
  CHECK(actors::CancelLiveActorAssets(kSlot, &installed));
  CHECK(content::FindLiveFreeActorAssetRequest() == 1);
  content::ClearLiveActorAssetQueue();
  actors::ResetLiveActorHandles();
  VS::Battle::actors[kSlot] = saved_actor;
}

TEST_CASE("Live actor loads report how they end and forget their tickets",
          "[actors][actors-spawning][asset-ownership]") {
  // #48: each load an actor queues is ticketed and settled; more loads than
  // the ticket table holds still queue because each settled ticket is gone.
  constexpr std::size_t kSlot = 10;
  constexpr std::size_t kLoads = 2 * content::ActorAssetCompletions::kCapacity;
  VS::Battle::Actor* const saved_actor = VS::Battle::actors[kSlot];
  content::ClearLiveActorAssetQueue();
  actors::ResetLiveActorHandles();
  actors::SettleLiveActorLoads();
  VS::Battle::Actor installed{};
  RegisterBorrowedSpawnActor(kSlot, installed);
  ActorAssetRequest request{};
  // The weapon parser refuses a target below the weapon slots at once.
  request.kind = Kind(ActorAssetKind::kWeaponModelParse);
  request.target_slot = -1;
  bool queued = true;
  {
    ChannelWarnings warnings("actors");
    for (std::size_t load = 0; load < kLoads; ++load) {
      queued = queued &&
               actors::QueueLiveActorOwnedAsset(&installed, request) == 0 &&
               content::UpdateLiveActorAssetQueue() == -1;
      actors::SettleLiveActorLoads();
    }
    CHECK(queued);
    CHECK(warnings.messages.size() == kLoads);
    CHECK(std::ranges::all_of(warnings.messages, [](const std::string& line) {
      return line.ends_with("asset load failed (result -2)");
    }));
  }
  content::ClearLiveActorAssetQueue();
  actors::ResetLiveActorHandles();
  VS::Battle::actors[kSlot] = saved_actor;
}

TEST_CASE("A live removal refuses an unregistered actor without adopting it",
          "[actors][actors-spawning]") {
  constexpr std::size_t kSlot = 11;
  VS::Battle::Actor* const saved_actor = VS::Battle::actors[kSlot];
  actors::ResetLiveActorHandles();
  VS::Battle::Actor foreign{};
  VS::Battle::Actor other{};
  VS::Battle::actors[kSlot] = &foreign;
  {
    ChannelWarnings warnings("actors");
    CHECK_FALSE(actors::ClaimLiveActorRemoval(kSlot, nullptr).has_value());
    CHECK_FALSE(actors::ClaimLiveActorRemoval(kSlot, &other).has_value());
    CHECK_FALSE(actors::ClaimLiveActorRemoval(kSlot, &foreign).has_value());
    CHECK(actors::LiveActorIdentity(&foreign) == SpawnedActor::kNone);
    CHECK(VS::Battle::actors[kSlot] == &foreign);
    CHECK(warnings.messages ==
          std::vector<std::string>{
              Refused("RemoveActorAtSlot",
                      "the actor has no registered instance; nothing is "
                      "released")});
  }
  actors::ResetLiveActorHandles();
  VS::Battle::actors[kSlot] = saved_actor;
}

TEST_CASE("Live actor shapes come from the spawn definitions",
          "[actors][actors-spawning][actor-shape]") {
  // #55: native code reads an actor's shape from the definition recorded
  // with its allocation, not from its allocation kind word (0x40).
  constexpr std::size_t kSlot = 12;
  VS::Battle::Actor* const saved_actor = VS::Battle::actors[kSlot];
  actors::ResetLiveActorHandles();
  VS::Battle::actors[kSlot] = nullptr;
  VS::Battle::Actor body{};
  VS::Battle::Actor other{};
  CHECK_FALSE(actors::LiveActorShape(nullptr).has_value());
  CHECK(actors::InstallLiveActorInstance(
            kSlot, &body, ActorShape::kSecondaryBody) != SpawnedActor::kNone);
  CHECK(VS::Battle::actors[kSlot] == &body);
  CHECK(actors::LiveActorShape(&body) == ActorShape::kSecondaryBody);
  CHECK_FALSE(actors::LiveActorShape(&other).has_value());
  // Leaving storage in a slot cannot re-register a retired actor.
  actors::InvalidateLiveActorHandle(kSlot, &body);
  CHECK_FALSE(actors::LiveActorShape(&body).has_value());
  actors::ResetLiveActorHandles();
  VS::Battle::actors[kSlot] = saved_actor;
}

TEST_CASE("A live actor instance installs only into a free spawn slot",
          "[actors][actors-spawning][actor-shape]") {
  constexpr std::size_t kSlot = 12;
  VS::Battle::Actor* const saved_actor = VS::Battle::actors[kSlot];
  actors::ResetLiveActorHandles();
  VS::Battle::actors[kSlot] = nullptr;
  VS::Battle::Actor body{};
  VS::Battle::Actor other{};
  CHECK(actors::InstallLiveActorInstance(kSlot, &body, ActorShape::kEquipped) !=
        SpawnedActor::kNone);
  CHECK(actors::InstallLiveActorInstance(
            kSlot, &other, ActorShape::kEquipped) == SpawnedActor::kNone);
  CHECK(actors::InstallLiveActorInstance(actors::kSpawnActorSlots, &other,
                                         ActorShape::kEquipped) ==
        SpawnedActor::kNone);
  CHECK(VS::Battle::actors[kSlot] == &body);
  CHECK_FALSE(actors::LiveActorShape(&other).has_value());
  actors::ResetLiveActorHandles();
  VS::Battle::actors[kSlot] = saved_actor;
}

namespace {
struct NativeActorStorageFixture {
  static constexpr std::size_t kSlot = 3;
  decltype(VS::Battle::actors) saved_actors = VS::Battle::actors;
  decltype(actors::actorRecords) saved_records = actors::actorRecords;
  std::vector<std::byte> arena = std::vector<std::byte>(65536);
  VS::Core::Memory::ScopedLiveGameHeap heap{arena};
  SpawnedActor instance = SpawnedActor::kNone;

  NativeActorStorageFixture() {
    content::ClearLiveActorAssetQueue();
    actors::ResetLiveActorHandles();
    VS::Battle::actors.fill(nullptr);
  }
  ~NativeActorStorageFixture() {
    content::ClearLiveActorAssetQueue();
    actors::SettleLiveActorLoads();
    Discard();
    actors::ResetLiveActorHandles();
    VS::Battle::actors = saved_actors;
    actors::actorRecords = saved_records;
  }
  VS::Battle::Actor& Allocate(
      ActorDefinition definition, std::string_view enemy_id = {},
      std::shared_ptr<const content::ActorArchetypeDefinition> archetype = {}) {
    instance = actors::AllocateLiveActorInstance(definition, kSlot, enemy_id,
                                                 std::move(archetype));
    auto* actor = actors::ResolveLiveActorInstance(instance);
    REQUIRE(actor != nullptr);
    if (actor == nullptr) throw std::logic_error("Actor allocation failed");
    return *actor;
  }
  SpawnedActor InstallBorrowed(VS::Battle::Actor& actor,
                               std::size_t slot = kSlot) {
    const auto identity =
        actors::InstallLiveActorInstance(slot, &actor, ActorShape::kEquipped);
    REQUIRE(identity != SpawnedActor::kNone);
    return identity;
  }
  void Discard() {
    if (instance != SpawnedActor::kNone) {
      actors::DiscardLiveActorInstance(instance);
      instance = SpawnedActor::kNone;
    }
  }
  content::ActorAssetOwner Owner() const {
    return {.value = static_cast<std::uint64_t>(instance)};
  }
};
}  // namespace

TEST_CASE("Live room enemy allocation owns its stable identity",
          "[actors][actors-spawning][actor-storage]") {
  NativeActorStorageFixture fixture;
  const auto archetype = std::make_shared<content::ActorArchetypeDefinition>();
  archetype->id = "archetype.training";
  fixture.Allocate(kEquippedActor, "enemy.training", archetype);
  const SpawnedActor actor = fixture.instance;
  {
    const auto identity = actors::LiveActorEnemyIdentity(actor);
    REQUIRE(identity.has_value());
    CHECK(*identity == "enemy.training");
    CHECK(actors::LiveActorArchetype(actor) == archetype);
  }

  fixture.Discard();
  CHECK_FALSE(actors::LiveActorEnemyIdentity(actor).has_value());
  CHECK(actors::LiveActorArchetype(actor) == nullptr);
  CHECK(archetype.use_count() == 1);
}

TEST_CASE("Native actor components do not overlap body and equipment state",
          "[actors][actors-spawning][actor-storage]") {
  NativeActorStorageFixture fixture;
  auto& actor =
      fixture.Allocate({.shape = ActorShape::kEquipped, .model_id = 0x23});
  REQUIRE(actor.model != nullptr);
  REQUIRE(actor.stats != nullptr);
  REQUIRE(actor.equipment_models[0] != nullptr);
  REQUIRE(actor.equipment_models[1] != nullptr);
  auto& body = *reinterpret_cast<actors::ActorRecord*>(actor.model);
  body.model_data_size = 0x12345678;
  actor.stats->current_hp = 57;
  actor.equipment_models[0]->weapon.reserved5e4 = 0x11223344;
  actor.equipment_models[1]->weapon.model_id = 32;
  CHECK(body.model_data_size == 0x12345678);
  CHECK(actor.stats->current_hp == 57);
  CHECK(actor.equipment_models[0]->weapon.reserved5e4 == 0x11223344);
  CHECK(actor.second_body == nullptr);
}

TEST_CASE("Native source capture reserves unpublished slots against mirrors",
          "[actors][actors-spawning][actor-storage][query-context][issue-57]") {
  NativeActorStorageFixture fixture;
  auto* allocated = &fixture.Allocate(kEquippedActor);
  const auto identity = fixture.instance;
  constexpr auto kSlot = NativeActorStorageFixture::kSlot;
  VS::Battle::Actor foreign{};
  VS::Battle::actors[kSlot] = &foreign;
  const auto pending = actors::CaptureLiveActorInstanceBindings();
  CHECK(pending[kSlot].identity == identity);
  CHECK(pending[kSlot].actor == nullptr);
  CHECK(actors::ResolveLiveActorAllocation(identity) == allocated);

  fixture.Discard();
  const auto released = actors::CaptureLiveActorInstanceBindings();
  CHECK(released[kSlot].identity == SpawnedActor::kNone);
  CHECK(released[kSlot].actor == &foreign);
  CHECK(actors::ResolveLiveActorAllocation(identity) == nullptr);
}

TEST_CASE("Pending model publication retains native ownership until discard",
          "[actors][actor-storage][query-source-producers][issue-57]") {
  NativeActorStorageFixture fixture;
  auto& actor = fixture.Allocate(kEquippedActor);
  REQUIRE(actor.model != nullptr);
  auto* body = reinterpret_cast<actors::ActorRecord*>(actor.model);
  const auto identity = fixture.instance;
  constexpr auto kSlot = NativeActorStorageFixture::kSlot;
  actors::ActorRecord foreign{};
  actors::actorRecords[kSlot] = &foreign;
  const auto reserved = actors::CaptureLiveActorModelBindings();
  CHECK(reserved[kSlot].record == nullptr);

  actors::actorRecords[kSlot] = body;
  const auto published = actors::CaptureLiveActorModelBindings();
  auto queries = VS::Field::CaptureLiveActorCollisionContext();
  CHECK(published[kSlot].identity == identity);
  CHECK(queries.BoundRecord(kSlot) == body);
  fixture.Discard();
  CHECK(queries.BoundRecord(kSlot) == nullptr);
}

TEST_CASE("Pending actors reserve AI and target inputs against foreign rows",
          "[actors][actor-storage][query-source-producers][issue-57]") {
  NativeActorStorageFixture fixture;
  fixture.Allocate(kEquippedActor);
  constexpr auto kSlot = NativeActorStorageFixture::kSlot;
  actors::ActorRecord model{};
  ai::ActorAiState foreign_ai{};
  foreign_ai.actor_id = kSlot;
  foreign_ai.model = reinterpret_cast<ai::ModelStatePrefix*>(&model);
  VS::Battle::Actor foreign{};
  foreign.model = &model.instance;
  VS::Battle::actors[kSlot] = &foreign;
  ai::FrameContext frame{};
  frame.actors[kSlot] = &foreign_ai;
  ai::CaptureLiveActorAiQueryInputs(frame, ai::LiveActorStateStore());
  CHECK(frame.Actor(kSlot) == nullptr);
  CHECK(frame.ActorInputs(kSlot) == nullptr);

  const ai::PerceptionView observer{};
  const auto pending = ai::CaptureLiveTargetPerceptionInputs(
      frame, observer, ai::LiveActorStateStore());
  CHECK_FALSE(pending.models[kSlot]);
  CHECK_FALSE(pending.ai_shapes[kSlot]);
  CHECK_FALSE(pending.frame_shapes[kSlot]);

  fixture.Discard();
  ai::FrameContext released{};
  released.actors[kSlot] = &foreign_ai;
  ai::CaptureLiveActorAiQueryInputs(released, ai::LiveActorStateStore());
  const auto inputs = ai::CaptureLiveTargetPerceptionInputs(
      released, observer, ai::LiveActorStateStore());
  CHECK(released.Actor(kSlot) == &foreign_ai);
  CHECK(inputs.models[kSlot].has_value());
}

TEST_CASE("Native secondary bodies bind independently of equipment storage",
          "[actors][actors-spawning][actor-storage]") {
  NativeActorStorageFixture fixture;
  auto& actor =
      fixture.Allocate({.shape = ActorShape::kSecondaryBody, .model_id = 0x31});
  REQUIRE(actor.second_body != nullptr);
  CHECK(actor.equipment_models[0] == nullptr);
  CHECK(actor.equipment_models[1] == nullptr);
  CHECK(actors::LiveActorRecordMemory(fixture.Owner(),
                                      content::ActorRecordTable::kActor, 7) ==
        At(reinterpret_cast<std::uintptr_t>(actor.second_body)));
  CHECK(actors::LiveActorRecordMemory(fixture.Owner(),
                                      content::ActorRecordTable::kWeapon,
                                      6) == AssetAddress::kNone);
  actor.second_body->model_data_size = 99;
  CHECK(reinterpret_cast<actors::ActorRecord*>(actor.model)->model_data_size ==
        0);
}

TEST_CASE("Mutable actor state cannot rewrite its creation definition",
          "[actors][actors-spawning][actor-storage]") {
  NativeActorStorageFixture fixture;
  constexpr ActorDefinition kDefinition{.shape = ActorShape::kEquipped,
                                        .model_id = 0x23};
  auto& actor = fixture.Allocate(kDefinition);
  actor.model_id = 0x45;
  actor.kind = actors::kAuxiliaryActorKind;
  actor.allocation_kind = 0;
  CHECK(actors::LiveActorDefinition(fixture.instance) == kDefinition);
  CHECK(actors::LiveActorShape(&actor) == ActorShape::kEquipped);
  CHECK(VS::Battle::actors[NativeActorStorageFixture::kSlot] == nullptr);
}

TEST_CASE("Discard and reallocation invalidate all old component destinations",
          "[actors][actors-spawning][actor-storage]") {
  NativeActorStorageFixture fixture;
  const auto free_units = VS::Core::Memory::GameHeap().FreeUnits();
  const auto* address = &fixture.Allocate(kEquippedActor);
  const auto stale = fixture.instance;
  const auto owner = fixture.Owner();
  fixture.Discard();
  CHECK(VS::Core::Memory::GameHeap().FreeUnits() == free_units);
  CHECK(&fixture.Allocate(kTwoBodyActor) == address);
  CHECK(fixture.instance != stale);
  CHECK_FALSE(actors::LiveActorDefinition(stale));
  CHECK(actors::LiveActorRecordMemory(owner, content::ActorRecordTable::kActor,
                                      NativeActorStorageFixture::kSlot) ==
        AssetAddress::kNone);
}

TEST_CASE("Native actor discard refuses outstanding owned asset requests",
          "[actors][actors-spawning][actor-storage]") {
  NativeActorStorageFixture fixture;
  auto& actor = fixture.Allocate(kEquippedActor);
  const ActorAssetRequest request{
      .kind = Kind(ActorAssetKind::kActorModelParse),
      .target_slot = NativeActorStorageFixture::kSlot};
  REQUIRE(actors::QueueLiveActorOwnedAsset(&actor, request) == 0);
  ChannelWarnings warnings("actors");
  actors::DiscardLiveActorInstance(fixture.instance);
  CHECK(actors::LiveActorDefinition(fixture.instance) == kEquippedActor);
  CHECK(warnings.messages ==
        std::vector<std::string>{Refused("DiscardUninstalledActor",
                                         "actor still owns queued loads")});
  CHECK(content::CancelLiveActorAssetRequests(fixture.Owner()));
}

TEST_CASE("Stale actor cleanup cannot replace a current instance identity",
          "[actors][actors-spawning][actor-identity]") {
  const int operation = GENERATE(0, 1, 2);
  CAPTURE(operation);
  NativeActorStorageFixture fixture;
  VS::Battle::Actor previous{}, current{};
  actors::ActorRecord body{};
  current.model = &body.instance;
  constexpr auto kSlot = NativeActorStorageFixture::kSlot;
  fixture.InstallBorrowed(previous);
  actors::InvalidateLiveActorHandle(kSlot, &previous);
  VS::Battle::actors[kSlot] = nullptr;
  const auto identity = fixture.InstallBorrowed(current);
  const content::ActorAssetOwner owner{
      .value = static_cast<std::uint64_t>(identity)};
  const ActorAssetRequest request{
      .kind = Kind(ActorAssetKind::kActorModelParse), .target_slot = kSlot};
  const auto ticket =
      Required(actors::SubmitLiveSlotActorAsset(kSlot, request));
  if (operation == 0) {
    CHECK_FALSE(actors::CancelLiveActorAssets(kSlot, &previous));
  } else if (operation == 1) {
    actors::FinishLiveActorAssets(kSlot, &previous);
  } else {
    actors::InvalidateLiveActorHandle(kSlot, &previous);
  }
  CHECK(actors::ResolveLiveActorInstance(identity) == &current);
  CHECK(actors::LiveActorRecordMemory(owner, content::ActorRecordTable::kActor,
                                      kSlot) ==
        At(reinterpret_cast<std::uintptr_t>(&body)));
  CHECK(content::LiveActorAssetCompletion(ticket).outcome ==
        content::ActorAssetOutcome::kPending);
  CHECK(content::CancelLiveActorAssetRequests(owner));
  content::ForgetLiveActorAsset(ticket);
}

TEST_CASE("AI decision cursors reject same-address actor replacement",
          "[actors][actors-spawning][actor-identity]") {
  NativeActorStorageFixture fixture;
  VS::Battle::Actor actor{};
  actor.id = 5;
  fixture.InstallBorrowed(actor, 0);
  const auto cursor = VS::Battle::Ai::LiveDecisionListHead();
  CHECK(VS::Battle::Ai::LiveDecisionListId(cursor) == 0);
  actors::InvalidateLiveActorHandle(0, &actor);
  VS::Battle::actors[0] = nullptr;
  actor.id = 9;
  fixture.InstallBorrowed(actor, 0);
  CHECK_FALSE(VS::Battle::Ai::LiveDecisionListId(cursor));
  CHECK(VS::Battle::Ai::LiveDecisionListHead() != cursor);
  CHECK(VS::Battle::Ai::LiveDecisionListId(
            VS::Battle::Ai::LiveDecisionListHead()) == 0);
}

TEST_CASE("Mutable actor pointers cannot redirect owned component destinations",
          "[actors][actors-spawning][actor-resource-identity]") {
  NativeActorStorageFixture fixture;
  auto& actor = fixture.Allocate(kEquippedActor);
  const auto body = At(reinterpret_cast<std::uintptr_t>(actor.model));
  const auto weapon =
      At(reinterpret_cast<std::uintptr_t>(actor.equipment_models[0]));
  actors::ActorRecord foreign_body{};
  actors::ActorModelSlot foreign_weapon{};
  actor.model = &foreign_body.instance;
  actor.equipment_models[0] = &foreign_weapon;
  CHECK(actors::LiveActorRecordMemory(
            fixture.Owner(), content::ActorRecordTable::kActor, 3) == body);
  CHECK(actors::LiveActorRecordMemory(
            fixture.Owner(), content::ActorRecordTable::kWeapon, 6) == weapon);
}

TEST_CASE("Actor identity lookup cannot adopt a foreign slot occupant",
          "[actors][actors-spawning][actor-ownership-final]") {
  NativeActorStorageFixture fixture;
  const ActorDefinition definition{.shape = ActorShape::kEquipped,
                                   .model_id = 0x23};
  auto& owned = fixture.Allocate(definition);
  const auto body = At(reinterpret_cast<std::uintptr_t>(owned.model));
  VS::Battle::Actor foreign{};
  VS::Battle::actors[NativeActorStorageFixture::kSlot] = &foreign;
  CHECK(actors::LiveActorIdentityAt(NativeActorStorageFixture::kSlot) ==
        SpawnedActor::kNone);
  CHECK(actors::LiveActorDefinition(fixture.instance) == definition);
  CHECK(actors::LiveActorRecordMemory(
            fixture.Owner(), content::ActorRecordTable::kActor,
            static_cast<int>(NativeActorStorageFixture::kSlot)) == body);
  VS::Battle::actors[NativeActorStorageFixture::kSlot] = nullptr;
}

TEST_CASE("Actor-bound assets refuse unregistered and removing owners",
          "[actors][actors-spawning][actor-owner-boundaries]") {
  NativeActorStorageFixture fixture;
  constexpr auto kSlot = NativeActorStorageFixture::kSlot;
  VS::Battle::Actor actor{};
  VS::Battle::actors[kSlot] = &actor;
  ActorAssetRequest request{};
  request.kind = Kind(ActorAssetKind::kActorModelLoad);
  request.target_slot = static_cast<std::int8_t>(kSlot);
  CHECK(actors::QueueLiveSlotActorAsset(kSlot, request) == -1);
  CHECK(actors::QueueLiveActorOwnedAsset(&actor, request) == -1);
  content::ClearLiveActorAssetQueue();

  VS::Battle::actors[kSlot] = nullptr;
  const auto identity = fixture.InstallBorrowed(actor);
  REQUIRE(actors::ClaimLiveActorRemoval(kSlot, &actor).has_value());
  CHECK(actors::QueueLiveActorOwnedAsset(&actor, request) == -1);
  CHECK_FALSE(actors::SubmitLiveSlotActorAsset(kSlot, request).has_value());
  CHECK(content::FindLiveFreeActorAssetRequest() == 0);
  content::ClearLiveActorAssetQueue();
  actors::SettleLiveActorLoads();
  actors::FinalizeLiveActorRemoval(identity);
}

TEST_CASE("A retained decision cursor uses its canonical actor slot",
          "[actors][actors-spawning][actor55-integration]") {
  NativeActorStorageFixture fixture;
  VS::Battle::Actor actor{};
  const auto identity = fixture.InstallBorrowed(actor);
  actor.id = 5;
  CHECK(VS::Battle::Ai::LiveDecisionListId(static_cast<std::size_t>(
            identity)) == static_cast<int>(NativeActorStorageFixture::kSlot));
}

TEST_CASE("Actual heap replacement invalidates registered actor identities",
          "[actors][actors-spawning][actor55-heap-reset]") {
  NativeActorStorageFixture fixture;
  VS::Battle::Actor actor{};
  const auto identity = fixture.InstallBorrowed(actor);
  VS::Boot::ResetLiveSessionHeap();
  CHECK_FALSE(actors::LiveActorDefinition(identity));
  CHECK(actors::LiveActorIdentityAt(NativeActorStorageFixture::kSlot) ==
        SpawnedActor::kNone);
}

TEST_CASE("Actual heap replacement cancels unpublished actor loads",
          "[actors][actors-spawning][actor55-heap-reset]") {
  NativeActorStorageFixture fixture;
  fixture.Allocate(kEquippedActor);
  const auto identity = fixture.instance;
  const auto owner = fixture.Owner();
  const ActorAssetRequest request{
      .kind = Kind(ActorAssetKind::kActorModelParse),
      .target_slot = NativeActorStorageFixture::kSlot};
  const auto ticket = Required(content::SubmitLiveActorAsset(
      request, owner, &actors::LiveActorRecordMemory));
  VS::Boot::ResetLiveSessionHeap();
  CHECK_FALSE(actors::LiveActorDefinition(identity));
  CHECK_FALSE(content::LiveActorAssetsQueued(owner));
  CHECK(content::LiveActorAssetCompletion(ticket).outcome ==
        content::ActorAssetOutcome::kCancelled);
  fixture.instance = SpawnedActor::kNone;
  content::ClearLiveActorAssetQueue();
  content::ForgetLiveActorAsset(ticket);
}

TEST_CASE(
    "Actual heap replacement retires pending scripted actors before reuse",
    "[actors][actors-spawning][actor55-heap-reset]") {
  NativeActorStorageFixture fixture;
  const actors::SpawnPlacement placement{};
  REQUIRE(actors::QueueLiveScriptedActorSpawn(NativeActorStorageFixture::kSlot,
                                              1, &placement) > 0);
  const auto refusals = VS::Core::Memory::RefusedLiveHeapRequestCount();
  VS::Boot::ResetLiveSessionHeap();
  actors::ResetLiveActorHandles();
  CHECK_FALSE(actors::CancelLivePendingScriptedActorSpawn(
      NativeActorStorageFixture::kSlot));
  CHECK(VS::Core::Memory::RefusedLiveHeapRequestCount() == refusals);
}
