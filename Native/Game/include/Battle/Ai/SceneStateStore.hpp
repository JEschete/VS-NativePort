#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "Actors/ActorInstances.hpp"

namespace VS::Battle::Ai {
struct ActorAiState;
struct ArenaOrbitState;

struct NavigationOverrideBinding {
  std::size_t storage_index = 0;
  std::uint64_t generation = 0;
  ActorAiState* parent = nullptr;
};

struct NavigationOverrideView {
  ActorAiState* source = nullptr;
  ActorAiState* parent = nullptr;
  std::optional<Actors::ActorAiBinding> owner;
};

class SceneStateStore {
 public:
  SceneStateStore();
  ~SceneStateStore();
  SceneStateStore(const SceneStateStore&) = delete;
  SceneStateStore& operator=(const SceneStateStore&) = delete;

  [[nodiscard]] std::expected<ActorAiState*, std::string> CreateOverride(
      ActorAiState& parent, std::optional<Actors::ActorAiBinding> owner);
  [[nodiscard]] std::optional<NavigationOverrideBinding> CaptureOverride(
      const ActorAiState* source) const;
  [[nodiscard]] std::optional<NavigationOverrideView> ResolveOverride(
      const NavigationOverrideBinding& binding) const;
  [[nodiscard]] bool RetireOverride(const NavigationOverrideBinding& binding);
  void ClearOverrides();

  [[nodiscard]] ArenaOrbitState* PublishArena(std::int16_t cooldown);
  [[nodiscard]] ArenaOrbitState* Arena() const;
  [[nodiscard]] std::uint64_t ArenaGeneration() const;
  void ReleaseArena();
  void Clear();

 private:
  struct OverrideSlot;
  std::vector<std::unique_ptr<OverrideSlot>> overrides_;
  std::uint64_t override_generation_ = 0;
  std::unique_ptr<ArenaOrbitState> arena_;
  std::uint64_t arena_generation_ = 0;
};

[[nodiscard]] SceneStateStore& LiveSceneStateStore();
void ResetLiveSceneStateStore();
}  // namespace VS::Battle::Ai
