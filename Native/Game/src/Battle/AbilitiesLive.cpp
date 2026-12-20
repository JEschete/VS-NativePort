// Hand-maintained (tools/port/owned.csv).
// Binds the typed battle abilities (Abilities.cpp) to the live action state,
// battle actors, kill and score progress, ability mapping and presentation.
#include "Battle/AbilitiesLive.hpp"

#include <cstddef>
#include <cstdint>
#include <iterator>

#include "Actors/ActorModelSlot.hpp"
#include "Actors/ActorRecord.hpp"
#include "Actors/ActorStateLive.hpp"
#include "Actors/Animation.hpp"
#include "Actors/AnimationControlLive.hpp"
#include "Actors/Location.hpp"
#include "Actors/ModelInstance.hpp"
#include "Actors/ShpModel.hpp"
#include "Actors/TextureAnimationRecords.hpp"
#include "Battle/AbilityState.hpp"
#include "Battle/Action.hpp"
#include "Battle/ActionCatalogLive.hpp"
#include "Battle/ActionCostsLive.hpp"
#include "Battle/ActionFlow.hpp"
#include "Battle/ActionMenu.hpp"
#include "Battle/ActionPhasesLive.hpp"
#include "Battle/ActionPreviewLive.hpp"
#include "Battle/ActionResolution.hpp"
#include "Battle/ActionTable.hpp"
#include "Battle/Actor.hpp"
#include "Battle/ActorMarkersLive.hpp"
#include "Battle/Ai/Perception.hpp"
#include "Battle/Ai/RelationsLive.hpp"
#include "Battle/BattleTypes.hpp"
#include "Battle/Damage.hpp"
#include "Battle/Feedback.hpp"
#include "Battle/FloatingLabelProducersLive.hpp"
#include "Battle/Hit.hpp"
#include "Battle/LearningLive.hpp"
#include "Content/ActorAssetsLive.hpp"
#include "Core/Log.hpp"
#include "Effects/Runtime.hpp"
#include "Effects/SecondaryEffectRequestsLive.hpp"
#include "Field/GameModeLive.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/PlatformPlacementLive.hpp"
#include "Input/ControllerLive.hpp"
#include "Items/ItemRecords.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/SceneNotificationsLive.hpp"
#include "Menu/TextBox.hpp"
#include "State/Progress.hpp"
#include "State/ScriptFlagsLive.hpp"
#include "State/Timers.hpp"

using VS::Battle::ActionRequestRecord;
using VS::Battle::ActionState;

namespace {
namespace battle = VS::Battle;
using battle::AbilityField;
using battle::AbilityKind;

// The pose the player plays while learning an ability.
constexpr int kAbilityLearnedPose = 6;
// The scene notification kind for the "learned" notice.
constexpr int kActionLearnedNotification = 0xC;
// The action availability word keeps its flags in the top byte.
constexpr std::uint32_t kActionAvailableMask = 0xFF000000u;
constexpr std::uint32_t kEffectBusyMask = 3;
// The pending unlocks pack the break art above the battle ability.
constexpr int kPendingBreakArtShift = 16;
// Action queue slots (queue[queueIndex & 3]).
constexpr std::uint32_t kQueueSlotMask = 3;

template <typename Array>
bool InRange(const Array& array, int index) {
  return index >= 0 && static_cast<std::size_t>(index) < std::size(array);
}

VS::Battle::Actor* LiveActor(int actor) {
  return InRange(VS::Battle::actors, actor) ? VS::Battle::actors[actor]
                                            : nullptr;
}

const VS::Battle::ActorStats* LiveStats(int actor) {
  const VS::Battle::Actor* record = LiveActor(actor);
  return record != nullptr ? record->stats : nullptr;
}

battle::ActionRequestView View(const ActionRequestRecord& request) {
  battle::ActionRequestView view;
  view.action_id = request.action_id;
  view.primary_actor = request.primary_target.target.target_actor;
  view.primary_targets_position = request.primary_target.targets_position != 0;
  view.target_count = request.target_count;
  view.first_target_actor = request.targets[0].target.target_actor;
  view.first_target_targets_position = request.targets[0].targets_position != 0;
  return view;
}

class LiveAbilityHost final : public battle::AbilityHost {
 public:
  // The action state may be absent for the unlock queries, which never read
  // it; the callers that do read it refuse an absent one first.
  explicit LiveAbilityHost(ActionState* state) : state_(state) {}

  [[nodiscard]] std::uint32_t QueueIndex() const override {
    return state_->queue_index;
  }
  void SetQueueIndex(std::uint32_t index) override {
    state_->queue_index = index;
  }
  [[nodiscard]] std::uint32_t ChainStep() const override {
    return state_->chain_step;
  }
  void SetChainStep(std::uint32_t step) override { state_->chain_step = step; }
  [[nodiscard]] int Field(AbilityField field) const override;
  void SetField(AbilityField field, int value) override;
  [[nodiscard]] battle::ActionRequestView QueuedAction() const override {
    return View(Queued());
  }
  [[nodiscard]] battle::ActionRequestView Selection() const override {
    return View(state_->selection);
  }
  [[nodiscard]] int TickSpeed() const override { return VS::State::tickSpeed; }
  void SetTickSpeed(int speed) override { VS::State::tickSpeed = speed; }
  void SetActionFlowMode(int mode) override {
    VS::Battle::actionFlowMode = static_cast<std::uint32_t>(mode);
  }
  [[nodiscard]] int RecoveryRewardMode() const override {
    return VS::Battle::recoveryRewardMode;
  }

  [[nodiscard]] battle::SelectionTargetView SelectionTarget(
      int index) const override;
  void CopySelectionTargetToPrimary(int index) override;
  void SetSelectionPrimaryVitals(int hp, int mp) override {
    state_->selection.primary_target.target.hp = hp;
    state_->selection.primary_target.target.mp = mp;
  }
  void SavePrimaryTarget() override {
    saved_primary_ = state_->selection.primary_target;
  }
  void RestoreSavedTargetAsFirst(int limb) override {
    state_->selection.targets[0] = saved_primary_;
    state_->selection.targets[0].target.target_limb =
        static_cast<signed char>(limb);
  }
  void SetSelectionTargetCount(int count) override {
    state_->selection.target_count = static_cast<std::uint16_t>(count);
  }
  void FocusSelectionOnActor(int actor) override;

  [[nodiscard]] int MappedAbility(AbilityKind kind, int index) const override;
  [[nodiscard]] bool ActionAvailable(int action_id) const override;
  [[nodiscard]] std::optional<std::uint8_t> ActionKind(
      int runtime_index) const override;
  [[nodiscard]] bool ActionDefinitionUnlocked(int action_id) const override;
  [[nodiscard]] std::optional<int> BreakArtActionId(int category,
                                                    int tier) const override;
  void SetActionDefinitionUnlocked(int action_id) override;
  [[nodiscard]] int ActorRoomSpawnIndex(int actor) const override;
  [[nodiscard]] int ActorHp(int actor) const override;
  [[nodiscard]] int ActorDefaultTargetLimb(int actor) const override;
  [[nodiscard]] int SpellClassCount(int spell_class) const override;
  [[nodiscard]] int SpellClassSpellId(int spell_class,
                                      int index) const override;
  [[nodiscard]] int AbilityActionId(AbilityKind kind, int index) const override;

  [[nodiscard]] int EquippedWeaponCategory() const override;
  [[nodiscard]] int ArtsLearned(int category) const override;
  [[nodiscard]] int WeaponCategoryKills(int category) const override;
  [[nodiscard]] std::optional<int> BreakArtRequirement(int category,
                                                       int tier) const override;
  [[nodiscard]] int BattleAbilitiesUnlocked() const override {
    return VS::State::artsStatus.kills.battle_abilities_unlocked;
  }
  [[nodiscard]] std::optional<int> BattleAbilityRequirement(
      int index) const override;
  [[nodiscard]] int TotalKills() const override {
    return VS::State::artsStatus.kills.total_kills;
  }
  void SetTotalKills(int kills) override {
    VS::State::artsStatus.kills.total_kills = static_cast<std::uint16_t>(kills);
  }
  [[nodiscard]] int MaxChain() const override {
    return VS::State::scoreData.max_chain;
  }
  void SetMaxChain(int chain) override {
    VS::State::scoreData.max_chain = static_cast<std::uint16_t>(chain);
  }
  [[nodiscard]] int ChainStreak() const override {
    return VS::State::scoreData.chain_streak;
  }
  void SetChainStreak(int streak) override {
    VS::State::scoreData.chain_streak = static_cast<std::uint16_t>(streak);
  }
  [[nodiscard]] int ScriptFlag(int flag) const override {
    return VS::State::LiveScriptFlag(flag);
  }

  void WaitForPostActionMovement() override {
    VS::Battle::WaitForLivePostActionMovement();
  }
  void FinishBattleAbilitySequence() override {
    VS::Battle::FinishLiveBattleAbilitySequence();
  }
  void PlayAbilityLearnedPose() override {
    VS::Actors::PlayLiveActorActionPose(0, nullptr, kAbilityLearnedPose);
  }
  void SpawnAbilityLearnedEffect() override {
    VS::Effects::LiveSpawnAbilityLearnedEffect();
  }
  void PauseMovingPlatforms() override {
    VS::Field::SetMovingPlatformsPausedEntry(1);
  }
  void PauseFieldForMenu() override { VS::Field::LivePauseFieldForMenu(); }
  void ShowActionLearnedNotification(int action_id) override {
    VS::Menu::ShowLiveSceneNotification(kActionLearnedNotification, action_id,
                                        1);
  }
  void OpenAbilityUnlockMenu(battle::PendingAbilityUnlocks unlocks) override {
    VS::Menu::Framework::OpenLiveAbilityUnlockMenu(
        unlocks.break_art ? 1 : 0, unlocks.battle_ability ? 1 : 0);
  }
  void ReleaseActorSequence(int actor, int kind) override {
    VS::Content::ReleaseLiveActorSequence(actor, kind);
  }
  void NotifyQueuedActionRelationships() override {
    VS::Battle::Ai::NotifyLiveActionRelationshipChanges(&Queued());
  }
  void ResolveSelectionIntoQueue(int action_id) override {
    VS::Battle::ResolveLiveActionTargets(action_id, &Queued(),
                                         &state_->selection, 1);
  }
  void QueueChainCount(int count) override {
    battle::LiveQueueChainCount(count);
  }
  void ShowAbilityTimingCue(int frames) override {
    VS::Battle::LiveShowAbilityTimingCue(frames);
  }
  void QueueAbilityTimingResult(int result) override {
    battle::LiveQueueAbilityTimingResult(result);
  }
  [[nodiscard]] std::uint32_t PressedButtons() const override {
    return VS::Input::LiveButtons().pressed;
  }
  [[nodiscard]] bool EffectsBusy() const override {
    return (static_cast<std::uint32_t>(VS::Effects::effectBusyFlags) &
            kEffectBusyMask) != 0;
  }
  [[nodiscard]] bool IsActorActionAnimationBusy(int actor) const override {
    return VS::Actors::IsLiveActorActionAnimationBusy(actor) != 0;
  }
  void RestoreActorIdlePose(int actor) override {
    VS::Actors::RestoreLiveActorIdlePose(actor);
  }

 private:
  [[nodiscard]] ActionRequestRecord& Queued() const {
    return state_->queue[state_->queue_index & kQueueSlotMask];
  }

  ActionState* state_;
  VS::Battle::HitResult saved_primary_{};
};

int LiveAbilityHost::Field(AbilityField field) const {
  switch (field) {
    case AbilityField::kPreviousChainButtons:
      return state_->previous_chain_buttons;
    case AbilityField::kChainAbilitySlot:
      return state_->chain_ability_slot;
    case AbilityField::kPreviousChainInput:
      return state_->previous_chain_input;
    case AbilityField::kAbilityInputSucceeded:
      return state_->ability_input_succeeded;
    case AbilityField::kAbilityInputAttempted:
      return state_->ability_input_attempted;
    case AbilityField::kDefenseContinued:
      return state_->defense_continued;
    case AbilityField::kAbilityTimer:
      return state_->ability_timer;
    case AbilityField::kAbilityWindow:
      return state_->ability_window;
  }
  return 0;
}

void LiveAbilityHost::SetField(AbilityField field, int value) {
  const auto byte = static_cast<char>(value);
  switch (field) {
    case AbilityField::kPreviousChainButtons:
      state_->previous_chain_buttons = byte;
      break;
    case AbilityField::kChainAbilitySlot:
      state_->chain_ability_slot = byte;
      break;
    case AbilityField::kPreviousChainInput:
      state_->previous_chain_input = byte;
      break;
    case AbilityField::kAbilityInputSucceeded:
      state_->ability_input_succeeded = byte;
      break;
    case AbilityField::kAbilityInputAttempted:
      state_->ability_input_attempted = byte;
      break;
    case AbilityField::kDefenseContinued:
      state_->defense_continued = byte;
      break;
    case AbilityField::kAbilityTimer:
      state_->ability_timer = static_cast<std::uint16_t>(value);
      break;
    case AbilityField::kAbilityWindow:
      state_->ability_window = static_cast<std::uint16_t>(value);
      break;
  }
}

battle::SelectionTargetView LiveAbilityHost::SelectionTarget(int index) const {
  battle::SelectionTargetView view;
  if (!InRange(state_->selection.targets, index)) {
    VS::Core::LogWarn("battle.ability",
                      "selection target index={} out of range", index);
    return view;
  }
  const VS::Battle::HitResult& target = state_->selection.targets[index];
  view.actor = target.target.target_actor;
  view.hp = target.target.hp;
  view.mp = target.target.mp;
  view.has_vital_effect = target.hp_effect != 0 || target.mp_effect != 0;
  return view;
}

void LiveAbilityHost::CopySelectionTargetToPrimary(int index) {
  if (!InRange(state_->selection.targets, index)) {
    VS::Core::LogWarn("battle.ability",
                      "selection target index={} out of range", index);
    return;
  }
  state_->selection.primary_target = state_->selection.targets[index];
}

void LiveAbilityHost::FocusSelectionOnActor(int actor) {
  VS::Actors::ActorLocationQuery position{};
  VS::Actors::LiveActorPlacement(actor, &position);
  state_->selection.focus_position.vx = position.location.position.vx;
  state_->selection.focus_position.vz = position.location.position.vz;
  state_->selection.focus_position.vy = position.location.position.vy;
}

int LiveAbilityHost::MappedAbility(AbilityKind kind, int index) const {
  const auto& mapped = kind == AbilityKind::kChain
                           ? VS::Input::LiveSettings().mapped_chain_abilities
                           : VS::Input::LiveSettings().mapped_defense_abilities;
  if (!InRange(mapped, index)) {
    VS::Core::LogWarn("battle.ability", "mapped ability index={} out of range",
                      index);
    return 0;
  }
  // The settings hold unsigned action ids.
  return static_cast<std::uint8_t>(mapped[index]);
}

bool LiveAbilityHost::ActionAvailable(int action_id) const {
  if (VS::Battle::characterState == nullptr ||
      VS::Battle::characterState->stats == nullptr) {
    VS::Core::LogWarn("battle.ability",
                      "action {} cost without character stats", action_id);
    return false;
  }
  const auto availability =
      static_cast<std::uint32_t>(battle::LiveActionCostAndAvailability(
          static_cast<std::uint32_t>(action_id),
          VS::Battle::characterState->stats, 0));
  return (availability & kActionAvailableMask) != 0;
}

std::optional<std::uint8_t> LiveAbilityHost::ActionKind(
    int runtime_index) const {
  const auto* rule = battle::LiveActionRule(runtime_index);
  if (rule != nullptr) return rule->kind;
  if (runtime_index != 0) {
    VS::Core::LogWarn("battle.ability",
                      "action kind requested for missing runtime index {}",
                      runtime_index);
  }
  return std::nullopt;
}

bool LiveAbilityHost::ActionDefinitionUnlocked(int action_id) const {
  return VS::Battle::LiveActionUnlocked(action_id);
}

std::optional<int> LiveAbilityHost::BreakArtActionId(int category,
                                                     int tier) const {
  return VS::Battle::LiveBreakArtAction(category, tier);
}

void LiveAbilityHost::SetActionDefinitionUnlocked(int action_id) {
  VS::Battle::SetLiveActionUnlocked(action_id, true);
}

int LiveAbilityHost::ActorRoomSpawnIndex(int actor) const {
  const VS::Battle::Actor* record = LiveActor(actor);
  if (record == nullptr) {
    VS::Core::LogWarn("battle.ability", "spawn slot of absent actor {}", actor);
    return 0;
  }
  return record->room_spawn_index;
}

int LiveAbilityHost::ActorHp(int actor) const {
  const VS::Battle::ActorStats* stats = LiveStats(actor);
  if (stats == nullptr) {
    VS::Core::LogWarn("battle.ability", "hp of absent actor {}", actor);
    return 0;
  }
  return stats->current_hp;
}

int LiveAbilityHost::ActorDefaultTargetLimb(int actor) const {
  const VS::Battle::ActorStats* stats = LiveStats(actor);
  if (stats == nullptr) {
    VS::Core::LogWarn("battle.ability", "target limb of absent actor {}",
                      actor);
    return 0;
  }
  return static_cast<int>(stats->default_target_limb);
}

int LiveAbilityHost::SpellClassCount(int spell_class) const {
  if (!InRange(VS::Battle::spellClassCounts, spell_class)) {
    VS::Core::LogWarn("battle.ability", "spell class {} out of range",
                      spell_class);
    return 0;
  }
  return VS::Battle::spellClassCounts[spell_class];
}

int LiveAbilityHost::SpellClassSpellId(int spell_class, int index) const {
  if (!InRange(VS::Battle::spellClassSpellIds, spell_class) ||
      VS::Battle::spellClassSpellIds[spell_class] == nullptr || index < 0) {
    VS::Core::LogWarn("battle.ability", "spell class {} entry {} unavailable",
                      spell_class, index);
    return -1;
  }
  return VS::Battle::spellClassSpellIds[spell_class][index];
}

int LiveAbilityHost::AbilityActionId(AbilityKind kind, int index) const {
  const auto& ids = kind == AbilityKind::kChain
                        ? VS::Battle::chainAbilityActionIds
                        : VS::Battle::defenseAbilityActionIds;
  if (!InRange(ids, index)) {
    VS::Core::LogWarn("battle.ability", "ability action index={} out of range",
                      index);
    return -1;
  }
  // The tables hold unsigned action ids.
  return static_cast<std::uint8_t>(ids[index]);
}

int LiveAbilityHost::EquippedWeaponCategory() const {
  if (VS::Battle::characterState == nullptr) {
    VS::Core::LogWarn("battle.ability",
                      "weapon category without character state");
    return 0;
  }
  return VS::Battle::characterState->equipped_weapon_category;
}

int LiveAbilityHost::ArtsLearned(int category) const {
  if (!InRange(VS::State::artsStatus.arts_learned, category)) {
    VS::Core::LogWarn("battle.ability", "arts of category {} out of range",
                      category);
    return 0;
  }
  return VS::State::artsStatus.arts_learned[category];
}

int LiveAbilityHost::WeaponCategoryKills(int category) const {
  if (!InRange(VS::State::artsStatus.kills.weapon_category_kills, category)) {
    VS::Core::LogWarn("battle.ability", "kills of category {} out of range",
                      category);
    return 0;
  }
  return VS::State::artsStatus.kills.weapon_category_kills[category];
}

std::optional<int> LiveAbilityHost::BreakArtRequirement(int category,
                                                        int tier) const {
  return VS::Battle::LiveBreakArtRequirement(category, tier);
}

std::optional<int> LiveAbilityHost::BattleAbilityRequirement(int index) const {
  return VS::Battle::LiveBattleAbilityRequirement(index);
}

bool HasActionState(const char* caller) {
  if (VS::Battle::actionState != nullptr) return true;
  VS::Core::LogWarn("battle.ability", "{} without an action state", caller);
  return false;
}

bool HasCharacterState(const char* caller) {
  if (VS::Battle::characterState != nullptr) return true;
  VS::Core::LogWarn("battle.ability", "{} without a character state", caller);
  return false;
}

int PackPendingUnlocks(battle::PendingAbilityUnlocks pending) {
  return (pending.break_art ? 1 << kPendingBreakArtShift : 0) |
         (pending.battle_ability ? 1 : 0);
}

// The original traces the acting actor's animation every timing update
// (VS::Core::Debugf "combat-flow").
void TraceAbilityTiming(const ActionState& state) {
  const ActionRequestRecord& queued =
      state.queue[state.queue_index & kQueueSlotMask];
  const int actor = queued.primary_target.target.target_actor;
  const VS::Actors::ActorRecord* record =
      InRange(VS::Actors::actorRecords, actor) ? VS::Actors::actorRecords[actor]
                                               : nullptr;
  if (record == nullptr) return;
  VS::Core::LogDebug(
      "combat-flow",
      "animation id={} state={} active={} held={} timer={} "
      "window={} effects={} action={}",
      static_cast<unsigned>(record->animation_id),
      static_cast<unsigned>(record->instance.action_animation_state),
      static_cast<unsigned>(record->instance.move_frames),
      static_cast<unsigned>(record->pose.holding_last_frame),
      static_cast<int>(state.ability_timer),
      static_cast<unsigned>(state.ability_window),
      static_cast<unsigned>(VS::Effects::effectBusyFlags),
      static_cast<unsigned>(queued.action_id));
}
}  // namespace

namespace VS::Battle {
void LiveArmDefenseAbilityTimingWindow(int target_actor_slot) {
  if (!HasActionState("arm defense window")) return;
  LiveAbilityHost host(VS::Battle::actionState);
  ArmDefenseAbilityTimingWindow(target_actor_slot, host);
}

int LivePendingBattleAbilityUnlocks() {
  if (!HasCharacterState("pending ability unlocks")) return 0;
  const LiveAbilityHost host(VS::Battle::actionState);
  return PackPendingUnlocks(PendingBattleAbilityUnlocks(host));
}

void LiveBeginPendingAbilityReward() {
  if (!HasActionState("pending ability reward")) return;
  LiveAbilityHost host(VS::Battle::actionState);
  BeginPendingAbilityReward(host);
}

void LiveGrantPendingAbilityUnlock() {
  if (!HasActionState("grant ability unlock")) return;
  LiveAbilityHost host(VS::Battle::actionState);
  GrantPendingAbilityUnlock(host);
}

int LiveIsActionUnlocked(unsigned action_id) {
  const LiveAbilityHost host(VS::Battle::actionState);
  return IsActionUnlocked(action_id, host) ? 1 : 0;
}

void LiveUnlockAction(unsigned action_id) {
  LiveAbilityHost host(VS::Battle::actionState);
  UnlockAction(action_id, host);
}

int LiveHasUnlockedSpellClass(int spell_class) {
  const LiveAbilityHost host(VS::Battle::actionState);
  return HasUnlockedSpellClass(spell_class, host) ? 1 : 0;
}

int LiveHasUnlockedWeaponBreakArt() {
  if (!HasCharacterState("break art unlocks")) return 0;
  const LiveAbilityHost host(VS::Battle::actionState);
  return HasUnlockedWeaponBreakArt(host) ? 1 : 0;
}

int LiveHasUnlockedBattleAbility(int defense) {
  const LiveAbilityHost host(VS::Battle::actionState);
  return HasUnlockedBattleAbility(defense, host) ? 1 : 0;
}

void LiveAdvanceBattleAbilitySequence() {
  if (!HasActionState("advance ability sequence")) return;
  LiveAbilityHost host(VS::Battle::actionState);
  AdvanceBattleAbilitySequence(host);
}

int LiveCanTriggerBattleAbility(int ability_input_slot) {
  if (!HasActionState("ability trigger check")) return 0;
  const LiveAbilityHost host(VS::Battle::actionState);
  return CanTriggerBattleAbility(ability_input_slot, host) ? 1 : 0;
}

void LiveUpdateBattleAbilityTiming() {
  if (!HasActionState("ability timing")) return;
  TraceAbilityTiming(*VS::Battle::actionState);
  LiveAbilityHost host(VS::Battle::actionState);
  UpdateBattleAbilityTiming(host);
}
}  // namespace VS::Battle
