#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstddef>
#include <cstdint>
#include <optional>

#include "Battle/Ai/FrameUpdateLive.hpp"

namespace VS::Battle::Ai {
struct FrameContext;
struct ActorAiState;
struct ActionCandidateRecord;

[[noreturn]] void RefuseLiveDecisionInputs(const char* message);

template <typename T>
T RequireDecisionValue(const std::optional<T>& value, const char* message) {
  if (!value) RefuseLiveDecisionInputs(message);
  return value.value();
}

std::size_t LiveDecisionListHead();
std::optional<int> LiveDecisionListId(std::size_t node);
std::size_t LiveDecisionListNext(std::size_t node);

template <typename World>
class LiveDecisionList : public LiveFrameWorld<World> {
 public:
  using LiveFrameWorld<World>::LiveFrameWorld;

  // Cursors index this query's captured order, not live actor identities.
  std::size_t ActorHead() const override {
    return this->Frame().RosterInputs().order.count != 0 ? 1 : 0;
  }
  std::optional<int> ActorId(std::size_t node) const override {
    const auto ids = this->Frame().RosterInputs().order.Ids();
    if (node == 0 || node > ids.size()) return std::nullopt;
    return ids[node - 1];
  }
  std::size_t ActorNext(std::size_t node) const override {
    const auto count = this->Frame().RosterInputs().order.count;
    if (node == 0 || node > count) {
      RefuseLiveDecisionInputs(
          "AI roster cursor is outside its captured order");
    }
    return node < count ? node + 1 : 0;
  }
};

std::optional<int> TryExecuteCheckedLiveActionCandidate(
    VS::Battle::Ai::FrameContext& frame, VS::Battle::Ai::ActorAiState* state,
    VS::Battle::Ai::ActionCandidateRecord* candidate);
std::optional<int> TryExecuteCheckedLivePlannedActions(
    VS::Battle::Ai::FrameContext& frame, VS::Battle::Ai::ActorAiState* state);
int TryExecuteLiveActionCandidate(
    VS::Battle::Ai::FrameContext& frame, VS::Battle::Ai::ActorAiState* state,
    VS::Battle::Ai::ActionCandidateRecord* candidate);
int TryExecuteLivePlannedActions(VS::Battle::Ai::FrameContext& frame,
                                 VS::Battle::Ai::ActorAiState* state);
bool UpdateCheckedLiveActorDecisions(VS::Battle::Ai::FrameContext& frame);
void UpdateLiveActorDecisions(VS::Battle::Ai::FrameContext& frame);
void ResetLiveDecisionMovement(VS::Battle::Ai::ActorAiState& state,
                               std::uint8_t area);
}  // namespace VS::Battle::Ai
