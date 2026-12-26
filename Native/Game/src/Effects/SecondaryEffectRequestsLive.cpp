// Hand-maintained (tools/port/owned.csv).
#include "Effects/SecondaryEffectRequestsLive.hpp"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <utility>

#include "Actors/Location.hpp"
#include "Actors/SkeletonLive.hpp"
#include "Battle/Action.hpp"
#include "Battle/ActionCatalogLive.hpp"
#include "Battle/ActionFlow.hpp"
#include "Battle/ActionOutcomesLive.hpp"
#include "Battle/ActionPreviewLive.hpp"
#include "Battle/CombatActionLive.hpp"
#include "Battle/Hit.hpp"
#include "Content/DataStore.hpp"
#include "Core/Log.hpp"
#include "Effects/ActionRequest.hpp"
#include "Effects/EffectRuntimeLive.hpp"
#include "Effects/Runtime.hpp"
#include "Effects/SecondaryEffectRequests.hpp"
#include "Legacy/Psx.hpp"

using VS::Battle::ActionRequestRecord;

namespace VS::Effects {
namespace {
std::uint64_t refusals = 0;

void Refuse(const char* what) {
  if (std::has_single_bit(++refusals)) {
    VS::Core::LogWarn("effects",
                      "Secondary effect request refused: {} ({} refusals)",
                      what, refusals);
  }
}

[[nodiscard]] ImpactTarget LiveImpactTarget(const VS::Battle::HitResult& hit) {
  // Position hits keep their sign-extended z and w halfwords in the 32-bit HP
  // and MP fields (#593); actor hits' pending amounts are not read here.
  return {.actor = hit.target.target_actor,
          .limb = hit.target.target_limb,
          .threshold = hit.target.hit_threshold,
          .impact = hit.target.impact_kind,
          .hp = static_cast<std::int16_t>(hit.target.hp),
          .mp = static_cast<std::int16_t>(hit.target.mp),
          .at_position = hit.targets_position != 0};
}

[[nodiscard]] LiveActionEffectTarget LiveEndpoint(
    const EffectEndpoint& endpoint) {
  LiveActionEffectTarget target{};
  target.type = static_cast<std::uint16_t>(endpoint.kind);
  target.color_preset = endpoint.color_preset;
  if (endpoint.kind == EffectEndpointKind::kActor) {
    target.SetActor({.actor = endpoint.actor,
                     .event_actor_slot = endpoint.slot,
                     .part = endpoint.part,
                     .reserved3 = 0});
  } else {
    target.position.vx = endpoint.position.x;
    target.position.vy = endpoint.position.y;
    target.position.vz = endpoint.position.z;
    target.position.pad = endpoint.position.w;
  }
  return target;
}

class LiveWorld final : public ActionImpactWorld {
 public:
  explicit LiveWorld(Battle::CombatActionId action = {}) : action_(action) {
    if (const auto* result = Battle::FindLiveCombatAction(action)) {
      native_ = *result;
    }
  }
  void Begin(const SingleTargetEffectRequest& request,
             std::int32_t parameter) override {
    LiveActionEffectRequest live{};
    live.effect_id = request.effect_id;
    live.count = 1;
    live.other_count = 0;
    live.source = LiveEndpoint(request.source);
    live.targets[0] = LiveEndpoint(request.target);
    static_cast<void>(
        LiveBeginCombatSecondaryEffects(&live, parameter, action_));
  }
  std::uint32_t BusyFlags() override {
    return static_cast<std::uint32_t>(effectBusyFlags);
  }

  std::optional<QueuedEffectAction> QueuedAction() override {
    if (action_ != Battle::CombatActionId::kNone) {
      if (!native_ ||
          Battle::LiveCombatTarget(native_->source).targets_position) {
        Refuse("retired combat action source");
        return std::nullopt;
      }
      return QueuedEffectAction{
          .action_id = native_->intent.action,
          .affinity = native_->affinity,
          .source_actor = native_->source.changes.target,
          .target_count = static_cast<std::uint16_t>(native_->hits.size())};
    }
    const ActionRequestRecord* queued = Queued();
    if (queued == nullptr) return std::nullopt;
    return QueuedEffectAction{
        .action_id = queued->action_id,
        .affinity = static_cast<std::uint8_t>(queued->affinity),
        .source_actor = queued->primary_target.target.target_actor,
        .target_count = queued->target_count};
  }
  std::optional<ImpactTarget> QueuedTarget(std::size_t index) override {
    if (action_ != Battle::CombatActionId::kNone) {
      if (!native_ || index >= native_->hits.size()) {
        Refuse("missing combat action target");
        return std::nullopt;
      }
      const auto& hit = native_->hits.at(index);
      if (std::holds_alternative<Battle::CombatActorTarget>(hit.target) &&
          Battle::LiveCombatTarget(hit).targets_position) {
        Refuse("retired combat action target");
        return std::nullopt;
      }
      Battle::HitResult projected{};
      Battle::WriteLiveActionHit(Battle::ProjectLiveCombatHit(hit), projected);
      return LiveImpactTarget(projected);
    }
    const ActionRequestRecord* queued = Queued();
    if (queued == nullptr) return std::nullopt;
    if (index >= std::size(queued->targets)) {
      Refuse("queued target past the target array");
      return std::nullopt;
    }
    return LiveImpactTarget(queued->targets[index]);
  }
  std::optional<ActionImpactBinding> ImpactBinding(
      std::int32_t action) override {
    if (native_) {
      return ActionImpactBinding{kDefaultHitEffect,
                                 native_->hit_prerequisites.front()};
    }
    const auto* rule = VS::Battle::LiveActionRule(action);
    if (rule == nullptr) {
      Refuse("missing action rule for hit effect");
      return std::nullopt;
    }
    const auto prerequisite = Content::HitAt(*rule, 0).prerequisite;
    if (rule->kind == Battle::kActionTypeBaseAttack) {
      return ActionImpactBinding{kDefaultHitEffect, prerequisite};
    }
    const auto original =
        Content::DataStore::Get()->Actions()->LegacyId(rule->id);
    if (!original) return std::nullopt;
    return ActionImpactBinding{*original, prerequisite};
  }
  std::int32_t BoneTag(std::uint8_t actor, std::int32_t limb,
                       std::int32_t kind) override {
    return kind == kHitEffectBoneTagKind
               ? Actors::FindLiveActorBodyPartBone(actor, limb)
               : Actors::FindLiveActorBoneTag(actor, limb, kind);
  }
  void PlayWeaponHitSounds(std::int32_t attacker) override {
    static_cast<void>(Battle::PlayLiveWeaponHitSounds(attacker));
  }

 private:
  Battle::CombatActionId action_;
  std::optional<Battle::CombatActionResult> native_;
  static const ActionRequestRecord* Queued() {
    if (VS::Battle::actionState == nullptr) {
      Refuse("no action state");
      return nullptr;
    }
    constexpr std::uint32_t kQueueMask = 3;
    return &VS::Battle::actionState
                ->queue[VS::Battle::actionState->queue_index & kQueueMask];
  }
};
}  // namespace

// decomp: func_8006C4C4 (src/BATTLE/BATTLE.PRG/146C.c:1569)
void LiveQueueActionHitEffect(int effect_id, VS::Battle::HitResult* hit_result,
                              int target_limb) {
  if (hit_result == nullptr) {
    Refuse("null hit");
    return;
  }
  LiveWorld world;
  static_cast<void>(QueueActionHitEffect(
      static_cast<std::uint16_t>(effect_id), LiveImpactTarget(*hit_result),
      static_cast<std::uint8_t>(target_limb), world));
}

// decomp: func_8006C84C (src/BATTLE/BATTLE.PRG/146C.c:1686)
int LiveQueueActionImpactEffects(int attacker_index) {
  LiveWorld world(Battle::CurrentLiveCombatAction());
  return QueueActionImpactEffects(attacker_index, world);
}

// decomp: func_8006F450 (src/BATTLE/BATTLE.PRG/146C.c:2874)
void LiveSpawnGroundPlaneImpactEffect(
    std::uint16_t* world_position_components) {
  if (world_position_components == nullptr) {
    Refuse("null ground position");
    return;
  }
  constexpr std::size_t kZ = 2;
  LiveWorld sink;
  SpawnGroundPlaneImpactEffect(
      static_cast<std::int16_t>(world_position_components[0]),
      static_cast<std::int16_t>(world_position_components[kZ]), sink);
}

// decomp: func_8006F4B0 (src/BATTLE/BATTLE.PRG/146C.c:2890)
void LiveSpawnTrapTileEffect(VS::Actors::ActorLocation* actor_location) {
  if (actor_location == nullptr) {
    Refuse("null trap location");
    return;
  }
  LiveWorld sink;
  static_cast<void>(SpawnTrapTileEffect(
      {.tile_x =
           static_cast<std::uint8_t>(actor_location->packed_tile.target.tile_x),
       .tile_z =
           static_cast<std::uint8_t>(actor_location->packed_tile.target.tile_z),
       .height = actor_location->position.vy},
      sink));
}

// decomp: func_8006F848 (src/BATTLE/BATTLE.PRG/146C.c:3002)
void LiveSpawnAbilityLearnedEffect() {
  LiveWorld sink;
  SpawnAbilityLearnedEffect(sink);
}
}  // namespace VS::Effects
