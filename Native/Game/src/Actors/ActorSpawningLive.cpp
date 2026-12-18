// Hand-maintained (tools/port/owned.csv).
// Live binding for the actor spawning rules (ActorSpawning.cpp).
#include "Actors/ActorSpawningLive.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "Actors/ActorAllocation.hpp"
#include "Actors/ActorLoads.hpp"
#include "Actors/ActorModelSlot.hpp"
#include "Actors/ActorMotionLive.hpp"
#include "Actors/ActorRecord.hpp"
#include "Actors/ActorRosterLive.hpp"
#include "Actors/ActorSpawning.hpp"
#include "Actors/ActorStateLive.hpp"
#include "Actors/ActorTableLive.hpp"
#include "Actors/AnimationControlLive.hpp"
#include "Actors/CharacterInit.hpp"
#include "Actors/ModelInstance.hpp"
#include "Actors/RoomActorCache.hpp"
#include "Actors/RoomEnemyMemoryLive.hpp"
#include "Actors/SkeletonLive.hpp"
#include "Actors/Spawning.hpp"
#include "Battle/AbilityState.hpp"
#include "Battle/ActionAnimation.hpp"
#include "Battle/ActionAnimationsLive.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/ActorCleanupLive.hpp"
#include "Battle/Ai/ActorCreationLive.hpp"
#include "Battle/Ai/ActorStateStore.hpp"
#include "Battle/Damage.hpp"
#include "Battle/Hud.hpp"
#include "Battle/HudOrchestrationLive.hpp"
#include "Battle/HudStateLive.hpp"
#include "Battle/StatusEffects.hpp"
#include "Battle/StatusLifecycleLive.hpp"
#include "Content/ActorAssets.hpp"
#include "Content/ActorAssetsLive.hpp"
#include "Content/RoomGameplay.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/Log.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Core/RandomLive.hpp"
#include "Core/Runtime.hpp"
#include "Core/String/GameText.hpp"
#include "Field/CameraLiveState.hpp"
#include "Field/GimmickResourcesLive.hpp"
#include "Field/Mpd.hpp"
#include "Field/RoomLoading.hpp"
#include "Field/RoomLoadingLiveState.hpp"
#include "Field/Zone.hpp"
#include "Items/Categories.hpp"
#include "Items/EquipmentLive.hpp"
#include "Items/InventoryLive.hpp"
#include "Items/ItemRecords.hpp"
#include "Legacy/Psx.hpp"
#include "State/Ashley.hpp"
#include "State/GameClockLive.hpp"

using VS::Battle::ActionSlot;
using VS::Battle::LimbStats;

namespace VS::Actors {
namespace {
using Content::AssetAddress;

constexpr int kNibbleMask = 0xF;
constexpr int kNibbleSignBit = 0x8;
constexpr int kNibbleRange = 0x10;

static_assert(std::size(VS::Battle::actors) == kBattleActorSlots);
static_assert(sizeof VS::Battle::ActorStats{}.name == kActorNameBytes);
static_assert(sizeof VS::Actors::CharacterInit{}.name == kActorNameBytes);
static_assert(std::size(VS::Battle::ActorStats{}.limbs) == kActorLimbs);
static_assert(std::size(VS::Actors::CharacterInit{}.limbs) == kActorLimbs);
static_assert(std::size(VS::Battle::ActorStats{}.status_timers) ==
              kStatusTimers);
static_assert(std::size(VS::Items::weaponCategoryUpperIds) >=
              kWeaponCategoryBounds);
static_assert(std::size(VS::Items::inventory.weapons) == kInventoryWeapons);
static_assert(std::size(VS::Items::inventory.blades) == kInventoryBlades);
static_assert(std::size(VS::Items::inventory.shields) == kInventoryShields);
static_assert(std::size(VS::Items::inventory.armor) == kInventoryArmor);
static_assert(std::size(VS::State::ashleySnapshot.stats.limbs) == kActorLimbs);
static_assert(std::size(VS::Actors::RoomActorRecord{}.limb_hp) == kActorLimbs);

// The actor's packed spawn AI fields (Battle/Actor.hpp): the settings word's
// bits past the linked group (the patrol row, wander radius and wander x and
// z, from bit 0), and the AI settings word (Content::RoomEnemyAiSettingsWord).
constexpr unsigned kWanderRadiusShift = 2;
constexpr unsigned kWanderXShift = 8;
constexpr unsigned kWanderZShift = 13;

[[nodiscard]] std::uint32_t WanderWord(const Content::RoomEnemyAi& ai) {
  return ai.patrol_row | (ai.wander_radius << kWanderRadiusShift) |
         (ai.wander_x << kWanderXShift) | (ai.wander_z << kWanderZShift);
}

template <typename Id, typename T>
[[nodiscard]] Id IdOf(T* pointer) {
  // A handle names any actor or template, not only kNone.
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
  return static_cast<Id>(reinterpret_cast<std::uintptr_t>(pointer));
}

template <typename T, typename Id>
[[nodiscard]] T* PointerOf(Id id) {
  return reinterpret_cast<T*>(static_cast<std::uintptr_t>(id));
}

[[nodiscard]] AssetAddress Address(const void* pointer) {
  return IdOf<AssetAddress>(pointer);
}

// A four-bit `char` field takes the low nibble's bit pattern.
[[nodiscard]] char Nibble(std::uint8_t value) {
  const int nibble = value & kNibbleMask;
  return static_cast<char>(nibble >= kNibbleSignBit ? nibble - kNibbleRange
                                                    : nibble);
}

[[nodiscard]] VS::Battle::Actor* SlotActor(std::size_t slot) {
  return slot < std::size(VS::Battle::actors) ? VS::Battle::actors[slot]
                                              : nullptr;
}

ActorInstanceTable& LiveActorHandles() {
  static ActorInstanceTable handles;
  return handles;
}

[[nodiscard]] std::uintptr_t ActorAddress(const VS::Battle::Actor* actor) {
  return reinterpret_cast<std::uintptr_t>(actor);
}

ActorInstanceComponents ComponentsOf(const Battle::Actor& actor,
                                     ActorShape shape) {
  ActorInstanceComponents components{.stats = actor.stats};
  if (shape == ActorShape::kAuxiliary) {
    components.gimmick = reinterpret_cast<Field::GimmickInstance*>(actor.model);
  } else {
    components.body = reinterpret_cast<ActorRecord*>(actor.model);
    if (shape == ActorShape::kSecondaryBody) {
      components.second_body = actor.second_body;
    } else {
      components.equipment = actor.equipment_models;
    }
  }
  return components;
}

void ReleaseOwnedRecord(SpawnedActor actor, Content::ActorRecordTable table,
                        int record) {
  const auto part =
      OwnedActorRecordPart(LiveActorHandles(), actor, table, record);
  if (!part) {
    WarnActorRefused("ReleaseOwnedRecord",
                     "record does not belong to the actor identity");
    return;
  }
  ReleaseLiveActorRecord(actor, *part);
}

[[nodiscard]] Content::ActorAssetOwner AssetOwnerOf(SpawnedActor actor) {
  return {.value = static_cast<std::uint64_t>(actor)};
}

ActorLoadTable& LiveActorLoads() {
  static ActorLoadTable loads;
  return loads;
}

ScriptedActorSpawnTable& LiveScriptedActorSpawns() {
  static ScriptedActorSpawnTable spawns;
  return spawns;
}

void CompletePendingScriptedActorLoad(SpawnedActor actor,
                                      Content::ActorAssetOutcome outcome);

// Reports on the "actors" channel how each of an actor's loads ended.
class LiveActorLoadHost final : public ActorLoadHost {
 public:
  [[nodiscard]] Content::ActorAssetCompletion Completion(
      Content::ActorAssetTicket ticket) override {
    return Content::LiveActorAssetCompletion(ticket);
  }
  void Forget(Content::ActorAssetTicket ticket) override {
    Content::ForgetLiveActorAsset(ticket);
  }
  void Settled(SpawnedActor actor,
               const Content::ActorAssetCompletion& completion) override {
    CompletePendingScriptedActorLoad(actor, completion.outcome);
    const auto handle = static_cast<std::uint64_t>(actor);
    switch (completion.outcome) {
      case Content::ActorAssetOutcome::kLoaded:
        VS::Core::Debugf("actors", "actor %#" PRIx64 " load done (result %d)",
                         handle, completion.result);
        return;
      case Content::ActorAssetOutcome::kCancelled:
        VS::Core::Debugf("actors", "actor %#" PRIx64 " load cancelled", handle);
        return;
      case Content::ActorAssetOutcome::kFailed:
        VS::Core::Warnf("actors",
                        "actor %#" PRIx64 " asset load failed (result %d)",
                        handle, completion.result);
        return;
      case Content::ActorAssetOutcome::kPending:
        VS::Core::Warnf("actors",
                        "actor %#" PRIx64 " load released before it ended",
                        handle);
        return;
      case Content::ActorAssetOutcome::kUnknown:
        VS::Core::Warnf("actors", "actor %#" PRIx64 " load ticket was lost",
                        handle);
        return;
    }
  }
};

// Native (#48): queues `request` for `actor` with a ticket its load table
// settles. The queue index, or -1 when the queue or ticket table is full.
[[nodiscard]] int QueueActorLoad(SpawnedActor actor,
                                 const Content::ActorAssetRequest& request) {
  LiveActorLoadHost host;
  LiveActorLoads().Settle(host);
  if (LiveActorHandles().Resolve(actor) == 0 ||
      LiveActorHandles().Removing(actor)) {
    WarnActorRefused("QueueActorLoad",
                     "actor is unregistered or being removed");
    return -1;
  }
  const int slot = Content::FindLiveFreeActorAssetRequest();
  if (slot < 0) {
    return -1;
  }
  const std::optional<Content::ActorAssetTicket> ticket =
      Content::SubmitLiveActorAsset(request, AssetOwnerOf(actor),
                                    &LiveActorRecordMemory);
  if (!ticket) {
    return -1;
  }
  if (!LiveActorLoads().Track(actor, *ticket)) {
    // Each tracked load holds one queued request, so the settled table has
    // room while the queue does.
    WarnActorRefused("QueueActorLoad", "the actor load table is full");
  }
  return slot;
}

template <typename T>
[[nodiscard]] T* ActorPointer(SpawnedActor actor, const char* operation) {
  const std::uintptr_t address = LiveActorHandles().Resolve(actor);
  const auto slot = LiveActorHandles().Slot(actor);
  if (address == 0 || (LiveActorHandles().Installed(actor) &&
                       (!slot || ActorAddress(SlotActor(*slot)) != address))) {
    if (actor != SpawnedActor::kNone) {
      WarnActorRefused(operation, "stale or invalid actor handle");
    }
    return nullptr;
  }
  return reinterpret_cast<T*>(address);
}

template <typename T>
[[nodiscard]] SpawnedActor BeginActorAllocation(
    std::size_t slot, T* allocation, ActorDefinition definition,
    std::string enemy_id,
    std::shared_ptr<const Content::ActorArchetypeDefinition> archetype) {
  const auto release = [](T* storage) {
    std::destroy_at(storage);
    Core::Memory::FreeLiveFromLowEnd(storage);
  };
  std::unique_ptr<T, decltype(release)> pending(allocation, release);
  auto* actor = &allocation->actor.actor;
  auto components = ComponentsOf(*actor, definition.shape);
  components.allocation = allocation;
  components.destroy_allocation = [](void* storage) {
    std::destroy_at(static_cast<T*>(storage));
  };
  const SpawnedActor handle = LiveActorHandles().Begin(
      slot, ActorAddress(actor), definition, true, components,
      std::move(enemy_id), std::move(archetype));
  if (handle == SpawnedActor::kNone) {
    WarnActorRefused("AllocateLiveActor",
                     "actor slot already has a live or pending identity");
  } else {
    static_cast<void>(pending.release());
  }
  return handle;
}

[[nodiscard]] VS::Battle::ActorStats* SlotStats(std::size_t slot) {
  VS::Battle::Actor* actor = SlotActor(slot);
  return actor != nullptr ? actor->stats : nullptr;
}

[[nodiscard]] VS::Battle::ActorStats* CharacterStats() {
  return VS::Battle::characterState != nullptr
             ? VS::Battle::characterState->stats
             : nullptr;
}

[[nodiscard]] WeaponRange RangeOf(const VS::Items::WeaponRange& range) {
  return {.range = range.range,
          .range_y = range.range_y,
          .range_z = range.range_z,
          .attack_shape_angle = range.AttackShapeAngle()};
}

template <typename T>
[[nodiscard]] T* AllocateInstanceStorage() {
  const auto release = [](T* payload) {
    Core::Memory::FreeLiveFromLowEnd(payload);
  };
  std::unique_ptr<T, decltype(release)> storage(
      static_cast<T*>(Core::Memory::AllocateLiveFromLowEnd(sizeof(T))),
      release);
  if (!storage) return nullptr;
  std::construct_at(storage.get());
  return storage.release();
}

void WriteName(std::string_view name, VS::Battle::ActorStats& stats) {
  std::fill(std::begin(stats.name), std::end(stats.name), '\0');
  const std::size_t count = std::min(name.size(), kActorNameBytes);
  std::copy_n(name.begin(), count, std::begin(stats.name));
  if (name.size() > kActorNameBytes) {
    stats.name[kActorNameBytes - 1] =
        std::bit_cast<char>(Core::String::kGameTextTerminator);
  }
}

void WriteInitialLimbs(const InitialStats& stats,
                       VS::Battle::ActorStats& live) {
  live.ResizeBodyParts(stats.limbs.size());
  for (std::size_t limb = 0; limb < stats.limbs.size(); ++limb) {
    const LimbInitialStats& source = stats.limbs.at(limb);
    LimbStats& target = live.limbs[limb];
    target.hp = source.hp;
    target.max_hp = source.hp;
    target.agility_defense_bonus =
        static_cast<signed char>(source.agility_defense_bonus);
    target.anchor_bone = source.anchor_bone;
    target.name_index = source.name_index;
    target.display_name = source.display_name;
    target.authored_anchor = source.authored_anchor;
    target.compact_name = source.compact_name;
    target.chain_evasion = static_cast<char>(source.chain_evasion);
    std::ranges::copy(source.types, std::begin(target.types));
    std::ranges::copy(source.affinities, std::begin(target.affinities));
    const auto& actions = stats.limb_actions.at(limb);
    for (std::size_t action = 0; action < kLimbActions; ++action) {
      ActionSlot& to = live.limb_actions[limb][action];
      to = {};
      if (action >= actions.size()) continue;
      const LimbActionStats& from = actions[action];
      to.action_id = from.action_id;
      to.index = Nibble(static_cast<int>(from.index));
      to.effect_model_id = Nibble(from.effect_model);
      to.opaque3 = 1;
    }
    live.dp_splash[limb].resize(stats.dp_splash.at(limb).size());
    for (std::size_t target_limb = 0;
         target_limb < stats.dp_splash.at(limb).size(); ++target_limb) {
      live.dp_splash[limb][target_limb] =
          static_cast<char>(stats.dp_splash.at(limb).at(target_limb));
    }
  }
}

// The actor table, allocations, asset queue, zone and Ashley's state the
// spawn rules edit, for one operation.
class LiveActorSpawnHost final : public ActorSpawnHost {
 public:
  explicit LiveActorSpawnHost(const char* operation) : operation_(operation) {}

  void Refuse(SpawnRefusal refusal) override {
    WarnActorRefused(operation_, SpawnRefusalText(refusal));
  }
  void Diagnostic(int code) override { Core::IgnoreDiagnostic(code, 0); }
  [[nodiscard]] int RandomAveraged(int range) override {
    return Core::NextLiveRandomAveraged(range);
  }

  // --- The actor table and allocations
  [[nodiscard]] SpawnedActor ActorAt(std::size_t slot) const override {
    return LiveActorIdentityAt(slot);
  }

  [[nodiscard]] bool SlotIsEmpty(std::size_t slot) const override {
    return SlotActor(slot) == nullptr;
  }

  [[nodiscard]] SpawnedActor Allocate(ActorDefinition definition,
                                      std::size_t slot) override {
    return AllocateLiveActorInstance(definition, slot);
  }

  [[nodiscard]] SpawnedActor AllocateRoomEnemy(
      ActorDefinition definition, std::size_t slot, std::string_view enemy_id,
      std::shared_ptr<const Content::ActorArchetypeDefinition> archetype)
      override {
    return AllocateLiveActorInstance(definition, slot, enemy_id,
                                     std::move(archetype));
  }

  void DiscardUninstalled(SpawnedActor actor) override {
    DiscardLiveActorInstance(actor);
  }

  void Install(std::size_t slot, SpawnedActor actor) override {
    VS::Battle::Actor* live =
        ActorPointer<VS::Battle::Actor>(actor, "InstallSpawnedActor");
    if (live == nullptr || slot >= std::size(VS::Battle::actors)) {
      return;
    }
    if (!LiveActorHandles().Publish(slot, actor)) {
      WarnActorRefused("InstallSpawnedActor",
                       "actor handle does not match the target slot");
      return;
    }
    VS::Battle::actors[slot] = live;
  }

  [[nodiscard]] bool InstallIfEmpty(std::size_t slot,
                                    SpawnedActor actor) override {
    if (slot >= std::size(VS::Battle::actors) ||
        VS::Battle::actors[slot] != nullptr) {
      WarnActorRefused(operation_, "target slot is occupied");
      return false;
    }
    VS::Battle::Actor* live =
        ActorPointer<VS::Battle::Actor>(actor, "InstallSpawnedActor");
    if (live == nullptr || !LiveActorHandles().Publish(slot, actor)) {
      WarnActorRefused(operation_,
                       "actor handle does not match the target slot");
      return false;
    }
    VS::Battle::actors[slot] = live;
    return true;
  }

  void SetEquippedWeaponCategory(SpawnedActor actor,
                                 std::uint8_t category) override {
    if (VS::Battle::Actor* live =
            ActorPointer<VS::Battle::Actor>(actor, "SetWeaponCategory");
        live != nullptr) {
      live->equipped_weapon_category = category;
    }
  }

  void WriteAuxiliaryIdentity(SpawnedActor actor,
                              const AuxiliaryIdentity& identity) override {
    VS::Battle::Actor* live =
        ActorPointer<VS::Battle::Actor>(actor, "WriteAuxiliaryIdentity");
    if (live == nullptr) {
      return;
    }
    live->model_id = identity.model_id;
    live->kind = identity.kind;
    live->id = identity.id;
    live->next = SpawnedActor::kNone;
    live->retain_after_defeat = 0;
  }

  [[nodiscard]] std::array<std::uint8_t, kWeaponCategoryBounds>
  WeaponCategoryBounds() const override {
    std::array<std::uint8_t, kWeaponCategoryBounds> bounds{};
    for (std::size_t i = 0; i < bounds.size(); ++i) {
      bounds.at(i) = VS::Items::weaponCategoryUpperIds[i];
    }
    return bounds;
  }

  // --- The installed actor in `slot`
  void WriteDefaults(std::size_t slot, const ActorDefaults& defaults) override {
    VS::Battle::Actor* actor = SlotActor(slot);
    if (actor == nullptr) {
      return;
    }
    actor->id = defaults.id;
    actor->model_id = defaults.model_id;
    actor->sub_type = 0;
    actor->blade_id = defaults.blade_id;
    actor->shield_id = defaults.shield_id;
    actor->weapon_drawn = defaults.disposition.weapon_drawn ? 1 : 0;
    actor->kind = defaults.disposition.kind;
    actor->interaction_flags = defaults.interaction_flags;
    actor->last_trigger_tile.word = 0;
    actor->facing = 0;
    actor->command_state = 0;
    actor->room_spawn_index = kNoRoomSpawn;
    actor->kill_counted = 0;
    actor->defeated = 0;
    VS::Battle::ActorStats* stats = actor->stats;
    if (stats == nullptr) {
      return;
    }
    stats->max_hp = kDefaultVitals;
    stats->current_hp = kDefaultVitals;
    stats->max_mp = kDefaultVitals;
    stats->current_mp = kDefaultVitals;
    stats->risk = 0;
    stats->action_recovery_timer = 0;
    stats->movement_class = static_cast<char>(defaults.gait.movement_class);
    stats->gait_class = static_cast<char>(defaults.gait.gait_class);
    stats->walk_speed = kDefaultWalkSpeed;
    stats->run_speed = kDefaultRunSpeed;
    stats->weapon.recovery_delay = kDefaultRecoveryDelay;
    stats->weapon.range.range = kDefaultWeaponRange[0];
    stats->weapon.range.range_y = kDefaultWeaponRange[1];
    stats->weapon.range.range_z = kDefaultWeaponRange[2];
    stats->cancels_hit_results = 0;
    stats->weapon.range.SetAttackShapeAngle(0);
    stats->actor_id = kNoRoomSpawn;
  }

  void WriteTemplateIdentity(std::size_t slot,
                             const TemplateIdentity& identity) override {
    VS::Battle::Actor* actor = SlotActor(slot);
    if (actor == nullptr) {
      return;
    }
    actor->id = identity.id;
    actor->model_id = identity.model_id;
    actor->sub_type = identity.sub_type;
    actor->blade_id = identity.blade_id;
    actor->shield_id = identity.shield_id;
    actor->weapon_drawn = identity.disposition.weapon_drawn ? 1 : 0;
    actor->kind = identity.disposition.kind;
    actor->retain_after_defeat = identity.retain_after_defeat ? 1 : 0;
    actor->interaction_flags = identity.interaction_flags;
    actor->command_state = 0;
    actor->last_trigger_tile.word = 0;
  }

  void WriteInitialStats(std::size_t slot, const InitialStats& stats) override {
    VS::Battle::ActorStats* live = SlotStats(slot);
    if (live == nullptr) {
      return;
    }
    live->actor_id = stats.actor_id;
    WriteName(stats.name, *live);
    live->max_hp = stats.hp;
    live->current_hp = stats.hp;
    live->risk = 0;
    live->max_mp = stats.mp;
    live->current_mp = stats.mp;
    live->total_strength = stats.strength;
    live->strength = stats.strength;
    live->total_intelligence = stats.intelligence;
    live->intelligence = stats.intelligence;
    live->total_agility = stats.agility;
    live->agility = stats.agility;
    live->movement_class = static_cast<char>(stats.gait.movement_class);
    live->gait_class = static_cast<char>(stats.gait.gait_class);
    live->walk_speed = stats.walk_speed;
    live->base_walk_speed = stats.walk_speed;
    live->run_speed = stats.run_speed;
    live->base_run_speed = stats.run_speed;
    live->enemy_class = stats.enemy_class;
    live->reach = stats.reach;
    live->recovery_delay_bonus = stats.recovery_delay_bonus;
    live->mobility_limb0 = stats.mobility_limbs[0];
    live->mobility_limb1 = stats.mobility_limbs[1];
    live->default_target_limb = stats.default_target_limb;
    live->cancels_hit_results = 0;
    live->is_analyzed = 0;
    WriteInitialLimbs(stats, *live);
    live->status_immunities = stats.status_immunities;
    live->statuses = stats.statuses;
    const SpawnedActor actor = LiveActorHandles().AllocatedAt(slot);
    if (!LiveActorHandles().SetDisplayName(actor, stats.name)) {
      WarnActorRefused(operation_, "display name has no allocated actor");
    }
    if (!SetLiveActorLimbActions(actor, stats.limb_actions)) {
      WarnActorRefused(operation_, "limb actions have no allocated actor");
    }
    if (!SetLiveActorEquipmentDropChances(actor, stats.drop_chances)) {
      WarnActorRefused(operation_, "drop chances have no allocated actor");
    }
    std::fill_n(std::begin(live->status_timers), kInitialStatusTimers, 0);
    live->action_recovery_timer = 0;
  }

  [[nodiscard]] WeaponRange BuildTemplateEquipment(
      std::size_t slot,
      const std::optional<TemplateEquipment>& equipment) override {
    if (!equipment) return {};
    VS::Battle::ActorStats* stats = SlotStats(slot);
    if (stats == nullptr) {
      WarnActorRefused(operation_, "template equipment has no actor stats");
      return {};
    }
    Items::BuildLiveWeaponStatsFromParts(&stats->weapon, &equipment->weapon);
    Items::BuildLiveShieldStatsFromParts(&stats->shield, &equipment->shield);
    Items::BuildLiveAccessoryStatsFromPart(&stats->accessory,
                                           &equipment->accessory);
    stats->ResizeBodyParts(equipment->armor.size());
    for (std::size_t limb = 0; limb < equipment->armor.size(); ++limb) {
      Items::BuildLiveArmorStatsFromPart(&stats->limbs[limb].armor,
                                         &equipment->armor[limb]);
    }
    return RangeOf(stats->weapon.range);
  }

  void WriteAttackReach(std::size_t slot, const AttackReach& reach) override {
    VS::Battle::ActorStats* stats = SlotStats(slot);
    if (stats == nullptr) {
      return;
    }
    stats->current_range = reach.range;
    stats->current_range_y = reach.range_y;
    stats->current_range_z = reach.range_z;
    stats->current_attack_shape_angle = reach.shape_angle;
    stats->current_attack_shape = kInitialAttackShape;
  }

  [[nodiscard]] SpawnedState State(std::size_t slot) const override {
    const VS::Battle::Actor* actor = SlotActor(slot);
    if (actor == nullptr) {
      return {};
    }
    SpawnedState state{.kind = actor->kind,
                       .weapon_drawn = actor->weapon_drawn};
    if (const VS::Battle::ActorStats* stats = actor->stats; stats != nullptr) {
      state.walk_speed = stats->walk_speed;
      state.run_speed = stats->run_speed;
    }
    return state;
  }

  void WriteSpawnDetails(std::size_t slot,
                         const SpawnDetails& details) override {
    VS::Battle::Actor* actor = SlotActor(slot);
    if (actor == nullptr) {
      return;
    }
    actor->facing = details.facing;
    actor->combat_pose = details.spawn_byte;
    actor->room_spawn_index = details.room_spawn_index;
    actor->kill_counted = 0;
    actor->defeated = 0;
    actor->ai_group = details.ai.group;
    actor->reserved30_bit4 = details.ai.decision;
    actor->ai_linked_group = details.ai.linked_group;
    actor->reserved31_bit6 = WanderWord(details.ai);
    actor->spawn_ai_settings = std::bit_cast<std::int32_t>(
        Content::RoomEnemyAiSettingsWord(details.ai));
    actor->ai_settings = details.ai_settings;
    VS::Battle::ActorStats* stats = actor->stats;
    if (stats == nullptr) {
      return;
    }
    stats->drop_item.id = details.drop.id;
    stats->drop_item.count = details.drop.count;
    stats->second_drop_item.id = details.second_drop.id;
    stats->second_drop_item.count = details.second_drop.count;
    stats->random_drop_item.id = details.random_drop.id;
    stats->random_drop_item.drop_rate = details.random_drop.count;
  }

  void SetTemplateWord(std::size_t slot, std::int32_t word) override {
    if (VS::Battle::Actor* actor = SlotActor(slot); actor != nullptr) {
      actor->ai_settings = word;
    }
  }

  void RestoreRemembered(std::size_t slot,
                         const RememberedSpawn& remembered) override {
    VS::Battle::ActorStats* stats = SlotStats(slot);
    if (stats == nullptr) {
      return;
    }
    if (remembered.limb_hp.size() != stats->limbs.size()) {
      WarnActorRefused(operation_,
                       "remembered body plan has a different part count");
      return;
    }
    stats->current_hp = remembered.current_hp;
    stats->max_hp = remembered.max_hp;
    stats->current_mp = remembered.current_mp;
    stats->max_mp = remembered.max_mp;
    stats->strength = remembered.strength;
    stats->total_strength = remembered.strength;
    stats->intelligence = remembered.intelligence;
    stats->total_intelligence = remembered.intelligence;
    stats->agility = remembered.agility;
    stats->total_agility = remembered.agility;
    for (std::size_t limb = 0; limb < stats->limbs.size(); ++limb) {
      stats->limbs[limb].hp = remembered.limb_hp.at(limb);
    }
  }

  void InflictStatuses(std::size_t slot, std::int32_t statuses) override {
    if (VS::Battle::ActorStats* stats = SlotStats(slot); stats != nullptr) {
      VS::Battle::InflictLiveActorStatuses(statuses, stats);
    }
  }

  void LinkAfterLeader(std::size_t slot) override {
    if (SlotActor(slot) != nullptr && SlotActor(kAshleySlot) != nullptr) {
      static_cast<void>(LinkLiveActorAfterLeader(ActorAt(slot)));
    }
  }

  void ClearNext(std::size_t slot) override {
    if (VS::Battle::Actor* actor = SlotActor(slot); actor != nullptr) {
      actor->next = SpawnedActor::kNone;
    }
  }

  [[nodiscard]] int FindBoneTag(std::size_t slot, int tag,
                                int kind) const override {
    return FindLiveActorBoneTag(static_cast<int>(slot), tag, kind);
  }

  [[nodiscard]] int BoneTag(std::size_t slot, int bone,
                            int kind) const override {
    return LiveActorBoneTag(static_cast<int>(slot), bone, kind);
  }

  [[nodiscard]] std::optional<EquippedModels> Equipped(
      std::size_t slot) const override {
    const VS::Battle::ActorStats* stats = SlotStats(slot);
    if (stats == nullptr) {
      return std::nullopt;
    }
    return EquippedModels{.has_blade = stats->weapon.blade.id != 0,
                          .weapon_model = stats->weapon.weapon_model_id,
                          .blade_material = stats->weapon.blade.material,
                          .has_shield = stats->shield.base.id != 0,
                          .shield_model = stats->shield.weapon_model_id,
                          .shield_material = stats->shield.base.material};
  }

  // --- Animation, display, AI and combat
  void DrawWeapon(std::size_t slot, int mode) override {
    SetLiveActorWeaponDrawn(static_cast<int>(slot), 1, mode);
  }
  void SetDisplayFlags(std::size_t slot, std::uint32_t flags) override {
    SetLiveActorDisplayFlags(static_cast<int>(slot), static_cast<int>(flags));
  }
  void PlayAnimation(std::size_t slot, int animation) override {
    static_cast<void>(
        PlayLiveActorAnimation(static_cast<int>(slot), animation, 0, 0));
  }
  void SetWalkRunSpeeds(std::size_t slot, std::uint64_t walk_speed_fixed,
                        std::uint64_t run_speed_fixed) override {
    SetLiveActorWalkRunSpeeds(static_cast<int>(slot), walk_speed_fixed,
                              run_speed_fixed);
  }
  void SetCombatPose(std::size_t slot, int pose) override {
    Battle::SetLiveEnemyCombatPose(static_cast<int>(slot), pose);
  }
  [[nodiscard]] int CreateAiState(std::size_t slot, int flags) override {
    return Battle::Ai::CreateLiveActorInstanceAi(LiveActorIdentityAt(slot),
                                                 flags);
  }
  void InitializePlaceholder(std::size_t slot, int actor_id) override {
    InitializeLivePlaceholderActor(static_cast<int>(slot), actor_id);
  }
  void QueueBaseSequence(SpawnedActor actor, std::size_t slot) override {
    VS::Battle::Actor* live =
        ActorPointer<VS::Battle::Actor>(actor, "QueueBaseSequence");
    if (live != nullptr) {
      QueueLiveActorBaseSequenceLoad(live, static_cast<int>(slot));
    }
  }
  void QueueWeaponSequence(SpawnedActor actor, std::size_t slot,
                           std::uint8_t category, int flags) override {
    char* live = ActorPointer<char>(actor, "QueueWeaponSequence");
    if (live != nullptr) {
      QueueLiveActorWeaponSequenceLoad(live, static_cast<int>(slot), category,
                                       flags);
    }
  }

  // --- The asset queue
  [[nodiscard]] int QueueAsset(
      const Content::ActorAssetRequest& request) override {
    return Content::QueueLiveActorAsset(request);
  }
  [[nodiscard]] std::optional<Content::ActorAssetTicket> SubmitOwnedAsset(
      const Content::ActorAssetRequest& request, SpawnedActor actor) override {
    if (ActorPointer<const VS::Battle::Actor>(actor, "SubmitOwnedAsset") ==
        nullptr) {
      return std::nullopt;
    }
    return Content::SubmitLiveActorAsset(request, AssetOwnerOf(actor),
                                         &LiveActorRecordMemory);
  }
  [[nodiscard]] int QueueOwnedAsset(const Content::ActorAssetRequest& request,
                                    SpawnedActor actor) override {
    if (ActorPointer<const VS::Battle::Actor>(actor, "QueueOwnedAsset") ==
        nullptr) {
      return -1;
    }
    return QueueActorLoad(actor, request);
  }
  [[nodiscard]] Content::ActorAssetCompletion AssetCompletion(
      Content::ActorAssetTicket ticket) override {
    return Content::LiveActorAssetCompletion(ticket);
  }
  void ForgetAsset(Content::ActorAssetTicket ticket) override {
    Content::ForgetLiveActorAsset(ticket);
  }
  [[nodiscard]] bool CancelOwnedAssets(SpawnedActor actor) override {
    if (ActorPointer<const VS::Battle::Actor>(actor, "CancelOwnedAssets") ==
        nullptr) {
      return false;
    }
    return Content::CancelLiveActorAssetRequests(AssetOwnerOf(actor));
  }
  [[nodiscard]] bool AssetQueueIdle() const override {
    return Content::FindLiveFreeActorAssetRequest() == 0;
  }
  void UpdateAssetQueue() override {
    static_cast<void>(Content::UpdateLiveActorAssetQueue());
  }
  void PumpLoading() override { State::UpdateLivePlayTimeAndLoading(); }
  void ReleaseActorModel(SpawnedActor owner, int slot) override {
    ReleaseOwnedRecord(owner, Content::ActorRecordTable::kActor, slot);
  }
  void ReleaseWeaponModel(SpawnedActor owner, int slot) override {
    ReleaseOwnedRecord(owner, Content::ActorRecordTable::kWeapon, slot);
  }

  // --- The zone
  [[nodiscard]] std::optional<RememberedSpawn> Remembered(
      std::uint8_t spawn_index) const override {
    if (!IsLiveRememberedRoom(VS::Field::zoneContext.zone_id,
                              VS::Field::zoneContext.room_id)) {
      return std::nullopt;
    }
    VS::Actors::RoomActorRecord record{};
    if (CopyLiveRememberedEnemy(spawn_index, &record) == nullptr) {
      return std::nullopt;
    }
    return DecodeRemembered(record);
  }

  // --- Ashley
  [[nodiscard]] AshleySnapshot ReadAshleySnapshot() const override {
    const VS::State::AshleyStatsSnapshot& saved =
        VS::State::ashleySnapshot.stats;
    AshleySnapshot snapshot{.pending = saved.is_pending != 0,
                            .current_hp = saved.current_hp,
                            .max_hp = saved.max_hp,
                            .current_mp = saved.current_mp,
                            .max_mp = saved.max_mp,
                            .strength = saved.strength,
                            .total_strength = saved.total_strength,
                            .intelligence = saved.intelligence,
                            .total_intelligence = saved.total_intelligence,
                            .agility = saved.agility,
                            .total_agility = saved.total_agility,
                            .risk = saved.risk,
                            .recovery_timer = saved.action_recovery_timer,
                            .statuses = saved.statuses,
                            .weapon_drawn = saved.weapon_drawn,
                            .camera_pitch = saved.camera_pitch,
                            .camera_distance = saved.camera_distance};
    for (std::size_t i = 0; i < kStatusTimers; ++i) {
      snapshot.status_timers.at(i) = saved.status_timers[i];
    }
    for (std::size_t limb = 0; limb < kActorLimbs; ++limb) {
      const VS::State::AshleyLimbSnapshot& source = saved.limbs[limb];
      AshleyLimbSnapshot& target = snapshot.limbs.at(limb);
      target.hp = source.hp;
      target.max_hp = source.max_hp;
      std::ranges::copy(source.types, target.types.begin());
      std::ranges::copy(source.affinities, target.affinities.begin());
    }
    return snapshot;
  }

  [[nodiscard]] SpawnedActor Character() const override {
    if (VS::Battle::characterState == nullptr) {
      return SpawnedActor::kNone;
    }
    for (std::size_t slot = 0; slot < kSpawnActorSlots; ++slot) {
      if (SlotActor(slot) == VS::Battle::characterState) {
        const SpawnedActor actor = LiveActorIdentityAt(slot);
        return ActorPointer<const VS::Battle::Actor>(actor, "CurrentActor") !=
                           nullptr &&
                       VS::Battle::characterState->stats != nullptr
                   ? actor
                   : SpawnedActor::kNone;
      }
    }
    WarnActorRefused("CurrentSpawnedActor",
                     "character state is not in the live actor table");
    return SpawnedActor::kNone;
  }

  void SetCharacter(SpawnedActor actor) override {
    if (actor == SpawnedActor::kNone) {
      VS::Battle::characterState = nullptr;
      return;
    }
    VS::Battle::Actor* live =
        ActorPointer<VS::Battle::Actor>(actor, "SetCharacter");
    if (live != nullptr) {
      VS::Battle::characterState = live;
    }
  }

  void RestoreAshleyVitals(const AshleySnapshot& snapshot) override {
    VS::Battle::ActorStats* stats = CharacterStats();
    if (stats == nullptr) {
      return;
    }
    stats->current_hp = snapshot.current_hp;
    stats->max_hp = snapshot.max_hp;
    stats->current_mp = snapshot.current_mp;
    stats->max_mp = snapshot.max_mp;
    stats->strength = static_cast<std::uint16_t>(snapshot.strength);
    stats->total_strength = static_cast<std::uint16_t>(snapshot.total_strength);
    stats->intelligence = static_cast<std::uint16_t>(snapshot.intelligence);
    stats->total_intelligence =
        static_cast<std::uint16_t>(snapshot.total_intelligence);
    stats->agility = static_cast<std::uint16_t>(snapshot.agility);
    stats->total_agility = static_cast<std::uint16_t>(snapshot.total_agility);
    stats->risk = static_cast<std::uint16_t>(snapshot.risk);
    stats->action_recovery_timer = snapshot.recovery_timer;
  }

  void InflictCharacterStatuses(std::int32_t statuses) override {
    if (VS::Battle::ActorStats* stats = CharacterStats(); stats != nullptr) {
      VS::Battle::InflictLiveActorStatuses(statuses, stats);
    }
  }

  void RestoreAshleyConditions(const AshleySnapshot& snapshot) override {
    VS::Battle::ActorStats* stats = CharacterStats();
    if (stats == nullptr) {
      return;
    }
    std::ranges::copy(snapshot.status_timers, std::begin(stats->status_timers));
    for (std::size_t limb = 0; limb < kActorLimbs; ++limb) {
      const AshleyLimbSnapshot& source = snapshot.limbs.at(limb);
      LimbStats& target = stats->limbs[limb];
      target.hp = static_cast<std::int16_t>(source.hp);
      target.max_hp = static_cast<std::int16_t>(source.max_hp);
      for (std::size_t i = 0; i < kLimbTypes; ++i) {
        target.types[i] = static_cast<std::int16_t>(source.types.at(i));
      }
      for (std::size_t i = 0; i < kLimbAffinities; ++i) {
        target.affinities[i] =
            static_cast<std::int16_t>(source.affinities.at(i));
      }
    }
  }

  void SetCharacterWeaponDrawn(std::int32_t weapon_drawn) override {
    if (VS::Battle::characterState != nullptr) {
      VS::Battle::characterState->weapon_drawn = weapon_drawn;
    }
  }

  void SetHudBattleMode(int mode) override {
    VS::Battle::SetLiveHudBattleMode(mode);
  }

  void ClearAshleySnapshotPending() override {
    VS::State::ashleySnapshot.stats.is_pending = 0;
  }

  void RestoreCamera(std::int32_t pitch, std::int32_t distance) override {
    VS::Field::sphericalCamera.motion.target_yaw = pitch;
    VS::Field::sphericalCamera.preferred_distance = distance;
  }

  [[nodiscard]] AshleyInventory ReadAshleyInventory() const override {
    const VS::Items::InventoryContents& live = VS::Items::inventory;
    AshleyInventory inventory;
    for (std::size_t i = 0; i < kInventoryWeapons; ++i) {
      inventory.weapons.at(i) = {.equipped = live.weapons[i].is_equipped != 0,
                                 .blade = live.weapons[i].blade};
    }
    for (std::size_t i = 0; i < kInventoryBlades; ++i) {
      inventory.blades.at(i) = {.model = live.blades[i].weapon_model_id,
                                .material = live.blades[i].material};
    }
    for (std::size_t i = 0; i < kInventoryShields; ++i) {
      const VS::Items::InventoryShield& shield = live.shields[i];
      inventory.shields.at(i) = {.equipped = shield.is_equipped != 0,
                                 .model = shield.base.weapon_model_id,
                                 .material = shield.base.material};
    }
    for (std::size_t i = 0; i < kInventoryArmor; ++i) {
      inventory.armor_limbs.at(i) = live.armor[i].limb;
    }
    return inventory;
  }

  [[nodiscard]] CharacterTemplate AshleyTemplate() const override {
    return DecodeCharacterTemplate(VS::Actors::kAshleyInitialLoadout);
  }

  [[nodiscard]] WeaponRange LoadAshleyWeapon(
      std::optional<std::size_t> weapon) override {
    VS::Battle::ActorStats* stats = CharacterStats();
    if (stats == nullptr) {
      return {};
    }
    Items::LoadLiveInventoryWeaponStats(
        &stats->weapon, weapon && *weapon < kInventoryWeapons
                            ? &VS::Items::inventory.weapons[*weapon]
                            : nullptr);
    return RangeOf(stats->weapon.range);
  }

  void LoadAshleyShield(std::optional<std::size_t> shield) override {
    if (VS::Battle::ActorStats* stats = CharacterStats(); stats != nullptr) {
      Items::LoadLiveInventoryShieldStats(
          &stats->shield, shield && *shield < kInventoryShields
                              ? &VS::Items::inventory.shields[*shield]
                              : nullptr);
    }
  }

  void LoadAshleyArmor(std::size_t limb,
                       std::optional<std::size_t> armor) override {
    VS::Battle::ActorStats* stats = CharacterStats();
    if (stats == nullptr || limb >= stats->limbs.size()) {
      return;
    }
    Items::LoadLiveInventoryArmorStats(&stats->limbs[limb].armor,
                                       armor && *armor < kInventoryArmor
                                           ? &VS::Items::inventory.armor[*armor]
                                           : nullptr);
  }

  void LoadAshleyAccessory(std::optional<std::size_t> armor) override {
    if (VS::Battle::ActorStats* stats = CharacterStats(); stats != nullptr) {
      Items::LoadLiveInventoryAccessoryStats(
          &stats->accessory, armor && *armor < kInventoryArmor
                                 ? &VS::Items::inventory.armor[*armor]
                                 : nullptr);
    }
  }

 private:
  const char* operation_;
};

void FinishOwnedActorLoads(SpawnedActor actor) {
  while (Content::LiveActorAssetsQueued(AssetOwnerOf(actor))) {
    static_cast<void>(Content::UpdateLiveActorAssetQueue());
    State::UpdateLivePlayTimeAndLoading();
  }
}

void CompletePendingScriptedActorLoad(SpawnedActor actor,
                                      Content::ActorAssetOutcome outcome) {
  ScriptedActorSpawnTable& pending = LiveScriptedActorSpawns();
  if (!pending.ContainsActor(actor)) {
    return;
  }
  LiveActorSpawnHost host("SettleScriptedActorSpawn");
  CompleteScriptedActorSpawn(host, pending, actor, outcome);
}

LimbTemplate DecodeLimb(const VS::Actors::LimbInit& limb) {
  LimbTemplate decoded{.hp = limb.hp,
                       .agility_defense_bonus = limb.agility_defense_bonus,
                       .chain_evasion = limb.chain_evasion};
  std::ranges::copy(limb.types, decoded.types.begin());
  std::ranges::copy(limb.affinities, decoded.affinities.begin());
  decoded.actions.resize(kLimbActions);
  for (std::size_t action = 0; action < kLimbActions; ++action) {
    const VS::Actors::LimbActionInit& source = limb.actions[action];
    decoded.actions.at(action) = {.action_id = source.action_id,
                                  .effect_model = source.effect_model,
                                  .index = source.index};
  }
  decoded.dp_splash.assign(limb.dp_splash.begin(), limb.dp_splash.end());
  return decoded;
}
}  // namespace

SpawnedActor AllocateLiveActorInstance(
    ActorDefinition definition, std::size_t slot, std::string_view enemy_id,
    std::shared_ptr<const Content::ActorArchetypeDefinition> archetype) {
  if (slot >= kSpawnActorSlots || SlotActor(slot) != nullptr) {
    WarnActorRefused("AllocateLiveActor", "actor slot is invalid or occupied");
    return SpawnedActor::kNone;
  }
  std::string owned_enemy_id(enemy_id);
  switch (definition.shape) {
    case ActorShape::kAuxiliary: {
      auto* storage = AllocateInstanceStorage<ActorCore>();
      if (storage == nullptr) break;
      auto& actor = storage->actor.actor;
      actor.stats = &storage->actor.stats;
      actor.model = reinterpret_cast<ModelInstance*>(&storage->gimmick);
      return BeginActorAllocation(slot, storage, definition,
                                  std::move(owned_enemy_id),
                                  std::move(archetype));
    }
    case ActorShape::kEquipped: {
      auto* storage = AllocateInstanceStorage<ActorAllocation>();
      if (storage == nullptr) break;
      auto& actor = storage->actor.actor;
      actor.stats = &storage->actor.stats;
      actor.model = &storage->body.instance;
      actor.equipment_models[0] = &storage->model_slots[0];
      actor.equipment_models[1] = &storage->model_slots[1];
      return BeginActorAllocation(slot, storage, definition,
                                  std::move(owned_enemy_id),
                                  std::move(archetype));
    }
    case ActorShape::kSecondaryBody: {
      auto* storage = AllocateInstanceStorage<SecondaryBodyAllocation>();
      if (storage == nullptr) break;
      auto& actor = storage->actor.actor;
      actor.stats = &storage->actor.stats;
      actor.model = &storage->body.instance;
      actor.second_body = &storage->second_body;
      return BeginActorAllocation(slot, storage, definition,
                                  std::move(owned_enemy_id),
                                  std::move(archetype));
    }
  }
  WarnActorRefused("AllocateLiveActor", "native instance allocation failed");
  return SpawnedActor::kNone;
}

std::optional<std::string_view> LiveActorEnemyIdentity(SpawnedActor actor) {
  return LiveActorHandles().EnemyIdentity(actor);
}

std::shared_ptr<const Content::ActorArchetypeDefinition> LiveActorArchetype(
    SpawnedActor actor) {
  return LiveActorHandles().EnemyArchetype(actor);
}

VS::Battle::Actor* ResolveLiveActorInstance(SpawnedActor actor) {
  return ActorPointer<VS::Battle::Actor>(actor, "ResolveActorInstance");
}

VS::Battle::Actor* ResolveLiveActorAllocation(SpawnedActor actor) {
  const auto address = LiveActorHandles().Resolve(actor);
  return address != 0 ? reinterpret_cast<VS::Battle::Actor*>(address) : nullptr;
}

ActorBindings CaptureLiveActorInstanceBindings() {
  ActorBindings bindings{};
  const auto& handles = LiveActorHandles();
  for (std::size_t slot = 0; slot < bindings.size(); ++slot) {
    auto& binding = bindings[slot];
    binding.identity = handles.AllocatedAt(slot);
    if (binding.identity == SpawnedActor::kNone) {
      binding.actor = SlotActor(slot);
    } else if (handles.Installed(binding.identity)) {
      binding.actor = ResolveLiveActorAllocation(binding.identity);
    }
  }
  return bindings;
}

SpawnedActor LiveActorIdentityAt(std::size_t slot) {
  const ActorInstanceTable& handles = LiveActorHandles();
  const SpawnedActor actor = handles.At(slot);
  return actor != SpawnedActor::kNone &&
                 handles.Resolve(actor) == ActorAddress(SlotActor(slot))
             ? actor
             : SpawnedActor::kNone;
}

std::optional<std::size_t> LiveActorSlot(SpawnedActor actor) {
  return LiveActorHandles().Slot(actor);
}

Battle::Ai::ActorAiState* LiveActorAiState(SpawnedActor actor) {
  return LiveActorHandles().AiState(actor);
}

std::optional<ActorAiBinding> CaptureLiveActorAiBinding(SpawnedActor actor) {
  return LiveActorHandles().AiBinding(actor);
}

std::optional<ActorAiBinding> CaptureLiveActorAiBindingForState(
    const Battle::Ai::ActorAiState* source) {
  if (source == nullptr) return std::nullopt;
  const auto& handles = LiveActorHandles();
  for (std::size_t slot = 0; slot < kSpawnActorSlots; ++slot) {
    const auto binding = handles.AiBinding(handles.AllocatedAt(slot));
    if (binding && handles.ResolveAiBinding(*binding) == source) {
      return binding;
    }
  }
  return std::nullopt;
}

Battle::Ai::ActorAiState* ResolveLiveActorAiBinding(ActorAiBinding binding) {
  return LiveActorHandles().ResolveAiBinding(binding);
}

bool BindLiveActorAiState(SpawnedActor actor, Battle::Ai::ActorAiState* state) {
  if (!LiveActorHandles().BindAiState(actor, state)) {
    WarnActorRefused("BindActorAiState",
                     "actor is absent, removing or already has AI state");
    return false;
  }
  return true;
}

bool UnbindLiveActorAiState(SpawnedActor actor,
                            Battle::Ai::ActorAiState* expected) {
  if (!LiveActorHandles().UnbindAiState(actor, expected)) {
    WarnActorRefused("UnbindActorAiState", "AI state does not belong to actor");
    return false;
  }
  return true;
}

void InvalidateLiveActorAiBindings() { LiveActorHandles().ResetAiBindings(); }

SpawnedActor LiveActorIdentity(const VS::Battle::Actor* actor) {
  if (actor == nullptr) return SpawnedActor::kNone;
  for (std::size_t slot = 0; slot < kSpawnActorSlots; ++slot) {
    if (SlotActor(slot) == actor) return LiveActorIdentityAt(slot);
  }
  return LiveActorHandles().Pending(ActorAddress(actor));
}

std::optional<Items::EquipmentDropChances> LiveActorEquipmentDropChances(
    const VS::Battle::Actor* actor) {
  return LiveActorHandles().DropChancesFor(LiveActorIdentity(actor));
}

bool SetLiveActorEquipmentDropChances(
    SpawnedActor actor, const Items::EquipmentDropChances& chances) {
  return LiveActorHandles().SetDropChances(actor, chances);
}

char* LiveActorDisplayName(const VS::Battle::Actor* actor) {
  if (actor == nullptr || actor->stats == nullptr) return nullptr;
  char* const name =
      LiveActorHandles().DisplayNameData(LiveActorIdentity(actor));
  return name != nullptr ? name : actor->stats->name.data();
}

std::string_view LiveActorDisplayNameView(const VS::Battle::Actor* actor) {
  if (actor == nullptr || actor->stats == nullptr) return {};
  const auto name = LiveActorHandles().DisplayNameFor(LiveActorIdentity(actor));
  if (name) return *name;
  if (std::ranges::all_of(actor->stats->name,
                          [](char glyph) { return glyph == '\0'; })) {
    return "\xE7";
  }
  return {actor->stats->name.data(), actor->stats->name.size()};
}

bool SetLiveActorLimbActions(
    SpawnedActor actor, std::span<const std::vector<ActorLimbAction>> actions) {
  return LiveActorHandles().SetLimbActions(actor, actions);
}

std::optional<std::size_t> LiveActorLimbActionCount(
    const VS::Battle::Actor* actor, std::size_t limb) {
  if (actor == nullptr || actor->stats == nullptr) return std::nullopt;
  const auto count =
      LiveActorHandles().LimbActionCountFor(LiveActorIdentity(actor), limb);
  if (count) return count;
  if (limb >= std::size(actor->stats->limb_actions)) return std::nullopt;
  return std::size(actor->stats->limb_actions[limb]);
}

std::optional<ActorLimbAction> LiveActorLimbAction(
    const VS::Battle::Actor* actor, std::size_t limb, std::size_t index) {
  if (actor == nullptr || actor->stats == nullptr) return std::nullopt;
  const auto actions =
      LiveActorHandles().LimbActionsFor(LiveActorIdentity(actor), limb);
  if (actions) {
    if (index >= actions->size()) return std::nullopt;
    return (*actions)[index];
  }
  if (limb >= std::size(actor->stats->limb_actions) ||
      index >= std::size(actor->stats->limb_actions[limb])) {
    return std::nullopt;
  }
  const VS::Battle::ActionSlot& slot = actor->stats->limb_actions[limb][index];
  return ActorLimbAction{
      .action_id = slot.action_id,
      .index = static_cast<std::size_t>(static_cast<std::uint8_t>(slot.index) &
                                        kNibbleMask),
      .effect_model = static_cast<std::uint8_t>(
          static_cast<std::uint8_t>(slot.effect_model_id) & kNibbleMask),
  };
}

std::optional<ActorLimbActionMetadata> LiveActorLimbActionMetadata(
    const VS::Battle::Actor* actor, std::size_t limb, std::size_t index) {
  if (actor == nullptr) return std::nullopt;
  return LiveActorHandles().LimbActionMetadataFor(LiveActorIdentity(actor),
                                                  limb, index);
}

bool SetLiveActorLimbActionMetadata(const VS::Battle::Actor* actor,
                                    std::size_t limb, std::size_t index,
                                    ActorLimbActionMetadata metadata) {
  return actor != nullptr &&
         LiveActorHandles().SetLimbActionMetadata(LiveActorIdentity(actor),
                                                  limb, index, metadata);
}

bool SetLiveActorCandidateActionSlot(
    const VS::Battle::Actor* actor,
    const Battle::Ai::ActionCandidateRecord* candidate,
    ActorActionSlotSelection selection) {
  return actor != nullptr &&
         LiveActorHandles().SetCandidateActionSlot(LiveActorIdentity(actor),
                                                   candidate, selection);
}

std::optional<ActorActionSlotSelection> LiveActorCandidateActionSlot(
    const VS::Battle::Actor* actor,
    const Battle::Ai::ActionCandidateRecord* candidate) {
  if (actor == nullptr) return std::nullopt;
  return LiveActorHandles().CandidateActionSlot(LiveActorIdentity(actor),
                                                candidate);
}

std::optional<ActorActionSlotSelection> LiveActorCandidateActionSlot(
    const Battle::Ai::ActionCandidateRecord* candidate) {
  return LiveActorHandles().CandidateActionSlot(candidate);
}

bool CopyLiveActorCandidateActionSlot(
    const Battle::Ai::ActionCandidateRecord* source,
    const Battle::Ai::ActionCandidateRecord* destination) {
  return LiveActorHandles().CopyCandidateActionSlot(source, destination);
}

void ClearLiveActorCandidateActionSlot(
    const Battle::Ai::ActionCandidateRecord* candidate) {
  LiveActorHandles().ClearCandidateActionSlot(candidate);
}

void ClearLiveActorCandidateActionSlots(const VS::Battle::Actor* actor) {
  if (actor != nullptr) {
    LiveActorHandles().ClearCandidateActionSlots(LiveActorIdentity(actor));
  }
}

bool SetLiveActorCommandActionSlot(const VS::Battle::Actor* actor,
                                   std::size_t limb, std::size_t index,
                                   std::size_t target_limb) {
  return actor != nullptr &&
         LiveActorHandles().SetCommandActionSlot(LiveActorIdentity(actor), limb,
                                                 index, target_limb);
}

std::optional<ActorActionSlotSelection> LiveActorCommandActionSlot(
    const VS::Battle::Actor* actor) {
  if (actor == nullptr) return std::nullopt;
  return LiveActorHandles().CommandActionSlot(LiveActorIdentity(actor));
}

std::optional<ActorLimbAction> LiveActorCommandAction(
    const VS::Battle::Actor* actor) {
  if (actor == nullptr) return std::nullopt;
  constexpr unsigned kHalfwordBits = 16;
  const auto packed = static_cast<std::uint32_t>(actor->command_arg0);
  const auto selection = LiveActorCommandActionSlot(actor).value_or(
      ActorActionSlotSelection{.limb = static_cast<std::uint16_t>(packed),
                               .index = packed >> kHalfwordBits});
  return LiveActorLimbAction(actor, selection.limb, selection.index);
}

void ClearLiveActorCommandActionSlot(const VS::Battle::Actor* actor) {
  if (actor != nullptr) {
    LiveActorHandles().ClearCommandActionSlot(LiveActorIdentity(actor));
  }
}

void FinalizeLiveActorRemoval(SpawnedActor actor) {
  ActorInstanceTable& handles = LiveActorHandles();
  const auto slot = handles.Slot(actor);
  auto* live = reinterpret_cast<VS::Battle::Actor*>(handles.Resolve(actor));
  if (!slot || live == nullptr || !handles.Removing(actor) ||
      Content::LiveActorAssetsQueued(AssetOwnerOf(actor)) ||
      handles.AiState(actor) != nullptr) {
    WarnActorRefused(
        "FinalizeActorRemoval",
        "actor removal is stale, unclaimed or still owns loads/AI");
    return;
  }
  const bool owns_storage = handles.OwnsStorage(actor);
  const auto components = handles.Components(actor);
  if (owns_storage && (!components || components->allocation == nullptr ||
                       components->destroy_allocation == nullptr)) {
    WarnActorRefused("FinalizeActorRemoval",
                     "owned allocation has no destructor");
    return;
  }
  if (!handles.Remove(*slot, actor)) {
    WarnActorRefused("FinalizeActorRemoval", "actor identity could not retire");
    return;
  }
  if (SlotActor(*slot) == live) VS::Battle::actors[*slot] = nullptr;
  if (VS::Battle::characterState == live) VS::Battle::characterState = nullptr;
  live->next = SpawnedActor::kNone;
  if (owns_storage) {
    components->destroy_allocation(components->allocation);
    Core::Memory::FreeLiveFromLowEnd(components->allocation);
  }
}

std::optional<ActorDefinition> LiveActorDefinition(SpawnedActor actor) {
  return LiveActorHandles().Definition(actor);
}

std::optional<ActorInstanceComponents> LiveActorComponents(SpawnedActor actor) {
  return LiveActorHandles().Components(actor);
}

ActorModelBindings CaptureLiveActorModelBindings() {
  ActorModelBindings bindings{};
  std::array<bool, kActorTableSlots> owned{};
  const auto sources = CaptureLiveActorInstanceBindings();
  for (std::size_t slot = 0; slot < sources.size(); ++slot) {
    const auto& source = sources[slot];
    const auto identity = source.identity;
    if (identity == SpawnedActor::kNone) continue;
    const auto components = LiveActorComponents(identity);
    const auto definition = LiveActorDefinition(identity);
    if (!components || !definition) {
      Core::Errorf("actors",
                   "Allocated actor has no model components: slot=%zu", slot);
      std::abort();
    }
    const auto bind = [&](ActorRecordPart part, ActorRecord* record) {
      const auto index = ActorPartRecordSlot(slot, part);
      if (index >= bindings.size()) {
        if (record == nullptr || source.actor == nullptr) return;
        Core::Errorf("actors", "Actor model component exceeds slots: slot=%zu",
                     slot);
        std::abort();
      }
      owned[index] = true;
      if (record == nullptr) return;
      // Model resources can publish before their actor joins the roster.
      if (source.actor == nullptr && actorRecords[index] != record) return;
      auto& target = bindings[index];
      if (target.record != nullptr) {
        Core::Errorf("actors", "Multiple actor components claim model slot=%zu",
                     index);
        std::abort();
      }
      target = {.record = record, .identity = identity};
    };
    const auto resources = definition->Resources();
    if (resources.model) bind(ActorRecordPart::kBody, components->body);
    if (resources.second_model) {
      bind(ActorRecordPart::kSecondBody, components->second_body);
    }
  }
  for (std::size_t slot = 0; slot < bindings.size(); ++slot) {
    if (!owned[slot]) bindings[slot].record = actorRecords[slot];
  }
  return bindings;
}

void ReleaseLiveActorRecord(SpawnedActor actor, ActorRecordPart part) {
  const auto slot = LiveActorHandles().Slot(actor);
  const auto components = LiveActorHandles().Components(actor);
  if (!slot || !components) {
    WarnActorRefused("ReleaseLiveActorRecord", "actor identity is stale");
    return;
  }
  const auto record = static_cast<int>(ActorPartRecordSlot(*slot, part));
  switch (part) {
    case ActorRecordPart::kBody:
      if (components->body != nullptr) {
        Content::DiscardLiveActorModel(record, components->body);
      }
      return;
    case ActorRecordPart::kSecondBody:
      if (components->second_body != nullptr &&
          record < Content::kActorRecordSlots) {
        Content::DiscardLiveActorModel(record, components->second_body);
      }
      return;
    case ActorRecordPart::kGimmick:
      if (components->gimmick != nullptr) {
        Field::DiscardLiveGimmickInstance(record, components->gimmick);
      }
      return;
    case ActorRecordPart::kWeapon:
    case ActorRecordPart::kShield: {
      auto* equipment =
          components->equipment[part == ActorRecordPart::kWeapon ? 0 : 1];
      if (equipment != nullptr && record < Content::kWeaponModelSlots) {
        Content::DiscardLiveWeaponModel(record, &equipment->weapon);
      }
      return;
    }
  }
}

void DiscardLiveActorInstance(SpawnedActor actor) {
  auto* live =
      ActorPointer<VS::Battle::Actor>(actor, "DiscardUninstalledActor");
  if (live == nullptr) return;
  const auto slot = LiveActorHandles().Slot(actor);
  const auto definition = LiveActorHandles().Definition(actor);
  const auto components = LiveActorHandles().Components(actor);
  const bool owns_storage = LiveActorHandles().OwnsStorage(actor);
  if (owns_storage && (!components || components->allocation == nullptr ||
                       components->destroy_allocation == nullptr)) {
    WarnActorRefused("DiscardUninstalledActor",
                     "owned allocation has no destructor");
    return;
  }
  if (Content::LiveActorAssetsQueued(AssetOwnerOf(actor))) {
    WarnActorRefused("DiscardUninstalledActor",
                     "actor still owns queued loads");
    return;
  }
  if (!LiveActorHandles().Discard(actor)) {
    WarnActorRefused("DiscardUninstalledActor",
                     "actor handle is already installed or stale");
    return;
  }
  if (slot && definition && components &&
      definition->shape == ActorShape::kAuxiliary &&
      components->gimmick != nullptr) {
    Field::DiscardLiveGimmickInstance(static_cast<int>(*slot),
                                      components->gimmick);
  }
  if (owns_storage) {
    components->destroy_allocation(components->allocation);
    Core::Memory::FreeLiveFromLowEnd(components->allocation);
  }
}

CharacterTemplate DecodeCharacterTemplate(
    const VS::Actors::CharacterInit& init) {
  TemplateEquipment equipment{.weapon = init.weapon,
                              .shield = init.shield,
                              .accessory = init.accessory};
  equipment.drop_chances.weapon = {
      .numerator = init.weapon.drop_rate,
      .denominator = Items::kLegacyDropChanceDenominator};
  equipment.drop_chances.shield = {
      .numerator = init.shield.drop_rate,
      .denominator = Items::kLegacyDropChanceDenominator};
  equipment.drop_chances.accessory = {
      .numerator = init.accessory.drop_rate,
      .denominator = Items::kLegacyDropChanceDenominator};
  CharacterTemplate decoded{
      .sub_type = init.sub_type,
      .model_id = init.model_id,
      .reach = init.reach,
      .enemy_class = init.enemy_class,
      .hp = init.hp,
      .mp = init.mp,
      .strength = init.strength,
      .intelligence = init.intelligence,
      .agility = init.agility,
      .recovery_delay_bonus = init.recovery_delay_bonus,
      .material = init.material,
      .walk_speed = init.walk_speed,
      .gait_class = init.gait_class,
      .run_speed = init.run_speed,
      .status_immunities = init.status_immunities,
      .ai_settings = init.ai_settings,
      .mobility_limbs = {init.mobility_limbs[0], init.mobility_limbs[1]},
      .default_target_limb = init.default_target_limb,
      .blade_model =
          static_cast<std::uint8_t>(init.weapon.blade.weapon_model_id),
      .blade_category = init.weapon.blade.category,
      .weapon_material = init.weapon.material,
      .shield_model =
          static_cast<std::uint8_t>(init.shield.base.weapon_model_id),
      .shield_material = init.shield.material,
      .archetype = {}};
  decoded.name.assign(std::begin(init.name), std::end(init.name));
  for (std::size_t limb = 0; limb < kActorLimbs; ++limb) {
    decoded.limbs.at(limb) = DecodeLimb(init.limbs[limb]);
    equipment.armor.at(limb) = init.limbs[limb].armor;
    equipment.drop_chances.armor.at(limb) = {
        .numerator = init.limbs[limb].armor.drop_rate,
        .denominator = Items::kLegacyDropChanceDenominator};
  }
  decoded.equipment = std::move(equipment);
  return decoded;
}

RememberedSpawn DecodeRemembered(const VS::Actors::RoomActorRecord& record) {
  RememberedSpawn decoded{.ai_flags = record.ai_flags,
                          .current_hp = record.current_hp,
                          .max_hp = record.max_hp,
                          .current_mp = record.current_mp,
                          .max_mp = record.max_mp,
                          .strength = record.strength,
                          .intelligence = record.intelligence,
                          .agility = record.agility,
                          .statuses = record.statuses,
                          .placement = {.tile_x = record.tile_x,
                                        .surface = record.surface,
                                        .tile_z = record.tile_z,
                                        .facing = record.facing}};
  decoded.limb_hp = record.limb_hp;
  return decoded;
}

void InvalidateLiveActorHandle(std::size_t slot, VS::Battle::Actor* actor) {
  if (actor == nullptr || SlotActor(slot) != actor) {
    WarnActorRefused("InvalidateLiveActorHandle",
                     "actor does not own the current slot");
    return;
  }
  const SpawnedActor handle = LiveActorIdentityAt(slot);
  if (handle == SpawnedActor::kNone) return;
  if (Battle::Ai::LiveActorStateStore().Find(handle) != nullptr) {
    Battle::Ai::FreeLiveActorInstanceAi(
        handle, Battle::Ai::ActorAiTeardown::kActorRemoval);
  }
  if (!LiveActorHandles().Remove(slot, handle)) {
    WarnActorRefused("InvalidateLiveActorHandle",
                     "actor handle could not be retired");
  }
}

std::optional<ActorResources> ClaimLiveActorRemoval(
    std::size_t slot, const VS::Battle::Actor* actor) {
  if (actor == nullptr || SlotActor(slot) != actor) {
    return std::nullopt;
  }
  const SpawnedActor handle = LiveActorIdentityAt(slot);
  if (handle == SpawnedActor::kNone) {
    WarnActorRefused("RemoveActorAtSlot",
                     "the actor has no registered instance; nothing is "
                     "released");
    return std::nullopt;
  }
  return LiveActorHandles().ClaimRemoval(slot, handle);
}

bool CancelLiveActorAssets(std::size_t slot, const VS::Battle::Actor* actor) {
  if (actor != SlotActor(slot)) {
    WarnActorRefused("CancelLiveActorAssets",
                     "actor does not own the current slot");
    return false;
  }
  const SpawnedActor handle = LiveActorIdentityAt(slot);
  if (handle == SpawnedActor::kNone) {
    return true;
  }
  if (!Content::CancelLiveActorAssetRequests(AssetOwnerOf(handle))) {
    return false;
  }
  LiveActorLoadHost host;
  LiveActorLoads().Release(host, handle);
  return true;
}

void FinishLiveActorAssets(std::size_t slot, const VS::Battle::Actor* actor) {
  if (actor != SlotActor(slot)) {
    WarnActorRefused("FinishLiveActorAssets",
                     "actor does not own the current slot");
    return;
  }
  const SpawnedActor handle = LiveActorIdentityAt(slot);
  if (handle == SpawnedActor::kNone) {
    return;
  }
  // Pumped like the spawn paths' drain loop (ActorSpawning.cpp).
  FinishOwnedActorLoads(handle);
  LiveActorLoadHost host;
  LiveActorLoads().Release(host, handle);
}

void SettleLiveActorLoads() {
  LiveActorLoadHost host;
  LiveActorLoads().Settle(host);
}

int QueueLiveSlotActorAsset(std::size_t slot,
                            const Content::ActorAssetRequest& request) {
  if (!Content::IsOwnableActorAssetRequest(request)) {
    return Content::QueueLiveActorAsset(request);
  }
  return QueueActorLoad(LiveActorIdentityAt(slot), request);
}

std::optional<Content::ActorAssetTicket> SubmitLiveSlotActorAsset(
    std::size_t slot, const Content::ActorAssetRequest& request) {
  const SpawnedActor handle = LiveActorIdentityAt(slot);
  if (handle == SpawnedActor::kNone || LiveActorHandles().Removing(handle) ||
      !Content::IsOwnableActorAssetRequest(request)) {
    WarnActorRefused("SubmitActorAsset",
                     "request has no current, non-removing actor owner");
    return std::nullopt;
  }
  return Content::SubmitLiveActorAsset(request, AssetOwnerOf(handle),
                                       &LiveActorRecordMemory);
}

std::optional<Content::ActorAssetTicket> SubmitLiveActorOwnedAsset(
    const VS::Battle::Actor* actor, const Content::ActorAssetRequest& request) {
  const auto slot = LiveActorSlot(LiveActorIdentity(actor));
  if (!slot) {
    WarnActorRefused("SubmitActorAsset", "actor is not registered");
    return std::nullopt;
  }
  return SubmitLiveSlotActorAsset(*slot, request);
}

int QueueLiveActorOwnedAsset(const VS::Battle::Actor* actor,
                             const Content::ActorAssetRequest& request) {
  if (!Content::IsOwnableActorAssetRequest(request)) {
    return Content::QueueLiveActorAsset(request);
  }
  return QueueActorLoad(LiveActorIdentity(actor), request);
}

AssetAddress LiveActorRecordMemory(Content::ActorAssetOwner owner,
                                   Content::ActorRecordTable table,
                                   int record) {
  // An owner's value is its actor's handle (AssetOwnerOf).
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
  const auto actor = static_cast<SpawnedActor>(owner.value);
  const ActorInstanceTable& handles = LiveActorHandles();
  const std::optional<ActorRecordPart> part =
      OwnedActorRecordPart(handles, actor, table, record);
  const auto components = handles.Components(actor);
  if (!part || !components) {
    return AssetAddress::kNone;
  }
  switch (*part) {
    case ActorRecordPart::kBody:
      return Address(components->body);
    case ActorRecordPart::kGimmick:
      return Address(components->gimmick);
    case ActorRecordPart::kSecondBody:
      return Address(components->second_body);
    case ActorRecordPart::kWeapon:
      return Address(components->equipment[0]);
    case ActorRecordPart::kShield:
      return Address(components->equipment[1]);
  }
  return AssetAddress::kNone;
}

std::optional<ActorShape> LiveActorShape(const VS::Battle::Actor* actor) {
  const auto definition =
      LiveActorHandles().Definition(LiveActorIdentity(actor));
  if (!definition) {
    return std::nullopt;
  }
  return definition->shape;
}

SpawnedActor InstallLiveActorInstance(std::size_t slot,
                                      VS::Battle::Actor* actor,
                                      ActorShape shape) {
  if (actor == nullptr || slot >= kSpawnActorSlots ||
      SlotActor(slot) != nullptr) {
    WarnActorRefused("InstallActorInstance",
                     "actor or free spawn slot is missing");
    return SpawnedActor::kNone;
  }
  ActorInstanceTable& handles = LiveActorHandles();
  const SpawnedActor handle =
      handles.Begin(slot, ActorAddress(actor), ActorDefinition{.shape = shape},
                    false, ComponentsOf(*actor, shape));
  if (handle == SpawnedActor::kNone || !handles.Publish(slot, handle)) {
    WarnActorRefused("InstallActorInstance",
                     "actor slot already has a live or pending identity");
    return SpawnedActor::kNone;
  }
  VS::Battle::actors[slot] = actor;
  return handle;
}

void ResetLiveActorHandles() {
  LiveActorSpawnHost host("ResetActorHandles");
  for (std::size_t slot = 0; slot < kSpawnActorSlots; ++slot) {
    static_cast<void>(
        CancelScriptedActorSpawn(host, LiveScriptedActorSpawns(), slot));
    const auto actor = LiveActorHandles().AllocatedAt(slot);
    if (actor != SpawnedActor::kNone && !host.CancelOwnedAssets(actor)) {
      FinishOwnedActorLoads(actor);
    }
  }
  LiveScriptedActorSpawns().Reset();
  LiveActorLoadHost load_host;
  LiveActorLoads().Settle(load_host);
  Battle::Ai::ResetLiveActorStateStore();
  for (std::size_t slot = 0; slot < kSpawnActorSlots; ++slot) {
    const auto actor = LiveActorHandles().AllocatedAt(slot);
    const auto components = LiveActorHandles().Components(actor);
    if (LiveActorHandles().OwnsStorage(actor) && components &&
        components->allocation != nullptr &&
        components->destroy_allocation != nullptr) {
      components->destroy_allocation(components->allocation);
    }
  }
  LiveActorHandles().Reset();
  Battle::SetLiveActorMarker(0, 0);
}

bool CancelLivePendingScriptedActorSpawn(std::size_t slot) {
  LiveActorSpawnHost host("CancelScriptedActorSpawn");
  if (!CancelScriptedActorSpawn(host, LiveScriptedActorSpawns(), slot)) {
    return false;
  }
  LiveActorLoadHost load_host;
  LiveActorLoads().Settle(load_host);
  return true;
}

// decomp: BATTLE.PRG func_800765B0 (src/BATTLE/BATTLE.PRG/146C.c:5877)
VS::Battle::Actor* CreateLiveAuxiliaryActor(int index, int actor_id,
                                            const SpawnPlacement* placement,
                                            int material, int /*unused*/) {
  constexpr const char* kOperation = "CreateAuxiliaryActor";
  if (placement == nullptr) {
    WarnActorRefused(kOperation, "no placement");
    return nullptr;
  }
  LiveActorSpawnHost host(kOperation);
  return ActorPointer<VS::Battle::Actor>(
      CreateAuxiliaryActor(host, index, actor_id, *placement, material),
      kOperation);
}

// decomp: BATTLE.PRG func_800774FC (src/BATTLE/BATTLE.PRG/146C.c:6377)
VS::Battle::Actor* CreateLiveActorWithEquipment(
    int actor_id, int model_id, int blade_model, int blade_material,
    int shield_model, int shield_material, const SpawnPlacement* placement,
    int flags) {
  constexpr const char* kOperation = "CreateActorWithEquipment";
  if (placement == nullptr) {
    WarnActorRefused(kOperation, "no placement");
    return nullptr;
  }
  LiveActorSpawnHost host(kOperation);
  return ActorPointer<VS::Battle::Actor>(
      CreateActorWithEquipment(host, actor_id, model_id, blade_model,
                               blade_material, shield_model, shield_material,
                               *placement, flags),
      kOperation);
}

// decomp: BATTLE.PRG func_800775C0 (src/BATTLE/BATTLE.PRG/146C.c:6578)
VS::Battle::Actor* SpawnLiveRoomEnemy(int actor_id, const RoomSpawn& spawn,
                                      const CharacterTemplate& character,
                                      int flags) {
  constexpr const char* kOperation = "SpawnRoomEnemy";
  LiveActorSpawnHost host(kOperation);
  return ActorPointer<VS::Battle::Actor>(
      SpawnRoomEnemy(host, actor_id, spawn, character, flags), kOperation);
}

// decomp: BATTLE.PRG func_8007C8F8 (src/BATTLE/BATTLE.PRG/146C.c:8881)
int QueueLiveAshleyModelLoad(int model_id) {
  LiveActorSpawnHost host("QueueAshleyModelLoad");
  return QueueAshleyModelLoad(host, model_id);
}

// decomp: BATTLE.PRG spawnModelActor (src/BATTLE/BATTLE.PRG/146C.c:8891; was
// func_8007C928)
int QueueLiveScriptedActorSpawn(unsigned actor_id, int model_id,
                                const SpawnPlacement* placement) {
  constexpr const char* kOperation = "QueueScriptedActorSpawn";
  VS::Core::Debugf("actors", "script spawn actor=%u model=%d existing=%p",
                   actor_id, model_id,
                   static_cast<void*>(actor_id < kSpawnActorSlots
                                          ? VS::Battle::actors[actor_id]
                                          : nullptr));
  if (placement == nullptr) {
    WarnActorRefused(kOperation, "no placement");
    return 0;
  }
  LiveActorSpawnHost host(kOperation);
  return QueueScriptedActorSpawn(host, LiveScriptedActorSpawns(), actor_id,
                                 model_id, *placement);
}

// decomp: BATTLE.PRG setActorWeaponModels (src/BATTLE/BATTLE.PRG/146C.c:8920;
// was func_8007CA20)
void LoadLiveActorEquipmentModels(int actor_id, int blade_model,
                                  int shield_model) {
  LiveActorSpawnHost host("LoadActorEquipmentModels");
  LoadActorEquipmentModels(host, actor_id, blade_model, shield_model);
}

// decomp: BATTLE.PRG restoreActorWeaponModels
// (src/BATTLE/BATTLE.PRG/146C.c:8933; was func_8007CAA4)
void RefreshLiveActorEquipmentModels(int actor_id) {
  LiveActorSpawnHost host("RefreshActorEquipmentModels");
  RefreshActorEquipmentModels(host, actor_id);
}

// decomp: BATTLE.PRG despawnActor (src/BATTLE/BATTLE.PRG/146C.c:9247; was
// func_8007D340)
void RemoveLiveScriptedActor(int actor_id) {
  static_cast<void>(RemoveLiveActorAtSlot(static_cast<unsigned>(actor_id), 0));
}

// decomp: INITBTL.PRG func_800F9AD8 (src/BATTLE/INITBTL.PRG/18.c:323)
void RestoreLiveAshleyRuntimeState() {
  LiveActorSpawnHost host("RestoreAshleyRuntimeState");
  RestoreAshleyRuntimeState(host);
}

// decomp: INITBTL.PRG func_800F9CCC (src/BATTLE/INITBTL.PRG/18.c:374)
void SpawnLiveAshleyWithEquipment() {
  LiveActorSpawnHost host("SpawnAshleyWithEquipment");
  SpawnAshleyWithEquipment(host);
}
}  // namespace VS::Actors
