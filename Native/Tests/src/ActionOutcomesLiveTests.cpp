#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <span>
#include <type_traits>
#include <utility>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Actors/ActorRecord.hpp"
#include "Battle/Action.hpp"
#include "Battle/ActionFlow.hpp"
#include "Battle/ActionOutcomesLive.hpp"
#include "Battle/ActionTable.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Damage.hpp"
#include "Content/DataStore.hpp"
#include "Content/ModuleData.hpp"
#include "Save/Snapshot.hpp"
#include "State/Progress.hpp"
#include "TestSupport/ActionRoot.hpp"

using VS::Core::Math::SVECTOR;

using VS::Battle::ActionDefinition;
using VS::Battle::ActionState;

namespace {
namespace b = VS::Battle;
struct LiveReset {
  ActionState* state = VS::Battle::actionState;
  decltype(VS::Battle::actors) actors = VS::Battle::actors;
  decltype(VS::Actors::actorRecords) records = VS::Actors::actorRecords;
  decltype(VS::Battle::actionDefinitions) definitions =
      VS::Battle::actionDefinitions;
  decltype(std::to_array(VS::State::learnedActionFlags)) learned =
      std::to_array(VS::State::learnedActionFlags);
  decltype(VS::State::unlockedActionIds) unlocked =
      VS::State::unlockedActionIds;
  ~LiveReset() {
    VS::Battle::actionState = state;
    std::ranges::copy(actors, std::begin(VS::Battle::actors));
    std::ranges::copy(records, std::begin(VS::Actors::actorRecords));
    std::ranges::copy(definitions, std::begin(VS::Battle::actionDefinitions));
    std::ranges::copy(learned, std::begin(VS::State::learnedActionFlags));
    VS::State::unlockedActionIds = std::move(unlocked);
  }
};
using Definition = ActionDefinition;
using DefinitionBytes = std::array<std::uint8_t, sizeof(Definition)>;

TEST_CASE("F00048 live native room slots retain their full target index",
          "[action-outcomes][F00048]") {
  const LiveReset reset;
  VS::Battle::Actor actor{};
  actor.room_spawn_index = 0x80;
  VS::Battle::actors[41] = &actor;
  b::ResolveLiveEnemyDefeat(-256, 41, -1);
  CHECK(actor.stats == nullptr);
  CHECK(actor.defeated == 0);
}
TEST_CASE("Action outcome module bindings preserve all five original ABIs",
          "[action-outcomes][redirect-binding]") {
  static_assert(std::is_same_v<decltype(&b::ResolveLiveEnemyDefeat),
                               void (*)(int, int, int)>);
  static_assert(
      std::is_same_v<decltype(&b::PlayLiveWeaponHitSounds), int (*)(int)>);
  static_assert(std::is_same_v<decltype(&b::ApplyLiveActionSourceEffects),
                               void (*)(int, SVECTOR*)>);
  static_assert(std::is_same_v<decltype(&b::BeginLiveActorDefeatAnimation),
                               int (*)(int)>);
  static_assert(
      std::is_same_v<decltype(&b::ApplyLearnedActionUnlocks), void (*)()>);
  const auto symbols = VS::Content::ModuleSymbols();
  const auto resolve = [&](const char* module, std::uint32_t address) {
    return VS::Content::ResolveModuleAddress(symbols, module, address);
  };
  CHECK(resolve("BATTLE/BATTLE.PRG", 0x8006C1CC) ==
        reinterpret_cast<void*>(&b::ResolveLiveEnemyDefeat));
  CHECK(resolve("BATTLE/BATTLE.PRG", 0x8006C5AC) ==
        reinterpret_cast<void*>(&b::PlayLiveWeaponHitSounds));
  CHECK(resolve("BATTLE/BATTLE.PRG", 0x8006CA20) ==
        reinterpret_cast<void*>(&b::ApplyLiveActionSourceEffects));
  CHECK(resolve("BATTLE/BATTLE.PRG", 0x80074A20) ==
        reinterpret_cast<void*>(&b::BeginLiveActorDefeatAnimation));
  CHECK(resolve("BATTLE/INITBTL.PRG", 0x800F9818) ==
        reinterpret_cast<void*>(&b::ApplyLearnedActionUnlocks));
}
TEST_CASE("F00059 live full native target count uses real placement services",
          "[action-outcomes][F00059][actors-state]") {
  const LiveReset reset;
  auto state = std::make_unique<ActionState>();
  VS::Actors::ActorRecord actor{};
  actor.instance.position = {-32768, 32767, -9, 77};
  actor.instance.facing = 0x340;
  VS::Actors::actorRecords[15] = &actor;
  VS::Battle::actionState = state.get();
  state->queue_index = 0xFFFFFFFF;
  auto& action = state->queue[3];
  action.target_count = 255;
  for (auto& hit : action.targets) {
    hit.target.target_actor = 15;
    hit.target.impact_kind = 5;
  }
  CHECK(b::PlayLiveWeaponHitSounds(-1000) == 1);
  CHECK(action.target_count == 255);
  CHECK(actor.instance.position.vx == -32768);
  CHECK(actor.instance.position.vy == 32767);
  CHECK(actor.instance.position.pad == 77);
}
TEST_CASE("F00061 live applies real result equipment changes to its queued hit",
          "[action-outcomes][F00061][action-result-commit]") {
  const LiveReset reset;
  auto state = std::make_unique<ActionState>();
  VS::Battle::Actor actor{};
  VS::Battle::ActorStats stats{};
  actor.stats = &stats;
  VS::Battle::actors[15] = &actor;
  VS::Battle::actionState = state.get();
  state->queue_index = 0xFFFFFFFE;
  auto& hit = state->queue[2].primary_target;
  hit.target.target_actor = 15;
  hit.target.impact_kind = 2;
  hit.weapon_dp_change = 2;
  hit.weapon_dp_effect = 2;
  stats.weapon.current_dp = 65535;
  stats.weapon.max_dp = 100;
  stats.current_hp = -7;
  stats.action_recovery_timer = 65535;
  b::ApplyLiveActionSourceEffects(15, nullptr);
  CHECK(stats.weapon.current_dp == 1);
  CHECK(stats.current_hp == -7);
  CHECK(stats.action_recovery_timer == 65535);
  CHECK(state->queue[0].primary_target.weapon_dp_effect == 0);
}
TEST_CASE("F00061 live unused argument and signed early gate do not read state",
          "[action-outcomes][F00061]") {
  const LiveReset reset;
  VS::Battle::actionState = nullptr;
  SVECTOR unused{11, -22, 33, -44};
  b::ApplyLiveActionSourceEffects(16, &unused);
  b::ApplyLiveActionSourceEffects(256, nullptr);
  CHECK(std::bit_cast<std::array<std::int16_t, 4>>(unused) ==
        std::array<std::int16_t, 4>{11, -22, 33, -44});
  CHECK(VS::Battle::actionState == nullptr);
}
TEST_CASE("F00156 live refresh and living path require no unused action state",
          "[action-outcomes][F00156][actor-cleanup]") {
  const auto hp = GENERATE(-32768, -1, 1, 32767);
  const LiveReset reset;
  VS::Battle::actionState = nullptr;
  VS::Battle::actors[1] = nullptr;
  CHECK(b::BeginLiveActorDefeatAnimation(1) == 0);
  VS::Battle::Actor actor{};
  VS::Battle::ActorStats stats{};
  actor.stats = &stats;
  actor.command_state = 77;
  stats.current_hp = static_cast<std::int16_t>(hp);
  VS::Battle::actors[1] = &actor;
  CHECK(b::BeginLiveActorDefeatAnimation(1) == 0);
  CHECK(actor.command_state == 0);
  CHECK(VS::Battle::actionState == nullptr);
}
TEST_CASE("F01851 applies MSB-first flags by index and clears stale unlocks",
          "[action-outcomes][F01851]") {
  const LiveReset reset;
  VS::test_support::ActionRoot root;
  const auto* actions = VS::Content::DataStore::Get()->Actions();
  REQUIRE(actions != nullptr);
  VS::State::ClearActionUnlocks();
  std::ranges::fill(VS::State::learnedActionFlags, 0xFF);

  for (const int index : std::array<int, 3>{0, 7, 8}) {
    const auto* rule = actions->Rule(index);
    REQUIRE(rule != nullptr);
    VS::State::SetActionUnlocked(rule->id, true);
  }
  b::ApplyLearnedActionUnlocks();

  std::array<std::uint8_t, VS::State::kLearnedActionFlagBytes> expected{};
  expected[0] = 0x81;
  expected[1] = 0x80;
  CHECK(std::to_array(VS::State::learnedActionFlags) == expected);

  VS::State::ClearActionUnlocks();
  b::ApplyLearnedActionUnlocks();
  CHECK(std::to_array(VS::State::learnedActionFlags) ==
        std::array<std::uint8_t, VS::State::kLearnedActionFlagBytes>{});
}
TEST_CASE("F01851 live changes only the unlock bit of every raw definition",
          "[action-outcomes][F01851]") {
  const auto pattern = GENERATE(0, 1, 2);
  const LiveReset reset;
  VS::test_support::ActionRoot root;
  const auto* actions = VS::Content::DataStore::Get()->Actions();
  REQUIRE(actions != nullptr);
  VS::State::ClearActionUnlocks();
  std::array<std::uint8_t, VS::State::kLearnedActionFlagBytes> expected_flags{};
  for (std::size_t byte = 0; byte < expected_flags.size(); ++byte) {
    const auto bits =
        static_cast<std::uint8_t>(pattern == 0   ? 0x81
                                  : pattern == 1 ? 0
                                                 : byte * 109 + 37);
    expected_flags.at(byte) = bits;
    for (std::size_t bit = 0; bit < VS::Save::kActionsPerLearnedByte; ++bit) {
      if ((bits & (0x80u >> bit)) == 0) continue;
      const auto* rule = actions->Rule(
          static_cast<int>(byte * VS::Save::kActionsPerLearnedByte + bit));
      REQUIRE(rule != nullptr);
      VS::State::SetActionUnlocked(rule->id, true);
    }
    VS::State::learnedActionFlags[byte] = static_cast<std::uint8_t>(~bits);
  }
  VS::Content::ActionRule native;
  native.id = "action.native-unlock";
  native.name = "Native unlock";
  root.definitions.native_actions.push_back(std::move(native));
  root.Publish();
  const auto* native_actions = VS::Content::DataStore::Get()->Actions();
  REQUIRE(native_actions != nullptr);
  const auto native_index =
      native_actions->RuntimeIndex("action.native-unlock");
  REQUIRE(native_index);
  CHECK(*native_index >= static_cast<int>(VS::Save::kLearnedActionCount));
  VS::State::SetActionUnlocked("action.native-unlock", true);
  for (std::size_t index = 0; index < std::size(VS::Battle::actionDefinitions);
       ++index) {
    DefinitionBytes raw{};
    for (std::size_t byte = 0; byte < raw.size(); ++byte) {
      raw.at(byte) = static_cast<std::uint8_t>(index * 37 + byte * 109);
    }
    raw.at(0) = static_cast<std::uint8_t>(255 - index);
    VS::Battle::actionDefinitions[index] = std::bit_cast<ActionDefinition>(raw);
  }
  const auto before = VS::Battle::actionDefinitions;
  b::ApplyLearnedActionUnlocks();
  for (std::size_t index = 0; index < before.size(); ++index) {
    auto expected = std::bit_cast<DefinitionBytes>(before.at(index));
    const auto bit =
        expected_flags.at(index / VS::Save::kActionsPerLearnedByte) &
        (0x80 >> (index % VS::Save::kActionsPerLearnedByte));
    expected.at(13) = static_cast<std::uint8_t>((expected.at(13) & 0x7F) |
                                                (bit != 0 ? 0x80 : 0));
    CHECK(std::bit_cast<DefinitionBytes>(
              VS::Battle::actionDefinitions[index]) == expected);
  }
  CHECK(std::to_array(VS::State::learnedActionFlags) == expected_flags);
  CHECK(VS::State::IsActionUnlocked("action.native-unlock"));
  VS::State::ClearActionUnlocks();
  b::ApplyLearnedActionUnlocks();
  CHECK_FALSE(VS::State::IsActionUnlocked("action.native-unlock"));
  CHECK(VS::Battle::actionDefinitions[0].unlocked == 0);
  CHECK(VS::Battle::actionDefinitions[255].unlocked == 0);
}
}  // namespace
