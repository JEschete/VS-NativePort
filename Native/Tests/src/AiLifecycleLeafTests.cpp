#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <stdexcept>
#include <type_traits>
#include <utility>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Actors/ActorSpawningLive.hpp"
#include "Battle/Action.hpp"
#include "Battle/ActionTable.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/ActorCleanupLive.hpp"
#include "Battle/Ai/ActorSettingsLive.hpp"
#include "Battle/Ai/ActorState.hpp"
#include "Battle/Ai/ActorStateStore.hpp"
#include "Battle/Ai/AiViews.hpp"
#include "Battle/Ai/DecisionsLive.hpp"
#include "Battle/Ai/FrameUpdateLive.hpp"
#include "Battle/Ai/Navigation.hpp"
#include "Battle/Ai/Perception.hpp"
#include "Battle/Ai/RelationsLive.hpp"
#include "Battle/Ai/RoomAiMap.hpp"
#include "Battle/Ai/RoomAiMapLive.hpp"
#include "Battle/Damage.hpp"
#include "Battle/Feedback.hpp"
#include "Content/ModuleData.hpp"
#include "Content/RoomNavigation.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Core/Random.hpp"
#include "Core/RandomLive.hpp"
#include "Core/Unported.hpp"
#include "Legacy/Psx.hpp"
#include "TestSupport/RoomInstances.hpp"

using VS::Battle::ActionDefinition;
using VS::Battle::ActionRequestRecord;

static_assert(
    std::is_same_v<decltype(&VS::Battle::Ai::ClearLiveActorAiNavigationReset),
                   void (*)(int)>);

namespace {
struct AiLifecycleFixture {
  decltype(VS::Battle::Ai::actorAiStates) saved = VS::Battle::Ai::actorAiStates;
  VS::Battle::Ai::ActorAiState state{};

  AiLifecycleFixture() {
    std::fill_n(VS::Battle::Ai::actorAiStates.begin(), saved.size(), nullptr);
  }

  ~AiLifecycleFixture() {
    std::copy(saved.begin(), saved.end(),
              VS::Battle::Ai::actorAiStates.begin());
  }
};

struct HostilityFixture {
  unsigned saved_random = VS::Core::BiosRand().State();
  VS::Battle::Ai::FrameContext frame{};
  VS::Battle::Actor* saved_actor = VS::Battle::actors[3];
  VS::Battle::Ai::ActorAiState state{};
  VS::Battle::Actor actor{};

  HostilityFixture() {
    state.actor_id = 3;
    VS::Battle::actors[3] = &actor;
  }

  ~HostilityFixture() {
    VS::Core::SeedBiosRand(saved_random);
    VS::Battle::actors[3] = saved_actor;
  }

  void SetRelation(int target, std::uint32_t word) {
    std::memcpy(&state.relations[target], &word, sizeof(word));
  }

  void MakeHostile(int target) {
    VS::Battle::Ai::MakeLiveTargetHostile(
        frame, reinterpret_cast<VS::Battle::Ai::ReactionView*>(&state), target);
  }

  void CheckInitialReaction(unsigned busy) const {
    REQUIRE(state.relations[7].classification == 3);
    CHECK(state.relations[7].counter == 0);
    CHECK(state.opaque18 == 1);
    CHECK(state.awareness_marker == 6);
    CHECK(state.awareness_frames_remaining == 40);
    CHECK(state.decision_delay == (busy == 0 ? 30 : (busy & 1)));
    CHECK(actor.command_flags == (busy == 0 ? 2 : 0x5A));
  }
};

int AshleyAllianceTestCallback(VS::Battle::Ai::FrameContext&,
                               VS::Battle::Ai::ActorAiState*) {
  return 0x5A;
}

template <std::size_t Size>
void RegisterActorRoster(std::array<VS::Battle::Actor, Size>& actors,
                         const std::array<int, Size>& ids) {
  for (std::size_t index = 0; index < actors.size(); ++index) {
    actors[index].id = ids[index];
    REQUIRE(
        VS::Actors::InstallLiveActorInstance(
            ids[index], &actors[index], VS::Actors::ActorShape::kEquipped) !=
        VS::Actors::SpawnedActor::kNone);
  }
  for (std::size_t index = 1; index < actors.size(); ++index) {
    actors[index - 1].next = VS::Actors::LiveActorIdentity(&actors[index]);
  }
}

VS::Battle::Ai::ActorAiState& CreateOwnedAi(VS::Actors::SpawnedActor identity) {
  const auto created = VS::Battle::Ai::LiveActorStateStore().Create(identity);
  REQUIRE(created.has_value());
  if (!created) throw std::runtime_error(created.error());
  REQUIRE(VS::Actors::BindLiveActorAiState(identity, *created));
  return **created;
}

struct OwnedLifecycleFixture : AiLifecycleFixture {
  decltype(VS::Battle::actors) saved_actors = VS::Battle::actors;
  VS::Battle::Actor actor{};
  VS::Battle::Ai::ActorAiState* owned = nullptr;

  explicit OwnedLifecycleFixture(int slot, bool present = true) {
    VS::Actors::ResetLiveActorHandles();
    VS::Battle::actors.fill(nullptr);
    actor.id = slot;
    const auto identity = VS::Actors::InstallLiveActorInstance(
        slot, &actor, VS::Actors::ActorShape::kEquipped);
    REQUIRE(identity != VS::Actors::SpawnedActor::kNone);
    if (present) owned = &CreateOwnedAi(identity);
  }

  ~OwnedLifecycleFixture() {
    VS::Actors::ResetLiveActorHandles();
    VS::Battle::actors = saved_actors;
  }

  VS::Battle::Ai::ActorAiState& State() {
    // Missing-owner cases keep a caller-owned canary, never a bound AI record.
    return owned != nullptr ? *owned : state;
  }
};

struct LinkedActorFixture {
  static constexpr std::array<int, 4> kIds{0, 2, 5, 9};
  AiLifecycleFixture table;
  decltype(VS::Battle::actors) saved_actors = VS::Battle::actors;
  std::array<VS::Battle::Actor, kIds.size()> actors{};
  std::array<VS::Battle::Ai::ActorAiState*, kIds.size()> states{};
  std::array<VS::Battle::Ai::ActorAiState, kIds.size()> foreign{};

  LinkedActorFixture() {
    VS::Actors::ResetLiveActorHandles();
    VS::Battle::actors.fill(nullptr);
    RegisterActorRoster(actors, kIds);
    for (std::size_t index = 0; index < kIds.size(); ++index) {
      auto& state =
          CreateOwnedAi(VS::Actors::LiveActorIdentity(&actors[index]));
      std::memset(&state, 0xA5, sizeof(state));
      state.linked_actor = 16;
      states[index] = &state;
      foreign[index].linked_actor = 16;
      VS::Battle::Ai::actorAiStates[kIds[index]] = &foreign[index];
    }
  }
  ~LinkedActorFixture() {
    VS::Actors::ResetLiveActorHandles();
    VS::Battle::actors = saved_actors;
  }
};

struct AshleyAllianceFixture {
  decltype(VS::Battle::Ai::actorAiStates) saved_ai_states =
      VS::Battle::Ai::actorAiStates;
  VS::Battle::Ai::FrameContext frame{};
  unsigned saved_random = VS::Core::BiosRand().State();
  VS::Battle::Actor* saved_actor0 = VS::Battle::actors[0];
  VS::Battle::Actor* saved_actor1 = VS::Battle::actors[1];
  char saved_marker1 = VS::Battle::actorMarkers[1];
  VS::Battle::ActorStats stats{};
  VS::Battle::Actor actors[2]{};
  std::array<VS::Battle::Ai::ActorAiState*, 2> states = InstallStates();
  VS::Battle::Ai::ActorAiState& state = *states[1];
  VS::Battle::Ai::ActorAiState& other_state = *states[0];

  std::array<VS::Battle::Ai::ActorAiState*, 2> InstallStates() {
    VS::Actors::ResetLiveActorHandles();
    std::fill_n(VS::Battle::Ai::actorAiStates.begin(), saved_ai_states.size(),
                nullptr);
    actors[0].id = 0;
    actors[1].id = 1;
    actors[1].stats = &stats;
    VS::Battle::actors[0] = VS::Battle::actors[1] = nullptr;
    REQUIRE(VS::Actors::InstallLiveActorInstance(
                0, &actors[0], VS::Actors::ActorShape::kEquipped) !=
            VS::Actors::SpawnedActor::kNone);
    actors[0].next = VS::Actors::InstallLiveActorInstance(
        1, &actors[1], VS::Actors::ActorShape::kEquipped);
    REQUIRE(actors[0].next != VS::Actors::SpawnedActor::kNone);
    auto& ashley = CreateOwnedAi(VS::Actors::LiveActorIdentity(&actors[0]));
    auto& enemy = CreateOwnedAi(actors[0].next);
    enemy.actor_id = 1;
    return {&ashley, &enemy};
  }

  ~AshleyAllianceFixture() {
    VS::Actors::ResetLiveActorHandles();
    std::copy(saved_ai_states.begin(), saved_ai_states.end(),
              VS::Battle::Ai::actorAiStates.begin());
    VS::Core::SeedBiosRand(saved_random);
    VS::Battle::actors[0] = saved_actor0;
    VS::Battle::actors[1] = saved_actor1;
    VS::Battle::actorMarkers[1] = saved_marker1;
  }

  VS::Battle::Ai::ReactionView* Reaction() {
    return reinterpret_cast<VS::Battle::Ai::ReactionView*>(&state);
  }

  VS::Battle::Ai::SettingsView* Settings() {
    return reinterpret_cast<VS::Battle::Ai::SettingsView*>(&state);
  }

  void CheckRestored(VS::Battle::Ai::DecisionCallback callback) {
    CHECK(Reaction()->temporary_ashley_alliance == 0);
    CHECK(Reaction()->alliance_reaction_count == 0);
    CHECK(Settings()->saved_decision_callback == nullptr);
    CHECK(Settings()->decision_callback == callback);
  }

  void CheckEntered(unsigned count,
                    VS::Battle::Ai::DecisionCallback saved_callback) {
    CHECK(Reaction()->alliance_reaction_count == count);
    CHECK(Reaction()->temporary_ashley_alliance == 1);
    CHECK(Settings()->saved_decision_callback == saved_callback);
    CHECK(Settings()->decision_callback ==
          VS::Battle::Ai::UpdateLiveEngagementApproachBehavior);
    CHECK(static_cast<unsigned char>(VS::Battle::actorMarkers[1]) == 0x85);
  }

  void CheckRecovery(int settings_bit, int busy, unsigned random) {
    CHECK(state.awareness_marker == (settings_bit ? 0x71 : 6));
    CHECK(state.awareness_frames_remaining == (settings_bit ? 0x72 : 40));
    CHECK(frame.randomState == (settings_bit ? 0x2000 : 0x2002));
    CHECK(VS::Core::BiosRand().State() == random);
    CHECK(state.decision_delay ==
          (busy == 1 ? 3 : (!settings_bit && busy == 0 ? 30 : 0)));
    CHECK(actors[1].command_flags == (!settings_bit && busy == 0 ? 2 : 0x5A));
  }

  void CheckDeferredRecovery() {
    CHECK(VS::Battle::actorMarkers[1] == 0x05);
    CHECK(state.relations[0].classification == 3);
    CHECK(state.awareness_marker == 6);
    CHECK(state.awareness_frames_remaining == 0x28);
    CHECK(state.decision_delay == 1);
    CHECK(frame.randomState == 0x2002);
  }
};

std::array<unsigned, 128> AshleyAllianceRollSeeds() {
  std::array<unsigned, 128> seeds{};
  unsigned found = 0;
  for (unsigned candidate = 1; candidate < 65536 && found < seeds.size();
       ++candidate) {
    VS::Core::Rand15 random(candidate);
    const auto roll = static_cast<unsigned>(random.Next()) & 0x7F;
    if (seeds[roll] == 0) {
      seeds[roll] = candidate;
      ++found;
    }
  }
  REQUIRE(found == seeds.size());
  return seeds;
}

std::array<unsigned, 3> TwoFavorableAllianceRolls() {
  for (unsigned candidate = 1; candidate < 256; ++candidate) {
    VS::Core::Rand15 random(candidate);
    const bool first = (random.Next() & 0x7F) < 0x4C;
    const auto first_state = random.State();
    const bool second = (random.Next() & 0x7F) < 0x4C;
    if (first && second) return {candidate, first_state, random.State()};
  }
  FAIL("No seed for two favorable alliance reactions");
  return {};
}

struct AshleyActionFixture : AshleyAllianceFixture {
  ActionDefinition saved_action = VS::Battle::actionDefinitions[42];
  ActionRequestRecord request{};

  AshleyActionFixture() {
    VS::Battle::actionDefinitions[42] = {};
    state.settings_bit27 = 1;
    state.decision_delay = 1;
    state.saved_relation_options = -1;
    other_state.saved_relation_options = -1;
    Settings()->decision_callback = AshleyAllianceTestCallback;
    request.action_id = 42;
    request.primary_target.target.target_actor = 0;
    request.target_count = 1;
    request.targets[0].target.target_actor = 1;
    VS::Battle::Ai::CaptureLiveFrameActorBindings(
        frame, VS::Battle::Ai::LiveActorStateStore());
    frame.roster = VS::Battle::Ai::CaptureLiveFrameRoster(
        frame, VS::Battle::Ai::LiveActorStateStore());
  }

  ~AshleyActionFixture() { VS::Battle::actionDefinitions[42] = saved_action; }

  void Apply(std::uint16_t flags) {
    VS::Battle::actionDefinitions[42].ai_flags =
        std::bit_cast<VS::Battle::ActionAiFlags>(flags);
    VS::Battle::Ai::ApplyLiveActorActionReaction(frame, Reaction(), &request);
  }
};

static_assert(offsetof(VS::Battle::Ai::SettingsView, saved_decision_callback) ==
              offsetof(VS::Battle::Ai::ActorAiState, reserved_60_6c));
static_assert(sizeof(VS::Battle::Ai::SettingsView::saved_decision_callback) <=
              sizeof(VS::Battle::Ai::ActorAiState::reserved_60_6c));
static_assert(offsetof(VS::Battle::Ai::ReactionView, alliance_reaction_count) ==
              offsetof(VS::Battle::Ai::ActorAiState, reserved120) + 6);

auto StateBytes(const VS::Battle::Ai::ActorAiState& state) {
  std::array<std::byte, sizeof(state)> bytes{};
  std::memcpy(bytes.data(), &state, bytes.size());
  return bytes;
}

std::uint64_t ExtensionHookHits() {
  for (const auto& hit : VS::Core::UnportedSnapshot()) {
    if (hit.site == "Battle::Ai::InitializeActorAiExtensionHook") {
      return hit.count;
    }
  }
  return 0;
}
}  // namespace

TEST_CASE("AI persistence retains the missing-state sentinel for every slot",
          "[ai][lifecycle-leaves]") {
  AiLifecycleFixture fixture;
  for (int slot = 0; slot < 16; ++slot) {
    CHECK(VS::Battle::Ai::PackLiveActorAiPersistenceFlags(slot) == -1);
  }
}

TEST_CASE("AI persistence packs every original bit without mutating live state",
          "[ai][lifecycle-leaves]") {
  const int slot = GENERATE(0, 1, 15);
  const unsigned noise = GENERATE(0u, 0xC80FFF3Fu);
  OwnedLifecycleFixture fixture(slot);
  auto& state = fixture.State();
  state.actor_id = 7;
  state.on_moving_platform = 0xA5;
  for (unsigned expected = 0; expected < 8192; ++expected) {
    const std::uint32_t relation = noise | (((expected >> 1) & 3) << 6) |
                                   (((expected >> 3) & 3) << 28) |
                                   (((expected >> 6) & 127) << 20);
    std::memcpy(&state.relations[0], &relation, sizeof(relation));
    state.temporary_ashley_alliance = static_cast<std::uint8_t>(expected & 1);
    state.behavior_mode = (expected & 32) ? 0 : 0xA5;
    const auto before = StateBytes(state);
    REQUIRE(VS::Battle::Ai::PackLiveActorAiPersistenceFlags(slot) ==
            static_cast<int>(expected));
    CHECK(StateBytes(state) == before);
  }
}

TEST_CASE("AI persistence preserves the complete original delay byte",
          "[ai][lifecycle-leaves]") {
  OwnedLifecycleFixture fixture(4);
  auto& state = fixture.State();
  state.behavior_mode = 1;
  for (unsigned delay = 0; delay < 256; ++delay) {
    state.temporary_ashley_alliance = static_cast<std::uint8_t>(delay);
    CHECK(VS::Battle::Ai::PackLiveActorAiPersistenceFlags(4) ==
          static_cast<int>(delay));
  }
}

TEST_CASE(
    "The original empty AI extension hook preserves state without reporting a "
    "gap",
    "[ai][lifecycle-leaves]") {
  AiLifecycleFixture fixture;
  fixture.state.on_moving_platform = 0xA5;
  VS::Battle::Ai::actorAiStates[3] = &fixture.state;
  const auto state = StateBytes(fixture.state);
  const auto hits = ExtensionHookHits();
  VS::Battle::Ai::InitializeLiveActorAiExtensionHook();
  VS::Battle::Ai::InitializeLiveActorAiExtensionHook();
  CHECK(StateBytes(fixture.state) == state);
  CHECK(VS::Battle::Ai::actorAiStates[3] == &fixture.state);
  CHECK(ExtensionHookHits() == hits);
}

TEST_CASE("AI navigation reset clears only the original hold byte",
          "[ai][lifecycle-leaves]") {
  const bool present = GENERATE(false, true);
  for (int slot = 0; slot < 16; ++slot) {
    OwnedLifecycleFixture fixture(slot, present);
    auto& state = fixture.State();
    state.on_moving_platform = 0xA5;
    state.actor_id = 7;
    state.behavior_mode = 0x5A;
    auto expected = StateBytes(state);
    if (present) {
      expected[offsetof(VS::Battle::Ai::ActorAiState, on_moving_platform)] =
          std::byte{0};
    }
    VS::Battle::Ai::ClearLiveActorAiNavigationReset(slot);
    CHECK(StateBytes(state) == expected);
  }
}

TEST_CASE("AI hostility preserves relation bits and both original RNG streams",
          "[ai][hostility]") {
  const int target = GENERATE(0, 1, 7, 15);
  const unsigned classification = GENERATE(0u, 1u, 2u, 3u);
  const std::uint32_t noise = GENERATE(0u, 0xFFFF803Fu);
  HostilityFixture fixture;
  for (unsigned counter = 0; counter < 128; ++counter) {
    fixture.state = {};
    fixture.state.actor_id = 3;
    fixture.state.opaque18 = 0xA5;
    fixture.state.awareness_marker = 0x77;
    fixture.state.awareness_frames_remaining = 0x66;
    for (int id = 0; id < 16; ++id) {
      fixture.SetRelation(id, 0xA5C10000u | static_cast<unsigned>(id));
    }
    const auto word = noise | (classification << 6) | (counter << 8);
    fixture.SetRelation(target, word);
    fixture.actor.command_flags = 0x5A;
    auto expected = fixture.state;
    const std::uint32_t hostile = (word & 0xFFFF803Fu) | 0xC0u;
    std::memcpy(&expected.relations[target], &hostile, sizeof(hostile));
    VS::Core::SeedBiosRand(1234);
    VS::Core::Rand15 expected_random(1234);
    auto& frame = fixture.frame;
    frame.randomState = 0xFFFF8001u;
    frame.lastBudgetTick = 7;
    if (classification != 3) {
      expected_random.Next();
      expected.opaque18 = 1;
      expected.awareness_marker = 6;
      expected.awareness_frames_remaining = 40;
      expected.decision_delay = 30;
    }
    fixture.MakeHostile(target);
    REQUIRE(StateBytes(fixture.state) == StateBytes(expected));
    CHECK(VS::Core::BiosRand().State() == expected_random.State());
    CHECK(frame.randomState ==
          (classification == 3 ? 0xFFFF8001u : 0xFFFF8008u));
    CHECK(fixture.actor.command_flags == (classification == 3 ? 0x5A : 2));
  }
}

TEST_CASE(
    "AI hostility respects busy reactions and does not refresh on reentry",
    "[ai][hostility]") {
  const unsigned busy = GENERATE(0u, 1u, 2u, 3u);
  HostilityFixture fixture;
  fixture.state.decision_delay = static_cast<std::uint8_t>(busy & 1);
  fixture.state.native_pointer_18c = (busy & 2) ? &fixture.actor : nullptr;
  fixture.SetRelation(7, 0xABCD7F7Fu);
  fixture.actor.command_flags = 0x5A;
  VS::Core::SeedBiosRand(1234);
  VS::Core::Rand15 expected_random(1234);
  expected_random.Next();
  auto& frame = fixture.frame;
  frame.randomState = 5;
  frame.lastBudgetTick = 11;
  fixture.MakeHostile(7);
  fixture.CheckInitialReaction(busy);
  CHECK(VS::Core::BiosRand().State() == expected_random.State());
  CHECK(frame.randomState == 16);
  fixture.state.opaque18 = 0xA5;
  fixture.state.awareness_marker = 0x77;
  fixture.state.awareness_frames_remaining = 0x66;
  fixture.state.relations[7].counter = 127;
  auto expected = fixture.state;
  expected.relations[7].counter = 0;
  frame.lastBudgetTick = 100;
  fixture.MakeHostile(7);
  CHECK(StateBytes(fixture.state) == StateBytes(expected));
  CHECK(VS::Core::BiosRand().State() == expected_random.State());
  CHECK(frame.randomState == 16);
  CHECK(fixture.actor.command_flags == (busy == 0 ? 2 : 0x5A));
}

TEST_CASE(
    "AI Ashley alliance begins after two favorable reactions and restores "
    "behavior",
    "[ai][ashley-alliance]") {
  AshleyAllianceFixture fixture;
  auto* settings = fixture.Settings();
  settings->decision_callback = AshleyAllianceTestCallback;
  fixture.state.settings_bit25 = 0;
  fixture.state.decision_delay = 1;
  fixture.state.relations[0].classification = 1;
  VS::Battle::actorMarkers[1] = 0x05;

  const auto [seed, after_first, after_second] = TwoFavorableAllianceRolls();
  VS::Core::SeedBiosRand(seed);

  VS::Battle::Ai::TryBeginLiveAshleyAlliance(fixture.frame, fixture.Reaction(),
                                             0);
  CHECK(fixture.Reaction()->alliance_reaction_count == 1);
  CHECK(fixture.Reaction()->temporary_ashley_alliance == 0);
  CHECK(settings->decision_callback == AshleyAllianceTestCallback);
  CHECK(VS::Core::BiosRand().State() == after_first);

  VS::Battle::Ai::TryBeginLiveAshleyAlliance(fixture.frame, fixture.Reaction(),
                                             0);
  fixture.CheckEntered(2, AshleyAllianceTestCallback);
  CHECK(VS::Core::BiosRand().State() == after_second);

  auto& frame = fixture.frame;
  frame.randomState = 0x2000;
  frame.lastBudgetTick = 2;
  VS::Battle::Ai::EndLiveAshleyAlliance(fixture.frame, fixture.Reaction());

  fixture.CheckRestored(AshleyAllianceTestCallback);
  fixture.CheckDeferredRecovery();
}

TEST_CASE(
    "AI Ashley alliance failed reactions leave progress and callback unchanged",
    "[ai][ashley-alliance]") {
  AshleyAllianceFixture fixture;
  auto* settings = fixture.Settings();
  settings->decision_callback = AshleyAllianceTestCallback;
  fixture.Reaction()->alliance_reaction_count = 1;
  VS::Battle::actorMarkers[1] = 0x05;

  unsigned seed = 0;
  unsigned after_roll = 0;
  for (unsigned candidate = 1; candidate < 256; ++candidate) {
    VS::Core::SeedBiosRand(candidate);
    const bool succeeds = (VS::Core::NextBiosRand() & 0x7F) < 0x4C;
    if (!succeeds) {
      seed = candidate;
      after_roll = VS::Core::BiosRand().State();
      break;
    }
  }
  REQUIRE(seed != 0);
  VS::Core::SeedBiosRand(seed);

  VS::Battle::Ai::TryBeginLiveAshleyAlliance(fixture.frame, fixture.Reaction(),
                                             0);

  CHECK(fixture.Reaction()->alliance_reaction_count == 1);
  CHECK(fixture.Reaction()->temporary_ashley_alliance == 0);
  CHECK(settings->decision_callback == AshleyAllianceTestCallback);
  CHECK(settings->saved_decision_callback == nullptr);
  CHECK(VS::Battle::actorMarkers[1] == 0x05);
  CHECK(VS::Core::BiosRand().State() == after_roll);
}

TEST_CASE(
    "AI Ashley alliance forced entry skips BIOS RNG and handles a null saved "
    "callback",
    "[ai][ashley-alliance]") {
  AshleyAllianceFixture fixture;
  fixture.Reaction()->alliance_reaction_count = 9;
  VS::Battle::actorMarkers[1] = 0x05;

  VS::Battle::Ai::EndLiveAshleyAlliance(fixture.frame, fixture.Reaction());
  fixture.CheckRestored(nullptr);
  CHECK(VS::Battle::actorMarkers[1] == 0x05);

  fixture.state.settings_bit25 = 1;
  const unsigned random_before = VS::Core::BiosRand().State();
  VS::Battle::Ai::TryBeginLiveAshleyAlliance(fixture.frame, fixture.Reaction(),
                                             1);
  CHECK(VS::Core::BiosRand().State() == random_before);
  fixture.CheckEntered(0, nullptr);

  VS::Battle::Ai::EndLiveAshleyAlliance(fixture.frame, fixture.Reaction());
  fixture.CheckRestored(VS::Battle::Ai::UpdateLiveEngagementApproachBehavior);
  CHECK(VS::Battle::actorMarkers[1] == 0x05);
}

TEST_CASE("AI Ashley alliance compares before truncating the reaction count",
          "[ai][ashley-alliance][alliance-wrap]") {
  AshleyAllianceFixture fixture;
  const auto seeds = AshleyAllianceRollSeeds();
  VS::Core::SeedBiosRand(seeds[0]);
  fixture.Reaction()->alliance_reaction_count = 255;
  fixture.Settings()->decision_callback = AshleyAllianceTestCallback;
  VS::Battle::Ai::TryBeginLiveAshleyAlliance(fixture.frame, fixture.Reaction(),
                                             0);
  CHECK(fixture.Reaction()->alliance_reaction_count == 0);
  CHECK(fixture.Reaction()->temporary_ashley_alliance == 1);
  CHECK(fixture.Settings()->saved_decision_callback ==
        AshleyAllianceTestCallback);
  CHECK(fixture.Settings()->decision_callback ==
        VS::Battle::Ai::UpdateLiveEngagementApproachBehavior);
}

TEST_CASE("AI Ashley alliance covers every masked roll and byte counter",
          "[ai][ashley-alliance][alliance-boundaries]") {
  AshleyAllianceFixture fixture;
  const auto seeds = AshleyAllianceRollSeeds();
  for (unsigned roll = 0; roll < seeds.size(); ++roll) {
    for (unsigned counter = 0; counter < 256; ++counter) {
      fixture.state = {};
      auto* settings = fixture.Settings();
      settings->decision_callback = AshleyAllianceTestCallback;
      fixture.Reaction()->alliance_reaction_count =
          static_cast<std::uint8_t>(counter);
      fixture.state.actor_id = 1;
      VS::Battle::actorMarkers[1] = 0x05;
      VS::Core::SeedBiosRand(seeds[roll]);
      VS::Core::Rand15 expected_random(seeds[roll]);
      REQUIRE((expected_random.Next() & 0x7F) == static_cast<int>(roll));
      VS::Battle::Ai::TryBeginLiveAshleyAlliance(fixture.frame,
                                                 fixture.Reaction(), 0);
      const bool favorable = roll < 0x4C;
      const bool entered = favorable && counter + 1 >= 2;
      CHECK(fixture.Reaction()->alliance_reaction_count ==
            static_cast<std::uint8_t>(counter + (favorable ? 1 : 0)));
      CHECK(fixture.Reaction()->temporary_ashley_alliance == entered);
      CHECK(settings->decision_callback ==
            (entered ? VS::Battle::Ai::UpdateLiveEngagementApproachBehavior
                     : AshleyAllianceTestCallback));
      CHECK(settings->saved_decision_callback ==
            (entered ? AshleyAllianceTestCallback : nullptr));
      CHECK(static_cast<unsigned char>(VS::Battle::actorMarkers[1]) ==
            (entered ? 0x85 : 0x05));
      CHECK(VS::Core::BiosRand().State() == expected_random.State());
    }
  }
}

TEST_CASE(
    "AI Ashley alliance follows actual helpful and harmful action reactions",
    "[ai][ashley-alliance][alliance-action]") {
  AshleyActionFixture fixture;
  const auto seeds = AshleyAllianceRollSeeds();
  fixture.state.relations[0].classification = 1;
  for (int reaction = 0; reaction < 2; ++reaction) {
    VS::Core::SeedBiosRand(seeds[0]);
    fixture.Apply(1u << 14);
  }
  REQUIRE(fixture.Reaction()->temporary_ashley_alliance == 1);
  CHECK(fixture.Settings()->saved_decision_callback ==
        AshleyAllianceTestCallback);
  CHECK(fixture.state.relations[0].timer == 28);
  fixture.Apply(1u << 15);
  CHECK(fixture.Reaction()->temporary_ashley_alliance == 0);
  CHECK(fixture.Reaction()->alliance_reaction_count == 0);
  CHECK(fixture.Settings()->decision_callback == AshleyAllianceTestCallback);
  CHECK(fixture.state.relations[0].classification == 3);
  CHECK(fixture.state.awareness_marker == 6);
}

TEST_CASE("AI saved relations force Ashley alliance without consuming BIOS RNG",
          "[ai][ashley-alliance][alliance-persistence]") {
  AshleyActionFixture fixture;
  fixture.frame.roster = VS::Battle::Ai::CaptureLiveFrameRoster(
      fixture.frame, VS::Battle::Ai::LiveActorStateStore());
  const auto random = VS::Core::BiosRand().State();
  for (int cycle = 0; cycle < 2; ++cycle) {
    fixture.state.saved_relation_options = 0x1235;
    VS::Battle::Ai::ApplyLiveSavedActorAiRelations(fixture.frame);
    REQUIRE(fixture.Reaction()->temporary_ashley_alliance == 1);
    CHECK(fixture.Reaction()->alliance_reaction_count == 0);
    CHECK(fixture.Settings()->saved_decision_callback ==
          AshleyAllianceTestCallback);
    CHECK(fixture.state.relations[0].classification == ((0x1235 >> 1) & 3));
    CHECK(fixture.state.relations[0].classification_timer ==
          ((0x1235 >> 6) & 127));
    CHECK(VS::Core::BiosRand().State() == random);
    VS::Battle::Ai::EndLiveAshleyAlliance(fixture.frame, fixture.Reaction());
    CHECK(fixture.Settings()->decision_callback == AshleyAllianceTestCallback);
  }
}

TEST_CASE("AI harm settles the owned peer grievance, not a foreign alias",
          "[ai][relations][ai-owned-relations][issue-540]") {
  AshleyActionFixture fixture;
  fixture.state.settings_bit27 = 0;
  fixture.state.relations[0].classification = 1;
  auto& held =
      reinterpret_cast<VS::Battle::Ai::ReactionView*>(&fixture.other_state)
          ->relations[1]
          .reaction_bits;
  held.classification = 3;
  held.previous_classification = 2;
  held.counter = 7;
  VS::Battle::Ai::ActorAiState foreign{};
  foreign.relations[1].classification_timer = 11;
  VS::Battle::Ai::actorAiStates[0] = &foreign;
  const auto before = StateBytes(foreign);
  fixture.Apply(1u << 15);
  CHECK(held.counter == 0);
  CHECK(held.classification == 2);
  CHECK(fixture.state.relations[0].timer == 28);
  CHECK(StateBytes(foreign) == before);
}

TEST_CASE("AI action notification clears the owned actor grace period",
          "[ai][relations][ai-owned-relations][issue-540]") {
  AshleyActionFixture fixture;
  fixture.other_state.reengagement_grace_frames = 25;
  fixture.state.reengagement_grace_frames = 17;
  VS::Battle::Ai::ActorAiState foreign{};
  foreign.reengagement_grace_frames = 31;
  VS::Battle::Ai::actorAiStates[0] = &foreign;
  VS::Battle::Ai::NotifyLiveActionRelationshipChanges(&fixture.request);
  CHECK(fixture.other_state.reengagement_grace_frames == 0);
  CHECK(fixture.state.reengagement_grace_frames == 17);
  CHECK(foreign.reengagement_grace_frames == 31);
}

TEST_CASE("Inactive Ashley alliance exit only resets the favorable counter",
          "[ai][ashley-alliance][alliance-inactive]") {
  AshleyAllianceFixture fixture;
  fixture.Settings()->decision_callback = AshleyAllianceTestCallback;
  fixture.Settings()->saved_decision_callback =
      VS::Battle::Ai::UpdateLiveEngagementApproachBehavior;
  VS::Battle::actorMarkers[1] = static_cast<char>(0xA5);
  const auto random = VS::Core::BiosRand().State();
  const auto frame_random = fixture.frame.randomState;
  for (unsigned count = 0; count < 256; ++count) {
    fixture.Reaction()->alliance_reaction_count =
        static_cast<std::uint8_t>(count);
    auto expected = fixture.state;
    reinterpret_cast<VS::Battle::Ai::ReactionView*>(&expected)
        ->alliance_reaction_count = 0;
    VS::Battle::Ai::EndLiveAshleyAlliance(fixture.frame, fixture.Reaction());
    CHECK(StateBytes(fixture.state) == StateBytes(expected));
    CHECK(static_cast<unsigned char>(VS::Battle::actorMarkers[1]) == 0xA5);
    CHECK(VS::Core::BiosRand().State() == random);
    CHECK(fixture.frame.randomState == frame_random);
  }
}

TEST_CASE("Ashley alliance recovery preserves callback and native busy gates",
          "[ai][ashley-alliance][alliance-recovery]") {
  const auto settings_bit = GENERATE(0, 1);
  const auto busy = GENERATE(0, 1, 2);
  const bool saved_callback = GENERATE(false, true);
  AshleyAllianceFixture fixture;
  auto* settings = fixture.Settings();
  settings->decision_callback =
      VS::Battle::Ai::UpdateLiveEngagementApproachBehavior;
  settings->saved_decision_callback =
      saved_callback ? AshleyAllianceTestCallback : nullptr;
  fixture.state.settings_bit25 = static_cast<std::uint8_t>(settings_bit);
  fixture.state.decision_delay = busy == 1 ? 3 : 0;
  fixture.state.native_pointer_18c = busy == 2 ? &fixture : nullptr;
  fixture.state.awareness_marker = 0x71;
  fixture.state.awareness_frames_remaining = 0x72;
  fixture.Reaction()->temporary_ashley_alliance = 1;
  fixture.Reaction()->alliance_reaction_count = 9;
  VS::Battle::actorMarkers[1] = static_cast<char>(0xA5);
  fixture.actors[1].command_flags = 0x5A;
  const auto random = VS::Core::BiosRand().State();
  auto& frame = fixture.frame;
  frame.randomState = 0x2000;
  frame.lastBudgetTick = 2;
  VS::Battle::Ai::EndLiveAshleyAlliance(fixture.frame, fixture.Reaction());
  fixture.CheckRestored(
      saved_callback ? AshleyAllianceTestCallback
                     : VS::Battle::Ai::UpdateLiveEngagementApproachBehavior);
  CHECK(static_cast<unsigned char>(VS::Battle::actorMarkers[1]) == 0x25);
  CHECK(fixture.state.relations[0].classification == 3);
  fixture.CheckRecovery(settings_bit, busy, random);
}

TEST_CASE("AI linked actors resolve through the live battle actor list",
          "[ai][relations][linked-actors][ai-owned-relations][issue-540]") {
  LinkedActorFixture fixture;
  auto& actors = fixture.actors;
  auto& states = fixture.states;
  const auto& foreign = fixture.foreign;
  // Ashley heads the list: it shares group 3 and is never examined or matched.
  actors[0].ai_group = 3;
  actors[0].ai_linked_group = 3;
  actors[1].ai_group = 3;
  actors[1].ai_linked_group = 4;
  actors[2].ai_group = 4;
  actors[2].ai_linked_group = 3;
  actors[3].ai_group = 4;
  actors[3].ai_linked_group = 4;
  actors[3].reserved30_bit4 = 0x1F;
  states[3]->linked_actor = 7;
  std::array<VS::Battle::Ai::ActorAiState, LinkedActorFixture::kIds.size()>
      expected{};
  for (std::size_t index = 0; index < states.size(); ++index) {
    expected[index] = *states[index];
  }
  const auto expected_foreign = foreign;
  expected[1].linked_actor = 5;
  expected[2].linked_actor = 2;
  VS::Battle::actors[0] = actors.data();
  VS::Battle::Ai::ResolveLiveAiLinkedActors();
  for (std::size_t index = 0; index < states.size(); ++index) {
    CHECK(StateBytes(*states[index]) == StateBytes(expected[index]));
    CHECK(StateBytes(foreign[index]) == StateBytes(expected_foreign[index]));
  }
  CHECK(states[0]->linked_actor == 16);
  CHECK(states[1]->linked_actor == 5);
  CHECK(states[2]->linked_actor == 2);
  CHECK(states[3]->linked_actor == 7);
}

TEST_CASE("AI saved settings flags apply through the actor-state creation view",
          "[ai][actor-settings][saved-settings]") {
  // The creation view's saved pair starts at the actor's group word, so its
  // second word is the room spawn's saved flags. Only that word's low half is
  // read and only the settings word is written.
  const auto bytes = [](const VS::Battle::Actor& actor) {
    std::array<std::byte, sizeof(VS::Battle::Actor)> image{};
    std::memcpy(image.data(), &actor, image.size());
    return image;
  };
  VS::Battle::Actor actor{};
  std::memset(&actor, 0xA5, sizeof(actor));
  actor.spawn_ai_settings = static_cast<int>(0xBEEF0ACFu);
  actor.ai_settings = 0x12345678;
  const auto before = bytes(actor);
  auto* view = reinterpret_cast<VS::Battle::Ai::AiActorView*>(&actor);
  REQUIRE((view->saved_ai_settings_flags & 1u) != 0);
  int packed = view->ai_settings;
  VS::Battle::Ai::ApplyLiveSavedAiSettingsFlags(
      &packed, reinterpret_cast<const VS::Battle::Ai::SavedSettingsPair*>(
                   &view->saved_ai_settings));
  CHECK(std::bit_cast<std::uint32_t>(packed) == 0xACF45678u);
  CHECK(bytes(actor) == before);
}

namespace {
// Ashley heads the list with the state under test; actors 2 and 5 follow in
// linked groups so the trailing link resolution has work to do.
struct ActorSettingsFixture {
  AiLifecycleFixture table;
  decltype(VS::Battle::actors) saved_actors = VS::Battle::actors;
  VS::test_support::ScopedRoomAiTables room_tables{std::nullopt};
  std::array<VS::Battle::Actor, 3> actors{};
  std::array<VS::Battle::Ai::ActorAiState*, 3> states{};

  ActorSettingsFixture() {
    VS::Actors::ResetLiveActorHandles();
    VS::Battle::actors.fill(nullptr);
    constexpr std::array<int, 3> kIds{0, 2, 5};
    RegisterActorRoster(actors, kIds);
    for (std::size_t index = 0; index < states.size(); ++index) {
      states[index] =
          &CreateOwnedAi(VS::Actors::LiveActorIdentity(&actors[index]));
      states[index]->actor_id = kIds[index];
    }
    actors[1].ai_group = 3;
    actors[1].ai_linked_group = 4;
    actors[2].ai_group = 4;
    actors[2].ai_linked_group = 3;
    State(1).linked_actor = 16;
    State(2).linked_actor = 16;
    VS::Battle::actors[0] = actors.data();
  }

  ~ActorSettingsFixture() {
    VS::Actors::ResetLiveActorHandles();
    VS::Battle::actors = saved_actors;
  }

  VS::Battle::Ai::ActorAiState& State(std::size_t index) const {
    auto* state = states.at(index);
    if (state == nullptr) throw std::logic_error("Missing actor settings AI");
    return *state;
  }

  // A room with AI navigation whose room waypoint 5 is the tile or empty.
  static void UseRoomWaypoint(std::optional<VS::Content::RoomTile> waypoint) {
    VS::Content::RoomAiNavigation ai;
    ai.room_waypoints.resize(6);
    ai.room_waypoints[5] = waypoint;
    auto tables = VS::Battle::Ai::BuildRoomAiTables(ai);
    if (!tables) FAIL(tables.error());
    VS::Battle::Ai::LiveRoomAiTables() = std::move(*tables);
  }

  // Ashley's spawn words and a patterned state viewed through the settings
  // view, with the given behaviour index and movement flags.
  VS::Battle::Ai::SettingsView& PrepareLeader(unsigned behaviour,
                                              std::uint16_t movement_flags) {
    VS::Battle::Actor& actor = actors[0];
    actor.sub_type = 0xAB;
    // Spawn group: AI group 0xF, behaviour bits 4-8, linked group 0x1F,
    // patrol row 2, wander radius 0x2A and wander tile (0x15, 0x1B).
    actor.ai_group = 0xF;
    actor.reserved30_bit4 = behaviour;
    actor.ai_linked_group = 0x1F;
    actor.reserved31_bit6 = 2u | (0x2Au << 2) | (0x15u << 8) | (0x1Bu << 13);
    // Spawn flags: mode bits 12-13 both set and patrol rate bit 14.
    actor.spawn_ai_settings = 0x7FFF;
    VS::Battle::Ai::ActorAiState& state = State(0);
    std::memset(&state, 0xA5, sizeof(state));
    state.actor_id = 0;
    state.linked_actor = 7;
    auto& view = reinterpret_cast<VS::Battle::Ai::SettingsView&>(state);
    view.actor = reinterpret_cast<VS::Battle::Ai::SettingsActorView*>(&actor);
    view.collision_radius = 129;
    view.movement_flags = movement_flags;
    return view;
  }

  // Every multi-bit field nonzero and neighbouring single-bit flags differ.
  static constexpr std::uint32_t kLeaderSettings =
      3u | (2u << 2) | (5u << 4) | (1u << 7) | (3u << 8) | (2u << 10) |
      (1u << 12) | (1u << 14) | (1u << 16) | (6u << 18) | (2u << 21) |
      (1u << 23) | (1u << 25) | (1u << 27) | (1u << 28) | (3u << 30);
};

// The state ApplyLiveActorAiSettings leaves from the fixture leader's
// settings and spawn words.
void ExpectLiveSettings(VS::Battle::Ai::ActorAiState& expected, int waypoints,
                        std::uint16_t movement_flags, unsigned behaviour) {
  auto& want = reinterpret_cast<VS::Battle::Ai::SettingsView&>(expected);
  const unsigned far = VS::Battle::Ai::kPerceptionRangesSquared[6];
  want.far_distance_squared = far;
  want.near_distance_squared = far > 0x23FFFF ? 0x240000 : far;
  want.angle = VS::Battle::Ai::viewAngles[1][0];
  want.view_cosine = VS::Core::Math::Cosine((want.angle / 2) * 4096 / 360);
  want.settings_bit15 = 0;
  want.settings_bit14 = 1;
  want.settings_bit13 = 0;
  want.action_movement_mask = waypoints == 2 ? 1 : 0;
  want.opaque_b2 = 3;
  want.opaque_b0 = VS::Battle::Ai::stepHeights[3][0];
  want.facing_delay = static_cast<std::uint16_t>(
      (32 * VS::Battle::Ai::facingDelayScales[2]) >> 4);
  want.settings_constant23 = 1;
  want.settings_byte3_bit0 = 0;
  want.settings_bit23 = 1;
  want.settings_bits21 = 2;
  want.settings_bits28 = 1;
  want.settings_bits30 = 3;
  want.settings_bit26 = 0;
  want.move_period = VS::Battle::Ai::kWanderTimingPresets[5].move_period;
  want.rest_period = VS::Battle::Ai::kWanderTimingPresets[5].rest_period;
  want.wander_rate = VS::Battle::Ai::kWanderTimingPresets[5].rate;
  want.settings_bit27 = 1;
  want.settings_bit25 = 1;
  if ((movement_flags & 0xC0) == 0) {
    want.settings_bits30_value = VS::Battle::Ai::kTerrainRejectMasks[3];
  }
  want.settings_byte0_bit7 = 1;
  want.allow_fallback_action = 1;
  want.settings_mode_low = 1;
  want.opaque102 = VS::Battle::Ai::kPatrolRates[1];
  want.opaque101 = 2;
  want.opaque_c8 = 0x2A;
  want.opaque_cc = 0x15;
  want.opaque_ce = 0x1B;
  want.decision_callback =
      behaviour < 9 ? VS::Battle::Ai::decisionCallbacks[behaviour] : nullptr;
  want.linked_actor = 16;
  // Ashley's action metadata only sets her action cost threshold.
  expected.max_spell_cost = 1;
}
}  // namespace

TEST_CASE("AI settings apply every decoded field through the live view",
          "[ai][actor-settings][settings-live]") {
  // 0: no room AI navigation; 1: empty waypoint; 2: active waypoint.
  const int waypoints = GENERATE(0, 1, 2);
  const std::uint16_t movement_flags = GENERATE(0x0000, 0x0040, 0xFF3F);
  const unsigned behaviour = GENERATE(0u, 4u, 8u, 9u, 31u);
  ActorSettingsFixture fixture;
  if (waypoints != 0) {
    ActorSettingsFixture::UseRoomWaypoint(
        waypoints == 2 ? std::optional(VS::Content::RoomTile{.x = 1, .z = 0})
                       : std::nullopt);
  }
  VS::Battle::Ai::SettingsView& view =
      fixture.PrepareLeader(behaviour, movement_flags);
  const VS::Battle::Ai::ActorAiState& state = fixture.State(0);
  VS::Battle::Ai::ActorAiState expected;
  std::memcpy(&expected, &state, sizeof(state));
  ExpectLiveSettings(expected, waypoints, movement_flags, behaviour);
  const auto& want =
      reinterpret_cast<const VS::Battle::Ai::SettingsView&>(expected);
  VS::Battle::Ai::SettingsWord word{};
  word.word = ActorSettingsFixture::kLeaderSettings;

  VS::Battle::Ai::ApplyLiveActorAiSettings(&view, &word);
  CHECK(state.linked_actor == 16);
  CHECK(view.decision_callback == want.decision_callback);
  CHECK(view.settings_bits30_value == want.settings_bits30_value);
  CHECK(view.action_movement_mask == want.action_movement_mask);
  CHECK(StateBytes(state) == StateBytes(expected));
  CHECK(fixture.State(1).linked_actor == 5);
  CHECK(fixture.State(2).linked_actor == 2);
}

TEST_CASE("AI settings retain their original module address",
          "[ai][actor-settings][settings-live]") {
  const auto symbols = VS::Content::ModuleSymbols();
  CHECK(
      VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                        0x800E5A9C) ==
      reinterpret_cast<const void*>(&VS::Battle::Ai::ApplyLiveActorAiSettings));
}
