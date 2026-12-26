// Hand-maintained (tools/port/owned.csv).
#include "Battle/ActionPresentation.hpp"

#include <algorithm>
#include <bit>
#include <limits>

#include "Battle/Action.hpp"

namespace VS::Battle {
namespace {
constexpr int kFirstChain = 22;
constexpr int kChainRange = 32;
constexpr int kFirstDefense = 40;
constexpr int kFirstBreakArt = 141;
constexpr int kFirstSpecial = 184;
constexpr int kFirstItem = 224;
constexpr int kFirstSpell = 55;
constexpr int kSpellSound = 0x34;
constexpr int kItemSound = 0x35;
constexpr int kBreakArtSound = 0x36;
constexpr int kChainFlag = 0xB8;
constexpr int kSpellFlag = 0xB7;
constexpr int kSpecialFlag = 0xB9;
constexpr std::uint32_t kNoAbilityInput = 0x8000;
constexpr std::uint16_t kActorTarget = 4;
constexpr std::uint16_t kWorldTarget = 5;
constexpr int kRootTag = 255;
constexpr int kFarDistance = 449;
constexpr int kTransientSpawn = 128;
constexpr std::uint16_t kHealCountLimit = 1000;
constexpr std::size_t kWeaponCategories = 10;
constexpr std::array kHeals{77, 96, 224, 225, 226, 227, 232, 233, 234, 235};
constexpr int kArtEffectMode = 3;
constexpr int kAnimationTickSpeed = 4;
constexpr int kAnimationPhase = 7;
constexpr int kEffectPhase = 6;
constexpr int kCommitPhase = 4;
constexpr int kPresentationPhase = 5;
constexpr int kMiscSelection = 8;
constexpr std::uint8_t kActorAsset = 5;
constexpr std::uint8_t kPlayerAsset = 4;
constexpr int kPlayerModels = 4;

enum class PresentationStyle { kCast, kActorArt, kWeaponArt, kItem };

PresentationStyle StyleOf(int action, ActionPresentationWorld& world) {
  // The original actor-art group includes both abilities and items.
  if (action < kFirstBreakArt) return PresentationStyle::kCast;
  if (action < kFirstSpecial) return PresentationStyle::kActorArt;
  if (action < kFirstItem) return PresentationStyle::kWeaponArt;
  const auto kind = world.ActionKind(action);
  if (kind == kActionTypeBreakArt) return PresentationStyle::kWeaponArt;
  if (kind == kActionTypeSpell) return PresentationStyle::kCast;
  return PresentationStyle::kItem;
}
ActionPose Pose(PresentationStyle style) {
  if (style == PresentationStyle::kActorArt) return ActionPose::kBreakArt;
  if (style == PresentationStyle::kWeaponArt) return ActionPose::kSpecial;
  return ActionPose::kSpell;
}
void AnimateWindow(PresentationAction& action, ActionPresentationWorld& world) {
  const auto frame = world.WindowFrame(action.Primary().actor);
  world.SetField(AbilityField::kAbilityWindow,
                 static_cast<std::uint16_t>(frame * 2U));
}
bool CancelSelection(ActionPresentationWorld& world) {
  if (world.Selection().Primary().actor != 0) {
    world.ReleaseMenu();
    world.ResetReaction(world.Selection().Primary().actor);
  } else {
    world.ClearSelectionKind();
    if (world.HasPresentation(world.Selection().Id())) {
      world.Selection().ClearId();
      world.ReturnToMenu();
      return true;
    }
    world.ReleaseMenu();
  }
  world.Selection().ClearId();
  world.Recover();
  return true;
}
bool RecordAttack(ActionPresentationWorld& world) {
  if (world.RulesRecordedAttack()) return true;
  auto& selection = world.Selection();
  const auto action = selection.Id();
  if (selection.Primary().actor != 0 ||
      (action != 1 &&
       StyleOf(action, world) != PresentationStyle::kWeaponArt)) {
    return true;
  }
  const auto target = selection.Target(0);
  if (target.position_kind != 0 ||
      world.Spawn(target.actor) == kTransientSpawn) {
    return true;
  }
  auto category = world.WeaponCategory();
  if (category == kWeaponCategories) category = 0;
  if (category >= kWeaponCategories) return false;
  const auto attacks = world.WeaponAttacks(category);
  if (attacks != std::numeric_limits<std::uint16_t>::max()) {
    world.SetWeaponAttacks(category, static_cast<std::uint16_t>(attacks + 1));
  }
  return true;
}
void ResetInputs(ActionPresentationWorld& world) {
  world.SetField(AbilityField::kPreviousChainButtons, 0);
  world.SetField(AbilityField::kPreviousChainInput, 0);
  world.SetField(AbilityField::kChainAbilitySlot, 0);
  world.SetField(AbilityField::kDefenseContinued, 0);
}
bool Targeted(const PresentationAction& action, int actor) {
  for (std::size_t i = 0; i < action.Count(); ++i) {
    const auto hit = action.Target(i);
    if (hit.position_kind == 0 && hit.actor == actor) return true;
  }
  return false;
}
bool AddTarget(const ActionHit& hit, const ActionPresentationWorld& world,
               ActionPresentationRequest& request) {
  if (hit.position_kind == 0) {
    for (std::size_t j = 0; j < request.count; ++j) {
      auto& target = request.targets.at(j);
      if (target.kind == kActorTarget && target.actor == hit.actor) {
        target.part = 0;
        return true;
      }
    }
  }
  if (request.count >= request.targets.size()) return false;
  auto& target = request.targets.at(request.count);
  if (hit.position_kind == 0) {
    const int limb = hit.limb == -1 ? world.DefaultLimb(hit.actor) : hit.limb;
    target.kind = kActorTarget;
    target.actor = hit.actor;
    target.part = static_cast<std::uint8_t>(world.BoneTag(hit.actor, limb));
  } else {
    target.kind = kWorldTarget;
    target.position = hit.Position();
  }
  ++request.count;
  return true;
}
int PreparePresentation(PresentationAction& action,
                        ActionPresentationWorld& world) {
  const auto sound_position = world.Placement(action.Primary().actor);
  const auto style = StyleOf(action.Id(), world);
  world.Animate(Pose(style), action.Primary().actor, 0, 0);
  if (style == PresentationStyle::kCast) {
    world.PlaySound(kSpellSound, sound_position);
    if (action.Primary().actor == 0) world.SetFlag(kSpellFlag);
    return 2;
  }
  if (style == PresentationStyle::kActorArt) {
    world.PlaySound(kBreakArtSound, sound_position);
    return kArtEffectMode;
  }
  if (style == PresentationStyle::kWeaponArt) {
    world.PlaySound(kSpellSound, sound_position);
    if (action.Primary().actor == 0) world.SetFlag(kSpecialFlag);
    return kArtEffectMode;
  }
  world.PlaySound(kItemSound, sound_position);
  return 1;
}
}  // namespace
// decomp: func_80070278 (src/BATTLE/BATTLE.PRG/146C.c:3219).
bool StartActionAnimation(ActionPresentationWorld& world) {
  world.SetField(AbilityField::kAbilityWindow, 0);
  world.SetField(AbilityField::kAbilityTimer, 0);
  auto& action = world.Queued();
  if (static_cast<std::uint32_t>(action.Id()) - kFirstChain < kChainRange &&
      action.Primary().position_kind == 0 && action.Primary().actor == 0) {
    world.SetFlag(kChainFlag);
  }
  const auto step = world.QueueIndex();
  if (step == 0) {
    if (!world.HasPresentation(action.Id())) {
      world.Animate(ActionPose::kMelee, action.Primary().actor,
                    action.Animation(), 0);
      AnimateWindow(action, world);
    } else {
      world.Animate(Pose(StyleOf(action.Id(), world)), action.Primary().actor,
                    1, 0);
      world.SetTickSpeed(kAnimationTickSpeed);
      world.SetField(AbilityField::kAbilityWindow, 0);
    }
  } else {
    if (action.Id() < kFirstDefense) {
      const auto slot = world.ChainSlot();
      if (slot == 0 || slot > kAbilityInputSlots) return false;
      world.Animate(ActionPose::kChain, action.Primary().actor,
                    world.MappedChain(slot - 1) - kFirstChain, step);
    } else {
      world.Animate(ActionPose::kDefense, action.Primary().actor, 0, 0);
    }
    AnimateWindow(action, world);
  }
  world.StopSound(kSpellSound);
  world.StopSound(kItemSound);
  world.StopSound(kBreakArtSound);
  world.ReleaseNotification();
  world.SetField(AbilityField::kChainAbilitySlot, 0);
  world.SetPhase(kAnimationPhase);
  return true;
}
// decomp: func_800704B0 (src/BATTLE/BATTLE.PRG/146C.c:3282).
void AdvanceActionEffectPhase(ActionPresentationWorld& world) {
  world.SetPhase(kEffectPhase);
  world.ClearEffectMode();
}
// decomp: func_80070F28 (src/BATTLE/BATTLE.PRG/146C.c:3487).
bool CommitSelectedAction(int target_selection_mode,
                          ActionPresentationWorld& world) {
  world.PrepareCamera();
  const auto preview = world.SelectedPreview();
  world.ClearSphereTargets();
  world.ClearPrimaryVolume();
  world.ClearSecondaryVolume();
  world.FreeSphere();
  if (target_selection_mode != 0 && preview == kRootTag) {
    return CancelSelection(world);
  }
  if (world.Selection().Primary().actor == 0 &&
      world.SelectionKind() == kMiscSelection && !world.ConsumeSelectedItem()) {
    return CancelSelection(world);
  }
  world.BeginCommit();
  if (world.Selection().Primary().actor == 0) {
    world.ClearSelectionKind();
  } else {
    world.Disengage(world.Selection().Primary().actor);
  }
  world.ReleaseMenu();
  if (target_selection_mode == 0) {
    world.CollectEnvironment();
  } else if (target_selection_mode == 2) {
    world.CollectAll();
  } else {
    world.CollectSingle();
  }
  world.ResolveSelection();
  if (!RecordAttack(world)) return false;
  const auto distance = world.TargetDistance();
  const auto zoom = world.Zoom(world.Selection().Id());
  world.SetZoom(distance >= kFarDistance && zoom == 1 ? 0 : zoom);
  ResetInputs(world);
  if (world.Selection().Id() >= kFirstSpell) {
    // The original cleared vs_main_scoredata.weaponKillStreak (+0x10F,
    // 0x8005FFAF) at 0x80071284.
    world.ResetWeaponKillStreak();
    if (std::ranges::find(kHeals, world.Selection().Id()) != kHeals.end() &&
        world.HealCount() < kHealCountLimit) {
      world.SetHealCount(static_cast<std::uint16_t>(world.HealCount() + 1));
    }
  }
  world.SetPhase(kCommitPhase);
  for (int actor = 0; actor < static_cast<int>(kPresentationTargets); ++actor) {
    if (actor != world.Selection().Primary().actor) world.RestoreIdle(actor);
  }
  world.EnableClut();
  world.TransformColors();
  world.FreezeAnimations();
  world.HideMarkers();
  world.HideMinimap();
  world.ResumeRoomAnimations();
  return true;
}
bool BuildActionPresentationRequest(PresentationAction& action,
                                    const ActionPresentationWorld& world,
                                    ActionPresentationRequest& request) {
  request.count = 0;
  request.other_count = 0;
  request.source.kind = kActorTarget;
  request.source.actor = action.Primary().actor;
  request.source.part = static_cast<std::uint8_t>(
      world.BoneTag(action.Primary().actor, kRootTag));
  for (std::size_t i = 0; i < action.Count(); ++i) {
    if (i >= kActionTargetCapacity ||
        !AddTarget(action.Target(i), world, request)) {
      return false;
    }
  }
  for (int actor = 0; actor < static_cast<int>(kPresentationTargets); ++actor) {
    if (world.EligibleBystander(actor) && !Targeted(action, actor) &&
        actor != action.Primary().actor) {
      request.others.at(request.other_count++) =
          static_cast<std::uint8_t>(actor);
    }
  }
  request.focus = action.Focus();
  request.focus.tag = 0;
  constexpr int kTerrainEffect = 39;
  constexpr int kGroundEffect = 36;
  if (request.effect == kTerrainEffect &&
      action.Target(0).position_kind == kActorTarget) {
    request.effect = kGroundEffect;
  }
  return true;
}
// decomp: func_8007138C (src/BATTLE/BATTLE.PRG/146C.c:3618).
bool StartActionPresentation(ActionPresentationWorld& world) {
  world.SetField(AbilityField::kAbilityInputSucceeded, 0);
  world.SetField(AbilityField::kAbilityInputAttempted,
                 (world.PlayerStatuses() & kNoAbilityInput) != 0 ? 1 : 0);
  auto& action = world.Queued();
  if (!world.HasPresentation(action.Id())) return StartActionAnimation(world);
  const auto mode = PreparePresentation(action, world);
  ActionPresentationRequest request{};
  request.effect = world.Effect(action.Id());
  if (!BuildActionPresentationRequest(action, world, request)) return false;
  world.Dispatch(request, mode, action.Variant());
  const auto style = StyleOf(action.Id(), world);
  if (style == PresentationStyle::kActorArt ||
      style == PresentationStyle::kWeaponArt) {
    const auto actor = action.Primary().actor;
    PresentationAsset asset{actor};
    if (style == PresentationStyle::kActorArt || actor != 0) {
      asset.kind = kActorAsset;
      asset.model = world.SourceModel(actor);
    } else {
      asset.kind = kPlayerAsset;
      if (action.Id() < kFirstItem) {
        asset.model = static_cast<std::uint8_t>((action.Id() - kFirstSpecial) %
                                                kPlayerModels);
      } else {
        const auto category = world.WeaponCategory();
        const auto tier = world.BreakArtTier(
            category == kWeaponCategories ? 0 : category, action.Id());
        if (!tier || *tier < 1 || *tier > kPlayerModels) return false;
        asset.model = static_cast<std::uint8_t>(*tier - 1);
      }
    }
    asset.material = world.SourceMaterial(actor);
    world.QueueAsset(asset);
  }
  world.HideHud();
  if (world.InformationEnabled()) world.ShowAction(action.Id());
  world.SetPhase(kPresentationPhase);
  return true;
}
}  // namespace VS::Battle
