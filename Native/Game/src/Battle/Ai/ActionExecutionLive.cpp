// Hand-maintained (tools/port/owned.csv).
#include "Battle/Ai/ActionExecutionLive.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <optional>
#include <type_traits>
#include <vector>

#include "Actors/ActorRecord.hpp"
#include "Actors/ActorSpawningLive.hpp"
#include "Actors/ModelInstance.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/ActionExecution.hpp"
#include "Battle/Ai/ActorCommandsLive.hpp"
#include "Battle/Ai/ActorState.hpp"
#include "Battle/Ai/AiViews.hpp"
#include "Battle/Ai/DecisionPrimitivesLive.hpp"
#include "Battle/Ai/DecisionsLive.hpp"
#include "Battle/Ai/EngagementLive.hpp"
#include "Battle/Ai/FrameUpdateLive.hpp"
#include "Battle/Ai/LiveRequire.hpp"
#include "Battle/Ai/Perception.hpp"
#include "Battle/Damage.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/FrameTiming.hpp"
#include "Field/Gimmicks.hpp"

namespace VS::Battle::Ai {
namespace {
using State = VS::Battle::Ai::ActorAiState;
constexpr std::size_t kClearedHeaderBytes = 14;
static_assert(sizeof(VS::Battle::Ai::ActionCandidateRecord) ==
              sizeof(ActionCandidate::Words));
static_assert(offsetof(State, should_flee) == kClearedHeaderBytes);
static_assert(std::is_same_v<decltype(State::current_candidate),
                             VS::Battle::Ai::ActionCandidateRecord*>);
static_assert(std::size(VS::Battle::Ai::actorAiStates) ==
              kCandidateTargetSlots);

class LiveExecution final : public LiveFrameWorld<ActionExecutionWorld> {
 public:
  LiveExecution(FrameContext& frame, State& state)
      : LiveFrameWorld(frame), binding_(frame, &state) {}
  std::optional<std::size_t> Handle(
      VS::Battle::Ai::ActionCandidateRecord* candidate) const {
    if (candidate == nullptr) return std::nullopt;
    const auto found = std::ranges::find(candidates_, candidate);
    if (found != candidates_.end()) return found - candidates_.begin();
    candidates_.push_back(candidate);
    return candidates_.size() - 1;
  }
  int CandidateCount() const override { return Source().candidate_count; }
  std::optional<std::size_t> RankedCandidate(std::size_t rank) const override {
    if (rank >= std::size(Source().candidate_order)) return std::nullopt;
    return Handle(Source().candidate_order[rank]);
  }
  std::size_t FallbackCandidate() const override {
    return RequireDecisionValue(Handle(&Source().current_choice),
                                "AI fallback candidate is missing");
  }
  std::optional<ActionCandidate> Candidate(std::size_t handle) const override {
    if (handle >= candidates_.size()) return std::nullopt;
    return ActionCandidate(
        std::bit_cast<ActionCandidate::Words>(CandidateRecord(handle)));
  }
  void StoreCandidate(std::size_t handle,
                      const ActionCandidate& candidate) override {
    CandidateRecord(handle) =
        std::bit_cast<VS::Battle::Ai::ActionCandidateRecord>(
            candidate.RawWords());
  }
  bool CanExecute(std::size_t handle) override {
    return CanExecuteLiveActionCandidate(Frame(), &Source(),
                                         &CandidateRecord(handle));
  }
  void TryEngage() override { TryEngageLiveActor(Frame(), &Source()); }
  bool EngagementReady() override { return IsLiveEngagementReady(&Source()); }
  void SelectCandidate(std::size_t handle) override {
    Source().current_candidate = &CandidateRecord(handle);
    Frame().candidate_engaged_this_update = 1;
    VS::Battle::Ai::candidateEngagedThisUpdate = 1;
  }
  bool TargetMoving(unsigned target) const override {
    if (target >= Frame().models.size()) return false;
    const auto* model = Frame().Model(static_cast<int>(target));
    return model != nullptr && model->locomotion_state != 0;
  }
  int RandomMasked(int mask) override {
    return NextLiveActorRandomMasked(Frame(), mask);
  }
  void IssueCommand(int command) override {
    IssueLiveActorCommand(Frame(), &Source(), command);
  }
  bool RequiresCooldown(std::size_t handle) override {
    return DoesLiveActionRequireCooldown(&Source(), &CandidateRecord(handle));
  }
  bool UsesRoomDelay() const override {
    return Source().temporary_ashley_alliance == 0;
  }
  std::optional<std::uint8_t> RoomDelay() const override {
    if (!Frame().room) return std::nullopt;
    return Frame().room->default_action_delay;
  }
  void SetDelay(std::uint8_t delay) override {
    Source().min_action_delay = delay;
  }
  bool HasRoom() const override { return Frame().room.has_value(); }
  std::optional<int> SpecialActor(unsigned slot) const override {
    if (!Frame().room || slot >= Frame().room->special_actors.size()) {
      return std::nullopt;
    }
    return LiveDecisionListId(
        static_cast<std::size_t>(Frame().room->special_actors[slot]));
  }
  std::optional<bool> GimmickReady(int actor) const override {
    if (actor < 0 ||
        static_cast<std::size_t>(actor) >=
            std::size(VS::Field::gimmickInstances) ||
        VS::Field::gimmickInstances[actor] == nullptr) {
      return std::nullopt;
    }
    const auto& gimmick = *VS::Field::gimmickInstances[actor];
    return gimmick.parent != 0 && gimmick.mode == 0;
  }

 private:
  State& Source() const { return binding_.RequireCurrent(); }
  ActionCandidateRecord& CandidateRecord(std::size_t handle) const {
    static_cast<void>(Source());
    return *candidates_.at(handle);
  }

  FrameActorBinding binding_;
  mutable std::vector<VS::Battle::Ai::ActionCandidateRecord*> candidates_;
};

class LiveDecisions final : public LiveDecisionList<DecisionUpdateWorld> {
 public:
  using LiveDecisionList::LiveDecisionList;

  bool SelectActor(int id) override {
    state_.reset();
    if (id < 0 || id >= kCandidateTargetSlots) return false;
    slot_ = static_cast<std::size_t>(id);
    auto* source = Frame().Actor(slot_);
    if (source == nullptr) return false;
    state_.emplace(Frame(), source);
    return true;
  }
  DecisionDispatchState State() const override {
    const auto& source = Source();
    return {.restricted = source.perception_skipped != 0,
            .partial = source.partial_perception != 0,
            .tile_x = source.tile.tile.tile_x,
            .tile_z = source.tile.tile.tile_z,
            .position = Core::Math::PositionOf(source.position),
            .point_height = source.point_height};
  }
  int ElapsedTicks() override { return Core::ElapsedFrameCounterTicks(); }
  int TickBudget() const override { return Frame().frame_tick_budget; }
  void CacheTick(int tick) override { Frame().lastBudgetTick = tick; }
  void IssueCommand(int command) override {
    IssueLiveActorCommand(Frame(), &Source(), command);
  }
  std::optional<DecisionPlayer> Player() const override {
    const auto* ai = Frame().ActorInputs(0);
    if (ai == nullptr) return DecisionPlayer{};
    const auto* record = Frame().Model(0);
    if (record == nullptr) return std::nullopt;
    return DecisionPlayer{.has_ai = true,
                          .moving = record->locomotion_state != 0,
                          .y = record->position.y,
                          .point_height = ai->point_height,
                          .body_height = ai->body_height};
  }
  std::optional<Core::Math::Position3> PlayerBattlePosition() const override {
    return Frame().player_battle_position;
  }
  void StorePlayerDistance(std::uint32_t distance) override {
    Source().distances_squared[0] = distance;
    RefreshLiveFrameActorInputs(Frame(), slot_);
  }
  std::optional<int> ExecutePlannedActions() override {
    return TryExecuteCheckedLivePlannedActions(Frame(), &Source());
  }
  std::optional<std::uint16_t> TileFlags(unsigned x,
                                         unsigned z) const override {
    if (!Frame().tileFlags || x >= kNavigationGridSide ||
        z >= kNavigationGridSide) {
      return std::nullopt;
    }
    return Frame().TileFlagsAt(static_cast<int>(x), static_cast<int>(z));
  }
  void ResetMovement(std::uint8_t area) override {
    ResetLiveDecisionMovement(Source(), area);
  }
  void ClearFirstDirectionWord() override { Frame().ClearDirectionTests(); }
  void DispatchMovement() override {
    DispatchLiveMovementBehavior(
        Frame(),
        reinterpret_cast<VS::Battle::Ai::DecisionDispatchView*>(&Source()));
  }
  void UpdateLocomotion() override {
    UpdateLiveActorLocomotionMode(
        Frame(),
        reinterpret_cast<VS::Battle::Ai::DecisionDispatchView*>(&Source()));
  }

 private:
  ActorAiState& Source() const {
    if (!state_) {
      RefuseLiveDecisionInputs("AI decision update requires a selected actor");
    }
    return state_->RequireCurrent();
  }

  std::optional<FrameActorBinding> state_;
  std::size_t slot_ = 0;
};
}  // namespace

[[noreturn]] void RefuseLiveDecisionInputs(const char* message) {
  VS::Core::Errorf("ai", "%s", message);
  std::abort();
}

std::size_t LiveDecisionListHead() {
  return static_cast<std::size_t>(VS::Actors::LiveActorIdentityAt(0));
}

std::optional<int> LiveDecisionListId(std::size_t node) {
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
  const auto identity = static_cast<VS::Actors::SpawnedActor>(node);
  if (VS::Actors::ResolveLiveActorInstance(identity) == nullptr) {
    return std::nullopt;
  }
  const auto slot = VS::Actors::LiveActorSlot(identity);
  return slot ? std::optional(static_cast<int>(*slot)) : std::nullopt;
}

std::size_t LiveDecisionListNext(std::size_t node) {
  Require(node != 0, "AI decision successor requires a list node");
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
  const auto identity = static_cast<VS::Actors::SpawnedActor>(node);
  const auto* actor = VS::Actors::ResolveLiveActorInstance(identity);
  return actor != nullptr ? static_cast<std::size_t>(actor->next) : 0;
}

void ResetLiveDecisionMovement(State& state, std::uint8_t area) {
  std::memset(&state, 0, kClearedHeaderBytes);
  state.movement_target = kCandidateTargetSlots;
  state.saved_destination.word = UINT32_MAX;
  state.ground_area = area;
  state.reserved154_area = area;
}

std::optional<int> TryExecuteCheckedLiveActionCandidate(
    VS::Battle::Ai::FrameContext& frame, State* state,
    VS::Battle::Ai::ActionCandidateRecord* candidate) {
  if (state == nullptr || candidate == nullptr) {
    VS::Core::Debugf("ai", "AI action execution requires state and candidate");
    return std::nullopt;
  }
  LiveExecution world(frame, *state);
  const auto handle = world.Handle(candidate);
  if (!handle) return std::nullopt;
  return TryExecuteActionCandidate(world, handle.value());
}

std::optional<int> TryExecuteCheckedLivePlannedActions(
    VS::Battle::Ai::FrameContext& frame, State* state) {
  if (state == nullptr) {
    VS::Core::Debugf("ai", "AI planned execution requires an actor state");
    return std::nullopt;
  }
  LiveExecution world(frame, *state);
  return TryExecutePlannedActions(world);
}

int TryExecuteLiveActionCandidate(
    VS::Battle::Ai::FrameContext& frame, State* state,
    VS::Battle::Ai::ActionCandidateRecord* candidate) {
  return RequireDecisionValue(
      TryExecuteCheckedLiveActionCandidate(frame, state, candidate),
      "AI candidate execution refused its inputs");
}

int TryExecuteLivePlannedActions(VS::Battle::Ai::FrameContext& frame,
                                 State* state) {
  return RequireDecisionValue(TryExecuteCheckedLivePlannedActions(frame, state),
                              "AI planned execution refused its inputs");
}

bool UpdateCheckedLiveActorDecisions(VS::Battle::Ai::FrameContext& frame) {
  if (!frame.roster) {
    VS::Core::Debugf("ai", "AI decision roster is unavailable: %s",
                     frame.roster.error().c_str());
    return false;
  }
  LiveDecisions world(frame);
  return UpdateActorDecisions(world);
}

void UpdateLiveActorDecisions(VS::Battle::Ai::FrameContext& frame) {
  Require(UpdateCheckedLiveActorDecisions(frame),
          "AI decision update refused its inputs");
}
}  // namespace VS::Battle::Ai
