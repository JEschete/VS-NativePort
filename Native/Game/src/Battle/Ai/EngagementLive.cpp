// Hand-maintained (tools/port/owned.csv).
// Live binding for the engagement roster and awareness markers
// (Engagement.cpp).
#include "Battle/Ai/EngagementLive.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <optional>

#include "Actors/ActorSpawningLive.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/ActorState.hpp"
#include "Battle/Ai/AiViews.hpp"
#include "Battle/Ai/FrameUpdateLive.hpp"
#include "Battle/Ai/LiveRequire.hpp"
#include "Battle/Ai/Perception.hpp"
#include "Battle/Ai/PlanningPrimitivesLive.hpp"
#include "Battle/Damage.hpp"
#include "Battle/Feedback.hpp"
#include "Battle/HudOrchestrationLive.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/Math/ScalarMath.hpp"

namespace VS::Battle::Ai {
namespace {
static_assert(std::size(VS::Battle::Ai::actorAiStates) ==
              kEngagementActorSlots);
// The perception view aliases the actor AI state that holds the actor ID.
static_assert(offsetof(VS::Battle::Ai::PerceptionUpdateView,
                       awareness_frames_remaining) ==
              offsetof(VS::Battle::Ai::ActorAiState,
                       awareness_frames_remaining));
static_assert(offsetof(VS::Battle::Ai::PerceptionUpdateView,
                       awareness_marker) ==
              offsetof(VS::Battle::Ai::ActorAiState, awareness_marker));
// The AI state's engagement data is the battle actor; its pose bits are the
// command flags byte.
static_assert(offsetof(VS::Battle::Ai::EngagementData, reserved_a) + 1 ==
              offsetof(VS::Battle::Actor, command_flags));
constexpr unsigned kPoseShift = 2;
constexpr unsigned kPoseMask = 3u << kPoseShift;

class LiveAwarenessMarkers final : public AwarenessMarkers {
 public:
  void SetMarker(int actor_id, int marker) override {
    VS::Battle::SetLiveActorMarker(actor_id, marker);
  }
};

FrameEngagedActorLink CaptureEngagedLink(
    const VS::Battle::Ai::FrameContext& frame,
    const VS::Battle::Ai::ActorAiState* pointer) {
  if (pointer == nullptr) return {};
  for (int actor_id = 0; actor_id < kEngagementActorSlots; ++actor_id) {
    if (frame.Actor(static_cast<std::size_t>(actor_id)) == pointer) {
      return {.kind = FrameEngagedActorLink::Kind::kActor,
              .actor_id = static_cast<std::uint8_t>(actor_id)};
    }
  }
  return {.kind = FrameEngagedActorLink::Kind::kUnmapped};
}

bool SameEngagedLink(const FrameEngagedActorLink& left,
                     const FrameEngagedActorLink& right) {
  return left.kind == right.kind && left.actor_id == right.actor_id;
}

std::optional<int> EngagedLinkId(const FrameEngagedActorLink& link) {
  switch (link.kind) {
    case FrameEngagedActorLink::Kind::kNull:
      return std::nullopt;
    case FrameEngagedActorLink::Kind::kActor:
      return link.actor_id;
    case FrameEngagedActorLink::Kind::kUnmapped:
      return kEngagementActorSlots;
  }
  return kEngagementActorSlots;
}

FrameEngagedActorLink EngagedLinkForId(std::optional<int> actor_id) {
  if (!actor_id.has_value()) return {};
  Require(*actor_id >= 0 && *actor_id < kEngagementActorSlots,
          "AI engaged-list mutation requires a valid actor ID");
  return {.kind = FrameEngagedActorLink::Kind::kActor,
          .actor_id = static_cast<std::uint8_t>(*actor_id)};
}

class FrameEngagedList final : public EngagedList {
 public:
  explicit FrameEngagedList(VS::Battle::Ai::FrameContext& frame)
      : frame_(frame), original_(Inputs(frame)), inputs_(original_) {
    Require(frame_.RoomForMutation() != nullptr,
            "AI engaged-list update requires a current room");
  }

  [[nodiscard]] std::optional<int> Head() const override {
    return EngagedLinkId(inputs_.head);
  }
  void SetHead(std::optional<int> actor_id) override {
    inputs_.head = EngagedLinkForId(actor_id);
    head_dirty_ = true;
  }
  [[nodiscard]] std::optional<int> Tail() const override {
    return EngagedLinkId(inputs_.tail);
  }
  void SetTail(std::optional<int> actor_id) override {
    inputs_.tail = EngagedLinkForId(actor_id);
    tail_dirty_ = true;
  }
  [[nodiscard]] std::optional<int> Next(int actor_id) const override {
    CheckActorId(actor_id);
    return EngagedLinkId(inputs_.next[static_cast<std::size_t>(actor_id)]);
  }
  void SetNext(int actor_id, std::optional<int> next) override {
    CheckActorId(actor_id);
    inputs_.next[static_cast<std::size_t>(actor_id)] = EngagedLinkForId(next);
    next_dirty_[static_cast<std::size_t>(actor_id)] = true;
  }
  [[nodiscard]] EngagementPhase Phase(int actor_id) const override {
    const auto& state = StateAt(actor_id);
    return {.phase = state.engagement_phase,
            .step = state.engagement_phase_step};
  }
  void SetPhase(int actor_id, EngagementPhase phase) override {
    auto& state = StateAt(actor_id);
    state.engagement_phase = phase.phase;
    state.engagement_phase_step = phase.step;
    state_dirty_ = true;
  }
  void SetPose(int actor_id, unsigned pose) override {
    CheckActorId(actor_id);
    const auto slot = static_cast<std::size_t>(actor_id);
    const bool in_roster = InRoster(actor_id);
    auto* actor = in_roster ? FrameBattleActorBinding(frame_, slot).Get()
                            : UnlinkedMemberActor(actor_id);
    Require(actor != nullptr, "AI engagement pose requires its captured actor");
    actor->command_flags =
        static_cast<std::uint8_t>((actor->command_flags & ~kPoseMask) |
                                  ((pose << kPoseShift) & kPoseMask));
    if (in_roster) {
      frame_.roster->inputs.command_flags[slot] = actor->command_flags;
    }
    state_dirty_ = true;
  }
  [[nodiscard]] unsigned AshleyClassification(int actor_id) const override {
    return StateAt(actor_id).relations[0].classification;
  }

  void Validate() const {
    auto* room = frame_.RoomForMutation();
    Require(room != nullptr, "AI engaged-list update lost its room");
    Require(
        SameEngagedLink(CaptureEngagedLink(frame_, room->engaged_head),
                        original_.head) &&
            SameEngagedLink(CaptureEngagedLink(frame_, room->engaged_cursor),
                            original_.tail),
        "AI engaged-list update conflicts with a changed room list");

    std::uint16_t visited = 0;
    for (std::optional<int> node = EngagedLinkId(original_.head);
         node.has_value();) {
      Require(*node >= 0 && *node < kEngagementActorSlots,
              "AI engaged-list update found an unmapped member");
      const auto bit =
          static_cast<std::uint16_t>(1u << static_cast<unsigned>(*node));
      Require((visited & bit) == 0,
              "AI engaged-list update found a repeated member");
      visited = static_cast<std::uint16_t>(visited | bit);
      auto* state = frame_.Actor(static_cast<std::size_t>(*node));
      Require(state != nullptr,
              "AI engaged-list update lost a captured member");
      const auto& expected = original_.next[static_cast<std::size_t>(*node)];
      Require(SameEngagedLink(CaptureEngagedLink(frame_, state->next_engaged),
                              expected),
              "AI engaged-list update conflicts with a changed member");
      node = EngagedLinkId(expected);
    }
  }

  void Commit() {
    if (!state_dirty_ && !head_dirty_ && !tail_dirty_ &&
        std::none_of(next_dirty_.begin(), next_dirty_.end(),
                     [](bool dirty) { return dirty; })) {
      return;
    }
    Validate();
    auto* room = frame_.RoomForMutation();
    Require(room != nullptr, "AI engaged-list update lost its room");

    std::array<VS::Battle::Ai::ActorAiState*, kFrameActorSlots>
        changed_states{};
    std::array<VS::Battle::Ai::ActorAiState*, kFrameActorSlots> next_states{};
    for (std::size_t slot = 0; slot < next_dirty_.size(); ++slot) {
      if (!next_dirty_[slot]) continue;
      changed_states[slot] = frame_.Actor(slot);
      Require(changed_states[slot] != nullptr,
              "AI engaged-list update lost a member state");
      Require(SameEngagedLink(CaptureEngagedLink(
                                  frame_, changed_states[slot]->next_engaged),
                              original_.next[slot]),
              "AI engaged-list update conflicts with a changed successor");
      next_states[slot] = ResolveLink(inputs_.next[slot]);
    }
    VS::Battle::Ai::ActorAiState* new_head =
        head_dirty_ ? ResolveLink(inputs_.head) : nullptr;
    VS::Battle::Ai::ActorAiState* new_tail =
        tail_dirty_ ? ResolveLink(inputs_.tail) : nullptr;
    if (head_dirty_) room->engaged_head = new_head;
    if (tail_dirty_) room->engaged_cursor = new_tail;
    for (std::size_t slot = 0; slot < next_dirty_.size(); ++slot) {
      if (next_dirty_[slot]) {
        changed_states[slot]->next_engaged = next_states[slot];
      }
    }
    frame_.engaged_list = inputs_;
  }

 private:
  static const FrameEngagedListInputs& Inputs(
      const VS::Battle::Ai::FrameContext& frame) {
    Require(frame.engaged_list.has_value(),
            "AI engaged-list update requires captured link inputs");
    return *frame.engaged_list;
  }

  static void CheckActorId(int actor_id) {
    Require(actor_id >= 0 && actor_id < kEngagementActorSlots,
            "AI engaged-list update requires a valid actor ID");
  }

  VS::Battle::Ai::ActorAiState& StateAt(int actor_id) const {
    CheckActorId(actor_id);
    auto* state = frame_.Actor(static_cast<std::size_t>(actor_id));
    Require(state != nullptr, "AI engaged list requires the member's state");
    return *state;
  }

  [[nodiscard]] bool InRoster(int actor_id) const {
    const auto& order = frame_.RosterInputs().order;
    for (std::size_t index = 0; index < order.count; ++index) {
      if (order.ids[index] == actor_id) return true;
    }
    return false;
  }

  // An event can unlink a member from the room list before disengaging it, as
  // the prologue does with the defeated guards. The roster no longer holds the
  // member, but its pose still belongs to the actor that owns its AI state.
  [[nodiscard]] VS::Battle::Actor* UnlinkedMemberActor(int actor_id) const {
    static_cast<void>(StateAt(actor_id));
    const auto slot = static_cast<std::size_t>(actor_id);
    if (const auto& binding = frame_.actor_bindings[slot]) {
      return Actors::ResolveLiveActorAllocation(binding->actor);
    }
    return Actors::CaptureLiveActorInstanceBindings()[slot].actor;
  }

  VS::Battle::Ai::ActorAiState* ResolveLink(
      const FrameEngagedActorLink& link) const {
    if (link.kind == FrameEngagedActorLink::Kind::kNull) return nullptr;
    Require(link.kind == FrameEngagedActorLink::Kind::kActor,
            "AI engaged-list update cannot publish an unmapped link");
    auto* state = frame_.Actor(link.actor_id);
    Require(state != nullptr, "AI engaged-list update lost a bound actor");
    return state;
  }

  VS::Battle::Ai::FrameContext& frame_;
  FrameEngagedListInputs original_{};
  FrameEngagedListInputs inputs_{};
  std::array<bool, kFrameActorSlots> next_dirty_{};
  bool state_dirty_ = false;
  bool head_dirty_ = false;
  bool tail_dirty_ = false;
};

void LinkFrameEngagedActor(VS::Battle::Ai::FrameContext& frame, int actor_id) {
  FrameEngagedList list(frame);
  const std::optional<int> head = list.Head();
  list.SetNext(actor_id, head);
  list.SetHead(actor_id);
  if (!head.has_value()) list.SetTail(actor_id);
  list.Commit();
}

void UnlinkFrameEngagedActor(VS::Battle::Ai::FrameContext& frame,
                             int actor_id) {
  FrameEngagedList list(frame);
  list.Validate();
  Require(UnlinkEngagedActor(list, actor_id),
          "AI engaged-list removal requires a list without repeats");
  list.Commit();
}

class LiveEngagementHost final : public EngagementBuildupHost {
 public:
  LiveEngagementHost(VS::Battle::Ai::ActorAiState& state,
                     VS::Battle::Ai::RoomAiState* room,
                     bool candidate_engaged_this_update,
                     VS::Battle::Ai::FrameContext& frame)
      : state_(state),
        room_(room),
        candidate_engaged_this_update_(candidate_engaged_this_update),
        frame_(frame) {}

  void SetMarker(int actor_id, int marker) override {
    VS::Battle::SetLiveActorMarker(actor_id, marker);
  }
  [[nodiscard]] bool CandidateEngagedThisUpdate() const override {
    return candidate_engaged_this_update_;
  }
  void ClearEngagementRequest() override { state_.engagement_request = 0; }
  void LinkEngagedActor() override {
    Require(room_ != nullptr, "AI engagement requires room state");
    if (frame_.engaged_list.has_value()) {
      LinkFrameEngagedActor(frame_, state_.actor_id);
      return;
    }
    if (room_->engaged_head == nullptr) room_->engaged_cursor = &state_;
    state_.next_engaged = room_->engaged_head;
    room_->engaged_head = &state_;
  }
  void UnlinkEngagedActor() override {
    if (frame_.engaged_list.has_value()) {
      UnlinkFrameEngagedActor(frame_, state_.actor_id);
      return;
    }
    UnlinkLiveEngagedActor(&state_);
  }
  [[nodiscard]] std::optional<bool> HasSingleOpponent() const override {
    const auto& order = frame_.RosterInputs().order;
    if (order.count == 0) return std::nullopt;
    return order.count == 2;
  }
  void RememberActionTarget() override {
    RememberLiveAiActionTarget(frame_, &state_);
  }

 private:
  VS::Battle::Ai::ActorAiState& state_;
  VS::Battle::Ai::RoomAiState* room_;
  bool candidate_engaged_this_update_;
  VS::Battle::Ai::FrameContext& frame_;
};

// Maps the room's engaged-list pointers to AI state table IDs. A pointer is
// matched by address alone, so a removed actor's stale successor is never
// dereferenced.
class LiveEngagedList final : public EngagedList {
 public:
  explicit LiveEngagedList(VS::Battle::Ai::RoomAiState& room) : room_(room) {}
  LiveEngagedList(VS::Battle::Ai::RoomAiState& room, Actors::SpawnedActor owner,
                  int slot, ActorAiState* state)
      : room_(room), owner_(owner), owner_slot_(slot), owner_state_(state) {}

  [[nodiscard]] std::optional<int> Head() const override {
    return IdOf(room_.engaged_head);
  }
  void SetHead(std::optional<int> actor_id) override {
    room_.engaged_head = StateOrNull(actor_id);
  }
  [[nodiscard]] std::optional<int> Tail() const override {
    return IdOf(room_.engaged_cursor);
  }
  void SetTail(std::optional<int> actor_id) override {
    room_.engaged_cursor = StateOrNull(actor_id);
  }
  [[nodiscard]] std::optional<int> Next(int actor_id) const override {
    return IdOf(At(actor_id).next_engaged);
  }
  void SetNext(int actor_id, std::optional<int> next) override {
    At(actor_id).next_engaged = StateOrNull(next);
  }
  [[nodiscard]] EngagementPhase Phase(int actor_id) const override {
    const VS::Battle::Ai::ActorAiState& state = At(actor_id);
    return {.phase = state.engagement_phase,
            .step = state.engagement_phase_step};
  }
  void SetPhase(int actor_id, EngagementPhase phase) override {
    VS::Battle::Ai::ActorAiState& state = At(actor_id);
    state.engagement_phase = phase.phase;
    state.engagement_phase_step = phase.step;
  }
  void SetPose(int actor_id, unsigned pose) override {
    VS::Battle::Ai::ActorAiState& state = At(actor_id);
    auto* actor = actor_id == owner_slot_
                      ? Actors::ResolveLiveActorInstance(owner_)
                      : reinterpret_cast<VS::Battle::Actor*>(state.actor);
    Require(actor != nullptr, "AI engagement pose requires the actor");
    actor->command_flags =
        static_cast<std::uint8_t>((actor->command_flags & ~kPoseMask) |
                                  ((pose << kPoseShift) & kPoseMask));
  }
  [[nodiscard]] unsigned AshleyClassification(int actor_id) const override {
    return At(actor_id).relations[0].classification;
  }

 private:
  std::optional<int> IdOf(const VS::Battle::Ai::ActorAiState* state) const {
    if (state == nullptr) return std::nullopt;
    for (int id = 0; id < kEngagementActorSlots; ++id) {
      if (StateAt(id) == state) {
        return id;
      }
    }
    Require(false, "AI engaged list holds a state outside the AI state table");
    return std::nullopt;
  }
  VS::Battle::Ai::ActorAiState* StateOrNull(std::optional<int> actor_id) const {
    if (!actor_id.has_value()) return nullptr;
    return &At(*actor_id);
  }
  VS::Battle::Ai::ActorAiState& At(int actor_id) const {
    VS::Battle::Ai::ActorAiState* state = StateAt(actor_id);
    Require(state != nullptr, "AI engaged list requires the member's state");
    return *state;
  }

  ActorAiState* StateAt(int actor_id) const {
    if (owner_ != Actors::SpawnedActor::kNone) {
      return actor_id == owner_slot_
                 ? owner_state_
                 : Actors::LiveActorAiState(Actors::LiveActorIdentityAt(
                       static_cast<std::size_t>(actor_id)));
    }
    return VS::Battle::Ai::actorAiStates[static_cast<std::size_t>(actor_id)];
  }

  VS::Battle::Ai::RoomAiState& room_;
  Actors::SpawnedActor owner_ = Actors::SpawnedActor::kNone;
  int owner_slot_ = -1;
  ActorAiState* owner_state_ = nullptr;
};

class LiveEngagementTable final : public EngagementTable {
 public:
  [[nodiscard]] bool HasActorState(int actor_id) const override {
    return VS::Battle::Ai::actorAiStates[static_cast<std::size_t>(actor_id)] !=
           nullptr;
  }
  void DisengageActorState(int actor_id) override {
    DisengageLiveActor(
        VS::Battle::Ai::actorAiStates[static_cast<std::size_t>(actor_id)]);
  }
};

VS::Battle::Ai::ActorAiState& StateOf(VS::Battle::Ai::ActorAiState* state) {
  Require(state != nullptr, "AI engagement requires an actor state");
  return *state;
}

EngagementTimers TimersOf(const VS::Battle::Ai::ActorAiState& state) {
  return {.engaged_frames = state.engagement_frames,
          .cooldown_frames = state.engagement_cooldown_frames,
          .grace_frames = state.reengagement_grace_frames};
}

void StoreTimers(VS::Battle::Ai::ActorAiState& state,
                 const EngagementTimers& timers) {
  state.engagement_frames = timers.engaged_frames;
  state.engagement_cooldown_frames = timers.cooldown_frames;
  state.reengagement_grace_frames = timers.grace_frames;
}

void StoreRoster(VS::Battle::Ai::RoomAiState& room,
                 const EngagementRoster& roster) {
  StoreEngagedMask(room, roster.engaged_mask);
  room.engaged_count = roster.engaged_count;
}

VS::Battle::Ai::FrameContext CaptureCurrentEngagementFrame() {
  VS::Battle::Ai::FrameContext frame;
  frame.room_generation =
      VS::Battle::Ai::CaptureLiveFrameContinuation().room_generation;
  frame.room =
      VS::Battle::Ai::CaptureFrameRoomInputs(VS::Battle::Ai::roomAiState);
  frame.candidate_engaged_this_update =
      VS::Battle::Ai::candidateEngagedThisUpdate;
  VS::Battle::Ai::CaptureLiveFrameActorBindings(frame);
  frame.roster = VS::Battle::Ai::CaptureLiveFrameRoster();
  VS::Battle::Ai::CaptureLiveEngagedListInputs(frame);
  return frame;
}

struct LiveEngagementInputs {
  VS::Battle::Ai::ActorAiState& state;
  VS::Battle::Ai::RoomAiState* room;
  EngagementTimers timers;
  std::optional<EngagementRoster> roster;
  LiveEngagementHost host;
};

LiveEngagementInputs CaptureLiveEngagementInputs(
    VS::Battle::Ai::FrameContext& frame,
    VS::Battle::Ai::ActorAiState* pointer) {
  Require(pointer != nullptr, "AI engagement requires an actor state");
  VS::Battle::Ai::ActorAiState& state = *pointer;
  VS::Battle::Ai::RoomAiState* room = frame.RoomForMutation();
  std::optional<EngagementRoster> roster;
  if (frame.room) {
    Require(room != nullptr, "AI engagement requires a current room");
    roster = frame.room->engagement;
  }
  return {state, room, TimersOf(state), roster,
          LiveEngagementHost(state, room,
                             frame.candidate_engaged_this_update != 0, frame)};
}

void StoreLiveEngagementRoster(VS::Battle::Ai::FrameContext& frame,
                               VS::Battle::Ai::RoomAiState* room,
                               const EngagementRoster& roster) {
  if (!frame.room.has_value()) {
    VS::Core::Errorf("ai", "AI engagement requires captured room inputs");
    std::abort();
  }
  auto* current_room = frame.RoomForMutation();
  Require(current_room != nullptr && current_room == room,
          "AI engagement cannot publish to a retired room");
  StoreRoster(*current_room, roster);
  frame.room->engagement.engaged_mask = roster.engaged_mask;
  frame.room->engagement.engaged_count = roster.engaged_count;
}

bool EngagementMembershipChanged(const EngagementRoster& before,
                                 const EngagementRoster& after) {
  return before.engaged_mask != after.engaged_mask ||
         before.engaged_count != after.engaged_count;
}
}  // namespace

VS::Battle::Ai::FrameContext CaptureLiveEngagementFrame() {
  return CaptureCurrentEngagementFrame();
}

void CaptureLiveEngagedListInputs(VS::Battle::Ai::FrameContext& frame) {
  frame.engaged_list.reset();
  if (!frame.room.has_value()) return;
  auto* room = frame.RoomForMutation();
  Require(room != nullptr, "AI engaged-list capture requires a current room");
  FrameEngagedListInputs inputs;
  inputs.head = CaptureEngagedLink(frame, room->engaged_head);
  inputs.tail = CaptureEngagedLink(frame, room->engaged_cursor);
  for (int actor_id = 0; actor_id < kEngagementActorSlots; ++actor_id) {
    auto* state = frame.Actor(static_cast<std::size_t>(actor_id));
    if (state != nullptr) {
      inputs.next[static_cast<std::size_t>(actor_id)] =
          CaptureEngagedLink(frame, state->next_engaged);
    }
  }
  frame.engaged_list = inputs;
}

std::uint16_t EngagedMask(const VS::Battle::Ai::RoomAiState& room) {
  std::uint16_t mask = 0;
  std::memcpy(&mask, room.engaged_mask_bytes.data(), sizeof(mask));
  return mask;
}

void StoreEngagedMask(VS::Battle::Ai::RoomAiState& room, std::uint16_t mask) {
  std::memcpy(room.engaged_mask_bytes.data(), &mask, sizeof(mask));
}

void SetLiveActorAwarenessIndicator(int actor_id, int marker) {
  LiveAwarenessMarkers markers;
  Require(SetActorAwarenessIndicator(markers, actor_id, marker),
          "AI awareness marker requires an actor ID in the AI state table");
}

void ResetLiveActorAwarenessIndicator(
    VS::Battle::Ai::PlanEvaluationView* state) {
  Require(state != nullptr, "AI marker reset requires an actor state");
  LiveAwarenessMarkers markers;
  Require(ResetActorAwarenessIndicator(markers, state->actor_id),
          "AI marker reset requires an actor ID in the AI state table");
}

void SetLiveTemporaryAwarenessIndicator(VS::Battle::Ai::ActorAiState* pointer,
                                        int marker, int frames) {
  VS::Battle::Ai::ActorAiState& state = StateOf(pointer);
  TemporaryAwareness awareness{
      .frames_remaining = state.awareness_frames_remaining,
      .marker = state.awareness_marker};
  SetTemporaryAwarenessIndicator(awareness, marker, frames);
  state.awareness_marker = awareness.marker;
  state.awareness_frames_remaining = awareness.frames_remaining;
}

bool IsLiveEngagementReady(const VS::Battle::Ai::ActorAiState* state) {
  Require(state != nullptr, "AI engagement readiness requires an actor state");
  return IsEngagementReady(state->engagement_frames);
}

void UpdateLiveTemporaryAwarenessIndicator(
    VS::Battle::Ai::PerceptionUpdateView* view) {
  VS::Battle::Ai::ActorAiState& state =
      StateOf(reinterpret_cast<VS::Battle::Ai::ActorAiState*>(view));
  TemporaryAwareness awareness{
      .frames_remaining = state.awareness_frames_remaining,
      .marker = state.awareness_marker};
  LiveAwarenessMarkers markers;
  const bool updated =
      UpdateTemporaryAwarenessIndicator(markers, state.actor_id, awareness);
  state.awareness_frames_remaining = awareness.frames_remaining;
  Require(updated, "AI temporary marker requires an actor ID in the table");
}

void DisengageLiveActorById(int actor_id) {
  LiveEngagementTable table;
  if (!DisengageActorById(table, actor_id).has_value()) {
    VS::Core::Warnf("ai", "AI disengagement ignored actor ID %d", actor_id);
  }
}

void DisengageLiveActor(VS::Battle::Ai::ActorAiState* pointer) {
  auto frame = CaptureCurrentEngagementFrame();
  DisengageLiveActorInFrame(frame, pointer);
}

void DisengageLiveActorInFrame(VS::Battle::Ai::FrameContext& frame,
                               VS::Battle::Ai::ActorAiState* pointer) {
  auto inputs = CaptureLiveEngagementInputs(frame, pointer);
  if (!inputs.roster.has_value() || inputs.room == nullptr) {
    VS::Core::Errorf("ai", "AI disengagement requires room state");
    std::abort();
  }
  EngagementRoster roster = *inputs.roster;
  const std::optional<bool> disengaged =
      DisengageActor(inputs.host, inputs.state.actor_id, inputs.timers, roster);
  Require(disengaged.has_value(),
          "AI disengagement requires a valid actor, roster and actor list");
  StoreTimers(inputs.state, inputs.timers);
  if (*disengaged) StoreLiveEngagementRoster(frame, inputs.room, roster);
}

void CountLiveEngagementApproachMove(VS::Battle::Ai::FrameContext& frame) {
  if (!frame.room.has_value()) {
    VS::Core::Errorf("ai", "AI pursuit requires captured room inputs");
    std::abort();
  }
  auto* room = frame.RoomForMutation();
  Require(room != nullptr, "AI pursuit requires the room approach counter");
  const std::int32_t count =
      Core::Math::WrappingAdd(frame.room->engagement.approach_moves, 1);
  room->approach_moves = count;
  frame.room->engagement.approach_moves = count;
}

bool TryEngageLiveActor(VS::Battle::Ai::ActorAiState* pointer) {
  auto frame = CaptureCurrentEngagementFrame();
  return TryEngageLiveActor(frame, pointer);
}

bool TryEngageLiveActor(VS::Battle::Ai::FrameContext& frame,
                        VS::Battle::Ai::ActorAiState* pointer) {
  auto inputs = CaptureLiveEngagementInputs(frame, pointer);
  const std::optional<EngagementRoster> original_roster = inputs.roster;
  const std::optional<bool> engaged =
      TryEngageActor(inputs.host, inputs.state.actor_id, inputs.timers,
                     inputs.roster.has_value() ? &*inputs.roster : nullptr);
  Require(engaged.has_value(),
          "AI engagement requires a valid actor, roster and room state");
  StoreTimers(inputs.state, inputs.timers);
  if (inputs.roster.has_value() && original_roster.has_value() &&
      EngagementMembershipChanged(*original_roster, *inputs.roster)) {
    StoreLiveEngagementRoster(frame, inputs.room, *inputs.roster);
  }
  return *engaged;
}

void UnlinkLiveEngagedActor(VS::Battle::Ai::ActorAiState* pointer) {
  auto frame = CaptureCurrentEngagementFrame();
  UnlinkLiveEngagedActorInFrame(frame, pointer);
}

void UnlinkLiveEngagedActorInFrame(VS::Battle::Ai::FrameContext& frame,
                                   VS::Battle::Ai::ActorAiState* pointer) {
  VS::Battle::Ai::ActorAiState& state = StateOf(pointer);
  Require(state.actor_id < kEngagementActorSlots &&
              frame.Actor(state.actor_id) == &state,
          "AI engaged-list removal requires its captured actor binding");
  Require(frame.engaged_list.has_value(),
          "AI engaged-list removal requires captured link inputs");
  UnlinkFrameEngagedActor(frame, state.actor_id);
}

void UnlinkLiveActorInstanceFromEngagement(Actors::SpawnedActor actor) {
  const auto slot = Actors::LiveActorSlot(actor);
  auto* state = Actors::LiveActorAiState(actor);
  Require(slot && state != nullptr && VS::Battle::Ai::roomAiState != nullptr,
          "AI engaged-list removal requires an owned state and room");
  if (!slot) return;
  auto frame = CaptureCurrentEngagementFrame();
  UnlinkLiveEngagedActorInFrame(frame, state);
}

void UpdateLiveEngagementBuildup(VS::Battle::Ai::ActorAiState* pointer) {
  auto frame = CaptureCurrentEngagementFrame();
  // Leaving the buildup remembers the target's tile from the captured models.
  frame.models = VS::Battle::Ai::CaptureLiveFrameModelInputs();
  UpdateLiveEngagementBuildupInFrame(frame, pointer);
}

void UpdateLiveEngagementBuildupInFrame(VS::Battle::Ai::FrameContext& frame,
                                        VS::Battle::Ai::ActorAiState* pointer) {
  auto inputs = CaptureLiveEngagementInputs(frame, pointer);
  const std::optional<EngagementRoster> original_roster = inputs.roster;
  const bool updated = UpdateEngagementBuildup(
      inputs.host, inputs.state.actor_id, inputs.timers,
      inputs.roster.has_value() ? &*inputs.roster : nullptr);
  Require(updated,
          "AI engagement buildup requires a valid actor, roster and list");
  StoreTimers(inputs.state, inputs.timers);
  if (inputs.roster.has_value() && original_roster.has_value() &&
      EngagementMembershipChanged(*original_roster, *inputs.roster)) {
    StoreLiveEngagementRoster(frame, inputs.room, *inputs.roster);
  }
}

void AnimateLiveEngagementPhase() {
  auto frame = CaptureCurrentEngagementFrame();
  AnimateLiveEngagementPhaseInFrame(frame);
}

void AnimateLiveEngagementPhaseInFrame(VS::Battle::Ai::FrameContext& frame) {
  Require(frame.engaged_list.has_value(),
          "AI engagement animation requires captured link inputs");
  FrameEngagedList list(frame);
  list.Validate();
  Require(AnimateEngagementPhase(list),
          "AI engagement animation requires a list without repeats");
  list.Commit();
}
}  // namespace VS::Battle::Ai
