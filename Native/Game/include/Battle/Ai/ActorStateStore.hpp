#pragma once

#include <expected>
#include <memory>
#include <string>
#include <unordered_map>

#include "Actors/ActorInstances.hpp"

namespace VS::Battle::Ai {
struct ActorAiState;

class ActorStateStore {
 public:
  ActorStateStore();
  ~ActorStateStore();
  ActorStateStore(const ActorStateStore&) = delete;
  ActorStateStore& operator=(const ActorStateStore&) = delete;

  [[nodiscard]] std::expected<ActorAiState*, std::string> Create(
      Actors::SpawnedActor actor);
  [[nodiscard]] ActorAiState* Find(Actors::SpawnedActor actor) const;
  [[nodiscard]] std::expected<void, std::string> Retire(
      Actors::SpawnedActor actor, const ActorAiState* expected);
  [[nodiscard]] bool Owns(const ActorAiState* state) const;
  void Clear();

 private:
  std::unordered_map<Actors::SpawnedActor, std::unique_ptr<ActorAiState>>
      actors_;
};

[[nodiscard]] ActorStateStore& LiveActorStateStore();
void ResetLiveActorStateStore();
}  // namespace VS::Battle::Ai
