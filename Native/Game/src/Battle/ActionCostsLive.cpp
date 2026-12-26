// Hand-maintained (tools/port/owned.csv).
#include "Battle/ActionCostsLive.hpp"

#include <array>
#include <bit>
#include <cstdlib>
#include <iterator>
#include <optional>
#include <vector>

#include "Battle/Action.hpp"
#include "Battle/ActionCatalogLive.hpp"
#include "Battle/ActionCosts.hpp"
#include "Battle/ActionFlow.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Damage.hpp"
#include "Content/ActionCatalog.hpp"
#include "Content/DataStore.hpp"
#include "Core/Diagnostics.hpp"

namespace VS::Battle {
namespace {
[[noreturn]] void Refuse() {
  VS::Core::Errorf(
      "battle",
      "Action cost refused missing used state/index or unsupported "
      "weapon resource type/cost (#352; only 1..4 or 0/0 supported)");
  std::abort();
}
template <typename T>
T Checked(std::optional<T> value) {
  if (!value) Refuse();
  return value.value();
}
class LiveCostActor final : public ActionCostActor {
 public:
  explicit LiveCostActor(VS::Battle::ActorStats* actor) : actor_(actor) {}
  ActionResources Resources() override {
    return {actor_->current_hp,
            actor_->current_mp,
            actor_->risk,
            actor_->weapon.current_pp,
            static_cast<std::uint8_t>(actor_->weapon.action_type),
            static_cast<std::uint8_t>(actor_->weapon.risk)};
  }
  void Pay(CostResource resource, std::int32_t value) override {
    switch (resource) {
      case CostResource::kMp:
        actor_->current_mp = value;
        break;
      case CostResource::kRisk:
        actor_->risk = static_cast<std::uint16_t>(value);
        break;
      case CostResource::kHp:
        actor_->current_hp = value;
        break;
      case CostResource::kWeaponPp:
        actor_->weapon.current_pp = static_cast<std::uint16_t>(value);
        break;
      case CostResource::kNone:
        break;
    }
  }
  std::uint32_t RecoveryTimer() override {
    return actor_->action_recovery_timer;
  }
  void SetRecoveryTimer(std::uint32_t value) override {
    actor_->action_recovery_timer = value;
  }
  std::uint8_t RecoveryBonus() override { return actor_->recovery_delay_bonus; }
  std::uint16_t WeaponRecoveryDelay() override {
    return actor_->weapon.recovery_delay;
  }
  std::uint32_t Statuses() override {
    return static_cast<std::uint32_t>(actor_->statuses);
  }

 private:
  VS::Battle::ActorStats* actor_;
};
class LiveCostDefinition final : public ActionCostDefinition {
 public:
  LiveCostDefinition(std::uint32_t action, const Content::ActionRule& rule)
      : action_(action), rule_(rule) {}
  std::uint8_t Type() override { return rule_.kind; }
  std::uint32_t Cost() override { return rule_.cost; }
  std::uint16_t RecoveryDelay() override { return rule_.recovery_delay; }
  bool Unlocked() override {
    return VS::Battle::LiveActionUnlocked(static_cast<int>(action_));
  }

 private:
  std::uint32_t action_;
  const Content::ActionRule& rule_;
};
VS::Battle::Actor* ActorAt(int slot) {
  if (slot < 0 ||
      static_cast<std::size_t>(slot) >= std::size(VS::Battle::actors)) {
    return nullptr;
  }
  return VS::Battle::actors[slot];
}
class LiveCostWorld final : public ActionCostWorld {
 public:
  LiveCostWorld() : definitions_(DefinitionCount()) {}
  // A captured chain step replaces the live action state for previews.
  explicit LiveCostWorld(const std::optional<ActionQueueInputs>& queue)
      : definitions_(DefinitionCount()), captured_(true), queue_(queue) {}
  ActionCostDefinition* Definition(std::uint32_t action) override {
    if (action >= definitions_.size()) return nullptr;
    auto& entry = definitions_.at(action);
    if (!entry) {
      const auto* rule = LiveActionRule(static_cast<int>(action));
      if (rule == nullptr) return nullptr;
      entry.emplace(action, *rule);
    }
    return &entry.value();
  }
  std::optional<ActionCostActor*> Actor(int slot) override {
    auto* actor = ActorAt(slot);
    if (actor == nullptr) return std::nullopt;
    if (actor->stats == nullptr) return nullptr;
    return &actor_.emplace(actor->stats);
  }
  std::optional<std::uint32_t> ChainStep() override {
    if (captured_) {
      return queue_ ? std::optional{queue_->chain_step} : std::nullopt;
    }
    return VS::Battle::actionState
               ? std::optional{VS::Battle::actionState->chain_step}
               : std::nullopt;
  }
  std::optional<std::uint32_t> WeaponDrawn(int slot) override {
    auto* actor = ActorAt(slot);
    return actor
               ? std::optional{static_cast<std::uint32_t>(actor->weapon_drawn)}
               : std::nullopt;
  }

 private:
  static std::size_t DefinitionCount() {
    const auto* store = Content::DataStore::Get();
    const auto* catalog = store != nullptr ? store->Actions() : nullptr;
    return catalog != nullptr
               ? catalog->actions.size() + catalog->native_actions.size()
               : 0;
  }
  std::vector<std::optional<LiveCostDefinition>> definitions_;
  std::optional<LiveCostActor> actor_;
  bool captured_ = false;
  std::optional<ActionQueueInputs> queue_;
};
ActionCost EvaluateLiveCost(std::uint32_t action, VS::Battle::ActorStats* actor,
                            int update, LiveCostWorld& world) {
  std::optional<LiveCostActor> owner;
  if (actor != nullptr) owner.emplace(actor);
  return Checked(ActionCostAndAvailability(
      action, owner ? &owner.value() : nullptr, update, world));
}
}  // namespace

ActionCost LiveActionCost(std::uint32_t action, VS::Battle::ActorStats* actor,
                          int update) {
  LiveCostWorld world;
  return EvaluateLiveCost(action, actor, update, world);
}

// decomp: getActionCost (src/BATTLE/BATTLE.PRG/146C.c:12913; was
// _getActionCost), WORD3.
std::uint32_t LiveActionCostAndAvailability(std::uint32_t action,
                                            VS::Battle::ActorStats* actor,
                                            int update) {
  const auto* rule = LiveActionRule(action);
  if (rule == nullptr || rule->cost > UINT8_MAX) {
    Core::Errorf("battle",
                 "Action %u requires a published original-byte cost for WORD3",
                 action);
    std::abort();
  }
  return LiveActionCost(action, actor, update).Packed();
}
ActionCost CapturedActionCost(std::uint32_t action,
                              VS::Battle::ActorStats* actor, int update,
                              const std::optional<ActionQueueInputs>& queue) {
  LiveCostWorld world(queue);
  return EvaluateLiveCost(action, actor, update, world);
}
// decomp: func_80085978 (src/BATTLE/BATTLE.PRG/146C.c:13005), VOID2.
void LivePreviewActorActionCost(int action, int slot) {
  LiveCostWorld world;
  if (!PreviewActorActionCost(action, slot, world)) Refuse();
}
// decomp: func_800859B4 (src/BATTLE/BATTLE.PRG/146C.c:13010), VOID3.
void LiveAddActionRecoveryDelay(std::uint32_t action,
                                VS::Battle::ActorStats* actor, int execute) {
  LiveCostWorld world;
  std::optional<LiveCostActor> owner;
  if (actor != nullptr) owner.emplace(actor);
  if (!AddActionRecoveryDelay(action, owner ? &owner.value() : nullptr, execute,
                              world)) {
    Refuse();
  }
}
// decomp: vs_battle_getActionFlags (src/BATTLE/BATTLE.PRG/146C.c:15436), INT2.
int LiveActorActionRestrictionFlags(int slot, int action) {
  LiveCostWorld world;
  return static_cast<int>(
      Checked(ActorActionRestrictionFlags(slot, action, world)));
}
}  // namespace VS::Battle
