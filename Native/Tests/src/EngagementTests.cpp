#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <stdexcept>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Actors/ActorRecord.hpp"
#include "Actors/ActorSpawningLive.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/ActorState.hpp"
#include "Battle/Ai/ActorStateStore.hpp"
#include "Battle/Ai/AiViews.hpp"
#include "Battle/Ai/DecisionPrimitivesLive.hpp"
#include "Battle/Ai/EngagementLive.hpp"
#include "Battle/Ai/FrameUpdateLive.hpp"
#include "Battle/Ai/Perception.hpp"
#include "Battle/Ai/PlanningPrimitives.hpp"
#include "Battle/Damage.hpp"
#include "Battle/Feedback.hpp"
#include "Legacy/Psx.hpp"
#include "TestSupport/RoomInstances.hpp"

namespace {
VS::Battle::Ai::FrameRoomInputs& RoomInputs(
    VS::Battle::Ai::FrameContext& frame) {
  if (!frame.room.has_value()) {
    throw std::logic_error("Missing engagement room inputs");
  }
  return *frame.room;
}

VS::Battle::Ai::FrameEngagedListInputs& EngagedListInputs(
    VS::Battle::Ai::FrameContext& frame) {
  if (!frame.engaged_list.has_value()) {
    throw std::logic_error("Missing engagement list inputs");
  }
  return *frame.engaged_list;
}

int EngagedActorId(const VS::Battle::Ai::FrameEngagedActorLink& link) {
  if (link.kind != VS::Battle::Ai::FrameEngagedActorLink::Kind::kActor) {
    throw std::logic_error("Missing engagement actor ID");
  }
  return link.actor_id;
}

struct EngagementFixture {
  decltype(VS::Battle::actors) saved_actors = VS::Battle::actors;
  decltype(VS::Battle::Ai::actorAiStates) saved_states =
      VS::Battle::Ai::actorAiStates;
  decltype(VS::Battle::actorMarkers) saved_markers = VS::Battle::actorMarkers;
  int saved_busy = VS::Battle::Ai::candidateEngagedThisUpdate;
  VS::test_support::ScopedRoomAiState room_owner;
  VS::Battle::Ai::RoomAiState& room = room_owner.State();
  std::array<VS::Battle::Actor, 3> actors{};
  std::array<VS::Battle::Ai::ActorAiState*, 3> states{};

  EngagementFixture() {
    VS::Actors::ResetLiveActorHandles();
    VS::Battle::Ai::candidateEngagedThisUpdate = 0;
    room.engagement_limit = 1;
    VS::Battle::Ai::StoreEngagedMask(room, 0);
    room.engaged_count = 0;
    std::fill_n(VS::Battle::actors.begin(), saved_actors.size(), nullptr);
    std::fill_n(VS::Battle::Ai::actorAiStates.begin(), saved_states.size(),
                nullptr);
    const std::array<int, 3> ids{0, 2, 5};
    for (std::size_t index = 0; index < actors.size(); ++index) {
      actors[index].id = ids[index];
      const auto identity = VS::Actors::InstallLiveActorInstance(
          ids[index], &actors[index], VS::Actors::ActorShape::kEquipped);
      REQUIRE(identity != VS::Actors::SpawnedActor::kNone);
      const auto created =
          VS::Battle::Ai::LiveActorStateStore().Create(identity);
      if (!created) throw std::runtime_error(created.error());
      states[index] = *created;
      auto& state = State(index);
      state.actor_id = ids[index];
      state.actor =
          reinterpret_cast<VS::Battle::Ai::EngagementData*>(&actors[index]);
      state.engagement_request = 7;
      VS::Battle::Ai::actorAiStates[ids[index]] = &state;
      REQUIRE(VS::Actors::BindLiveActorAiState(identity, &state));
    }
    for (std::size_t index = 1; index < actors.size(); ++index) {
      actors[index - 1].next = VS::Actors::LiveActorIdentity(&actors[index]);
    }
    std::fill_n(VS::Battle::actorMarkers.begin(), saved_markers.size(),
                std::bit_cast<char>(uint8_t{0x80}));
  }

  ~EngagementFixture() {
    VS::Actors::ResetLiveActorHandles();
    VS::Battle::Ai::candidateEngagedThisUpdate = saved_busy;
    std::copy(saved_actors.begin(), saved_actors.end(),
              VS::Battle::actors.begin());
    std::copy(saved_states.begin(), saved_states.end(),
              VS::Battle::Ai::actorAiStates.begin());
    std::copy(saved_markers.begin(), saved_markers.end(),
              VS::Battle::actorMarkers.begin());
  }

  uint16_t Mask() const {
    uint16_t result = 0;
    std::memcpy(&result, room.engaged_mask_bytes.data(), sizeof(result));
    return result;
  }

  VS::Battle::Ai::ActorAiState& State(std::size_t index) const {
    auto* state = states.at(index);
    if (state == nullptr) throw std::logic_error("Missing engagement AI");
    return *state;
  }

  void CheckSingleMember(std::size_t index) const {
    CHECK(room.engaged_count == 1);
    CHECK(Mask() == (1u << State(index).actor_id));
    CHECK(room.engaged_head == &State(index));
    CHECK(room.engaged_cursor == &State(index));
  }

  void CheckListSingleMember(std::size_t index) const {
    CHECK(room.engaged_head == &State(index));
    CHECK(room.engaged_cursor == &State(index));
  }

  void CheckPair() const {
    CHECK(room.engaged_count == 2);
    CHECK(Mask() == 0x24);
    CHECK(room.engaged_head == &State(2));
    CHECK(State(2).next_engaged == &State(1));
    CHECK(room.engaged_cursor == &State(1));
  }

  void CheckEmpty() const {
    CHECK(room.engaged_count == 0);
    CHECK(Mask() == 0);
    CHECK(room.engaged_head == nullptr);
    CHECK(room.engaged_cursor == nullptr);
  }

  VS::Battle::Ai::FrameContext CaptureFrame() {
    VS::Battle::Ai::FrameContext frame;
    VS::Battle::Ai::CaptureFrameRoomBinding(
        frame, VS::Battle::Ai::BattleRoomAiRuntime());
    VS::Battle::Ai::CaptureLiveFrameActorBindings(
        frame, VS::Battle::Ai::LiveActorStateStore());
    frame.roster = VS::Battle::Ai::CaptureLiveFrameRoster(
        frame, VS::Battle::Ai::LiveActorStateStore());
    if (!frame.roster) throw std::logic_error(frame.roster.error());
    VS::Battle::Ai::CaptureLiveEngagedListInputs(frame);
    return frame;
  }
};

void CheckFrameUnlinkResult(EngagementFixture& fixture,
                            VS::Battle::Ai::FrameContext& frame) {
  fixture.CheckListSingleMember(1);
  CHECK(fixture.room.engaged_count == 2);
  CHECK(fixture.State(2).next_engaged == &fixture.State(1));
  CHECK(EngagedActorId(EngagedListInputs(frame).head) == 2);
  CHECK(EngagedActorId(EngagedListInputs(frame).tail) == 2);
  CHECK(fixture.State(2).engagement_phase == 0);
  CHECK((fixture.actors[2].command_flags & 0x0Cu) == 0x08u);
}
}  // namespace

TEST_CASE("AI engagement becomes ready at exactly thirty-two buildup frames",
          "[ai][engagement]") {
  const uint16_t timer = GENERATE(0, 1, 31, 32, 33, 65535);
  VS::Battle::Ai::ActorAiState state{};
  state.engagement_frames = timer;
  CHECK(VS::Battle::Ai::IsLiveEngagementReady(&state) == (timer >= 32));
}

TEST_CASE(
    "AI joining owns membership, list links and repeat-request bookkeeping",
    "[ai][engagement]") {
  EngagementFixture fixture;
  CHECK(VS::Battle::Ai::TryEngageLiveActor(&fixture.State(1)));
  CHECK(fixture.State(1).engagement_frames == 1);
  CHECK(fixture.State(1).engagement_request == 0);
  fixture.CheckSingleMember(1);
  CHECK(VS::Battle::Ai::TryEngageLiveActor(&fixture.State(2)));
  fixture.CheckPair();
  CHECK(VS::Battle::Ai::TryEngageLiveActor(&fixture.State(2)));
  fixture.CheckPair();
  CHECK_FALSE(VS::Battle::Ai::TryEngageLiveActor(&fixture.State(0)));
  fixture.CheckPair();
}

TEST_CASE(
    "AI engagement rejects scheduling and cooldown blocks without mutation",
    "[ai][engagement]") {
  const auto blocked = GENERATE(0, 1, 2);
  EngagementFixture fixture;
  if (blocked == 0) fixture.State(1).engagement_cooldown_frames = 1;
  if (blocked == 1) VS::Battle::Ai::candidateEngagedThisUpdate = 1;
  if (blocked == 2) {
    fixture.room.engagement_limit = 0;
    REQUIRE(VS::Battle::Ai::TryEngageLiveActor(&fixture.State(2)));
  }
  const auto count = fixture.room.engaged_count;
  const auto mask = fixture.Mask();
  CHECK_FALSE(VS::Battle::Ai::TryEngageLiveActor(&fixture.State(1)));
  CHECK(fixture.State(1).engagement_frames == 0);
  CHECK(fixture.State(1).engagement_request == 7);
  CHECK(fixture.room.engaged_count == count);
  CHECK(fixture.Mask() == mask);
}

TEST_CASE("AI engagement consumes its frame's busy-candidate input",
          "[ai][engagement][query-context][issue-57]") {
  EngagementFixture fixture;
  VS::Battle::Ai::FrameContext frame;
  VS::Battle::Ai::CaptureFrameRoomBinding(
      frame, VS::Battle::Ai::BattleRoomAiRuntime());
  frame.candidate_engaged_this_update = 1;
  VS::Battle::Ai::candidateEngagedThisUpdate = 0;
  CHECK_FALSE(VS::Battle::Ai::TryEngageLiveActor(frame, &fixture.State(1)));
  fixture.CheckEmpty();
}

TEST_CASE("AI frame engagement owns stable linked-list IDs across joins",
          "[ai][engagement][query-context][issue-57]") {
  EngagementFixture fixture;
  fixture.room.engagement_limit = 2;
  auto frame = fixture.CaptureFrame();
  CHECK(EngagedListInputs(frame).head.kind ==
        VS::Battle::Ai::FrameEngagedActorLink::Kind::kNull);
  CHECK(VS::Battle::Ai::TryEngageLiveActor(frame, &fixture.State(1)));
  CHECK(EngagedListInputs(frame).head.kind ==
        VS::Battle::Ai::FrameEngagedActorLink::Kind::kActor);
  CHECK(EngagedActorId(EngagedListInputs(frame).head) == 2);
  CHECK(EngagedActorId(EngagedListInputs(frame).tail) == 2);
  CHECK(VS::Battle::Ai::TryEngageLiveActor(frame, &fixture.State(2)));
  CHECK(EngagedActorId(EngagedListInputs(frame).head) == 5);
  CHECK(EngagedActorId(EngagedListInputs(frame).tail) == 2);
  fixture.CheckPair();
}

TEST_CASE("AI frame unlink resolves engaged links through captured actor IDs",
          "[ai][engagement][query-context][issue-57]") {
  EngagementFixture fixture;
  REQUIRE(VS::Battle::Ai::TryEngageLiveActor(&fixture.State(1)));
  REQUIRE(VS::Battle::Ai::TryEngageLiveActor(&fixture.State(2)));
  auto frame = fixture.CaptureFrame();
  CHECK(EngagedActorId(EngagedListInputs(frame).head) == 5);
  CHECK(EngagedActorId(EngagedListInputs(frame).tail) == 2);

  VS::Battle::Ai::UnlinkLiveEngagedActorInFrame(frame, &fixture.State(2));
  CheckFrameUnlinkResult(fixture, frame);
}

TEST_CASE("AI frame disengagement poses a member unlinked from the room list",
          "[ai][engagement][query-context][issue-553]") {
  EngagementFixture fixture;
  fixture.room.engagement_limit = 2;
  REQUIRE(VS::Battle::Ai::TryEngageLiveActor(&fixture.State(1)));
  REQUIRE(VS::Battle::Ai::TryEngageLiveActor(&fixture.State(2)));
  fixture.actors[1].next = VS::Actors::SpawnedActor::kNone;
  auto frame = fixture.CaptureFrame();
  REQUIRE(frame.RosterInputs().order.count == 2);

  VS::Battle::Ai::DisengageLiveActorInFrame(frame, &fixture.State(2));

  fixture.CheckSingleMember(1);
  CHECK(fixture.State(2).engagement_phase == 0);
  CHECK((fixture.actors[2].command_flags & 0x0Cu) == 0x08u);
  CHECK(frame.RosterInputs().command_flags[5] == 0);
}

TEST_CASE("AI frame engagement animation uses captured actor bindings",
          "[ai][engagement][query-context][issue-57]") {
  EngagementFixture fixture;
  REQUIRE(VS::Battle::Ai::TryEngageLiveActor(&fixture.State(1)));
  auto frame = fixture.CaptureFrame();

  VS::Battle::Ai::AnimateLiveEngagementPhaseInFrame(frame);

  CHECK(fixture.State(1).engagement_phase == 1);
  CHECK(fixture.State(1).engagement_phase_step == 1);
  CHECK((fixture.actors[1].command_flags & 0x0Cu) == 0x04u);
}

TEST_CASE("AI engagement reads and updates its captured room roster",
          "[ai][engagement][query-context][issue-57]") {
  EngagementFixture fixture;
  auto frame = fixture.CaptureFrame();
  fixture.room.engagement_limit = 0;
  REQUIRE(VS::Battle::Ai::TryEngageLiveActor(frame, &fixture.State(1)));
  CHECK(RoomInputs(frame).engagement.limit == 1);
  CHECK(RoomInputs(frame).engagement.engaged_count == 1);
  CHECK(RoomInputs(frame).engagement.engaged_mask ==
        (1u << fixture.State(1).actor_id));
  fixture.room.engaged_count = 0;
  VS::Battle::Ai::StoreEngagedMask(fixture.room, 0);
  VS::Battle::Ai::DisengageLiveActorInFrame(frame, &fixture.State(1));
  CHECK(fixture.room.engaged_count == 0);
  CHECK(fixture.Mask() == 0);
  CHECK(RoomInputs(frame).engagement.engaged_count == 0);
  CHECK(RoomInputs(frame).engagement.engaged_mask == 0);
}

TEST_CASE("AI engagement does not publish an unchanged captured roster",
          "[ai][engagement][query-context][issue-57]") {
  EngagementFixture fixture;
  VS::Battle::Ai::FrameContext frame;
  VS::Battle::Ai::CaptureFrameRoomBinding(
      frame, VS::Battle::Ai::BattleRoomAiRuntime());
  frame.candidate_engaged_this_update = 1;
  fixture.room.engaged_count = 1;
  VS::Battle::Ai::StoreEngagedMask(
      fixture.room,
      static_cast<std::uint16_t>(1u << fixture.State(1).actor_id));
  CHECK_FALSE(VS::Battle::Ai::TryEngageLiveActor(frame, &fixture.State(1)));
  CHECK(fixture.room.engaged_count == 1);
  CHECK(fixture.Mask() == (1u << fixture.State(1).actor_id));
}

TEST_CASE("AI approach eligibility consumes captured engagement counters",
          "[ai][engagement][query-context][issue-57]") {
  EngagementFixture fixture;
  VS::Battle::Ai::FrameContext frame;
  VS::Battle::Ai::CaptureFrameRoomBinding(
      frame, VS::Battle::Ai::BattleRoomAiRuntime());
  VS::Battle::Ai::ActionCandidateRecord candidate{};
  candidate.target_id = 1;
  fixture.State(1).relations[1].active = 1;
  fixture.room.approach_moves = 2;
  CHECK(VS::Battle::Ai::CanApproachLiveEngagedTarget(frame, &fixture.State(1),
                                                     &candidate));
  VS::Battle::Ai::CountLiveEngagementApproachMove(frame);
  CHECK(fixture.room.approach_moves == 1);
  CHECK(RoomInputs(frame).engagement.approach_moves == 1);
}

TEST_CASE(
    "AI recent-leave state rejoins at ready threshold without a fresh warmup",
    "[ai][engagement]") {
  EngagementFixture fixture;
  fixture.State(1).reengagement_grace_frames = 1;
  CHECK(VS::Battle::Ai::TryEngageLiveActor(&fixture.State(1)));
  CHECK(fixture.State(1).engagement_frames == 32);
  CHECK(VS::Battle::Ai::IsLiveEngagementReady(&fixture.State(1)));
}

TEST_CASE("AI existing buildup consumer advances a real join to readiness",
          "[ai][engagement]") {
  EngagementFixture fixture;
  REQUIRE(VS::Battle::Ai::TryEngageLiveActor(&fixture.State(1)));
  for (int tick = 0; tick < 30; ++tick) {
    VS::Battle::Ai::UpdateLiveEngagementBuildup(&fixture.State(1));
  }
  CHECK(fixture.State(1).engagement_frames == 31);
  CHECK_FALSE(VS::Battle::Ai::IsLiveEngagementReady(&fixture.State(1)));
  VS::Battle::Ai::UpdateLiveEngagementBuildup(&fixture.State(1));
  CHECK(VS::Battle::Ai::IsLiveEngagementReady(&fixture.State(1)));
  CHECK(static_cast<unsigned char>(VS::Battle::actorMarkers[2]) == 0x84);
}

TEST_CASE("AI buildup past its limit remembers the target's captured tile",
          "[ai][engagement][target-memory][issue-57]") {
  EngagementFixture fixture;
  struct RestoreRecords {
    decltype(VS::Actors::actorRecords) saved = VS::Actors::actorRecords;
    ~RestoreRecords() { VS::Actors::actorRecords = saved; }
  } restore;
  // An unowned record slot, which the frame's model capture reads directly.
  constexpr unsigned kTarget = 7;
  VS::Actors::ActorRecord record{};
  record.instance.current_tile_x = 0xD4;
  record.instance.current_tile_layer = 0xC3;
  record.instance.current_tile_z = 0xB2;
  record.instance.current_tile_spare = 0xA1;
  VS::Actors::actorRecords[kTarget] = &record;
  VS::Battle::Ai::ActionCandidateRecord candidate{};
  candidate.target_id = kTarget;
  auto& state = fixture.State(1);
  state.candidate_count = 1;
  state.candidate_order[0] = &candidate;
  state.tile.word = 0x55332211u;
  REQUIRE(VS::Battle::Ai::TryEngageLiveActor(&state));
  state.engagement_frames = VS::Battle::Ai::kEngagementBuildupLimitFrames;
  VS::Battle::Ai::UpdateLiveEngagementBuildup(&state);
  fixture.CheckEmpty();
  CHECK(state.previous_tile == static_cast<int>((kTarget << 24) | 0x332211u));
  CHECK(state.remembered_target_tile == 0xA1B2C3D4u);
  CHECK(state.target_memory_frames == VS::Battle::Ai::kTargetMemoryFrames);
}

TEST_CASE(
    "AI leave unlinks the actor and preserves the two-actor cooldown exception",
    "[ai][engagement]") {
  const bool two_actors = GENERATE(false, true);
  EngagementFixture fixture;
  if (two_actors) fixture.actors[1].next = VS::Actors::SpawnedActor::kNone;
  auto frame = fixture.CaptureFrame();
  REQUIRE(VS::Battle::Ai::TryEngageLiveActor(frame, &fixture.State(1)));
  if (two_actors) {
    fixture.actors[1].next = VS::Actors::LiveActorIdentity(&fixture.actors[2]);
  }
  VS::Battle::Ai::DisengageLiveActorInFrame(frame, &fixture.State(1));
  CHECK(fixture.State(1).engagement_frames == 0);
  CHECK(fixture.State(1).engagement_cooldown_frames == (two_actors ? 0 : 48));
  CHECK(fixture.State(1).reengagement_grace_frames == 90);
  fixture.CheckEmpty();
  CHECK(static_cast<unsigned char>(VS::Battle::actorMarkers[2]) == 0x80);
  VS::Battle::Ai::DisengageLiveActor(&fixture.State(1));
  fixture.CheckEmpty();
}

TEST_CASE("AI leaving the list head preserves the remaining encounter",
          "[ai][engagement][ai-owned-engagement]") {
  const bool foreign_alias = GENERATE(false, true);
  EngagementFixture fixture;
  REQUIRE(VS::Battle::Ai::TryEngageLiveActor(&fixture.State(1)));
  REQUIRE(VS::Battle::Ai::TryEngageLiveActor(&fixture.State(2)));
  VS::Battle::Ai::ActorAiState foreign{};
  foreign.engagement_frames = 17;
  VS::Battle::Ai::actorAiStates[5] = foreign_alias ? &foreign : nullptr;
  VS::Battle::Ai::DisengageLiveActorById(5);
  CHECK(fixture.room.engaged_head == &fixture.State(1));
  CHECK(fixture.room.engaged_cursor == &fixture.State(1));
  CHECK(fixture.room.engaged_count == 1);
  CHECK(fixture.Mask() == 4);
  VS::Battle::Ai::DisengageLiveActorById(0);
  VS::Battle::Ai::DisengageLiveActorById(7);
  CHECK(fixture.room.engaged_count == 1);
  CHECK(foreign.engagement_frames == 17);
}

TEST_CASE("AI disengagement ignores a foreign alias after owner retirement",
          "[ai][engagement][ai-owned-engagement]") {
  EngagementFixture fixture;
  REQUIRE(VS::Battle::Ai::TryEngageLiveActor(&fixture.State(1)));
  const auto identity = VS::Actors::LiveActorIdentity(&fixture.actors[2]);
  auto* state = &fixture.State(2);
  REQUIRE(VS::Actors::UnbindLiveActorAiState(identity, state));
  REQUIRE(VS::Battle::Ai::LiveActorStateStore()
              .Retire(identity, state)
              .has_value());
  fixture.states[2] = nullptr;
  VS::Battle::Ai::ActorAiState foreign{};
  foreign.engagement_frames = 17;
  VS::Battle::Ai::actorAiStates[5] = &foreign;
  VS::Battle::Ai::DisengageLiveActorById(5);
  fixture.CheckSingleMember(1);
  CHECK(foreign.engagement_frames == 17);
}

TEST_CASE("AI disengagement by ID ignores IDs outside the AI state table",
          "[ai][engagement]") {
  const int actor_id = GENERATE(-1, 16, 255);
  EngagementFixture fixture;
  REQUIRE(VS::Battle::Ai::TryEngageLiveActor(&fixture.State(1)));
  VS::Battle::Ai::DisengageLiveActorById(actor_id);
  fixture.CheckSingleMember(1);
  CHECK(fixture.State(1).engagement_frames == 1);
}

TEST_CASE("AI marker wrappers never reset every actor through Ashley's index",
          "[ai][engagement]") {
  EngagementFixture fixture;
  const auto before = VS::Battle::actorMarkers;
  VS::Battle::Ai::SetLiveActorAwarenessIndicator(0, 0);
  CHECK(VS::Battle::actorMarkers == before);
  VS::Battle::Ai::SetLiveActorAwarenessIndicator(2, 5);
  CHECK(static_cast<unsigned char>(VS::Battle::actorMarkers[2]) == 0x85);
  VS::Battle::Ai::ResetLiveActorAwarenessIndicator(
      reinterpret_cast<VS::Battle::Ai::PlanEvaluationView*>(&fixture.State(1)));
  CHECK(static_cast<unsigned char>(VS::Battle::actorMarkers[2]) == 0);
}

TEST_CASE(
    "AI temporary awareness consumes the existing indicator producer's timer",
    "[ai][engagement]") {
  EngagementFixture fixture;
  auto& state = fixture.State(1);
  VS::Battle::Ai::SetLiveTemporaryAwarenessIndicator(&state, 7, 2);
  auto* view = reinterpret_cast<VS::Battle::Ai::PerceptionUpdateView*>(&state);
  VS::Battle::Ai::UpdateLiveTemporaryAwarenessIndicator(view);
  CHECK(state.awareness_frames_remaining == 1);
  CHECK(static_cast<unsigned char>(VS::Battle::actorMarkers[2]) == 0x87);
  VS::Battle::Ai::UpdateLiveTemporaryAwarenessIndicator(view);
  CHECK(state.awareness_frames_remaining == 0);
  CHECK(static_cast<unsigned char>(VS::Battle::actorMarkers[2]) == 0x80);
  VS::Battle::Ai::UpdateLiveTemporaryAwarenessIndicator(view);
  CHECK(state.awareness_marker == 7);
}

TEST_CASE("AI temporary awareness keeps the stored widths of marker and frames",
          "[ai][engagement]") {
  VS::Battle::Ai::TemporaryAwareness awareness{.frames_remaining = 9,
                                               .marker = 3};
  VS::Battle::Ai::SetTemporaryAwarenessIndicator(awareness, 0x12345, 0x1FF);
  CHECK(awareness.marker == 0x2345);
  CHECK(awareness.frames_remaining == 0xFF);
  VS::Battle::Ai::SetTemporaryAwarenessIndicator(awareness, -1, -1);
  CHECK(awareness.marker == 0xFFFF);
  CHECK(awareness.frames_remaining == 0xFF);

  EngagementFixture fixture;
  auto& state = fixture.State(1);
  VS::Battle::Ai::SetLiveTemporaryAwarenessIndicator(&state, 0x10007, 0x128);
  CHECK(state.awareness_marker == 7);
  CHECK(state.awareness_frames_remaining == 0x28);
  CHECK(static_cast<unsigned char>(VS::Battle::actorMarkers[2]) == 0x80);
}
