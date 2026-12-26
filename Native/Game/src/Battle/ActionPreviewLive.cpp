// Hand-maintained (tools/port/owned.csv).
#include "Battle/ActionPreviewLive.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

#include "Actors/SkeletonLive.hpp"
#include "Battle/Action.hpp"
#include "Battle/ActionCameraSelectionLive.hpp"
#include "Battle/ActionCatalogLive.hpp"
#include "Battle/ActionCostsLive.hpp"
#include "Battle/ActionEffectDispatchLive.hpp"
#include "Battle/ActionFlow.hpp"
#include "Battle/ActionPreview.hpp"
#include "Battle/ActionResolution.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/FrameUpdateLive.hpp"
#include "Battle/AttackPrerequisitesLive.hpp"
#include "Battle/CombatActionLive.hpp"
#include "Battle/Damage.hpp"
#include "Battle/HitCalculationsLive.hpp"
#include "Battle/Sphere.hpp"
#include "Battle/SphereContainmentLive.hpp"
#include "Content/ActionCatalog.hpp"
#include "Content/DataStore.hpp"
#include "Core/Diagnostics.hpp"
#include "Field/SegmentCollisionLive.hpp"

using VS::Core::Math::SVECTOR;

using VS::Battle::ActionRequestRecord;
using VS::Battle::TargetVolume;

namespace VS::Battle {
namespace {
constexpr unsigned kEffectLaneBits = 2;
constexpr unsigned kReservedEffectShift = 28;
constexpr std::uint32_t kEffectLaneMask = 3;

void ReadHit(const HitResult& hit, ActionHit& value) {
  value.actor = hit.target.target_actor;
  value.limb = hit.target.target_limb;
  value.threshold = hit.target.hit_threshold;
  value.impact = hit.target.impact_kind;
  value.hp = hit.target.hp;
  value.mp = hit.target.mp;
  value.stat_changes = {hit.risk_change,         hit.strength_change,
                        hit.intelligence_change, hit.agility_change,
                        hit.max_hp_change,       hit.max_mp_change};
  value.remove_statuses = std::bit_cast<std::uint32_t>(hit.remove_statuses);
  value.inflict_statuses = std::bit_cast<std::uint32_t>(hit.inflict_statuses);
  const std::array<std::uint32_t, kReservedEffectShift / kEffectLaneBits> modes{
      hit.hp_effect,        hit.mp_effect,           hit.risk_effect,
      hit.strength_effect,  hit.intelligence_effect, hit.agility_effect,
      hit.max_hp_effect,    hit.max_mp_effect,       hit.stat_status_effect,
      hit.weapon_dp_effect, hit.weapon_pp_effect,    hit.armor_dp_effect,
      hit.shield_pp_effect, hit.source_result};
  value.effects = hit.reserved_bits28 << kReservedEffectShift;
  for (std::size_t index = 0; index < modes.size(); ++index) {
    value.effects |= modes[index] << (index * kEffectLaneBits);
  }
  value.limbs.resize(hit.limbs.size());
  for (std::size_t index = 0; index < hit.limbs.size(); ++index) {
    value.limbs[index] = {hit.limbs[index].effects.hp_change,
                          hit.limbs[index].effects.armor_dp_change};
  }
  value.equipment_changes = {hit.weapon_dp_change, hit.weapon_pp_change,
                             hit.armor_dp_change, hit.shield_pp_change};
  value.position_kind = hit.targets_position;
}
[[noreturn]] void Refuse() {
  VS::Core::Errorf("battle",
                   "Action preview/resolution refused used missing state "
                   "or index; world physical-auto damage and redirects "
                   "without an available source origin are unsupported");
  std::abort();
}
template <typename T>
T Checked(std::optional<T> value) {
  if (!value) Refuse();
  return value.value();
}
// A captured bone point as the live queries stored it: halfword components
// with no tag.
std::optional<ActionPoint> PointOf(
    const std::optional<Core::Math::Vec3>& point) {
  if (!point) return std::nullopt;
  return ActionPoint{.x = static_cast<std::int16_t>(point->x),
                     .y = static_cast<std::int16_t>(point->y),
                     .z = static_cast<std::int16_t>(point->z),
                     .tag = 0};
}
void ResolveLiveCompatibilityActionTargetsInContext(
    int action, ActionRequestRecord* result, ActionRequestRecord* source,
    int execute, const VS::Battle::Ai::FrameContext* frame,
    ResolutionContext& resolution);
ResolutionContext CaptureResolution(
    bool preview, const VS::Battle::Ai::FrameContext* frame = nullptr) {
  if (frame == nullptr) {
    return {.action_queue = CaptureLiveActionQueueInputs(), .preview = preview};
  }
  if (!frame->action_queue) {
    Core::Debugf("battle", "Framed action preview has no queue capture: %s",
                 frame->action_queue.error().c_str());
    return {.frame = frame, .preview = preview};
  }
  return {
      .action_queue = *frame->action_queue, .frame = frame, .preview = preview};
}
struct LiveActor final : ResolutionActor {
  explicit LiveActor(VS::Battle::ActorStats& value) : stats(value) {}
  VS::Battle::ActorStats& stats;
  std::uint8_t Slot() override { return stats.actor_id; }
  std::uint32_t DefaultLimb() override { return stats.default_target_limb; }
  std::size_t LimbCount() const override { return stats.limbs.size(); }
  bool Cancels() override { return stats.cancels_hit_results != 0; }
  bool HasBlade() override { return Items::HasEquipment(stats.weapon.blade); }
  std::uint8_t DamageType() override {
    return static_cast<std::uint8_t>(stats.weapon.damage_type);
  }
  std::array<std::int16_t, kActionAffinityCount> Affinities() override {
    std::array<std::int16_t, kActionAffinityCount> values{};
    std::copy_n(stats.weapon.class_affinity.affinities[0].begin(),
                values.size(), values.begin());
    return values;
  }
};
struct LiveDefinition final : ResolutionDefinition {
  explicit LiveDefinition(const VS::Content::ActionRule& value)
      : definition(value) {}
  const VS::Content::ActionRule& definition;
  std::size_t HitCount() const override { return definition.hits.size(); }
  ResolutionDescriptor Hit(int hit) override {
    const auto value =
        VS::Content::HitAt(definition, static_cast<std::size_t>(hit));
    return {value.prerequisite, value.stat_calculator, value.damage_type,
            value.affinity};
  }
  bool Redirects() override {
    return (definition.behavior & VS::Content::kBehaviorHitsFirstObstruction) !=
           0;
  }
  VS::Content::ActionCategoryPolicy Category() override {
    return definition.category.policy;
  }
  PreviewVolume Range() override {
    return {definition.range.shape, 1, 0, definition.range.extent, 0, {}};
  }
  // The original packs the area angle above its shape in one byte and reads
  // that byte as both.
  PreviewVolume Area() override {
    const auto packed = static_cast<std::uint8_t>(
        definition.area.shape | (definition.area.angle << kAreaAngleShift));
    return {packed, 1, 0, definition.area.extent, packed, {}};
  }

 private:
  static constexpr unsigned kAreaAngleShift = 3;
};
class LiveWorld final : public ActionPreviewWorld {
 public:
  explicit LiveWorld(ResolutionContext& resolution,
                     const VS::Battle::Ai::FrameContext* frame = nullptr)
      : frame_(frame),
        resolution_(resolution),
        definitions_(DefinitionCount()) {}
  LiveWorld(ActionRequest& result, ActionRequest& source,
            ActionRequestRecord& live_result, ActionRequestRecord& live_source,
            const VS::Battle::Ai::FrameContext* frame,
            ResolutionContext& resolution)
      : result_(&result),
        source_(&source),
        live_result_(&live_result),
        live_source_(&live_source),
        frame_(frame),
        resolution_(resolution),
        definitions_(DefinitionCount()) {}
  const SVECTOR* source_position{};
  const SVECTOR* target_position{};
  ActionRequestRecord* preview_result{};
  ResolutionDefinition* Definition(std::uint32_t action) override {
    if (action >= definitions_.size()) return nullptr;
    auto& definition = definitions_.at(action);
    if (!definition) {
      const auto* source = VS::Battle::LiveActionRule(static_cast<int>(action));
      if (source == nullptr) return nullptr;
      definition.emplace(*source);
    }
    return &definition.value();
  }
  std::optional<ResolutionActor*> Actor(int slot) override {
    auto* actor = BoundActor(slot);
    if (actor == nullptr) return std::nullopt;
    auto* stats = resolution_.BindStats(actor->stats);
    if (stats == nullptr) return nullptr;
    for (auto& owner : owners_) {
      if (&owner->stats == stats) return owner.get();
    }
    return owners_.emplace_back(std::make_unique<LiveActor>(*stats)).get();
  }
  std::optional<std::uint32_t> WeaponDrawn(int slot) override {
    const auto* actor = BoundActor(slot);
    return actor
               ? std::optional{static_cast<std::uint32_t>(actor->weapon_drawn)}
               : std::nullopt;
  }
  std::optional<std::uint8_t> SpawnId(int slot) override {
    const auto* actor = BoundActor(slot);
    return actor ? std::optional{actor->room_spawn_index} : std::nullopt;
  }
  std::optional<ActionPoint> SourceOrigin(int slot) override {
    if (frame_ != nullptr) {
      const auto* skeleton = FrameSkeleton(slot);
      if (skeleton == nullptr) return std::nullopt;
      return PointOf(
          skeleton->BoneEndpointPosition(0, Actors::BoneEndpoint::kBase));
    }
    return CallLive([&] {
      SVECTOR position{};
      return Actors::LiveActorBonePosition(slot, 0, &position, 0) >= 0
                 ? std::optional{std::bit_cast<ActionPoint>(position)}
                 : std::nullopt;
    });
  }
  std::optional<ActionPoint> TargetPosition(int slot, int limb) override {
    const auto actor = Actor(slot);
    if (!actor || actor.value() == nullptr || limb < 0 ||
        static_cast<std::size_t>(limb) >= actor.value()->LimbCount()) {
      return std::nullopt;
    }
    if (frame_ != nullptr) return FrameTargetPosition(slot, limb);
    return CallLive([&] {
      SVECTOR position{};
      LiveActionTargetLimbPosition(slot, limb, &position);
      return std::bit_cast<ActionPoint>(position);
    });
  }
  std::optional<ActionPoint> LimbPosition(int slot, int limb) override {
    if (frame_ != nullptr) {
      const auto* stats = resolution_.StatsAt(slot);
      if (stats != nullptr &&
          stats->HasBodyPartLabel(static_cast<std::size_t>(limb))) {
        return FramePartPosition(slot, limb, Actors::BoneEndpoint::kMiddle);
      }
      const auto* skeleton = FrameSkeleton(slot);
      return skeleton != nullptr ? PointOf(skeleton->LowGroupBonePosition(
                                       limb, Actors::BoneEndpoint::kMiddle))
                                 : std::nullopt;
    }
    return CallLive([&] {
      SVECTOR position{};
      const int bone = Actors::FindLiveActorTargetPartBone(slot, limb);
      return bone >= 0 && Actors::LiveActorBonePosition(slot, bone, &position,
                                                        2) >= 0
                 ? std::optional{std::bit_cast<ActionPoint>(position)}
                 : std::nullopt;
    });
  }
  std::optional<ActionPoint> PreviewPosition(bool target) override {
    const auto* position = target ? target_position : source_position;
    return position ? std::optional{std::bit_cast<ActionPoint>(*position)}
                    : std::nullopt;
  }
  bool Contains(const PreviewVolume& volume, ActionPoint point) override {
    return CallLive([&] {
      auto live_volume = std::bit_cast<TargetVolume>(volume);
      auto components =
          std::bit_cast<std::array<std::uint16_t, kActionPointComponents>>(
              point);
      return IsLivePointInTargetVolume(&live_volume, components) != 0;
    });
  }
  std::optional<ActionPoint> Trace(ActionPoint origin, ActionPoint target,
                                   int source) override {
    if (frame_ != nullptr) {
      const auto hit = Field::TraceLiveOwnedActorAndTerrainCollision(
          collision_context_, {origin.x, origin.y, origin.z},
          {target.x, target.y, target.z}, source);
      return hit ? std::optional{ActionPointFromSegmentHit(*hit)}
                 : std::nullopt;
    }
    return CallLive([&] {
      const auto from = std::bit_cast<SVECTOR>(origin);
      const auto to = std::bit_cast<SVECTOR>(target);
      SVECTOR impact{};
      return Field::TraceLiveActorAndTerrainCollision(&from, &to, &impact,
                                                      source)
                 ? std::optional{std::bit_cast<ActionPoint>(impact)}
                 : std::nullopt;
    });
  }
  void ResetHitState() override {
    resolution_.prerequisite = 0;
    resolution_.previous = 0;
    resolution_.last_value = 0;
  }
  void Prerequisite(std::uint32_t value) override {
    resolution_.prerequisite = value;
  }
  void PreviousHit(std::uint32_t value) override {
    resolution_.previous = value;
  }
  std::optional<std::uint32_t> QueueIndex() override {
    return resolution_.action_queue
               ? std::optional{resolution_.action_queue->queue_index}
               : std::nullopt;
  }
  std::uint32_t Check(ResolutionDefinition& definition, ActionHit& target,
                      int hit) override {
    return CallLive([&] {
      auto& owner = static_cast<LiveDefinition&>(definition);
      return static_cast<std::uint32_t>(LiveCheckActionHitPrerequisite(
          &owner.definition, reinterpret_cast<unsigned char*>(LiveHit(target)),
          hit, resolution_));
    });
  }
  std::uint32_t Roll(ResolutionDefinition& definition, ActionHit& source,
                     ActionHit& target, int hit, int execute) override {
    return CallLive([&] {
      auto& owner = static_cast<LiveDefinition&>(definition);
      return static_cast<std::uint32_t>(
          LiveRollActionHit(&owner.definition, LiveHit(source), LiveHit(target),
                            hit, execute, resolution_));
    });
  }
  void Effect(ResolutionDefinition& definition, ActionHit& source,
              ActionHit& target, int execute, int hit) override {
    CallLive([&] {
      auto& owner = static_cast<LiveDefinition&>(definition);
      ApplyLiveActionHitEffect(&owner.definition, LiveHit(source),
                               LiveHit(target), execute, hit, resolution_);
    });
  }
  void Injuries(ActionHit& target) override {
    CallLive(
        [&] { DeriveLiveLimbInjuryStatuses(LiveHit(target), resolution_); });
  }
  bool Recovery(std::uint32_t action, ResolutionActor& actor) override {
    CallLive([&] {
      auto& owner = static_cast<LiveActor&>(actor);
      LiveAddActionRecoveryDelay(action, &owner.stats, 1);
    });
    return true;
  }
  std::optional<std::uint32_t> Cost(std::uint32_t action,
                                    ResolutionActor* actor,
                                    int update) override {
    return CallLive([&] {
      auto* owner = static_cast<LiveActor*>(actor);
      auto* stats = owner ? &owner->stats : nullptr;
      return CapturedActionCostAndAvailability(action, stats, update,
                                               resolution_.action_queue);
    });
  }
  bool Resolve(std::uint32_t action, ActionRequest& result,
               ActionRequest& source, int execute) override {
    if (preview_result == nullptr) Refuse();
    ActionRequestRecord live_source{};
    WriteLiveActionRequest(source, live_source);
    const auto live_action = std::bit_cast<int>(action);
    const auto native =
        TryResolveLiveCombatRequest(live_action, *preview_result, live_source,
                                    execute != 0, resolution_.action_queue);
    if (!native) {
      Core::Errorf("combat", "%s", native.error().c_str());
      Refuse();
    }
    native_availability_ = *native;
    if (!native_availability_) {
      ResolveLiveCompatibilityActionTargetsInContext(
          std::bit_cast<int>(action), preview_result, &live_source, execute,
          frame_, resolution_);
    }
    ReadLiveActionRequest(*preview_result, result);
    ReadLiveActionRequest(live_source, source);
    return true;
  }
  std::optional<std::uint32_t> PreviewCost(std::uint32_t action,
                                           int source) override {
    return native_availability_
               ? native_availability_
               : ActionPreviewWorld::PreviewCost(action, source);
  }
  void Publish() override {
    if (live_result_ == nullptr) return;
    WriteLiveActionRequest(*result_, *live_result_);
    if (live_source_ != live_result_) {
      WriteLiveActionRequest(*source_, *live_source_);
    }
  }

 private:
  const VS::Battle::Actor* BoundActor(int slot) const {
    return resolution_.ActorAt(slot);
  }
  const Actors::SkeletonSnapshot* FrameSkeleton(int slot) const {
    return VS::Battle::Ai::ResolveLiveFramePlanningSkeleton(*frame_, slot);
  }
  std::optional<ActionPoint> FramePartPosition(
      int slot, int limb, Actors::BoneEndpoint endpoint) const {
    const auto* skeleton = FrameSkeleton(slot);
    if (skeleton == nullptr) return std::nullopt;
    const auto* stats = resolution_.StatsAt(slot);
    if (stats != nullptr) {
      const auto anchor = stats->BodyPartAnchor(static_cast<std::size_t>(limb));
      if (anchor) {
        if (*anchor >
            static_cast<std::uint32_t>(std::numeric_limits<int>::max())) {
          return std::nullopt;
        }
        return PointOf(skeleton->BoneEndpointPosition(static_cast<int>(*anchor),
                                                      endpoint));
      }
    }
    const auto bone =
        skeleton->FindBoneTag(limb, Actors::BoneTagKind::kLowLimb);
    return bone ? PointOf(skeleton->BoneEndpointPosition(
                      static_cast<int>(*bone), endpoint))
                : std::nullopt;
  }
  ActionPoint FrameTargetPosition(int slot, int limb) const {
    return Checked(FramePartPosition(slot, limb, Actors::BoneEndpoint::kBase));
  }
  // Legacy callbacks can touch either request through globals. Publish all
  // native writes before entry, then reload the complete native-capacity
  // records, retaining only the explicitly cached definition/stats owners.
  // Reload can allocate. Run it after normal returns, not in destructor
  // cleanup; a failed callback unwinds these temporary native views.
  template <class Callback>
  std::invoke_result_t<Callback> CallLive(Callback&& callback) {
    Publish();
    if constexpr (std::is_void_v<std::invoke_result_t<Callback>>) {
      std::forward<Callback>(callback)();
      Reload();
    } else {
      std::invoke_result_t<Callback> result =
          std::forward<Callback>(callback)();
      Reload();
      return result;
    }
  }
  void Reload() {
    if (live_result_ == nullptr) return;
    ReadLiveActionRequest(*live_result_, *result_);
    if (live_source_ != live_result_) {
      ReadLiveActionRequest(*live_source_, *source_);
    }
  }
  VS::Battle::HitResult* LiveHit(ActionHit& hit) {
    if (result_ == nullptr) Refuse();
    if (&hit == &result_->primary) return &live_result_->primary_target;
    for (std::size_t i = 0; i < result_->targets.size(); ++i) {
      if (&hit == &result_->targets.at(i)) return &live_result_->targets[i];
    }
    Refuse();
  }
  static std::size_t DefinitionCount() {
    const auto* store = VS::Content::DataStore::Get();
    const auto* catalog = store != nullptr ? store->Actions() : nullptr;
    return catalog != nullptr
               ? catalog->actions.size() + catalog->native_actions.size()
               : 0;
  }
  ActionRequest* result_{};
  ActionRequest* source_{};
  ActionRequestRecord* live_result_{};
  ActionRequestRecord* live_source_{};
  const VS::Battle::Ai::FrameContext* frame_{};
  ResolutionContext& resolution_;
  std::vector<std::optional<LiveDefinition>> definitions_;
  std::vector<std::unique_ptr<LiveActor>> owners_;
  std::optional<std::uint32_t> native_availability_;
  std::optional<Field::SegmentCollisionContext> collision_context_;
};
void ResolveLiveCompatibilityActionTargetsInContext(
    int action, ActionRequestRecord* result, ActionRequestRecord* source,
    int execute, const VS::Battle::Ai::FrameContext* frame,
    ResolutionContext& resolution) {
  if (result == nullptr || source == nullptr) Refuse();
  ForgetLiveCombatRequest(*result);
  ActionRequest native_result{};
  ActionRequest native_source{};
  if (result != source) ReadLiveActionRequest(*source, native_source);
  auto& input = result == source ? native_result : native_source;
  LiveWorld world(native_result, input, *result, *source, frame, resolution);
  if (!ResolveActionTargets(static_cast<std::uint32_t>(action), native_result,
                            input, execute, world)) {
    Refuse();
  }
  world.Publish();
}
}  // namespace

ActionHit ReadLiveActionHit(const HitResult& hit) {
  ActionHit value;
  ReadHit(hit, value);
  return value;
}

void WriteLiveActionHit(const ActionHit& value, HitResult& hit) {
  hit.target = {.target_actor = value.actor,
                .target_limb = value.limb,
                .hit_threshold = value.threshold,
                .impact_kind = value.impact,
                .hp = value.hp,
                .mp = value.mp};
  const auto& [risk, strength, intelligence, agility, max_hp, max_mp] =
      value.stat_changes;
  hit.risk_change = risk;
  hit.strength_change = strength;
  hit.intelligence_change = intelligence;
  hit.agility_change = agility;
  hit.max_hp_change = max_hp;
  hit.max_mp_change = max_mp;
  hit.remove_statuses = std::bit_cast<std::int32_t>(value.remove_statuses);
  hit.inflict_statuses = std::bit_cast<std::int32_t>(value.inflict_statuses);
  auto modes = value.effects;
  const auto next = [&modes] {
    const auto mode = modes & kEffectLaneMask;
    modes >>= kEffectLaneBits;
    return mode;
  };
  hit.hp_effect = next();
  hit.mp_effect = next();
  hit.risk_effect = next();
  hit.strength_effect = next();
  hit.intelligence_effect = next();
  hit.agility_effect = next();
  hit.max_hp_effect = next();
  hit.max_mp_effect = next();
  hit.stat_status_effect = next();
  hit.weapon_dp_effect = next();
  hit.weapon_pp_effect = next();
  hit.armor_dp_effect = next();
  hit.shield_pp_effect = next();
  hit.source_result = next();
  hit.reserved_bits28 = modes;
  hit.limbs.resize(value.limbs.size());
  for (std::size_t index = 0; index < value.limbs.size(); ++index) {
    hit.limbs[index].effects = {value.limbs[index].hp,
                                value.limbs[index].armor_dp};
  }
  const auto& [weapon_dp, weapon_pp, armor_dp, shield_pp] =
      value.equipment_changes;
  hit.weapon_dp_change = weapon_dp;
  hit.weapon_pp_change = weapon_pp;
  hit.armor_dp_change = armor_dp;
  hit.shield_pp_change = shield_pp;
  hit.targets_position = value.position_kind;
}

void ReadLiveActionRequest(const ActionRequestRecord& source,
                           ActionRequest& destination) {
  destination.action = source.action_id;
  destination.affinity = std::bit_cast<std::uint8_t>(source.affinity);
  destination.damage_type = std::bit_cast<std::uint8_t>(source.damage_type);
  ReadHit(source.primary_target, destination.primary);
  destination.animation = source.target_redirected;
  destination.count = source.target_count;
  for (std::size_t index = 0; index < source.targets.size(); ++index) {
    ReadHit(source.targets[index], destination.targets[index]);
  }
  destination.focus = std::bit_cast<ActionPoint>(source.focus_position);
}

void WriteLiveActionRequest(const ActionRequest& source,
                            ActionRequestRecord& destination) {
  destination.action_id = source.action;
  destination.affinity = std::bit_cast<std::int8_t>(source.affinity);
  destination.damage_type = std::bit_cast<std::int8_t>(source.damage_type);
  WriteLiveActionHit(source.primary, destination.primary_target);
  destination.target_redirected = source.animation;
  destination.target_count = source.count;
  for (std::size_t index = 0; index < source.targets.size(); ++index) {
    WriteLiveActionHit(source.targets[index], destination.targets[index]);
  }
  destination.focus_position = std::bit_cast<SVECTOR>(source.focus);
}

ActionPoint ActionPointFromSegmentHit(const Field::SegmentHit& hit) {
  return {hit.x, hit.y, hit.z,
          static_cast<std::int16_t>(hit.actor_slot ? *hit.actor_slot + 1 : 0)};
}

// decomp: func_800856F8 (src/BATTLE/BATTLE.PRG/146C.c:12896).
void ClearLiveActionRequest(void* request) {
  if (request == nullptr) Refuse();
  ForgetLiveCombatRequest(*static_cast<ActionRequestRecord*>(request));
  ActionRequest value;
  ClearActionRequest(value);
  WriteLiveActionRequest(value, *static_cast<ActionRequestRecord*>(request));
}
// decomp: func_80085718 (src/BATTLE/BATTLE.PRG/146C.c:12898).
void InitializeLiveActionHit(VS::Battle::HitResult* hit) {
  if (hit == nullptr) Refuse();
  ActionHit value;
  InitializeActionHit(value);
  WriteLiveActionHit(value, *hit);
}
// decomp: func_80085A34 (src/BATTLE/BATTLE.PRG/146C.c:13024).
void FinalizeLiveActionHit(VS::Battle::HitResult* hit) {
  if (hit == nullptr) Refuse();
  auto value = ReadLiveActionHit(*hit);
  FinalizeActionHit(value);
  WriteLiveActionHit(value, *hit);
}
// decomp: func_80085B10 (src/BATTLE/BATTLE.PRG/146C.c:13221).
void ResolveLiveActionTargets(int action, ActionRequestRecord* result,
                              ActionRequestRecord* source, int execute) {
  if (result == nullptr || source == nullptr) Refuse();
  const auto native =
      TryResolveLiveCombatRequest(action, *result, *source, execute != 0);
  if (!native) {
    Core::Errorf("combat", "%s", native.error().c_str());
    Refuse();
  }
  if (*native) return;
  ResolveLiveCompatibilityActionTargets(action, result, source, execute);
}

void ResolveLiveCompatibilityActionTargets(int action,
                                           ActionRequestRecord* result,
                                           ActionRequestRecord* source,
                                           int execute) {
  auto resolution = CaptureResolution(execute == 0);
  ResolveLiveCompatibilityActionTargetsInContext(action, result, source,
                                                 execute, nullptr, resolution);
}
// decomp: func_8008631C (src/BATTLE/BATTLE.PRG/146C.c:13285).
int PreviewLiveActionAgainstLimb(int action, int source, int target, int limb,
                                 void* result) {
  if (result == nullptr) Refuse();
  auto resolution = CaptureResolution(true);
  LiveWorld world(resolution);
  world.preview_result = static_cast<ActionRequestRecord*>(result);
  ActionRequest output{};
  return std::bit_cast<int>(
      Checked(PreviewActionAgainstLimb(static_cast<std::uint32_t>(action),
                                       source, target, limb, output, world)));
}
int PreviewLiveActionAgainstLimb(const VS::Battle::Ai::FrameContext& frame,
                                 int action, int source, int target, int limb,
                                 void* result) {
  if (result == nullptr) Refuse();
  auto resolution = CaptureResolution(true, &frame);
  LiveWorld world(resolution, &frame);
  world.preview_result = static_cast<ActionRequestRecord*>(result);
  ActionRequest output{};
  return std::bit_cast<int>(
      Checked(PreviewActionAgainstLimb(static_cast<std::uint32_t>(action),
                                       source, target, limb, output, world)));
}
// decomp: func_800863A4 (src/BATTLE/BATTLE.PRG/146C.c:13300).
int PreviewLiveActionAgainstActor(int action, int source, int target, int limb,
                                  SVECTOR* source_position,
                                  SVECTOR* target_position,
                                  ActionRequestRecord* result) {
  if (result == nullptr) Refuse();
  auto resolution = CaptureResolution(true);
  LiveWorld world(resolution);
  world.preview_result = result;
  world.source_position = source_position;
  world.target_position = target_position;
  ActionRequest output{};
  return std::bit_cast<int>(
      Checked(PreviewActionAgainstActor(static_cast<std::uint32_t>(action),
                                        source, target, limb, output, world)));
}
int PreviewLiveActionAgainstActor(const VS::Battle::Ai::FrameContext& frame,
                                  int action, int source, int target, int limb,
                                  SVECTOR* source_position,
                                  SVECTOR* target_position,
                                  ActionRequestRecord* result) {
  if (result == nullptr) Refuse();
  auto resolution = CaptureResolution(true, &frame);
  LiveWorld world(resolution, &frame);
  world.preview_result = result;
  world.source_position = source_position;
  world.target_position = target_position;
  ActionRequest output{};
  return std::bit_cast<int>(
      Checked(PreviewActionAgainstActor(static_cast<std::uint32_t>(action),
                                        source, target, limb, output, world)));
}
}  // namespace VS::Battle
