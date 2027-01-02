// Hand-maintained (tools/port/owned.csv).
#include "Effects/EffectInstancesLive.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>

#include "Core/Log.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Effects/BehaviorId.hpp"
#include "Effects/Behaviors.hpp"
#include "Effects/EffectInstances.hpp"
#include "Effects/ParticlePoolLive.hpp"
#include "Effects/Particles.hpp"
#include "Effects/PrimaryEffectLive.hpp"
#include "Effects/Runtime.hpp"
#include "Effects/SpawnRequest.hpp"

namespace VS::Effects {
namespace {
using Instance = LiveEffectInstance;
using Slot = LiveRendererSlot;
using Spawn = LiveEffectSpawnRequest;

std::uint64_t refusedCalls = 0;

void Refuse(std::string_view call, std::string_view reason) {
  if (std::has_single_bit(++refusedCalls)) {
    VS::Core::LogWarn("effects",
                      "effect instance: {} refused: {} ({} refusals)", call,
                      reason, refusedCalls);
  }
}

// Whether the spawn request and its four endpoints are present.
[[nodiscard]] bool Usable(const Spawn* spawn, std::string_view call) {
  if (spawn == nullptr || spawn->source == nullptr ||
      spawn->emit_from == nullptr || spawn->target == nullptr ||
      spawn->emit_to == nullptr) {
    Refuse(call, "no spawn request or endpoint");
    return false;
  }
  return true;
}

class LiveStart final : public EffectInstanceStart {
 public:
  LiveStart(const Spawn& spawn, Instance& instance)
      : spawn_(&spawn), instance_(&instance) {}

  void Begin(const EffectInstanceIdentity& identity) override {
    instance_->parent = spawn_->parent;
    instance_->particle_count = 0;
    instance_->priority = static_cast<char>(identity.priority);
    instance_->script_index = identity.script_index;
    instance_->script = spawn_->script;
    std::ranges::fill(instance_->registers, char{0});
    instance_->token = identity.token;
    instance_->child_count = 0;
    instance_->frame = 0;
    instance_->particles = nullptr;
  }
  void ClearTransform(std::size_t transform) override {
    // 5BF94.c:4655-4666 clears all but the position's x, y and z.
    LiveTransformSlot& slot = std::span(instance_->transforms)[transform];
    slot.rotation = {};
    slot.flags = 0;
    slot.reserved_8 = 0;
    slot.reserved_c = 0;
    slot.frame = 0;
    slot.reserved_10 = {};
    slot.position.pad = 0;
    slot.reserved_2c = {};
    slot.actor = 0;
    slot.bone = 0;
    slot.target_actor = 0;
    slot.target_bone = 0;
  }
  void TakeEndpoints() override {
    LiveEffectInstanceTargets& context = instance_->context;
    context.source = *spawn_->source;
    context.emit_from = *spawn_->emit_from;
    context.target = *spawn_->target;
    context.emit_to = *spawn_->emit_to;
    context.timeline = nullptr;
    context.renderer = nullptr;
    context.parameter = 0;
    context.combat_action = spawn_->combat_action;
  }

 private:
  const Spawn* spawn_;
  Instance* instance_;
};

[[nodiscard]] EffectSpawn SpawnOf(const Spawn& spawn) {
  return {.priority = spawn.priority,
          .script_index = spawn.script_index,
          .token = spawn.token};
}

void Start(const Spawn& spawn, Instance& instance) {
  LiveStart start(spawn, instance);
  InitEffectInstance(SpawnOf(spawn), start);
}

// The renderers of the instance it targets.
class LiveRendererChain final : public RendererChain {
 public:
  LiveRendererChain() = default;
  explicit LiveRendererChain(Instance& instance) : instance_(&instance) {}

  void Target(Instance& instance) { instance_ = &instance; }

  Slot* First() override { return instance_->context.renderer; }
  void SetFirst(Slot* slot) override { instance_->context.renderer = slot; }
  Slot* Next(Slot& slot) override { return slot.next; }
  void SetNext(Slot& slot, Slot* next) override { slot.next = next; }
  Slot* NewSlot(BehaviorId behavior) override {
    void* storage = Core::Memory::AllocateLiveFromHighEnd(sizeof(Slot));
    if (storage == nullptr) {
      return nullptr;
    }
    return std::construct_at(
        static_cast<Slot*>(storage),
        Slot{.next = nullptr, .behavior = behavior, .state = {}});
  }
  void Run(Slot& slot, RendererCommand command,
           std::int32_t parameters) override {
    static_cast<void>(RunBehavior(slot.behavior, slot, command, parameters));
  }
  void Free(Slot& slot) override {
    slot.state.Release();
    Core::Memory::FreeLiveFromHighEnd(&slot);
  }

 private:
  Instance* instance_ = nullptr;
};

class LiveInstanceChain final : public EffectInstanceChain {
 public:
  explicit LiveInstanceChain(Instance*& first, const Spawn* spawn = nullptr)
      : first_(&first), spawn_(spawn) {}

  Instance* First() override { return *first_; }
  void SetFirst(Instance* instance) override { *first_ = instance; }
  Instance* Next(Instance& instance) override { return instance.next; }
  void SetNext(Instance& instance, Instance* next) override {
    instance.next = next;
  }
  std::uint8_t PriorityOf(Instance& instance) override {
    return static_cast<std::uint8_t>(instance.priority);
  }
  Instance* StartInstance() override {
    if (spawn_ == nullptr) {
      return nullptr;
    }
    void* storage = Core::Memory::AllocateLiveFromHighEnd(sizeof(Instance));
    if (storage == nullptr) {
      return nullptr;
    }
    Instance* instance = std::construct_at(static_cast<Instance*>(storage));
    Start(*spawn_, *instance);
    return instance;
  }
  void ReleaseParticles(Instance& instance) override {
    LiveReleaseAllEffectParticles(&instance);
  }
  RendererChain& Renderers(Instance& instance) override {
    renderers_.Target(instance);
    return renderers_;
  }
  void ReleaseToken(Instance& instance) override {
    // All successfully spawned targets of one request share a single token.
    if (instance.token == 0) return;
    for (const Instance* other = First(); other; other = other->next) {
      if (other->token == instance.token) return;
    }
    LiveReleaseEffectToken(static_cast<int>(instance.token));
  }
  void Free(Instance& instance) override {
    if (currentInstance == &instance) currentInstance = nullptr;
    Core::Memory::FreeLiveFromHighEnd(&instance);
  }

 private:
  Instance** first_;
  const Spawn* spawn_;
  LiveRendererChain renderers_;
};

using Create = Instance* (*)(std::int32_t, EffectInstanceChain&);

[[nodiscard]] Instance* CreateOn(Instance*& first, Spawn* spawn, Create create,
                                 std::string_view call) {
  if (!Usable(spawn, call)) {
    return nullptr;
  }
  LiveInstanceChain chain(first, spawn);
  return create(spawn->priority, chain);
}

// An instance's renderers, as a frame updates them.
class LiveRendererUpdates final : public EffectRendererUpdates {
 public:
  Slot* FirstRenderer(Instance& instance) override {
    return instance.context.renderer;
  }
  Slot* NextRenderer(Slot& slot) override { return slot.next; }
  bool UpdateRenderer(Slot& slot) override {
    return LiveUpdateEffectRenderer(slot);
  }
  void DetachRenderer(Instance& instance, Slot& slot) override {
    LiveDetachEffectRenderer(&instance, &slot);
  }
};
}  // namespace

void RendererState::Release() {
  if (payload_ != nullptr) {
    Core::Memory::FreeLiveFromHighEnd(payload_);
  }
  Forget();
}

void LiveInitEffectInstance(LiveEffectSpawnRequest* spawn_request,
                            LiveEffectInstance* instance) {
  if (instance == nullptr) {
    Refuse("init", "no effect instance");
    return;
  }
  if (Usable(spawn_request, "init")) {
    Start(*spawn_request, *instance);
  }
}

LiveEffectInstance* LiveCreatePrimaryEffectInstance(
    LiveEffectSpawnRequest* spawn_request) {
  return CreateOn(primaryInstances, spawn_request, &CreatePrimaryEffectInstance,
                  "create primary");
}

LiveEffectInstance* LiveCreateSecondaryEffectInstance(
    LiveEffectSpawnRequest* spawn_request) {
  return CreateOn(secondaryInstances, spawn_request,
                  &CreateSecondaryEffectInstance, "create secondary");
}

void LiveDestroyPrimaryEffectInstance(LiveEffectInstance* instance) {
  if (instance == nullptr) {
    Refuse("destroy primary", "no effect instance");
    return;
  }
  LiveInstanceChain chain(primaryInstances);
  DestroyPrimaryEffectInstance(*instance, chain);
}

void LiveDestroySecondaryEffectInstance(LiveEffectInstance* instance) {
  if (instance == nullptr) {
    Refuse("destroy secondary", "no effect instance");
    return;
  }
  LiveInstanceChain chain(secondaryInstances);
  DestroySecondaryEffectInstance(*instance, chain);
}

void LiveSetSecondaryEffectPhase(int phase, LiveEffectInstance* instance) {
  const std::optional<SecondaryEffectPhase> known =
      ToSecondaryEffectPhase(phase);
  if (instance == nullptr || !known) {
    Refuse("secondary phase", "no effect instance or an unknown phase");
    return;
  }
  SetSecondaryEffectPhase(instance->context.phase, *known);
}

LiveRendererSlot* LiveAttachEffectRenderer(LiveEffectInstance* instance,
                                           BehaviorId behavior,
                                           int renderer_parameters) {
  if (instance == nullptr || !behavior.Valid()) {
    Refuse("attach renderer", "no effect instance or behavior");
    return nullptr;
  }
  LiveRendererChain renderers(*instance);
  return AttachEffectRenderer(renderers, behavior, renderer_parameters);
}

void LiveDetachEffectRenderer(LiveEffectInstance* instance,
                              LiveRendererSlot* slot) {
  if (instance == nullptr || slot == nullptr) {
    Refuse("detach renderer", "no effect instance or renderer slot");
    return;
  }
  LiveRendererChain renderers(*instance);
  if (!DetachEffectRenderer(renderers, *slot)) {
    Refuse("detach renderer", "a slot the instance does not hold");
  }
}

bool LiveUpdateEffectRenderer(LiveRendererSlot& slot) {
  if (!slot.behavior.Valid()) {
    Refuse("renderer update", "the slot has no behavior; detached");
    return false;
  }
  return RunBehavior(slot.behavior, slot, RendererCommand::kUpdate, 0);
}

void LiveUpdateEffectRenderers(LiveEffectInstance* instance) {
  if (instance == nullptr) {
    Refuse("update renderers", "no effect instance");
    return;
  }
  LiveRendererUpdates renderers;
  UpdateEffectRenderers(*instance, renderers);
}
}  // namespace VS::Effects
