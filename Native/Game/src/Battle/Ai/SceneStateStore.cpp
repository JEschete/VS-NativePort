#include "Battle/Ai/SceneStateStore.hpp"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "Actors/ActorSpawningLive.hpp"
#include "Battle/Ai/ActorState.hpp"
#include "Battle/Ai/ActorStateStore.hpp"
#include "Battle/Ai/AiState.hpp"
#include "Battle/Ai/OrbitingBoss.hpp"

namespace VS::Battle::Ai {
namespace {
void AdvanceGeneration(std::uint64_t& generation) {
  if (++generation == 0) ++generation;
}
}  // namespace

struct SceneStateStore::OverrideSlot {
  // Backing storage survives retirement within the scene, not its generation.
  std::optional<ActorAiState> source;
  ActorAiState* parent = nullptr;
  std::optional<Actors::ActorAiBinding> owner;
  std::uint64_t generation = 0;
};

SceneStateStore::SceneStateStore() = default;
SceneStateStore::~SceneStateStore() = default;

std::expected<ActorAiState*, std::string> SceneStateStore::CreateOverride(
    ActorAiState& parent, std::optional<Actors::ActorAiBinding> owner) {
  OverrideSlot* available = nullptr;
  for (const auto& slot : overrides_) {
    if (slot->source && slot->parent == &parent) {
      return std::unexpected("Actor already owns a navigation override");
    }
    if (!slot->source && available == nullptr) available = slot.get();
  }
  if (available == nullptr) {
    overrides_.push_back(std::make_unique<OverrideSlot>());
    available = overrides_.back().get();
  }
  AdvanceGeneration(override_generation_);
  available->parent = &parent;
  available->owner = owner;
  available->generation = override_generation_;
  return &available->source.emplace();
}

std::optional<NavigationOverrideBinding> SceneStateStore::CaptureOverride(
    const ActorAiState* source) const {
  if (source == nullptr) return std::nullopt;
  for (std::size_t index = 0; index < overrides_.size(); ++index) {
    const auto& slot = *overrides_[index];
    if (slot.source && &*slot.source == source) {
      return NavigationOverrideBinding{index, slot.generation, slot.parent};
    }
  }
  return std::nullopt;
}

std::optional<NavigationOverrideView> SceneStateStore::ResolveOverride(
    const NavigationOverrideBinding& binding) const {
  if (binding.storage_index >= overrides_.size()) return std::nullopt;
  auto& slot = *overrides_[binding.storage_index];
  if (!slot.source || slot.generation != binding.generation ||
      slot.parent != binding.parent) {
    return std::nullopt;
  }
  return NavigationOverrideView{&*slot.source, slot.parent, slot.owner};
}

bool SceneStateStore::RetireOverride(const NavigationOverrideBinding& binding) {
  if (!ResolveOverride(binding)) return false;
  auto& slot = *overrides_[binding.storage_index];
  slot.source.reset();
  slot.parent = nullptr;
  slot.owner.reset();
  return true;
}

void SceneStateStore::ClearOverrides() { overrides_.clear(); }

ArenaOrbitState* SceneStateStore::PublishArena(std::int16_t cooldown) {
  auto arena = std::make_unique<ArenaOrbitState>();
  arena->cooldown = cooldown;
  AdvanceGeneration(arena_generation_);
  arena_ = std::move(arena);
  return arena_.get();
}

ArenaOrbitState* SceneStateStore::Arena() const { return arena_.get(); }

std::uint64_t SceneStateStore::ArenaGeneration() const {
  return arena_generation_;
}

void SceneStateStore::ReleaseArena() {
  AdvanceGeneration(arena_generation_);
  arena_.reset();
}

void SceneStateStore::Clear() {
  ReleaseArena();
  ClearOverrides();
}

void ResetLiveSceneStateStore() {
  auto& scene = LiveSceneStateStore();
  auto& actors = LiveActorStateStore();
  for (std::size_t slot = 0; slot < Actors::kSpawnActorSlots; ++slot) {
    auto* state = actors.Find(Actors::LiveActorIdentityAt(slot));
    if (state != nullptr && scene.CaptureOverride(static_cast<ActorAiState*>(
                                state->native_pointer_18c))) {
      state->native_pointer_18c = nullptr;
    }
  }
  if (arenaOrbit == scene.Arena()) arenaOrbit = nullptr;
  scene.Clear();
}
}  // namespace VS::Battle::Ai
