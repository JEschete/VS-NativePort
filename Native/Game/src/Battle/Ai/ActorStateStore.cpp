#include "Battle/Ai/ActorStateStore.hpp"

#include <algorithm>
#include <expected>
#include <memory>
#include <string>
#include <utility>

#include "Actors/ActorSpawningLive.hpp"
#include "Battle/Ai/ActorState.hpp"
#include "Battle/Ai/AiState.hpp"
#include "Battle/Ai/SceneStateStore.hpp"

namespace VS::Battle::Ai {
ActorStateStore::ActorStateStore() = default;
ActorStateStore::~ActorStateStore() = default;

std::expected<ActorAiState*, std::string> ActorStateStore::Create(
    Actors::SpawnedActor actor) {
  if (actor == Actors::SpawnedActor::kNone) {
    return std::unexpected("AI storage requires an actor identity");
  }
  if (actors_.contains(actor)) {
    return std::unexpected("Actor already owns AI storage");
  }
  auto state = std::make_unique<ActorAiState>();
  const auto entry = actors_.emplace(actor, std::move(state)).first;
  return entry->second.get();
}

ActorAiState* ActorStateStore::Find(Actors::SpawnedActor actor) const {
  const auto entry = actors_.find(actor);
  return entry != actors_.end() ? entry->second.get() : nullptr;
}

std::expected<void, std::string> ActorStateStore::Retire(
    Actors::SpawnedActor actor, const ActorAiState* expected) {
  const auto entry = actors_.find(actor);
  if (entry == actors_.end() || entry->second.get() != expected) {
    return std::unexpected("AI storage does not belong to the expected actor");
  }
  actors_.erase(entry);
  return {};
}

bool ActorStateStore::Owns(const ActorAiState* state) const {
  return state != nullptr &&
         std::ranges::any_of(actors_, [state](const auto& entry) {
           return entry.second.get() == state;
         });
}

void ActorStateStore::Clear() { actors_.clear(); }

void ResetLiveActorStateStore() {
  ResetLiveSceneStateStore();
  auto& store = LiveActorStateStore();
  for (auto*& state : actorAiStates) {
    if (store.Owns(state)) state = nullptr;
  }
  Actors::InvalidateLiveActorAiBindings();
  store.Clear();
}
}  // namespace VS::Battle::Ai
