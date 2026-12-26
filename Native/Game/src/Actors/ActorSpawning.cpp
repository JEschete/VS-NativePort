// Hand-maintained (tools/port/owned.csv).
// Actor spawning rules (ActorSpawning.hpp).
#include "Actors/ActorSpawning.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "Actors/ActorRoster.hpp"
#include "Actors/BattleActorState.hpp"
#include "Battle/StatValues.hpp"
#include "Content/ActorArchetype.hpp"
#include "Content/ActorAssets.hpp"
#include "Items/EquipmentStats.hpp"

namespace VS::Actors {
namespace {
using Content::ActorAssetKind;
using Content::ActorAssetRequest;
using Appearance = std::optional<Content::EquipmentAppearance>;

constexpr int kSpawnFlagKindMask = 0x3;
constexpr int kSpawnFlagDrawn = 1;
constexpr int kSpawnFlagFollower = 2;
constexpr int kSpawnFlagFollowerAlt = 3;
constexpr int kInteractionFlagsMask = 0x1C;
constexpr int kRetainAfterDefeatFlag = 0x80;
constexpr int kTextureOverrideFlag = 0x80;
constexpr unsigned kOverrideSubKindShift = 8;
constexpr unsigned kOverrideTextureShift = 12;
constexpr int kOverrideNibble = 0xF;
// A refused model load, like a full queue.
constexpr int kRefusedModelLoad = -1;
constexpr std::uint8_t kSurfaceMask = 1;
// The surface byte's high nibble carries a gimmick's model variant
// (146C.c:5921).
constexpr unsigned kVariantShift = 4;
constexpr unsigned kFacingQuadrantShift = 6;
constexpr std::uint8_t kScriptedSpawnFlags = 6;
constexpr int kNoDrawMode = 0;
constexpr int kModelsOnlyDrawMode = 2;
constexpr int kIdleAnimation = 0;
constexpr int kNeutralCombatPose = 0;
constexpr int kBattleHudMode = 1;
constexpr int kBoneTagLimbKind = 2;
constexpr int kBoneTagNameKind = 0;
constexpr int kSpeedScaleNumerator = 9;
constexpr int kSpeedScaleDenominator = 10;

[[nodiscard]] std::optional<std::size_t> CheckedSlot(ActorSpawnHost& host,
                                                     std::int64_t actor_id) {
  if (actor_id < 0 ||
      actor_id >= static_cast<std::int64_t>(kBattleActorSlots)) {
    host.Refuse(SpawnRefusal::kActorSlot);
    return std::nullopt;
  }
  return static_cast<std::size_t>(actor_id);
}

[[nodiscard]] bool InstalledActor(ActorSpawnHost& host, std::size_t slot) {
  if (slot >= kBattleActorSlots) {
    host.Refuse(SpawnRefusal::kActorSlot);
    return false;
  }
  if (host.ActorAt(slot) == SpawnedActor::kNone) {
    host.Refuse(SpawnRefusal::kNoActor);
    return false;
  }
  return true;
}

// The listed kinds join the list after Ashley; refuse before anything is
// allocated when they cannot.
[[nodiscard]] bool LeaderLinkAllowed(ActorSpawnHost& host, std::size_t slot,
                                     int flags, bool leader_ends_chain) {
  if ((DispositionFor(slot, flags).kind & kListedActorKinds) == 0) {
    return true;
  }
  if (slot == kAshleySlot) {
    if (leader_ends_chain) {
      return true;
    }
    host.Refuse(SpawnRefusal::kSelfLeader);
    return false;
  }
  if (host.ActorAt(kAshleySlot) == SpawnedActor::kNone) {
    host.Refuse(SpawnRefusal::kNoLeader);
    return false;
  }
  return true;
}

void LinkListed(ActorSpawnHost& host, std::size_t slot, std::uint16_t kind) {
  if ((kind & kListedActorKinds) == 0) {
    return;
  }
  if (slot == kAshleySlot) {
    host.ClearNext(slot);
  } else {
    host.LinkAfterLeader(slot);
  }
}

// The asset queue is drained a frame at a time (146C.c:6111).
void DrainAssetQueue(ActorSpawnHost& host) {
  while (!host.AssetQueueIdle()) {
    host.UpdateAssetQueue();
    host.PumpLoading();
  }
}

class OwnedSpawnAssets {
 public:
  OwnedSpawnAssets(ActorSpawnHost& host, SpawnedActor actor, std::size_t slot)
      : host_(host), actor_(actor), slot_(slot) {}

  [[nodiscard]] bool Submit(ActorRecordPart part, ActorAssetRequest& request) {
    request.target_slot =
        static_cast<std::int8_t>(ActorPartRecordSlot(slot_, part));
    if (tickets_.size() == count_) return false;
    const auto ticket = host_.SubmitOwnedAsset(request, actor_);
    if (!ticket) return false;
    tickets_.at(count_++) = *ticket;
    return true;
  }

  [[nodiscard]] bool SubmitSequence(ActorAssetRequest& request) {
    return Submit(ActorRecordPart::kBody, request);
  }

  [[nodiscard]] bool Finish() {
    if (count_ == 0) return true;
    DrainAssetQueue(host_);
    bool loaded = true;
    bool pending = false;
    for (std::size_t i = 0; i < count_; ++i) {
      const auto outcome = host_.AssetCompletion(tickets_.at(i)).outcome;
      loaded = outcome == Content::ActorAssetOutcome::kLoaded && loaded;
      pending = outcome == Content::ActorAssetOutcome::kPending || pending;
    }
    if (!pending) Forget();
    return loaded;
  }

  [[nodiscard]] bool CancelOrFinish() {
    if (host_.CancelOwnedAssets(actor_)) {
      Forget();
      return true;
    }
    static_cast<void>(Finish());
    return count_ == 0;
  }

 private:
  void Forget() {
    for (std::size_t i = 0; i < count_; ++i) {
      host_.ForgetAsset(tickets_.at(i));
    }
    count_ = 0;
  }

  static constexpr std::size_t kCapacity = 5;
  ActorSpawnHost& host_;
  SpawnedActor actor_;
  std::size_t slot_;
  std::array<Content::ActorAssetTicket, kCapacity> tickets_{};
  std::size_t count_ = 0;
};

[[nodiscard]] std::int32_t RollStat(ActorSpawnHost& host, std::int32_t value,
                                    bool randomize) {
  const std::int32_t roll =
      randomize ? host.RandomAveraged(kStatRollRange) - kStatRollBias : 0;
  return ClampInitialStat(value, roll);
}

[[nodiscard]] std::uint32_t SettledDisplayFlags(std::int32_t weapon_drawn) {
  return (weapon_drawn & 1) != 0 ? kWeaponDrawnDisplayFlags
                                 : kSheathedDisplayFlags;
}

bool ApplyInitialStats(ActorSpawnHost& host, std::size_t slot,
                       const CharacterTemplate& character, bool randomize) {
  InitialStats stats;
  stats.actor_id = static_cast<std::uint8_t>(slot);
  stats.name = character.name;
  stats.hp = RollStat(host, character.hp, randomize);
  // A template without MP keeps none and draws no roll.
  stats.mp = character.mp != 0 ? RollStat(host, character.mp, randomize) : 0;
  stats.strength = RollStat(host, character.strength, randomize);
  stats.intelligence = RollStat(host, character.intelligence, randomize);
  stats.agility = RollStat(host, character.agility, randomize);
  stats.gait = {.movement_class = character.material,
                .gait_class = character.gait_class};
  stats.walk_speed = ScaledSpeed(character.walk_speed);
  stats.run_speed = ScaledSpeed(character.run_speed);
  stats.enemy_class = character.enemy_class;
  stats.reach = character.reach;
  stats.recovery_delay_bonus = character.recovery_delay_bonus;
  stats.mobility_limbs = character.mobility_limbs;
  stats.default_target_limb = character.default_target_limb;

  const WeaponRange range =
      host.BuildTemplateEquipment(slot, character.equipment);
  const auto reach = AttackReachFor(range, stats.reach);
  if (!reach) {
    host.Refuse(SpawnRefusal::kAttackReach);
    return false;
  }

  stats.limbs.resize(character.limbs.size());
  stats.limb_actions.resize(character.limbs.size());
  stats.dp_splash.resize(character.limbs.size());
  stats.drop_chances.armor.resize(character.limbs.size());
  for (std::size_t limb = 0; limb < character.limbs.size(); ++limb) {
    const LimbTemplate& source = character.limbs.at(limb);
    LimbInitialStats& target = stats.limbs.at(limb);
    target.hp = source.hp;
    target.agility_defense_bonus = source.agility_defense_bonus;
    // A limb without a tagged bone anchors to bone 0 and has no name.
    const int bone =
        source.anchor_bone
            ? static_cast<int>(*source.anchor_bone)
            : host.FindBoneTag(slot, static_cast<int>(limb), kBoneTagLimbKind);
    if (bone >= 0) {
      target.anchor_bone = static_cast<std::uint32_t>(bone);
      if (!source.anchor_bone || !source.display_name.empty()) {
        target.name_index = static_cast<std::uint8_t>(
            host.BoneTag(slot, bone, kBoneTagNameKind));
      }
    }
    target.display_name = source.display_name;
    target.authored_anchor = source.anchor_bone.has_value();
    target.compact_name = source.compact_name;
    target.chain_evasion = source.chain_evasion;
    std::ranges::copy(source.types, target.types.begin());
    std::copy_n(source.affinities.begin(), kInitialLimbAffinities,
                target.affinities.begin());
    auto& actions = stats.limb_actions.at(limb);
    actions.reserve(source.actions.size());
    for (const LimbActionTemplate& from : source.actions) {
      actions.push_back({
          .action_id = from.action_id,
          .index = from.index,
          .effect_model = from.effect_model,
      });
    }
    stats.dp_splash.at(limb) = source.dp_splash;
  }
  stats.status_immunities = character.status_immunities;
  stats.statuses = InitialStatuses(character.status_immunities);
  if (character.equipment) {
    stats.drop_chances = character.equipment->drop_chances;
  }

  host.WriteInitialStats(slot, stats);
  host.WriteAttackReach(slot, *reach);
  return true;
}

void ApplyDefaults(ActorSpawnHost& host, std::size_t slot, int model_id,
                   int blade_id, int shield_id, int flags) {
  const SpawnDisposition disposition = DispositionFor(slot, flags);
  host.WriteDefaults(slot, {.id = static_cast<std::int32_t>(slot),
                            .model_id = static_cast<std::uint16_t>(model_id),
                            .blade_id = static_cast<std::uint8_t>(blade_id),
                            .shield_id = static_cast<std::uint8_t>(shield_id),
                            .disposition = disposition,
                            .interaction_flags = static_cast<std::uint8_t>(
                                flags & kInteractionFlagsMask),
                            .gait = DefaultMovementGait(model_id)});
  if (disposition.weapon_drawn) {
    host.DrawWeapon(slot, kNoDrawMode);
  }
}

bool ApplyTemplate(ActorSpawnHost& host, std::size_t slot,
                   const CharacterTemplate& character, int blade_id,
                   int shield_id, int flags, bool randomize) {
  const SpawnDisposition disposition = DispositionFor(slot, flags);
  host.WriteTemplateIdentity(
      slot, {.id = static_cast<std::int32_t>(slot),
             .model_id = character.model_id,
             .sub_type = character.sub_type,
             .blade_id = static_cast<std::uint8_t>(blade_id),
             .shield_id = static_cast<std::uint8_t>(shield_id),
             .disposition = disposition,
             .retain_after_defeat = (flags & kRetainAfterDefeatFlag) != 0,
             .interaction_flags =
                 static_cast<std::uint8_t>(flags & kInteractionFlagsMask)});
  if (disposition.weapon_drawn) {
    host.DrawWeapon(slot, kNoDrawMode);
  }
  return ApplyInitialStats(host, slot, character, randomize);
}

// Native (#48): the request names no memory; the owning actor provides its
// model memory when the record binds.
[[nodiscard]] ActorAssetRequest ModelLoadRequest(int index, int model_id,
                                                 SpawnPlacement placement,
                                                 int flags) {
  ActorAssetRequest request{};
  request.kind = static_cast<std::uint8_t>(ActorAssetKind::kActorModelLoad);
  request.target_slot = static_cast<std::int8_t>(index);
  request.model_id = static_cast<std::int16_t>(model_id);
  request.placement = PackPlacement(placement);
  if ((flags & kTextureOverrideFlag) != 0) {
    request.sub_kind = static_cast<std::uint8_t>(
        (static_cast<unsigned>(flags) >> kOverrideSubKindShift) &
        kOverrideNibble);
    request.texture_slot = static_cast<std::uint8_t>(
        (static_cast<unsigned>(flags) >> kOverrideTextureShift) &
        kOverrideNibble);
  } else {
    request.sub_kind = kDefaultSubKind;
  }
  request.variant = 0;
  request.material = kModelLoadMaterial;
  return request;
}

// Native (#48): the actor owns its body load, as it owns its equipment loads.
[[nodiscard]] int QueueModelLoad(ActorSpawnHost& host, SpawnedActor actor,
                                 int index, int model_id,
                                 SpawnPlacement placement, int flags) {
  return host.QueueOwnedAsset(
      ModelLoadRequest(index, model_id, placement, flags), actor);
}

[[nodiscard]] ActorAssetRequest EquipmentLoadRequest(
    std::size_t slot, int model_id, EquipmentHand hand, int material,
    const Appearance& appearance) {
  const ActorRecordPart part = hand == EquipmentHand::kWeapon
                                   ? ActorRecordPart::kWeapon
                                   : ActorRecordPart::kShield;
  ActorAssetRequest request{};
  request.kind = static_cast<std::uint8_t>(ActorAssetKind::kWeaponModelLoad);
  request.appearance = appearance;
  request.target_slot =
      static_cast<std::int8_t>(ActorPartRecordSlot(slot, part));
  request.model_id = static_cast<std::int16_t>(model_id);
  request.sub_kind = static_cast<std::uint8_t>(slot);
  request.texture_slot =
      hand == EquipmentHand::kWeapon ? kWeaponTextureSlot : kShieldTextureSlot;
  request.material = static_cast<std::uint8_t>(material);
  return request;
}

void QueueEquipment(ActorSpawnHost& host, SpawnedActor actor, int actor_id,
                    int model_id, EquipmentHand hand, int material,
                    const Appearance& appearance = {}) {
  if (!appearance && model_id == kUnchangedEquipment) {
    return;
  }
  const std::int64_t slot = (static_cast<std::int64_t>(actor_id) * 2) +
                            static_cast<std::int64_t>(hand);
  if (slot < 0 || slot >= kEquipmentModelSlots) {
    host.Refuse(SpawnRefusal::kEquipmentSlot);
    return;
  }
  host.ReleaseWeaponModel(actor, static_cast<int>(slot));
  if (!appearance && model_id == 0) {
    return;
  }
  const ActorAssetRequest request = EquipmentLoadRequest(
      static_cast<std::size_t>(actor_id), model_id, hand, material, appearance);
  // Native (#48): scripts load equipment for published actors, so the actor
  // owns the load and removal cancels it before the equipment memory goes.
  // The actor provides that memory when the record binds.
  static_cast<void>(host.QueueOwnedAsset(request, actor));
}

[[nodiscard]] bool SubmitEquippedEquipment(OwnedSpawnAssets& assets,
                                           ActorSpawnHost& host,
                                           SpawnedActor actor, std::size_t slot,
                                           int model_id, EquipmentHand hand,
                                           int material,
                                           const Appearance& appearance) {
  if (!appearance && model_id == kUnchangedEquipment) {
    return true;
  }
  const ActorRecordPart part = hand == EquipmentHand::kWeapon
                                   ? ActorRecordPart::kWeapon
                                   : ActorRecordPart::kShield;
  const std::size_t record = ActorPartRecordSlot(slot, part);
  if (record >= kEquipmentModelSlots) {
    host.Refuse(SpawnRefusal::kEquipmentSlot);
    return false;
  }
  host.ReleaseWeaponModel(actor, static_cast<int>(record));
  if (!appearance && model_id == 0) {
    return true;
  }
  ActorAssetRequest request =
      EquipmentLoadRequest(slot, model_id, hand, material, appearance);
  return assets.Submit(part, request);
}

void ReleaseEquippedAssets(ActorSpawnHost& host, SpawnedActor actor,
                           std::size_t slot) {
  host.ReleaseActorModel(actor, static_cast<int>(ActorPartRecordSlot(
                                    slot, ActorRecordPart::kBody)));
  host.ReleaseWeaponModel(actor, static_cast<int>(ActorPartRecordSlot(
                                     slot, ActorRecordPart::kWeapon)));
  host.ReleaseWeaponModel(actor, static_cast<int>(ActorPartRecordSlot(
                                     slot, ActorRecordPart::kShield)));
}

[[nodiscard]] SpawnedActor AllocateEquipped(
    ActorSpawnHost& host, std::size_t slot, int model_id, int blade_model,
    int blade_material, int shield_model, int shield_material,
    SpawnPlacement placement, int flags, const AshleyEquipment* inventory) {
  const SpawnedActor actor =
      host.Allocate({.shape = ActorShape::kEquipped,
                     .model_id = static_cast<std::uint16_t>(model_id)},
                    slot);
  if (actor == SpawnedActor::kNone) {
    host.Refuse(SpawnRefusal::kAllocation);
    return SpawnedActor::kNone;
  }
  const std::uint8_t category =
      inventory && inventory->blade_appearance
          ? inventory->blade_category
          : EquippedWeaponCategory(blade_model, host.WeaponCategoryBounds());
  host.SetEquippedWeaponCategory(actor, category);
  OwnedSpawnAssets assets(host, actor, slot);
  ActorAssetRequest model =
      ModelLoadRequest(static_cast<int>(slot), model_id, placement, flags);
  bool submitted = assets.Submit(ActorRecordPart::kBody, model);
  if (submitted && model_id != kBareModel) {
    host.QueueBaseSequence(actor, slot);
    submitted = SubmitEquippedEquipment(
        assets, host, actor, slot, blade_model, EquipmentHand::kWeapon,
        blade_material, inventory ? inventory->blade_appearance : std::nullopt);
    if (submitted) {
      submitted = SubmitEquippedEquipment(
          assets, host, actor, slot, shield_model, EquipmentHand::kShield,
          shield_material,
          inventory ? inventory->shield_appearance : std::nullopt);
    }
    if (submitted) {
      host.QueueWeaponSequence(actor, slot, category, flags);
    }
  }
  if (!submitted || !assets.Finish()) {
    host.Refuse(SpawnRefusal::kAssetQueue);
    if (!assets.CancelOrFinish()) {
      return SpawnedActor::kNone;
    }
    ReleaseEquippedAssets(host, actor, slot);
    host.DiscardUninstalled(actor);
    return SpawnedActor::kNone;
  }
  return actor;
}

void Register(ActorSpawnHost& host, SpawnedActor actor, std::size_t slot,
              int model_id, int blade_id, int shield_id, int flags) {
  host.PlayAnimation(slot, kIdleAnimation);
  host.SetDisplayFlags(slot, kLoadingDisplayFlags);
  host.Install(slot, actor);
  ApplyDefaults(host, slot, model_id, blade_id, shield_id, flags);
  host.SetWalkRunSpeeds(slot, kRegisteredWalkSpeed, kRegisteredRunSpeed);
  host.SetCombatPose(slot, kNeutralCombatPose);
  const SpawnedState state = host.State(slot);
  LinkListed(host, slot, state.kind);
  host.SetDisplayFlags(slot, SettledDisplayFlags(state.weapon_drawn));
  host.SetTemplateWord(slot, 0);
  static_cast<void>(host.CreateAiState(slot, kFreshAiFlags));
}

}  // namespace

const char* SpawnRefusalText(SpawnRefusal refusal) {
  switch (refusal) {
    case SpawnRefusal::kActorSlot:
      return "actor id outside the actor table";
    case SpawnRefusal::kNoActor:
      return "no actor in the slot";
    case SpawnRefusal::kEquipmentSlot:
      return "equipment model slot outside the weapon model table";
    case SpawnRefusal::kAllocation:
      return "actor allocation refused";
    case SpawnRefusal::kAssetQueue:
      return "actor asset request submission or completion failed";
    case SpawnRefusal::kNoLeader:
      return "listed actor without Ashley's actor to follow";
    case SpawnRefusal::kSelfLeader:
      return "room enemy in Ashley's slot would follow itself";
    case SpawnRefusal::kAshleyBlade:
      return "Ashley's weapon names no blade in the inventory";
    case SpawnRefusal::kAshleyActor:
      return "Ashley's actor could not be created";
    case SpawnRefusal::kNoCharacter:
      return "no character actor to restore";
    case SpawnRefusal::kNativeAssets:
      return "room enemy has incomplete native archetype resources";
    case SpawnRefusal::kAttackReach:
      return "weapon range plus reach exceeds the targeting volume";
  }
  return "unknown refusal";
}

RoomSpawn RoomSpawnOf(std::uint8_t index,
                      const Content::RoomEnemyPlacement& enemy) {
  const auto drop = [](const Content::RoomItemDrop& item) {
    return ItemDrop{.id = static_cast<std::uint16_t>(item.item),
                    .count = static_cast<std::uint8_t>(item.amount),
                    .definition = item.definition};
  };
  std::vector<ItemDrop> guaranteed{
      enemy.drop ? drop(*enemy.drop) : ItemDrop{},
      enemy.second_drop ? drop(*enemy.second_drop) : ItemDrop{}};
  for (const auto& item : enemy.additional_drops) {
    guaranteed.push_back(drop(item));
  }
  return {
      .index = index,
      .placement = {.tile_x = static_cast<std::uint8_t>(enemy.tile_x),
                    .surface = static_cast<std::uint8_t>(enemy.surface),
                    .tile_z = static_cast<std::uint8_t>(enemy.tile_z),
                    .facing = static_cast<std::uint8_t>(enemy.facing_quadrant)},
      .ai = enemy.ai,
      .guaranteed_items = std::move(guaranteed),
      .random_drop = enemy.random_drop ? drop(*enemy.random_drop) : ItemDrop{},
      .facing = static_cast<std::uint8_t>(enemy.disposition),
      .variant = static_cast<std::uint8_t>(enemy.variant),
      .combat_pose = static_cast<std::uint8_t>(enemy.combat_pose),
      .enemy_id = enemy.enemy_id};
}

SpawnDisposition DispositionFor(std::size_t slot, int flags) {
  if (slot == kAshleySlot) {
    return {.kind = kLeaderActorKind};
  }
  if (slot == 1) {
    return {.kind = kNeutralActorKind};
  }
  switch (flags & kSpawnFlagKindMask) {
    case kSpawnFlagDrawn:
      return {.kind = static_cast<std::uint16_t>(kHostileActorKind),
              .weapon_drawn = true};
    case kSpawnFlagFollower:
    case kSpawnFlagFollowerAlt:
      return {.kind = static_cast<std::uint16_t>(kPeacefulActorKind)};
    default:
      return {.kind = kNeutralActorKind};
  }
}

MovementGait DefaultMovementGait(int model_id) {
  // func_80076D50 (146C.c:6341): two models move on their own classes.
  constexpr int kWideStrideModel = 41;
  constexpr int kHeavyStrideModel = 48;
  constexpr MovementGait kWideStride{.movement_class = 16, .gait_class = 32};
  constexpr MovementGait kHeavyStride{.movement_class = 2, .gait_class = 8};
  constexpr MovementGait kDefaultStride{.movement_class = 2, .gait_class = 4};
  if (model_id == kWideStrideModel) {
    return kWideStride;
  }
  if (model_id == kHeavyStrideModel) {
    return kHeavyStride;
  }
  return kDefaultStride;
}

std::uint8_t EquippedWeaponCategory(
    int blade_model,
    std::span<const std::uint8_t, kWeaponCategoryBounds> bounds) {
  if (blade_model == 0) {
    return kUnarmedWeaponCategory;
  }
  for (std::size_t category = 1; category < kWeaponCategoryBounds; ++category) {
    if (bounds[category] >= blade_model) {
      return static_cast<std::uint8_t>(category);
    }
  }
  return static_cast<std::uint8_t>(kWeaponCategoryBounds);
}

std::int32_t ClampInitialStat(std::int32_t base, std::int32_t roll) {
  const std::int64_t value = std::int64_t{base} + roll;
  if (base <= kMaxInitialStat) {
    return static_cast<std::int32_t>(
        std::clamp<std::int64_t>(value, 0, kMaxInitialStat));
  }
  return VS::Battle::SaturateStat(value);
}

std::uint32_t ScaledSpeed(std::uint32_t speed) {
  const std::uint64_t scaled =
      std::uint64_t{speed} * kSpeedScaleNumerator / kSpeedScaleDenominator;
  return static_cast<std::uint32_t>(scaled);
}

std::int32_t InitialStatuses(std::int32_t immunities) {
  constexpr std::uint32_t kSignBit = 0x80000000U;
  return immunities < 0 ? static_cast<std::int32_t>(kSignBit) : 0;
}

std::optional<AttackReach> AttackReachFor(WeaponRange range,
                                          std::uint8_t reach) {
  const auto combined =
      Items::WithActorReach({range.range, range.range_y, range.range_z}, reach);
  if (!combined) return std::nullopt;
  return AttackReach{.range = combined->range,
                     .range_y = combined->range_y,
                     .range_z = combined->range_z,
                     .shape_angle = static_cast<std::uint8_t>(
                         range.attack_shape_angle & kAttackShapeAngleMask)};
}

std::uint8_t AuxiliaryTextureSlot(int actor_id) {
  // The original rounded the division by 256 toward zero.
  constexpr int kTextureSlotDivisor = 256;
  return static_cast<std::uint8_t>(actor_id / kTextureSlotDivisor);
}

SpawnPlacement RoomEnemyPlacement(
    const RoomSpawn& spawn, const std::optional<RememberedSpawn>& remembered) {
  if (remembered) {
    return {.tile_x = remembered->placement.tile_x,
            .surface = static_cast<std::uint8_t>(remembered->placement.surface &
                                                 kSurfaceMask),
            .tile_z = remembered->placement.tile_z,
            .facing = remembered->placement.facing};
  }
  return {.tile_x = spawn.placement.tile_x,
          .surface =
              static_cast<std::uint8_t>(spawn.placement.surface & kSurfaceMask),
          .tile_z = spawn.placement.tile_z,
          .facing = static_cast<std::uint8_t>(spawn.placement.facing
                                              << kFacingQuadrantShift)};
}

std::optional<AshleyEquipment> ChooseAshleyEquipment(
    const Items::InventoryModel& inventory, std::uint8_t reach) {
  AshleyEquipment equipment;
  for (const auto& entry : inventory.State().weapons) {
    if (!entry.item.equipped) continue;
    equipment.weapon =
        inventory.HandleAt(Items::InventoryTable::kWeapon, entry.slot);
    Items::WeaponLoadout weapon;
    if (!equipment.weapon ||
        !Items::LoadInventoryWeaponStats(weapon, equipment.weapon, inventory) ||
        !Items::WithActorReach(weapon.range, reach)) {
      return std::nullopt;
    }
    equipment.blade_model = weapon.blade.import_model;
    equipment.blade_appearance = weapon.blade.appearance;
    if (equipment.blade_appearance)
      equipment.blade_category = weapon.blade.category;
    equipment.blade_material = weapon.blade.material;
  }
  for (const auto& entry : inventory.State().shields) {
    if (!entry.item.equipped) continue;
    equipment.shield =
        inventory.HandleAt(Items::InventoryTable::kShield, entry.slot);
    Items::ShieldLoadout shield;
    if (!equipment.shield ||
        !Items::LoadInventoryShieldStats(shield, equipment.shield, inventory)) {
      return std::nullopt;
    }
    equipment.shield_model = shield.base.import_model;
    equipment.shield_appearance = shield.base.appearance;
    equipment.shield_material = shield.base.material;
  }
  return equipment;
}

// decomp: BATTLE.PRG func_800765B0 (src/BATTLE/BATTLE.PRG/146C.c:5877)
SpawnedActor CreateAuxiliaryActor(ActorSpawnHost& host, int index, int actor_id,
                                  SpawnPlacement placement, int material) {
  if (index == kAnyAuxiliarySlot) {
    std::optional<int> free;
    for (std::size_t slot = kFirstAuxiliarySlot; slot < kSpawnActorSlots;
         ++slot) {
      if (host.ActorAt(slot) == SpawnedActor::kNone) {
        free = static_cast<int>(slot);
        break;
      }
    }
    if (!free) {
      host.Diagnostic(kNoAuxiliarySlotDiagnostic);
      return SpawnedActor::kNone;
    }
    index = *free;
  }
  const std::optional<std::size_t> slot = CheckedSlot(host, index);
  if (!slot || host.ActorAt(*slot) != SpawnedActor::kNone) {
    return SpawnedActor::kNone;
  }
  const SpawnedActor actor =
      host.Allocate({.shape = ActorShape::kAuxiliary,
                     .model_id = static_cast<std::uint16_t>(actor_id)},
                    *slot);
  if (actor == SpawnedActor::kNone) {
    host.Refuse(SpawnRefusal::kAllocation);
    return SpawnedActor::kNone;
  }
  host.WriteAuxiliaryIdentity(actor, {.id = index});

  SpawnPlacement queued = placement;
  queued.surface &= kSurfaceMask;
  ActorAssetRequest request{};
  request.kind = static_cast<std::uint8_t>(ActorAssetKind::kGimmick);
  request.placement = PackPlacement(queued);
  request.sub_kind = static_cast<std::uint8_t>(actor_id);
  request.texture_slot = AuxiliaryTextureSlot(actor_id);
  request.material = static_cast<std::uint8_t>(material);
  request.variant =
      static_cast<std::uint8_t>(placement.surface >> kVariantShift);
  OwnedSpawnAssets assets(host, actor, *slot);
  if (!assets.Submit(ActorRecordPart::kGimmick, request) || !assets.Finish()) {
    host.Refuse(SpawnRefusal::kAssetQueue);
    if (assets.CancelOrFinish()) host.DiscardUninstalled(actor);
    return SpawnedActor::kNone;
  }

  host.Install(*slot, actor);
  if (host.ActorAt(*slot) != actor) {
    host.Refuse(SpawnRefusal::kAllocation);
    host.DiscardUninstalled(actor);
    return SpawnedActor::kNone;
  }
  host.InitializePlaceholder(*slot, actor_id);
  static_cast<void>(host.CreateAiState(*slot, kFreshAiFlags));
  host.SetDisplayFlags(*slot, kWeaponDrawnDisplayFlags);
  return actor;
}

// decomp: BATTLE.PRG func_80076784 (src/BATTLE/BATTLE.PRG/146C.c:5941)
void ApplyActorInitialStats(ActorSpawnHost& host, std::size_t slot,
                            const CharacterTemplate& character,
                            bool randomize) {
  if (InstalledActor(host, slot)) {
    ApplyInitialStats(host, slot, character, randomize);
  }
}

// decomp: BATTLE.PRG func_80076D50 (src/BATTLE/BATTLE.PRG/146C.c:6104)
void InitializeActorDefaults(ActorSpawnHost& host, std::size_t slot,
                             int model_id, int blade_id, int shield_id,
                             int flags) {
  if (InstalledActor(host, slot)) {
    ApplyDefaults(host, slot, model_id, blade_id, shield_id, flags);
  }
}

std::optional<ActorRecordPart> ActorRecordPartAt(
    ActorShape shape, std::size_t slot, Content::ActorRecordTable table,
    std::size_t record) {
  static constexpr std::array kEquippedParts{ActorRecordPart::kBody,
                                             ActorRecordPart::kWeapon,
                                             ActorRecordPart::kShield};
  static constexpr std::array kSecondaryBodyParts{ActorRecordPart::kBody,
                                                  ActorRecordPart::kSecondBody};
  static constexpr std::array kAuxiliaryParts{ActorRecordPart::kGimmick};
  std::span<const ActorRecordPart> parts;
  switch (shape) {
    case ActorShape::kEquipped:
      parts = kEquippedParts;
      break;
    case ActorShape::kSecondaryBody:
      parts = kSecondaryBodyParts;
      break;
    case ActorShape::kAuxiliary:
      parts = kAuxiliaryParts;
      break;
  }
  for (const ActorRecordPart part : parts) {
    if (ActorPartTable(part) == table &&
        ActorPartRecordSlot(slot, part) == record) {
      return part;
    }
  }
  return std::nullopt;
}

std::optional<ActorRecordPart> OwnedActorRecordPart(
    const ActorInstanceTable& handles, SpawnedActor actor,
    Content::ActorRecordTable table, int record) {
  const std::optional<std::size_t> slot = handles.Slot(actor);
  const std::optional<ActorDefinition> definition = handles.Definition(actor);
  if (!slot || !definition || record < 0) {
    return std::nullopt;
  }
  return ActorRecordPartAt(definition->shape, *slot, table,
                           static_cast<std::size_t>(record));
}

// decomp: BATTLE.PRG func_80076F24 (src/BATTLE/BATTLE.PRG/146C.c:6179)
void InitializeActorFromTemplate(ActorSpawnHost& host, std::size_t slot,
                                 const CharacterTemplate& character,
                                 int blade_id, int shield_id, int flags,
                                 bool randomize) {
  if (InstalledActor(host, slot)) {
    ApplyTemplate(host, slot, character, blade_id, shield_id, flags, randomize);
  }
}

// decomp: BATTLE.PRG func_80077078 (src/BATTLE/BATTLE.PRG/146C.c:6234)
int QueueActorModelLoad(ActorSpawnHost& host, SpawnedActor actor, int index,
                        int model_id, SpawnPlacement placement, int flags) {
  if (actor == SpawnedActor::kNone) {
    host.Refuse(SpawnRefusal::kNoActor);
    return kRefusedModelLoad;
  }
  return QueueModelLoad(host, actor, index, model_id, placement, flags);
}

// decomp: BATTLE.PRG setActorWeaponModel (src/BATTLE/BATTLE.PRG/146C.c:6270;
// was func_80077130)
void QueueEquipmentModelLoad(ActorSpawnHost& host, SpawnedActor actor,
                             int actor_id, int model_id, EquipmentHand hand,
                             int material) {
  if (actor == SpawnedActor::kNone) {
    host.Refuse(SpawnRefusal::kNoActor);
    return;
  }
  QueueEquipment(host, actor, actor_id, model_id, hand, material);
}

// decomp: BATTLE.PRG func_80077240 (src/BATTLE/BATTLE.PRG/146C.c:6307)
SpawnedActor AllocateActorWithEquipment(ActorSpawnHost& host, int actor_id,
                                        int model_id, int blade_model,
                                        int blade_material, int shield_model,
                                        int shield_material,
                                        SpawnPlacement placement, int flags,
                                        const AshleyEquipment* inventory) {
  const std::optional<std::size_t> slot = CheckedSlot(host, actor_id);
  if (!slot || host.ActorAt(*slot) != SpawnedActor::kNone ||
      *slot >= kEquippedActorSlots) {
    return SpawnedActor::kNone;
  }
  return AllocateEquipped(host, *slot, model_id, blade_model, blade_material,
                          shield_model, shield_material, placement, flags,
                          inventory);
}

// decomp: BATTLE.PRG func_800773BC (src/BATTLE/BATTLE.PRG/146C.c:6352)
void RegisterLoadedActor(ActorSpawnHost& host, SpawnedActor actor,
                         std::size_t slot, int model_id, int blade_id,
                         int shield_id, int flags) {
  if (slot >= kBattleActorSlots) {
    host.Refuse(SpawnRefusal::kActorSlot);
    return;
  }
  if (actor == SpawnedActor::kNone) {
    host.Refuse(SpawnRefusal::kNoActor);
    return;
  }
  if (!LeaderLinkAllowed(host, slot, flags, true)) {
    return;
  }
  Register(host, actor, slot, model_id, blade_id, shield_id, flags);
}

// decomp: BATTLE.PRG func_800774FC (src/BATTLE/BATTLE.PRG/146C.c:6377)
// The original allocated through func_80077240 and linked Ashley's list while
// registering; the leader link is checked before AllocateActorWithEquipment
// so a refused link allocates nothing.
SpawnedActor CreateActorWithEquipment(ActorSpawnHost& host, int actor_id,
                                      int model_id, int blade_model,
                                      int blade_material, int shield_model,
                                      int shield_material,
                                      SpawnPlacement placement, int flags,
                                      const AshleyEquipment* inventory) {
  const std::optional<std::size_t> slot = CheckedSlot(host, actor_id);
  if (!slot || host.ActorAt(*slot) != SpawnedActor::kNone ||
      *slot >= kEquippedActorSlots) {
    return SpawnedActor::kNone;
  }
  if (!LeaderLinkAllowed(host, *slot, flags, true)) {
    return SpawnedActor::kNone;
  }
  const SpawnedActor actor = AllocateActorWithEquipment(
      host, actor_id, model_id, blade_model, blade_material, shield_model,
      shield_material, placement, flags, inventory);
  if (actor == SpawnedActor::kNone) {
    return SpawnedActor::kNone;
  }
  DrainAssetQueue(host);
  Register(host, actor, *slot, model_id, blade_model, shield_model, flags);
  return actor;
}

namespace {

// The parts of a room enemy's native archetype its spawn queues.
struct RoomEnemyParts {
  bool second_body = false;
  bool bare = false;
  bool weapon = false;
  bool shield = false;
  bool battle_animation = false;
  bool common_animation = false;
};

bool HasBladeAppearance(const CharacterTemplate& character) {
  return character.equipment && character.equipment->weapon.blade.appearance;
}

bool HasShieldAppearance(const CharacterTemplate& character) {
  return character.equipment && character.equipment->shield.base.appearance;
}

// Native (#200): a room enemy loads only from its native archetype; the ZUD
// file read and section parse are retired.
[[nodiscard]] const NativeRoomEnemyAssets* RoomEnemySource(
    ActorSpawnHost& host, const CharacterTemplate& character) {
  const auto& native = character.native_assets;
  if (!native || !native->archetype || !native->archetype->body ||
      (character.model_id != kBareModel && !native->secondary_body &&
       ((character.blade_model != 0 && !HasBladeAppearance(character) &&
         !native->archetype->weapon) ||
        (character.shield_model != 0 && !HasShieldAppearance(character) &&
         !native->archetype->shield)))) {
    host.Refuse(SpawnRefusal::kNativeAssets);
    return nullptr;
  }
  return &*native;
}

// The second body, equipment and animation requests after the body's, each
// carrying the previous request's fields as the original's stack record did.
[[nodiscard]] bool QueueRoomEnemyParts(
    OwnedSpawnAssets& assets, ActorAssetRequest& request, std::size_t slot,
    const NativeRoomEnemyAssets& native, const CharacterTemplate& character,
    const RoomEnemyParts& parts, std::uint8_t body_model,
    std::uint8_t category) {
  const auto slot_byte = static_cast<std::uint8_t>(slot);
  request.native_model.reset();
  request.native_texture.reset();
  if (parts.second_body) {
    request.kind = static_cast<std::uint8_t>(ActorAssetKind::kActorModelLoad);
    request.model_id = static_cast<std::int16_t>(body_model + 1);
    request.sub_kind = slot_byte;
    request.texture_slot = kSecondBodyTextureSlot;
    request.variant = 0;
    request.native_model = native.secondary_body;
    request.native_texture = native.secondary_texture;
    if (!assets.Submit(ActorRecordPart::kSecondBody, request)) return false;
    request.native_model.reset();
    request.native_texture.reset();
  } else {
    if (parts.weapon) {
      request.kind =
          static_cast<std::uint8_t>(ActorAssetKind::kWeaponModelParse);
      request.data = Content::AssetAddress::kNone;
      request.native_weapon = native.archetype->weapon;
      request.appearance = character.equipment
                               ? character.equipment->weapon.blade.appearance
                               : std::nullopt;
      request.model_id = character.blade_model;
      request.sub_kind = slot_byte;
      request.texture_slot = kWeaponTextureSlot;
      request.material = character.weapon_material;
      if (!assets.Submit(ActorRecordPart::kWeapon, request)) return false;
    }
    if (parts.shield) {
      request.kind =
          static_cast<std::uint8_t>(ActorAssetKind::kWeaponModelParse);
      request.data = Content::AssetAddress::kNone;
      request.native_weapon = native.archetype->shield;
      request.appearance = character.equipment
                               ? character.equipment->shield.base.appearance
                               : std::nullopt;
      request.model_id = character.shield_model;
      request.sub_kind = slot_byte;
      request.texture_slot = kShieldTextureSlot;
      request.material = character.shield_material;
      if (!assets.Submit(ActorRecordPart::kShield, request)) return false;
    }
  }
  request.native_weapon.reset();
  request.appearance.reset();
  if (parts.battle_animation) {
    request.kind = static_cast<std::uint8_t>(ActorAssetKind::kSequenceParse);
    request.data = Content::AssetAddress::kNone;
    request.native_sequence = native.archetype->battle_animation;
    request.sub_kind = 0;
    request.model_id = category;
    if (!assets.SubmitSequence(request)) return false;
  }
  if (parts.common_animation) {
    request.kind = static_cast<std::uint8_t>(ActorAssetKind::kSequenceParse);
    request.data = Content::AssetAddress::kNone;
    request.native_sequence = native.archetype->common_animation;
    request.sub_kind = 0;
    request.model_id = 0;
    if (!assets.SubmitSequence(request)) return false;
  }
  return true;
}

void ReleaseRoomEnemyAssets(ActorSpawnHost& host, SpawnedActor actor,
                            std::size_t slot, const RoomEnemyParts& parts) {
  const auto release_record = [&](ActorRecordPart part) {
    const std::size_t record = ActorPartRecordSlot(slot, part);
    if (record < Content::kActorRecordSlots) {
      host.ReleaseActorModel(actor, static_cast<int>(record));
    }
  };
  const auto release_equipment = [&](ActorRecordPart part) {
    const std::size_t record = ActorPartRecordSlot(slot, part);
    if (record < Content::kWeaponModelSlots) {
      host.ReleaseWeaponModel(actor, static_cast<int>(record));
    }
  };
  release_record(ActorRecordPart::kBody);
  if (parts.second_body) {
    release_record(ActorRecordPart::kSecondBody);
    return;
  }
  if (parts.weapon) release_equipment(ActorRecordPart::kWeapon);
  if (parts.shield) release_equipment(ActorRecordPart::kShield);
}

void DiscardRoomEnemy(ActorSpawnHost& host, SpawnedActor actor,
                      std::size_t slot, const RoomEnemyParts& parts) {
  ReleaseRoomEnemyAssets(host, actor, slot, parts);
  host.DiscardUninstalled(actor);
}

// Installs the loaded enemy, applies its template and restores what its room
// remembered of it.
[[nodiscard]] bool SettleRoomEnemy(
    ActorSpawnHost& host, std::size_t slot, SpawnedActor actor,
    const RoomSpawn& spawn, const CharacterTemplate& character,
    const std::optional<RememberedSpawn>& remembered, int flags) {
  host.Install(slot, actor);
  if (host.ActorAt(slot) != actor) {
    return false;
  }
  if (!ApplyTemplate(host, slot, character, character.blade_model,
                     character.shield_model, flags, true))
    return false;
  const SpawnedState state = host.State(slot);
  host.SetDisplayFlags(slot, SettledDisplayFlags(state.weapon_drawn));
  host.PlayAnimation(slot, kIdleAnimation);
  host.SetWalkRunSpeeds(slot,
                        std::uint64_t{state.walk_speed} << kSpeedFractionBits,
                        std::uint64_t{state.run_speed} << kSpeedFractionBits);
  if ((state.kind & kListedActorKinds) != 0) {
    host.LinkAfterLeader(slot);
  }
  host.WriteSpawnDetails(slot, {.facing = spawn.facing,
                                .spawn_byte = spawn.combat_pose,
                                .room_spawn_index = spawn.index,
                                .guaranteed_items = spawn.guaranteed_items,
                                .random_drop = spawn.random_drop,
                                .ai = spawn.ai,
                                .ai_settings = character.ai_settings});

  int ai_state = 0;
  if (remembered) {
    host.RestoreRemembered(slot, *remembered);
    host.InflictStatuses(slot, remembered->statuses);
    ai_state = host.CreateAiState(slot, remembered->ai_flags);
  } else {
    ai_state = host.CreateAiState(slot, kFreshAiFlags);
  }
  host.SetCombatPose(slot,
                     ai_state == 0 ? spawn.combat_pose : kNeutralCombatPose);
  return true;
}
}  // namespace

// decomp: BATTLE.PRG func_800775C0 (src/BATTLE/BATTLE.PRG/146C.c:6578)
SpawnedActor SpawnRoomEnemy(ActorSpawnHost& host, int actor_id,
                            const RoomSpawn& spawn,
                            const CharacterTemplate& character, int flags) {
  const std::optional<std::size_t> checked = CheckedSlot(host, actor_id);
  if (!checked || host.ActorAt(*checked) != SpawnedActor::kNone) {
    return SpawnedActor::kNone;
  }
  const std::size_t slot = *checked;
  if (!LeaderLinkAllowed(host, slot, flags, false)) {
    return SpawnedActor::kNone;
  }
  const NativeRoomEnemyAssets* const native = RoomEnemySource(host, character);
  if (native == nullptr) {
    return SpawnedActor::kNone;
  }
  RoomEnemyParts parts;
  parts.second_body = native->secondary_body != nullptr;
  parts.bare = character.model_id == kBareModel;
  parts.battle_animation =
      !parts.bare &&
      (slot < 2 || (flags & kSpawnFlagKindMask) == kSpawnFlagDrawn) &&
      native->archetype->battle_animation != nullptr;
  parts.common_animation =
      !parts.bare && native->archetype->common_animation != nullptr;
  const bool has_blade =
      HasBladeAppearance(character) || character.blade_model != 0;
  const bool has_shield =
      HasShieldAppearance(character) || character.shield_model != 0;
  parts.weapon = !parts.bare && !parts.second_body && has_blade;
  parts.shield = !parts.bare && !parts.second_body && has_shield;

  const SpawnedActor actor = host.AllocateRoomEnemy(
      {.shape = parts.second_body ? ActorShape::kSecondaryBody
                                  : ActorShape::kEquipped,
       .model_id = character.model_id},
      slot, spawn.enemy_id, native->archetype);
  if (actor == SpawnedActor::kNone) {
    host.Refuse(SpawnRefusal::kAllocation);
    return SpawnedActor::kNone;
  }
  const std::uint8_t category =
      has_blade ? character.blade_category : kUnarmedWeaponCategory;
  host.SetEquippedWeaponCategory(actor, category);
  const std::optional<RememberedSpawn> remembered =
      host.Remembered(spawn.index);
  // The zone template at the ZUD index was the enemy's own, so its model is
  // the template's.
  const std::uint8_t body_model = character.model_id;

  // One request, its fields carried from each queued request to the next as
  // the original's stack record was.
  ActorAssetRequest request{};
  request.kind = static_cast<std::uint8_t>(ActorAssetKind::kActorModelParse);
  request.data = Content::AssetAddress::kNone;
  if (!parts.bare) {
    request.native_model = native->archetype->body;
    request.native_texture = native->body_texture;
  }
  request.model_id = body_model;
  request.placement = PackPlacement(RoomEnemyPlacement(spawn, remembered));
  request.sub_kind = kDefaultSubKind;
  request.variant = static_cast<std::uint8_t>(spawn.variant & 1U);
  request.material = character.material;
  OwnedSpawnAssets assets(host, actor, slot);
  if (!assets.Submit(ActorRecordPart::kBody, request) ||
      (!parts.bare &&
       !QueueRoomEnemyParts(assets, request, slot, *native, character, parts,
                            body_model, category))) {
    host.Refuse(SpawnRefusal::kAssetQueue);
    if (!assets.CancelOrFinish()) return SpawnedActor::kNone;
    DiscardRoomEnemy(host, actor, slot, parts);
    return SpawnedActor::kNone;
  }
  if (!assets.Finish()) {
    host.Refuse(SpawnRefusal::kAssetQueue);
    if (!assets.CancelOrFinish()) return SpawnedActor::kNone;
    DiscardRoomEnemy(host, actor, slot, parts);
    return SpawnedActor::kNone;
  }
  if (!SettleRoomEnemy(host, slot, actor, spawn, character, remembered,
                       flags)) {
    DiscardRoomEnemy(host, actor, slot, parts);
    return SpawnedActor::kNone;
  }
  return actor;
}

// decomp: BATTLE.PRG func_8007C8F8 (src/BATTLE/BATTLE.PRG/146C.c:8881)
// The script advances immediately; the actor load table reports and forgets
// the eventual outcome. A request without its destination owner is refused.
int QueueAshleyModelLoad(ActorSpawnHost& host, int model_id) {
  const SpawnedActor ashley = host.ActorAt(kAshleySlot);
  if (ashley == SpawnedActor::kNone) {
    host.Refuse(SpawnRefusal::kNoActor);
    return 0;
  }
  ActorAssetRequest request{};
  request.model_id = static_cast<std::int16_t>(model_id);
  request.kind = static_cast<std::uint8_t>(ActorAssetKind::kActorModelLoad);
  request.target_slot = static_cast<std::int8_t>(kAshleySlot);
  const int queued = host.QueueOwnedAsset(request, ashley);
  if (queued < 0) {
    host.Refuse(SpawnRefusal::kAssetQueue);
    return 0;
  }
  return queued + 1;
}

// decomp: BATTLE.PRG spawnModelActor (src/BATTLE/BATTLE.PRG/146C.c:8891; was
// func_8007C928)
bool ScriptedActorSpawnTable::ContainsSlot(std::size_t slot) const {
  return slot < pending_.size() && pending_.at(slot).has_value();
}

bool ScriptedActorSpawnTable::ContainsActor(SpawnedActor actor) const {
  return std::ranges::any_of(pending_, [actor](const auto& pending) {
    return pending && pending->actor == actor;
  });
}

bool ScriptedActorSpawnTable::Track(PendingScriptedActorSpawn spawn) {
  if (spawn.actor == SpawnedActor::kNone || spawn.slot >= pending_.size() ||
      pending_.at(spawn.slot).has_value()) {
    return false;
  }
  pending_.at(spawn.slot) = spawn;
  return true;
}

std::optional<PendingScriptedActorSpawn> ScriptedActorSpawnTable::Take(
    SpawnedActor actor) {
  for (auto& pending : pending_) {
    if (pending && pending->actor == actor) {
      const PendingScriptedActorSpawn spawn = *pending;
      pending.reset();
      return spawn;
    }
  }
  return std::nullopt;
}

std::optional<PendingScriptedActorSpawn> ScriptedActorSpawnTable::TakeSlot(
    std::size_t slot) {
  if (slot >= pending_.size() || !pending_.at(slot)) {
    return std::nullopt;
  }
  const PendingScriptedActorSpawn spawn = *pending_.at(slot);
  pending_.at(slot).reset();
  return spawn;
}

void ScriptedActorSpawnTable::Reset() { pending_.fill(std::nullopt); }

namespace {
void DiscardPendingScriptedActor(ActorSpawnHost& host,
                                 const PendingScriptedActorSpawn& spawn) {
  if (!host.CancelOwnedAssets(spawn.actor)) {
    DrainAssetQueue(host);
  }
  host.ReleaseActorModel(spawn.actor, static_cast<int>(spawn.slot));
  host.DiscardUninstalled(spawn.actor);
}
}  // namespace

int QueueScriptedActorSpawn(ActorSpawnHost& host,
                            ScriptedActorSpawnTable& pending,
                            std::uint32_t actor_id, int model_id,
                            SpawnPlacement placement) {
  if (actor_id >= kSpawnActorSlots) {
    return 0;
  }
  const std::size_t slot = actor_id;
  if (pending.ContainsSlot(slot) || host.ActorAt(slot) != SpawnedActor::kNone) {
    return 0;
  }
  const SpawnedActor actor =
      host.Allocate({.shape = ActorShape::kEquipped,
                     .model_id = static_cast<std::uint16_t>(model_id)},
                    slot);
  if (actor == SpawnedActor::kNone) {
    host.Refuse(SpawnRefusal::kAllocation);
    return 0;
  }
  // Native (#55): keep the actor unpublished until its owned model load
  // completes, so its slot never exposes an uninitialized model.
  const int request = host.QueueOwnedAsset(
      ModelLoadRequest(static_cast<int>(slot), model_id, placement, 0), actor);
  if (request < 0) {
    host.DiscardUninstalled(actor);
    host.Refuse(SpawnRefusal::kAssetQueue);
    return 0;
  }
  if (!pending.Track({.actor = actor, .slot = slot, .model_id = model_id})) {
    DiscardPendingScriptedActor(
        host, {.actor = actor, .slot = slot, .model_id = model_id});
    host.Refuse(SpawnRefusal::kAssetQueue);
    return 0;
  }
  return request + 1;
}

void CompleteScriptedActorSpawn(ActorSpawnHost& host,
                                ScriptedActorSpawnTable& pending,
                                SpawnedActor actor,
                                Content::ActorAssetOutcome outcome) {
  const std::optional<PendingScriptedActorSpawn> spawn = pending.Take(actor);
  if (!spawn) {
    return;
  }
  if (outcome != Content::ActorAssetOutcome::kLoaded) {
    host.Refuse(SpawnRefusal::kAssetQueue);
    DiscardPendingScriptedActor(host, *spawn);
    return;
  }
  if (!host.InstallIfEmpty(spawn->slot, actor)) {
    host.Refuse(SpawnRefusal::kAllocation);
    DiscardPendingScriptedActor(host, *spawn);
    return;
  }
  ApplyDefaults(host, spawn->slot, spawn->model_id, 0, 0, kScriptedSpawnFlags);
  static_cast<void>(host.CreateAiState(spawn->slot, kFreshAiFlags));
}

bool CancelScriptedActorSpawn(ActorSpawnHost& host,
                              ScriptedActorSpawnTable& pending,
                              std::size_t slot) {
  const std::optional<PendingScriptedActorSpawn> spawn = pending.TakeSlot(slot);
  if (!spawn) {
    return false;
  }
  DiscardPendingScriptedActor(host, *spawn);
  return true;
}

// decomp: BATTLE.PRG setActorWeaponModels (src/BATTLE/BATTLE.PRG/146C.c:8920;
// was func_8007CA20)
void LoadActorEquipmentModels(ActorSpawnHost& host, int actor_id,
                              int blade_model, int shield_model) {
  const std::optional<std::size_t> slot = CheckedSlot(host, actor_id);
  if (!slot) {
    return;
  }
  const SpawnedActor actor = host.ActorAt(*slot);
  if (actor == SpawnedActor::kNone) {
    return;
  }
  QueueEquipment(host, actor, actor_id, blade_model, EquipmentHand::kWeapon, 0);
  QueueEquipment(host, actor, actor_id, shield_model, EquipmentHand::kShield,
                 0);
}

// decomp: BATTLE.PRG restoreActorWeaponModels
// (src/BATTLE/BATTLE.PRG/146C.c:8933; was func_8007CAA4)
void RefreshActorEquipmentModels(ActorSpawnHost& host, int actor_id) {
  const std::optional<std::size_t> slot = CheckedSlot(host, actor_id);
  if (!slot) {
    return;
  }
  const SpawnedActor actor = host.ActorAt(*slot);
  if (actor == SpawnedActor::kNone) {
    return;
  }
  const std::optional<EquippedModels> models = host.Equipped(*slot);
  if (!models) {
    return;
  }
  if (models->has_blade) {
    QueueEquipment(host, actor, actor_id, models->weapon_model,
                   EquipmentHand::kWeapon, models->blade_material,
                   models->blade_appearance);
  } else {
    QueueEquipment(host, actor, actor_id, 0, EquipmentHand::kWeapon, 0);
  }
  if (models->has_shield) {
    QueueEquipment(host, actor, actor_id, models->shield_model,
                   EquipmentHand::kShield, models->shield_material,
                   models->shield_appearance);
  } else {
    // The original's blade form (#302): the weapon slot is released again.
    QueueEquipment(host, actor, actor_id, 0, EquipmentHand::kWeapon, 0);
  }
}

// decomp: INITBTL.PRG func_800F9AD8 (src/BATTLE/INITBTL.PRG/18.c:323)
void RestoreAshleyRuntimeState(ActorSpawnHost& host) {
  if (host.Character() == SpawnedActor::kNone) {
    host.Refuse(SpawnRefusal::kNoCharacter);
    return;
  }
  const AshleySnapshot snapshot = host.ReadAshleySnapshot();
  host.RestoreAshleyVitals(snapshot);
  host.InflictCharacterStatuses(snapshot.statuses);
  host.RestoreAshleyConditions(snapshot);
  host.SetCharacterWeaponDrawn(snapshot.weapon_drawn);
  if ((snapshot.weapon_drawn & 1) != 0) {
    host.DrawWeapon(kAshleySlot, kModelsOnlyDrawMode);
    host.SetHudBattleMode(kBattleHudMode);
  }
  host.ClearAshleySnapshotPending();
  host.RestoreCamera(snapshot.camera_pitch, snapshot.camera_distance);
}

// decomp: INITBTL.PRG func_800F9CCC (src/BATTLE/INITBTL.PRG/18.c:374)
void SpawnAshleyWithEquipment(ActorSpawnHost& host) {
  const auto& inventory = host.ReadAshleyInventory();
  const CharacterTemplate character = host.AshleyTemplate();
  const std::optional<AshleyEquipment> equipment =
      ChooseAshleyEquipment(inventory, character.reach);
  if (!equipment) {
    host.Refuse(SpawnRefusal::kAshleyBlade);
    return;
  }
  const SpawnedActor actor = CreateActorWithEquipment(
      host, kAshleySlot, 0, equipment->blade_model, equipment->blade_material,
      equipment->shield_model, equipment->shield_material, kAshleyPlacement, 0,
      &*equipment);
  if (actor == SpawnedActor::kNone) {
    host.Refuse(SpawnRefusal::kAshleyActor);
    return;
  }
  host.SetCharacter(actor);
  if (!ApplyTemplate(host, kAshleySlot, character, kAshleyTemplateBlade, 0,
                     kAshleyTemplateFlags, false))
    return;
  const WeaponRange range = host.LoadAshleyWeapon(equipment->weapon);
  const auto reach = AttackReachFor(range, character.reach);
  if (!reach) {
    host.Refuse(SpawnRefusal::kAttackReach);
    return;
  }
  host.WriteAttackReach(kAshleySlot, *reach);
  host.LoadAshleyShield(equipment->shield);
  for (std::size_t limb = 0; limb < kActorLimbs; ++limb) {
    host.LoadAshleyArmor(limb, std::nullopt);
    for (const auto& armor : inventory.State().armor) {
      if (armor.item.worn_limb == limb + 1) {
        host.LoadAshleyArmor(
            limb,
            inventory.HandleAt(Items::InventoryTable::kArmor, armor.slot));
      }
    }
  }
  host.LoadAshleyAccessory(std::nullopt);
  for (const auto& armor : inventory.State().armor) {
    if (armor.item.worn_limb == kAccessoryLimb) {
      host.LoadAshleyAccessory(
          inventory.HandleAt(Items::InventoryTable::kArmor, armor.slot));
    }
  }
  if (host.ReadAshleySnapshot().pending) {
    RestoreAshleyRuntimeState(host);
  }
  DrainAssetQueue(host);
}
}  // namespace VS::Actors
