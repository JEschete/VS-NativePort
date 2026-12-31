#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <iterator>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include "Actors/ActorRecord.hpp"
#include "Actors/ActorSpawningLive.hpp"
#include "Audio/Seq/Channel.hpp"
#include "Audio/SfxChannelGroups.hpp"
#include "Audio/SfxLive.hpp"
#include "Audio/SoundPlaybackLive.hpp"
#include "Battle/AbilitiesLive.hpp"
#include "Battle/AbilityState.hpp"
#include "Battle/ActionCatalogLive.hpp"
#include "Battle/ActionCostsLive.hpp"
#include "Battle/ActionEffectDispatchLive.hpp"
#include "Battle/ActionFlow.hpp"
#include "Battle/ActionOutcomesLive.hpp"
#include "Battle/ActionPreviewLive.hpp"
#include "Battle/ActionResolution.hpp"
#include "Battle/ActionResultsLive.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/ActorState.hpp"
#include "Battle/Ai/AiState.hpp"
#include "Battle/AttackPrerequisiteTable.hpp"
#include "Battle/AttackPrerequisitesLive.hpp"
#include "Battle/BasicActionEffectsLive.hpp"
#include "Battle/CombatActionLive.hpp"
#include "Battle/Damage.hpp"
#include "Battle/DamageCalculationsLive.hpp"
#include "Battle/DamagePoliciesLive.hpp"
#include "Battle/DamageRecoveryEffectsLive.hpp"
#include "Battle/Feedback.hpp"
#include "Battle/HitCalculationsLive.hpp"
#include "Battle/HitChance.hpp"
#include "Battle/HitModifiersLive.hpp"
#include "Battle/StatFactorsLive.hpp"
#include "Battle/StatusEffects.hpp"
#include "Battle/StatusLifecycleLive.hpp"
#include "Battle/StatusQueueLive.hpp"
#include "Battle/TargetingState.hpp"
#include "Content/DataStore.hpp"
#include "Content/MaterialCatalog.hpp"
#include "Core/FrameClock.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Core/Random.hpp"
#include "Core/RandomLive.hpp"
#include "Effects/Behaviors.hpp"
#include "Effects/Runtime.hpp"
#include "Extract/EffectBehaviorNaming.hpp"
#include "Field/Interactions.hpp"
#include "Input/Actions.hpp"
#include "Input/ControllerLive.hpp"
#include "Input/Settings.hpp"
#include "Items/EquipmentLive.hpp"
#include "Items/EquipmentStats.hpp"
#include "Items/Inventory.hpp"
#include "Items/InventoryLive.hpp"
#include "Items/ItemRecords.hpp"
#include "Items/ItemRecordsLive.hpp"
#include "Items/Loot.hpp"
#include "Items/LootLive.hpp"
#include "Items/LootLiveState.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/ItemRowsLiveState.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/Framework/TextBoxes.hpp"
#include "Menu/Inventory/InventoryTerminalLive.hpp"
#include "Menu/Inventory/ItemList.hpp"
#include "Menu/Loot/LootPoliciesLive.hpp"
#include "Menu/Loot/LootRowsLive.hpp"
#include "Menu/Loot/LootScreen.hpp"
#include "Menu/Loot/LootStaging.hpp"
#include "Menu/Loot/LootStagingLive.hpp"
#include "Menu/Loot/LootTerminal.hpp"
#include "Menu/Loot/LootTerminalLive.hpp"
#include "Menu/Loot/Paging.hpp"
#include "Menu/Sounds.hpp"
#include "Menu/TextBox.hpp"
#include "Menu/TextBoxStateLive.hpp"
#include "Menu/TextBoxTextLive.hpp"
#include "Menu/UnlockNotificationsLiveFixture.hpp"
#include "Render/Display.hpp"
#include "Render/Frame.hpp"
#include "Render/GameFontLive.hpp"
#include "Render/Render.hpp"
#include "Render/UiPrimitives.hpp"
#include "State/KillScoreLive.hpp"
#include "State/Progress.hpp"
#include "State/ScriptFlagsLive.hpp"
#include "State/StateFlags.hpp"
#include "State/Timers.hpp"
#include "TestSupport/BattleCatalogRoot.hpp"
#include "TestSupport/CompactFontFixture.hpp"
#include "TestSupport/Inventory.hpp"
#include "TestSupport/LearningRoot.hpp"

using VS::Battle::ActionRequestRecord;
using VS::Battle::ActionState;
using VS::Battle::kActionTypeAbility;
using VS::Battle::kActionTypeBaseAttack;
using VS::Battle::kActionTypeBreakArt;
using VS::Battle::kActionTypeItem;
using VS::Battle::kActionTypeSpell;

using VS::Legacy::ClearOTagR;

int Tests_CombatTargetResults(void);

namespace {
namespace items = VS::Items;
namespace inventory = VS::Items::Inventory;
namespace loot_menu = VS::Menu::Loot;
namespace test_items = VS::test_support;
using InventoryTable = items::InventoryTable;
using ItemHandle = items::ItemHandle;
using test_items::InventoryCatalog;
using test_items::InventoryHandle;
using test_items::InventoryOk;
using test_items::InventoryValue;

// Original named action definitions, SLUS_010.40 file offset 0x3C1DC.
constexpr std::array<std::pair<int, int>, 28> kAbilityCosts{{
    {22, 1}, {23, 2}, {24, 1}, {25, 2}, {26, 1}, {27, 1}, {28, 2},
    {29, 2}, {30, 1}, {31, 3}, {32, 3}, {34, 3}, {35, 3}, {37, 3},
    {40, 1}, {41, 6}, {42, 2}, {43, 2}, {44, 4}, {45, 4}, {46, 4},
    {47, 4}, {48, 4}, {49, 4}, {50, 4}, {51, 4}, {52, 4}, {53, 6},
}};

// SLUS_010.40 _artsPointsRequirements / _battleAbilitiesPointsRequirements,
// file offsets 0x405E4 / 0x4065C.
constexpr std::array<std::array<std::uint16_t, 4>, 10> kBreakArtThresholds{{
    {10, 65, 175, 340},
    {20, 90, 235, 425},
    {25, 110, 260, 485},
    {18, 80, 210, 420},
    {20, 100, 245, 465},
    {15, 90, 215, 410},
    {20, 95, 205, 385},
    {15, 95, 220, 405},
    {20, 95, 230, 430},
    {30, 105, 250, 460},
}};
constexpr std::array<std::uint16_t, 22> kAbilityThresholds{{
    20,  54,   72,   95,   125,  165,  216,  283,  369,  482,  628,
    818, 1066, 1387, 1805, 2349, 3055, 3973, 5167, 6719, 8737, 11359,
}};

struct AbilityFixture {
  VS::test_support::BattleCatalogRoot catalogs;
  test_items::LiveInventoryScope inventory_scope;
  ActionState* saved_action = VS::Battle::actionState;
  VS::Battle::Actor* saved_character = VS::Battle::characterState;
  std::array<VS::Battle::Actor*, 2> saved_actors{VS::Battle::actors[0],
                                                 VS::Battle::actors[1]};
  std::array<VS::Actors::ActorRecord*, 2> saved_records{
      VS::Actors::actorRecords[0], VS::Actors::actorRecords[1]};
  VS::Input::Settings saved_settings = VS::Input::LiveSettings();
  decltype(VS::State::unlockedActionIds) saved_unlocked_actions =
      VS::State::unlockedActionIds;
  decltype(VS::Input::LiveControllerState().buttons.pressed) saved_pressed =
      VS::Input::LiveControllerState().buttons.pressed;
  decltype(VS::State::scoreData) saved_score = VS::State::scoreData;
  decltype(VS::Battle::floatingLabels) saved_labels =
      VS::Battle::floatingLabels;
  decltype(VS::Battle::floatingLabelCount) saved_label_count =
      VS::Battle::floatingLabelCount;
  int saved_tick_speed = VS::State::tickSpeed;
  std::uint8_t saved_difficulty = VS::State::LiveScriptFlag(1);
  ActionState action{};
  VS::Battle::Actor actors[2]{};
  VS::Battle::ActorStats stats[2]{};
  VS::Actors::ActorRecord records[2]{};
  VS::Battle::FloatingLabelSlots labels{};

  AbilityFixture() {
    VS::Battle::actionState = &action;
    VS::Battle::characterState = &actors[0];
    for (int index = 0; index < 2; ++index) {
      VS::Battle::actors[index] = &actors[index];
      VS::Actors::actorRecords[index] = &records[index];
      actors[index].id = index;
      actors[index].stats = &stats[index];
      actors[index].room_spawn_index = 1;
      stats[index].actor_id = index;
      stats[index].current_hp = 600;
      stats[index].current_mp = 120;
      records[index].instance.action_animation_state = 1;
    }
    catalogs.actions = VS::test_support::SyntheticActions().definitions;
    for (const auto& [id, cost] : kAbilityCosts) {
      AuthorRule(id, {kActionTypeAbility, cost});
    }
    AuthorRule(1, {kActionTypeBaseAttack, 0});
    AuthorRule(54, {kActionTypeSpell, 0});
    AuthorRule(99, {kActionTypeSpell, 0});
    AuthorRule(141, {kActionTypeBreakArt, 0});
    catalogs.Publish();
    VS::State::ClearActionUnlocks();
    for (const auto& [id, cost] : kAbilityCosts) {
      VS::State::SetActionUnlocked(catalogs.actions->actions[id].id, true);
    }
    VS::Input::LiveSettings() = {};
    for (int index = 0; index < 3; ++index) {
      VS::Input::LiveSettings().mapped_chain_abilities[index] =
          static_cast<char>(22 + index);
      VS::Input::LiveSettings().mapped_defense_abilities[index] =
          static_cast<char>(40 + index);
    }
    VS::Input::LiveControllerState().buttons.pressed = VS::Input::Circle;
    VS::Battle::floatingLabels = &labels;
    VS::Battle::floatingLabelCount = 0;
    VS::State::tickSpeed = 2;
    VS::State::SetLiveScriptFlag(1, 0);
    Prepare();
  }

  ~AbilityFixture() {
    VS::Battle::actionState = saved_action;
    VS::Battle::characterState = saved_character;
    for (int index = 0; index < 2; ++index) {
      VS::Battle::actors[index] = saved_actors[index];
      VS::Actors::actorRecords[index] = saved_records[index];
    }
    VS::Input::LiveSettings() = saved_settings;
    VS::State::unlockedActionIds = std::move(saved_unlocked_actions);
    VS::Input::LiveControllerState().buttons.pressed = saved_pressed;
    VS::State::scoreData = saved_score;
    VS::Battle::floatingLabels = saved_labels;
    VS::Battle::floatingLabelCount = saved_label_count;
    VS::State::tickSpeed = saved_tick_speed;
    VS::State::SetLiveScriptFlag(1, saved_difficulty);
  }

  void Prepare(bool defense = false, int action_id = 1, unsigned index = 0) {
    action = {};
    action.queue_index = index;
    auto& request = Request();
    request.action_id = action_id;
    request.primary_target.target.target_actor = defense ? 1 : 0;
    request.target_count = 1;
    request.targets[0].target.target_actor = defense ? 0 : 1;
    action.ability_window = 100;
  }

  void PublishTargetRules() {
    catalogs.actions = VS::test_support::SyntheticActions().definitions;
    catalogs.actions->actions[1].category = {};
    catalogs.Publish();
  }

  struct RuleCost {
    int kind = 0;
    int cost = 0;
  };

  VS::Content::ActionCatalog& Actions() {
    if (!catalogs.actions.has_value()) {
      throw std::bad_optional_access();
    }
    return catalogs.actions.value();
  }

  void AuthorRule(int action_id, RuleCost rule_cost) {
    auto& rule = Actions().actions[static_cast<std::size_t>(action_id)];
    rule.kind = static_cast<std::uint8_t>(rule_cost.kind);
    rule.cost = static_cast<std::uint32_t>(rule_cost.cost);
  }

  void SetRule(int action_id, RuleCost rule_cost) {
    AuthorRule(action_id, rule_cost);
    catalogs.Publish();
  }

  void SetSemanticUnlock(int action_id, bool unlocked) {
    VS::State::SetActionUnlocked(
        Actions().actions[static_cast<std::size_t>(action_id)].id, unlocked);
  }

  void PrepareLimbResults(int limb_count, unsigned queue_index,
                          bool filtered_entries) {
    PublishTargetRules();
    Prepare(false, 1, queue_index);
    VS::Actors::actorRecords[1] = nullptr;
    auto& target = stats[1];
    target.current_hp = target.max_hp = 63;
    target.current_mp = target.max_mp = 40;
    for (auto& limb : target.limbs) {
      limb.hp = limb.max_hp = 20;
    }
    auto& request = Request();
    const int first_limb = filtered_entries ? 2 : 0;
    request.target_count = first_limb + limb_count;
    if (filtered_entries) {
      auto& other_actor = request.targets[0];
      other_actor.target.target_actor = 0;
      other_actor.target.hp = 50;
      other_actor.hp_effect = 1;
      auto& world_point = request.targets[1];
      world_point = other_actor;
      world_point.targets_position = 1;
      world_point.target.target_actor = 1;
    }
    for (int limb = 0; limb < limb_count; ++limb) {
      auto& hit = request.targets[first_limb + limb];
      const auto amount = static_cast<std::int16_t>(limb + 1);
      hit.target.target_actor = 1;
      hit.target.target_limb = limb;
      hit.target.hp = hit.target.mp = amount;
      hit.hp_effect = hit.mp_effect = 1;
      hit.limbs[limb].effects.hp_change = amount;
    }
  }

  ActionRequestRecord& Request() {
    return action.queue[action.queue_index & 3];
  }

  void CheckInputResult(int success, int slot) const {
    CHECK(action.ability_input_succeeded == success);
    CHECK(action.chain_ability_slot == slot);
    CHECK(action.previous_chain_input == slot);
  }
};

using AbilityEffect = VS::Battle::ActionEffectMediator;

struct AbilityHit {
  int calculator;
  int factor;
  AbilityEffect apply;
  bool self = false;
};

struct AbilityEffectFixture : AbilityFixture {
  VS::Battle::ResolutionContext resolution{};
  decltype(VS::Battle::statCalculators) saved_calculators =
      VS::Battle::statCalculators;
  int saved_critical = VS::Battle::criticalHitOccurred;
  VS::Battle::Ai::ActorAiState ai[2]{};
  VS::Battle::HitResult source{};
  VS::Battle::HitResult target{};

  AbilityEffectFixture() {
    action.queue_index = 3;
    action.selection.action_id = 99;
    action.selection.primary_target.hp_effect = 1;
    action.selection.primary_target.target.hp = 101;
    action.selection.primary_target.target.mp = 9;
    action.selection.targets[0].target.hp = 83;
    action.selection.targets[0].target.mp = 18;
    AuthorRule(99, {kActionTypeSpell, 25});
    VS::Battle::InitializeLiveActionHit(&source);
    VS::Battle::InitializeLiveActionHit(&target);
    target.target.target_actor = 1;
    for (int index = 0; index < 2; ++index) {
      auto& actor = stats[index];
      actor.max_hp = 1000;
      actor.max_mp = 300;
      actor.current_hp = index == 0 ? 600 : 800;
      actor.current_mp = index == 0 ? 100 : 200;
      actor.walk_speed = actor.base_walk_speed = 8;
      actor.run_speed = actor.base_run_speed = 12;
      actor.weapon.blade.id = 1;
      actor.weapon.current_dp = 100;
      actor.weapon.max_dp = 1000;
      actor.weapon.current_pp = 70;
      actor.weapon.max_pp = 255;
      actor.shield.base.id = 1;
      actor.shield.current_pp = 90;
      actor.shield.max_pp = 255;
      for (int limb = 0; limb < 6; ++limb) {
        actor.limbs[limb].hp = 50;
        actor.limbs[limb].max_hp = 100;
        actor.dp_splash[limb][limb] = 100;
      }
    }
    BindCalculators();
    catalogs.status.rules[12] = {0x1000, 0x1000, 0};
    catalogs.status.rules[13] = {0x2000, 0x2000, 0};
    catalogs.status.rules[14] = {0x4000, 0x20000, 0};
    catalogs.status.rules[15] = {0x8000, 0x8800, 0x10};
    catalogs.Publish();
  }

  ~AbilityEffectFixture() {
    std::copy(saved_calculators.begin(), saved_calculators.end(),
              VS::Battle::statCalculators.begin());
    VS::Battle::criticalHitOccurred = saved_critical;
  }

  static void BindCalculators() {
    // BATTLE.PRG _statCalculators, original pointer table at file 0x7FB0C.
    VS::Battle::statCalculators[1] = VS::Battle::LiveLastActionStatValue;
    VS::Battle::statCalculators[4] = VS::Battle::LiveScalePreviousTargetHit;
    VS::Battle::statCalculators[5] = VS::Battle::LiveScaleSourceMissingHp;
    VS::Battle::statCalculators[6] = VS::Battle::LiveScaleTargetCurrentHp;
    VS::Battle::statCalculators[8] = VS::Battle::LiveWeaponPpWithChainOffset;
    VS::Battle::statCalculators[9] = VS::Battle::LiveScaleIncomingSpellDamage;
    VS::Battle::statCalculators[10] =
        VS::Battle::LiveScaleIncomingPhysicalDamage;
    VS::Battle::statCalculators[11] = VS::Battle::LiveScaleSourceMissingMp;
    VS::Battle::statCalculators[18] = VS::Battle::LiveScalePreviousTargetHit;
    VS::Battle::statCalculators[19] = VS::Battle::LiveScaleIncomingSpellDamage;
    VS::Battle::statCalculators[20] =
        VS::Battle::LiveScaleIncomingPhysicalDamage;
    VS::Battle::statCalculators[21] = VS::Battle::LiveScaleIncomingSpellCost;
    VS::Battle::statCalculators[22] = VS::Battle::LiveScaleIncomingDamage;
    VS::Battle::statCalculators[23] = VS::Battle::LiveSourceShieldPp;
  }

  void Queue(int id, int hit, const AbilityHit& contract) {
    auto& rule = Actions().actions.at(static_cast<std::size_t>(id));
    rule.category.policy =
        id <= 31 ? VS::Content::ActionCategoryPolicy::kDirectLimbOrObject
                 : VS::Content::ActionCategoryPolicy::kEnvironment;
    auto& authored = rule.hits.at(static_cast<std::size_t>(hit));
    if (!authored) authored.emplace();
    authored->stat_calculator = static_cast<std::uint8_t>(contract.calculator);
    authored->stat_factor = static_cast<std::uint8_t>(contract.factor);
    // The catalog refuses an all-zero hit; an absent hit reads the same.
    if (*authored == VS::Content::ActionHit{}) authored.reset();
    catalogs.Publish();
    resolution.action_queue = VS::Battle::CaptureLiveActionQueueInputs();
    contract.apply(VS::Battle::LiveActionRule(id), &source,
                   contract.self ? &source : &target, hit, 0, resolution);
  }

  void Commit() {
    VS::Battle::ApplyLiveActorActionResult(&source);
    VS::Battle::ApplyLiveActorActionResult(&target);
  }

  void CheckResources(int source_hp, int source_mp, int target_hp,
                      int target_mp) const {
    CHECK(stats[0].current_hp == source_hp);
    CHECK(stats[0].current_mp == source_mp);
    CHECK(stats[1].current_hp == target_hp);
    CHECK(stats[1].current_mp == target_mp);
  }
};

struct TwoHitArt {
  int id;
  int damage_type;
  int factor;
  int first_affinity;
  int second_affinity;
};

// Both hit words in SLUS_010.40 action records, file offset 0x3C1DC.
constexpr auto kTwoHitArts = std::to_array<TwoHitArt>({
    {186, 3, 2, 0, 0},
    {194, 2, 2, 0, 0},
    {210, 1, 2, 0, 3},
    {211, 1, 3, 6, 7},
    {216, 3, 1, 7, 3},
    {217, 3, 2, 6, 2},
    {218, 3, 2, 7, 4},
    {219, 3, 3, 6, 5},
    {222, 1, 3, 6, 6},
});

struct ArtResolutionFixture : AbilityEffectFixture {
  decltype(VS::Battle::hitFunctions) saved_hits = VS::Battle::hitFunctions;
  decltype(VS::Battle::attackPrerequisiteFunctions) saved_prerequisites =
      VS::Battle::attackPrerequisiteFunctions;
  ArtResolutionFixture() {
    // BATTLE.PRG dispatch tables at file 0x7FA34 and 0x7FA54.
    VS::Battle::hitFunctions[1] = VS::Battle::PreviousLiveHitSuccessThreshold;
    VS::Battle::hitFunctions[3] = VS::Battle::LiveAgilityHitChance;
    VS::Battle::attackPrerequisiteFunctions[1] =
        VS::Battle::AcceptAttackPrerequisiteSlot;
    VS::Battle::attackPrerequisiteFunctions[2] =
        VS::Battle::AcceptAttackPrerequisiteSlot;
    VS::Battle::statCalculators[25] = VS::Battle::LivePhysicalDamageWithDebuffs;
    stats[0].agility = 200;
    stats[0].strength = 150;
    stats[1].strength = 80;
    for (int index = 0; index < 7; ++index) {
      stats[1].limbs[0].affinities[index] =
          static_cast<std::int16_t>(10 * index);
      if (index < 4) {
        stats[1].limbs[0].types[index] = static_cast<std::int16_t>(10 * index);
      }
    }
  }

  ~ArtResolutionFixture() {
    std::copy(saved_hits.begin(), saved_hits.end(),
              VS::Battle::hitFunctions.begin());
    std::copy(saved_prerequisites.begin(), saved_prerequisites.end(),
              VS::Battle::attackPrerequisiteFunctions.begin());
  }

  ActionRequestRecord Resolve(int id) {
    ActionRequestRecord input{};
    ActionRequestRecord result{};
    input.target_count = 1;
    input.targets[0].target.target_actor = 1;
    VS::Battle::ResolveLiveActionTargets(id, &result, &input, 0);
    return result;
  }

  void CheckResolvedHits(int id, int damage) {
    const auto resolved = Resolve(id);
    REQUIRE(resolved.target_count == 1);
    CHECK(resolved.targets[0].target.hp == damage);
    CHECK(resolved.targets[0].hp_effect == 1);
    stats[1].cancels_hit_results = 1;
    actors[1].room_spawn_index = 0x80;
    const auto cancelled = Resolve(id);
    CHECK(cancelled.targets[0].target.hp == 0);
    CHECK(cancelled.targets[0].target.impact_kind == 4);
    target = resolved.targets[0];
  }
};

items::MiscItem MiscValue(int id, int count) {
  return {
      .definition = id == 0 ? std::string{} : test_items::ItemDefinition(id),
      .count = static_cast<std::uint8_t>(count)};
}

std::vector<ItemHandle> HeldHandles(const items::InventoryModel& model) {
  std::vector<ItemHandle> handles;
  const auto append = [&](InventoryTable table, const auto& entries) {
    for (const auto& entry : entries) {
      handles.push_back(InventoryHandle(model, table, entry.slot));
    }
  };
  const auto& state = model.State();
  append(InventoryTable::kWeapon, state.weapons);
  append(InventoryTable::kShield, state.shields);
  append(InventoryTable::kBlade, state.blades);
  append(InventoryTable::kGrip, state.grips);
  append(InventoryTable::kArmor, state.armor);
  append(InventoryTable::kGem, state.gems);
  append(InventoryTable::kMisc, state.misc);
  return handles;
}

void CheckHeldHandles(const items::InventoryModel& model,
                      std::span<const ItemHandle> handles) {
  CHECK(std::ranges::all_of(
      handles, [&](ItemHandle item) { return model.Check(item).has_value(); }));
}

void ClearInventory(items::InventoryModel& model) {
  for (const auto handle : HeldHandles(model)) {
    if (model.Check(handle)) InventoryOk(model.Remove(handle));
  }
}

std::uint8_t MiscCount(const items::InventoryModel& model, std::size_t slot) {
  const auto handle = InventoryHandle(model, InventoryTable::kMisc, slot);
  const auto* item = model.Misc(handle);
  if (item == nullptr) FAIL("misc instance is missing");
  return item->count;
}

struct LootInventoryFixture {
  test_items::LiveInventoryScope live_inventory;
  loot_menu::LootTerminalWorkspace workspace{test_items::EmptyInventory()};
  items::InventoryModel& source = workspace.inventory;

  LootInventoryFixture() { Configure(99, -1, 2, false, false); }

  static items::InventoryModel& Target() { return items::LiveInventory(); }

  void Configure(int first, int second, int incoming, bool free_slot,
                 bool reverse_order) {
    items::InventoryState state;
    const auto capacity = Target().Policy().Capacity(InventoryTable::kMisc);
    for (int slot = 0; slot < capacity - (free_slot ? 1 : 0); ++slot) {
      const auto item = slot == 0                  ? MiscValue(323, first)
                        : slot == 1 && second >= 0 ? MiscValue(323, second)
                                                   : MiscValue(324, 100);
      const auto item_slot = static_cast<std::uint16_t>(slot);
      state.misc.push_back({item_slot, item});
      state.order.misc.push_back(item_slot);
    }
    if (reverse_order) std::ranges::reverse(state.order.misc);
    items::ReplaceLiveInventory(InventoryValue(items::InventoryModel::FromState(
        InventoryCatalog(), items::kCarriedPolicy, std::move(state))));
    source = test_items::EmptyInventory();
    InventoryValue(source.Add(MiscValue(323, incoming)));
  }

  static void FillMiscStock(int occupied) {
    items::InventoryState state;
    for (int slot = 0; slot < occupied; ++slot) {
      state.misc.push_back(
          {static_cast<std::uint16_t>(slot), MiscValue(324, 100)});
      state.order.misc.push_back(static_cast<std::uint16_t>(slot));
    }
    items::ReplaceLiveInventory(InventoryValue(items::InventoryModel::FromState(
        InventoryCatalog(), items::kCarriedPolicy, std::move(state))));
  }

  ItemHandle SourceItem() const {
    return InventoryHandle(source, InventoryTable::kMisc);
  }
  bool CanCopy() const {
    return inventory::CanCopyItem(Target(), SourceItem(), source).has_value();
  }
  items::InventoryModel::Result<ItemHandle> Copy() {
    return inventory::CopyLiveItem(Target(), SourceItem(), source);
  }
  static int Quantity(int id) {
    const auto definition =
        test_items::ItemDefinition(static_cast<std::uint32_t>(id));
    int quantity = 0;
    for (const auto& entry : Target().State().misc) {
      if (entry.item.definition == definition) quantity += entry.item.count;
    }
    return quantity;
  }

  void CheckQueryUnchanged(bool expected) {
    const auto before = Target().State();
    const auto original = source.State();
    const auto held = HeldHandles(Target());
    const auto incoming = SourceItem();
    CHECK(CanCopy() == expected);
    CHECK(Target().State() == before);
    CHECK(source.State() == original);
    CheckHeldHandles(Target(), held);
    CHECK(source.Check(incoming));
  }

  std::optional<ItemHandle> CheckWrite(bool fits, bool transfer = false) {
    const auto before = Target().State();
    const auto original = source.State();
    const auto held = HeldHandles(Target());
    const auto item = SourceItem();
    const auto incoming = MiscCount(source, item.slot);
    const int quantity = Quantity(323);
    const int other = Quantity(324);
    const auto result =
        transfer ? loot_menu::ClaimStagedItem(Target(), item, source) : Copy();
    CHECK(result.has_value() == fits);
    if (!fits) CHECK(Target().State() == before);
    CHECK(Quantity(323) == quantity + (fits ? incoming : 0));
    CHECK(Quantity(324) == other);
    CHECK(source.State() ==
          (fits && transfer ? items::InventoryState{} : original));
    CHECK(source.Check(item).has_value() == (!fits || !transfer));
    CheckHeldHandles(Target(), held);
    CHECK(std::ranges::all_of(Target().State().misc, [](const auto& entry) {
      return entry.item.count > 0 &&
             entry.item.count <= inventory::kMiscStackLimit;
    }));
    if (result) CheckReceivingOrder(*result, before.order.misc);
    return result ? std::optional(*result) : std::nullopt;
  }

  static void CheckReceivingOrder(ItemHandle received,
                                  const std::vector<std::uint16_t>& before) {
    CHECK(Target().Check(received));
    InventoryOk(Target().RebuildOrder(InventoryTable::kMisc));
    const auto& order = Target().State().order.misc;
    REQUIRE(order.size() >= before.size());
    CHECK(std::ranges::equal(std::span(order).first(before.size()), before));
    CHECK(std::ranges::count(order, received.slot) == 1);
  }
};

struct LootRandomFixture {
  decltype(std::to_array(VS::Core::randomShuffleTable)) saved_table =
      std::to_array(VS::Core::randomShuffleTable);
  int saved_index = VS::Core::randomShuffleIndex;

  LootRandomFixture() { VS::Core::InitializeLiveRandomShuffleTable(); }

  ~LootRandomFixture() {
    std::copy(saved_table.begin(), saved_table.end(),
              VS::Core::randomShuffleTable);
    VS::Core::randomShuffleIndex = saved_index;
    VS::Core::SeedBiosRand(1);
  }

  static void CheckSequence(VS::Core::Random& expected) {
    CHECK(VS::Core::NextLiveRandomBounded(255) == expected.Next(255));
    CHECK(VS::Core::NextBiosRand() == expected.Raw());
  }

  static void ForceFirstRoll(int roll) {
    std::fill_n(VS::Core::randomShuffleTable, 97, 0);
    VS::Core::randomShuffleIndex = 96;
    VS::Core::randomShuffleTable[0] = 32767 - (roll * 32768 + 254) / 255;
    VS::Core::SeedBiosRand(1234);
  }

  static void CheckOneForcedDraw() {
    VS::Core::Rand15 expected(1234);
    CHECK(VS::Core::randomShuffleIndex == 0);
    CHECK(VS::Core::randomShuffleTable[0] == expected.Next());
    CHECK(VS::Core::NextBiosRand() == expected.Next());
    for (int index = 1; index < 97; ++index) {
      CHECK(VS::Core::randomShuffleTable[index] == 0);
    }
  }
};

void CheckLootItem(const VS::Items::LootedItem& item, int id, int count,
                   int flags) {
  CHECK(
      item.item.definition ==
      (id != 0 && count != 0 ? test_items::ItemDefinition(id) : std::string{}));
  CHECK(static_cast<int>(item.item.count) == count);
  CHECK(static_cast<int>(item.difficulty_flags) == flags);
}

struct EnemyLootFixture : LootInventoryFixture {
  static constexpr std::size_t kHeapUnits =
      384 + 10 * ((sizeof(items::LootListNode) +
                   VS::Core::Memory::kHeapUnitBytes - 1) /
                  VS::Core::Memory::kHeapUnitBytes);
  LootRandomFixture random;
  alignas(VS::Core::Memory::kHeapUnitBytes) std::array<
      std::byte, VS::Core::Memory::kHeapUnitBytes * kHeapUnits> arena{};
  VS::Core::Memory::ScopedLiveGameHeap heap{arena};
  VS::Items::LootListNode* saved_head = VS::Items::lootListHead;
  VS::Battle::Actor* saved_actor = VS::Battle::actors[1];
  VS::Battle::Actor* saved_second_actor = VS::Battle::actors[2];
  items::InventoryModel* saved_staging = VS::Menu::Loot::stagedInventory;
  VS::Items::BattleLoot* saved_entry = VS::Menu::Framework::SessionLootEntry();
  VS::Menu::Loot::LootRow* saved_rows = VS::Menu::Loot::lootList;
  std::size_t saved_count = VS::Menu::Loot::lootListCount;
  std::size_t saved_offset = VS::Menu::Loot::lootListOffset;
  std::size_t saved_selection = VS::Menu::Loot::selectedLoot;
  std::size_t saved_capacity = VS::Menu::Loot::lootListCapacity;
  std::uint8_t saved_difficulty = VS::State::stateFlags.difficulty;
  std::vector<loot_menu::LootRow>& rows = workspace.rows;
  VS::Battle::Actor enemy{};
  VS::Battle::Actor second_enemy{};
  VS::Battle::ActorStats stats{};
  VS::Actors::SpawnedActor identity = VS::Actors::SpawnedActor::kNone;
  VS::Actors::SpawnedActor second_identity = VS::Actors::SpawnedActor::kNone;

  EnemyLootFixture() {
    enemy.id = 1;
    enemy.room_spawn_index = 1;
    enemy.stats = &stats;
    identity = Register(1, enemy);
    UpdateDropChances(identity);
    VS::Items::lootListHead = nullptr;
    items::ReplaceLiveInventory(test_items::EmptyInventory());
    source = test_items::EmptyInventory();
    loot_menu::Live::ResetPaging();
    VS::Menu::Loot::stagedInventory = &source;
    VS::Menu::Framework::SetSessionLootEntry(nullptr);
    VS::Menu::Loot::lootList = rows.data();
    VS::Menu::Loot::lootListCapacity = rows.size();
    VS::Menu::Loot::lootListCount = 0;
    VS::Menu::Loot::lootListOffset = 0;
    VS::Menu::Loot::selectedLoot = 0;
    VS::State::stateFlags.difficulty = 0;
  }

  ~EnemyLootFixture() {
    VS::Items::ClearLiveRoomLootList();
    VS::Items::lootListHead = saved_head;
    VS::Actors::InvalidateLiveActorHandle(1, &enemy);
    if (second_identity != VS::Actors::SpawnedActor::kNone) {
      VS::Actors::InvalidateLiveActorHandle(2, &second_enemy);
      VS::Battle::actors[2] = saved_second_actor;
    }
    VS::Battle::actors[1] = saved_actor;
    VS::Menu::Loot::stagedInventory = saved_staging;
    VS::Menu::Framework::SetSessionLootEntry(saved_entry);
    VS::Menu::Loot::lootList = saved_rows;
    VS::Menu::Loot::lootListCount = saved_count;
    VS::Menu::Loot::lootListOffset = saved_offset;
    VS::Menu::Loot::selectedLoot = saved_selection;
    VS::Menu::Loot::lootListCapacity = saved_capacity;
    VS::State::stateFlags.difficulty = saved_difficulty;
  }

  static VS::Actors::SpawnedActor Register(std::size_t slot,
                                           VS::Battle::Actor& actor) {
    REQUIRE(VS::Actors::LiveActorIdentityAt(slot) ==
            VS::Actors::SpawnedActor::kNone);
    auto* const saved = VS::Battle::actors[slot];
    VS::Battle::actors[slot] = nullptr;
    const auto handle = VS::Actors::InstallLiveActorInstance(
        slot, &actor, VS::Actors::ActorShape::kEquipped);
    if (handle == VS::Actors::SpawnedActor::kNone) {
      VS::Battle::actors[slot] = saved;
      FAIL("loot fixture actor registration failed");
    }
    return handle;
  }

  void UpdateDropChances(VS::Actors::SpawnedActor actor) const {
    VS::Items::EquipmentDropChances chances;
    chances.weapon.numerator =
        static_cast<std::uint8_t>(stats.weapon.drop_rate);
    chances.shield.numerator =
        static_cast<std::uint8_t>(stats.shield.drop_rate);
    chances.accessory.numerator =
        static_cast<std::uint8_t>(stats.accessory.drop_rate);
    chances.armor.resize(stats.limbs.size());
    for (std::size_t at = 0; at < stats.limbs.size(); ++at) {
      chances.armor[at].numerator =
          static_cast<std::uint8_t>(stats.limbs[at].armor.drop_rate);
    }
    REQUIRE(VS::Actors::SetLiveActorEquipmentDropChances(actor, chances));
  }

  void Queue() {
    UpdateDropChances(identity);
    VS::Items::QueueLiveEnemyLoot(&enemy);
  }

  void QueueSecondEnemy() {
    second_enemy = enemy;
    second_enemy.id = 2;
    second_identity = Register(2, second_enemy);
    UpdateDropChances(second_identity);
    VS::Items::QueueLiveEnemyLoot(&second_enemy);
  }

  void SetGuaranteed(int count) {
    stats.guaranteed_items.clear();
    if (count > 0) stats.guaranteed_items.push_back({323, 2});
    if (count > 1) stats.guaranteed_items.push_back({324, 3});
  }

  void CheckQueued(int guaranteed, bool /*candidate*/, bool success) {
    REQUIRE(VS::Items::lootListHead != nullptr);
    CHECK(VS::Items::lootListHead->actor_id == enemy.id);
    CHECK(VS::Items::lootListHead->next == nullptr);
    const auto& loot = VS::Items::lootListHead->loot;
    CheckLootItem(loot.misc[0], guaranteed > 0 ? 323 : 0,
                  guaranteed > 0 ? 2 : 0, guaranteed > 0 ? 3 : 0);
    CheckLootItem(loot.misc[1], guaranteed > 1 ? 324 : 0,
                  guaranteed > 1 ? 3 : 0, guaranteed > 1 ? 3 : 0);
    CheckLootItem(loot.misc[2], success ? 325 : 0, success ? 1 : 0,
                  success ? 3 : 0);
  }

  void DeliverRows(int count) {
    REQUIRE(std::cmp_equal(VS::Menu::Loot::lootListCount, count));
    for (int index = 0; index < count; ++index) {
      const auto& row = rows[index];
      CHECK(row.category == static_cast<int>(VS::Items::ItemCategory::kMisc));
      CHECK(row.state == 1);
      CHECK(row.slide_step == 0);
      const auto received =
          loot_menu::ClaimStagedItem(Target(), row.item, source);
      REQUIRE(received);
      if (received) CHECK(Target().Check(*received));
      CHECK_FALSE(source.Check(row.item));
    }
  }

  void CheckCleared() {
    VS::Items::ClearLiveRoomLootList();
    CHECK(VS::Items::lootListHead == nullptr);
    CHECK(VS::Core::Memory::GameHeap().Empty());
  }
};

VS::Items::EquipmentPart EquipmentDropPart(std::uint16_t id) {
  VS::Items::EquipmentPart part{};
  part.id = id;
  part.import_model = 44;
  part.category = id >= 127 && id <= 253
                      ? test_items::InventoryArmor(id).category
                  : id >= 96 && id <= 126 ? 1
                                          : 2;
  part.strength = 40012;
  part.intelligence = -60005;
  part.agility = 262;
  part.current_dp = 1234;
  part.max_dp = 9876;
  part.current_pp = 345;
  part.max_pp = 654;
  part.damage_type = 7;
  part.cost_type = 15;
  part.cost = 11;
  part.material = 5;
  part.recovery_delay = 0x42;
  part.gem_slots = 3;
  part.gem_effects = 5;
  part.range = {.range = 5, .range_y = 7, .range_z = 9};
  part.range.SetAttackShape(2);
  part.range.SetAttackShapeAngle(13);
  for (int index = 0; index < 4; ++index) {
    part.types[index] = static_cast<signed char>(index * 7 - 21);
  }
  for (int index = 0; index < 8; ++index) {
    part.classes[index] = static_cast<signed char>(index * 11 - 33);
    part.affinities[index] = static_cast<signed char>(index * 13 - 39);
  }
  return part;
}

template <typename Item>
void CheckDropIdentity(const Item& item, const VS::Items::EquipmentPart& part) {
  CHECK(item.definition == test_items::ItemDefinition(part.id));
  CHECK(item.attributes.strength == part.strength);
  CHECK(item.attributes.intelligence == part.intelligence);
  CHECK(item.attributes.agility == part.agility);
}

template <typename Item>
void CheckDropDurability(const Item& item,
                         const VS::Items::EquipmentPart& part) {
  CHECK(item.model == part.import_model);
  CHECK(item.category == part.category);
  CHECK(item.durability.dp == part.current_dp);
  CHECK(item.durability.max_dp == part.max_dp);
  CHECK(item.durability.pp == part.current_pp);
  CHECK(item.durability.max_pp == part.max_pp);
  CHECK(item.material == VS::Content::kMaterialIds[part.material]);
}

template <typename Item>
void CheckDropAffinities(const Item& item,
                         const VS::Items::EquipmentPart& part) {
  for (int index = 0; index < 8; ++index) {
    CHECK(item.classes[index] == (index < 6 ? part.classes[index] : 0));
    CHECK(item.affinities[index] == (index < 7 ? part.affinities[index] : 0));
  }
}

template <typename Item>
void CheckDropTypes(const Item& item, const VS::Items::EquipmentPart& part) {
  for (int index = 0; index < 4; ++index) {
    CHECK(item.types[index] == part.types[index]);
  }
}

template <typename Item>
void CheckEmptyDrop(const Item& item) {
  CHECK(item == Item{});
}

void CheckBladeDrop(const items::BladeItem& item,
                    const VS::Items::EquipmentPart& part) {
  CheckDropIdentity(item, part);
  CheckDropDurability(item, part);
  CheckDropAffinities(item, part);
  CHECK(item.cost == part.cost);
  CHECK(item.damage_type == (part.damage_type & items::kBladeDamageTypeMask));
  CHECK(item.cost_type == (part.cost_type & items::kBladeCostTypeMask));
  CHECK(item.recovery_delay == part.recovery_delay);
  CHECK(item.range == part.range);
}

void CheckGripDrop(const items::GripItem& item,
                   const VS::Items::EquipmentPart& part) {
  CheckDropIdentity(item, part);
  CheckDropTypes(item, part);
  CHECK(item.category == part.category);
  CHECK(item.gem_capacity == part.gem_slots);
}

void CheckArmorDrop(const items::ArmorItem& item,
                    const VS::Items::EquipmentPart& part) {
  CheckDropIdentity(item, part);
  CheckDropDurability(item, part);
  CheckDropTypes(item, part);
  CheckDropAffinities(item, part);
  CHECK(item.gem_capacity == part.gem_slots);
}

template <typename Item, typename Write>
Item NativeDropPart(const items::EquipmentPart& part, Write write) {
  Item item;
  InventoryOk(write(item, part, *InventoryCatalog()));
  return item;
}

template <typename Loadout>
void PrepareDropGems(Loadout& source) {
  source.gems[0] = EquipmentDropPart(300);
  source.gems[2] = EquipmentDropPart(302);
}

template <typename Drop, typename Loadout>
void CheckDropGems(const Drop& drop, const Loadout& source) {
  REQUIRE(drop.gems.size() == source.gems.size());
  for (std::size_t index = 0; index < source.gems.size(); ++index) {
    const auto& gem = drop.gems[index];
    const auto& part = source.gems[index];
    if (part.id == 0) {
      CHECK_FALSE(gem);
    } else {
      if (!gem) FAIL("dropped gem socket is missing");
      CheckDropIdentity(*gem, part);
      CheckDropAffinities(*gem, part);
      CHECK(gem->effects == part.gem_effects);
    }
  }
}

void PrepareEquipmentDrop(VS::Items::WeaponLoadout& source) {
  source.blade = EquipmentDropPart(14);
  source.grip = EquipmentDropPart(96);
  PrepareDropGems(source);
  source.current_dp = 9;
  source.current_pp = 8;
  for (int index = 0; index < 23; ++index) {
    source.name[index] = static_cast<char>(10 + index);
  }
  source.name[23] = static_cast<char>(0xE7);
}

void PrepareEquipmentDrop(VS::Items::ShieldLoadout& source) {
  source.base = EquipmentDropPart(127);
  PrepareDropGems(source);
  source.current_dp = 9;
  source.current_pp = 8;
}

void PrepareEquipmentDrop(VS::Items::ArmorLoadout& source) {
  source.armor = EquipmentDropPart(149);
  source.current_dp = 9;
}

void PrepareEquipmentDrop(VS::Items::AccessorySpawnLoadout& source) {
  source.accessory = EquipmentDropPart(237);
}

void CheckEquipmentDrop(const VS::Items::LootedWeapon& drop,
                        const VS::Items::WeaponLoadout& source) {
  CHECK(drop.header.difficulty_flags == 3);
  CheckBladeDrop(drop.blade, source.blade);
  CheckGripDrop(drop.grip, source.grip);
  CheckDropGems(drop, source);
  CHECK(drop.name == source.name);
}

void CheckEquipmentDrop(const VS::Items::LootedShield& drop,
                        const VS::Items::ShieldLoadout& source) {
  CHECK(drop.header.difficulty_flags == 3);
  CheckArmorDrop(drop.shield, source.base);
  CheckDropGems(drop, source);
}

void CheckEquipmentDrop(const VS::Items::LootedArmor& drop,
                        const VS::Items::ArmorLoadout& source) {
  CHECK(drop.header.difficulty_flags == 3);
  CheckArmorDrop(drop.armor, source.armor);
}

void CheckEquipmentDrop(const VS::Items::LootedArmor& drop,
                        const VS::Items::AccessorySpawnLoadout& source) {
  CHECK(drop.header.difficulty_flags == 3);
  CheckArmorDrop(drop.armor, source.accessory);
}

// Native loot rolls draw from the battle's random sequence.
template <typename Drop, typename Loadout, auto Roll>
bool RollDrop(Drop* looted, const Loadout* base) {
  VS::Items::Live::LiveItemRandom random;
  return Roll(*looted, *base, random, *InventoryCatalog());
}

bool RollArmorDrop(VS::Items::LootedArmor* looted,
                   const VS::Items::ArmorLoadout* base) {
  VS::Items::Live::LiveItemRandom random;
  return items::RollEnemyArmorDrop(
      std::span<items::LootedArmor, items::kLootArmorSlots>(
          looted, items::kLootArmorSlots),
      *base, random, *InventoryCatalog());
}

bool CopyGuaranteedDrops(
    VS::Items::BattleLoot& loot,
    const std::array<VS::Items::MiscItemStack, 2>& source) {
  return items::CopyGuaranteedEnemyItemDrops(loot, source, *InventoryCatalog());
}

bool RollItemDrop(VS::Items::BattleLoot& loot,
                  const VS::Items::MiscItemDrop& source) {
  VS::Items::Live::LiveItemRandom random;
  return items::RollEnemyItemDrop(loot, source, random, *InventoryCatalog());
}

template <typename Drop, typename Loadout>
void CheckEquipmentRoll(int roll, int rate,
                        bool (*drop)(Drop*, const Loadout*)) {
  LootRandomFixture random;
  random.ForceFirstRoll(roll);
  Loadout source{};
  PrepareEquipmentDrop(source);
  source.drop_rate = static_cast<decltype(source.drop_rate)>(rate);
  const auto before = source;
  std::array<Drop, 2> result{};
  CHECK(drop(result.data(), &source) == (roll < rate));
  if (roll < rate) {
    CheckEquipmentDrop(result[0], source);
    result[0] = {};
  }
  CheckEmptyDrop(result);
  CHECK(source == before);
  random.CheckOneForcedDraw();
}

struct EquipmentCapacity {
  int parents;
  int blades;
  int grips;
  int gems;
};

template <typename Loadout>
void EnableEquipmentDrop(Loadout& source) {
  PrepareEquipmentDrop(source);
  source.drop_rate = static_cast<decltype(source.drop_rate)>(255);
}

items::BattleLoot EquipmentBundle(unsigned gem_mask) {
  items::WeaponLoadout weapon;
  PrepareEquipmentDrop(weapon);
  items::BattleLoot loot;
  loot.weapon.header.difficulty_flags = items::kLootDropped;
  loot.weapon.blade = NativeDropPart<items::BladeItem>(
      weapon.blade, items::WriteInventoryBladeStats);
  loot.weapon.grip = NativeDropPart<items::GripItem>(
      weapon.grip, items::WriteInventoryGripStats);
  loot.weapon.name = weapon.name;
  loot.weapon.gems.resize(items::kWeaponGemCount);
  loot.shield.header.difficulty_flags = items::kLootDropped;
  loot.shield.shield = NativeDropPart<items::ArmorItem>(
      EquipmentDropPart(127), items::WriteInventoryArmorStats);
  loot.shield.gems.resize(items::kWeaponGemCount);
  for (std::size_t socket = 0; socket < items::kWeaponGemCount; ++socket) {
    if ((gem_mask & (1U << socket)) == 0) continue;
    const auto gem = NativeDropPart<items::GemItem>(
        EquipmentDropPart(static_cast<std::uint16_t>(300 + socket)),
        items::WriteInventoryGemStats);
    loot.weapon.gems[socket] = gem;
    loot.shield.gems[socket] = gem;
  }
  loot.blade = {{items::kLootDropped}, loot.weapon.blade};
  loot.grip = {{items::kLootDropped}, loot.weapon.grip};
  loot.armor[0] = {
      {items::kLootDropped},
      NativeDropPart<items::ArmorItem>(EquipmentDropPart(149),
                                       items::WriteInventoryArmorStats)};
  loot.gem = {{items::kLootDropped},
              NativeDropPart<items::GemItem>(EquipmentDropPart(300),
                                             items::WriteInventoryGemStats)};
  loot.misc[0] = {items::kLootDropped, MiscValue(323, 1)};
  return loot;
}

items::InventoryModel::Result<ItemHandle> StageCategory(
    items::ItemCategory category, const items::BattleLoot& loot,
    items::InventoryModel& model) {
  switch (category) {
    case items::ItemCategory::kWeapon:
      return loot_menu::StageWeapon(loot.weapon, model);
    case items::ItemCategory::kBlade:
      return loot_menu::StageBlade(loot.blade.blade, model);
    case items::ItemCategory::kGrip:
      return loot_menu::StageGrip(loot.grip.grip, model);
    case items::ItemCategory::kShield:
      return loot_menu::StageShield(loot.shield, model);
    case items::ItemCategory::kArmor:
      return loot_menu::StageArmor(loot.armor[0].armor, model);
    case items::ItemCategory::kGem:
      return loot_menu::StageGem(loot.gem.gem, model);
    case items::ItemCategory::kMisc:
      return loot_menu::StageMiscItem(loot.misc[0], model);
    case items::ItemCategory::kManage:
      break;
  }
  return std::unexpected("fixture category has no inventory table");
}

items::InventoryModel WideSocketInventory(const items::BattleLoot& bundle,
                                          bool shield, std::uint16_t slot) {
  auto policy = items::kCarriedPolicy;
  policy.capacities[static_cast<std::size_t>(InventoryTable::kGem)] = 300;
  const auto& gem = bundle.weapon.gems.at(2);
  if (!gem) {
    throw std::logic_error("fixture socket is missing");
  }
  items::InventoryState state;
  state.gems = {{slot, *gem}};
  const items::GemSockets sockets{std::nullopt, std::nullopt, slot};
  if (shield) {
    state.shields = {{0, {.base = bundle.shield.shield, .gems = sockets}}};
  } else {
    state.blades = {{0, bundle.weapon.blade}};
    state.grips = {{0, bundle.weapon.grip}};
    state.weapons = {
        {0,
         {.blade = 0, .grip = 0, .gems = sockets, .name = bundle.weapon.name}}};
  }
  return InventoryValue(items::InventoryModel::FromState(
      InventoryCatalog(), policy, std::move(state)));
}

std::optional<ItemHandle> LoadedLastGem(const items::InventoryModel& model,
                                        ItemHandle item) {
  if (item.table == InventoryTable::kShield) {
    items::ShieldLoadout loadout;
    InventoryOk(items::LoadInventoryShieldStats(loadout, item, model));
    return loadout.gems[2].inventory_item;
  }
  items::WeaponLoadout loadout;
  InventoryOk(items::LoadInventoryWeaponStats(loadout, item, model));
  return loadout.gems[2].inventory_item;
}

void CheckTransferredWideGem(const items::InventoryModel& target,
                             ItemHandle received,
                             const items::GemItem& expected) {
  const auto copied_gem = InventoryHandle(target, InventoryTable::kGem);
  CHECK(LoadedLastGem(target, received) == copied_gem);
  CHECK(InventoryValue(target.Parent(copied_gem)) == received);
  const auto* value = target.Gem(copied_gem);
  if (value == nullptr) {
    FAIL("transferred gem missing");
    return;
  }
  CHECK(*value == expected);
}

template <typename Item, typename Loadout>
void CheckClaimedGems(const Item& item, const Loadout& source,
                      ItemHandle parent) {
  const auto& model = items::LiveInventory();
  for (std::size_t index = 0; index < source.gems.size(); ++index) {
    const auto slot = item.gems[index];
    const auto& part = source.gems[index];
    CHECK(slot.has_value() == (part.id != 0));
    if (slot) {
      const auto handle = InventoryHandle(model, InventoryTable::kGem, *slot);
      const auto* gem = model.Gem(handle);
      if (gem == nullptr) FAIL("claimed gem is missing");
      CheckDropIdentity(*gem, part);
      CheckDropAffinities(*gem, part);
      CHECK(gem->effects == part.gem_effects);
      CHECK(InventoryValue(model.Parent(handle)) == parent);
    }
  }
}

struct EquipmentStagingFixture : EnemyLootFixture {
  void CollectArmorPage(std::vector<int>& seen, bool claim) {
    for (std::size_t index = 0; index < VS::Menu::Loot::lootListCount;
         ++index) {
      const auto& row = rows[index];
      REQUIRE(row.category ==
              static_cast<int>(VS::Items::ItemCategory::kArmor));
      const auto* armor = source.Armor(row.item);
      if (armor == nullptr) FAIL("staged armor has a stale or foreign handle");
      const auto reference = source.Items().Find(armor->definition);
      const auto* definition =
          reference ? source.Items().Get(*reference) : nullptr;
      if (definition == nullptr) FAIL("staged armor has no definition");
      if (!definition->legacy_id) FAIL("staged original armor has no alias");
      seen.push_back(static_cast<int>(*definition->legacy_id));
      if (claim) {
        CHECK(row.state == 1);
        CHECK(loot_menu::ClaimStagedItem(Target(), row.item, source));
        CHECK_FALSE(source.Check(row.item));
      }
    }
  }

  void AdvanceArmorPage(bool first_claimed) {
    VS::Menu::Loot::lootListCount = 0;
    REQUIRE(VS::Menu::Loot::Live::AdvanceStagedInventory() == 1);
    REQUIRE(VS::Menu::Loot::lootListCount == 8);
    for (int index = 0; index < 8; ++index) {
      CHECK(rows[index].state == !first_claimed);
    }
    ClearInventory(Target());
    VS::Menu::Loot::Live::RefreshClaimableRows();
  }

  void CheckArmorBatchComplete(std::vector<int>& seen) {
    std::sort(seen.begin(), seen.end());
    std::vector<int> expected_ids;
    for (int actor = 0; actor < 8; ++actor) {
      expected_ids.insert(expected_ids.end(),
                          {149 + actor * 2, 150 + actor * 2, 223 + actor});
    }
    std::ranges::sort(expected_ids);
    CHECK(seen == expected_ids);
    VS::Menu::Loot::lootListCount = 0;
    CHECK(VS::Menu::Loot::Live::AdvanceStagedInventory() == 0);
    VS::Core::Random expected;
    for (int index = 0; index < 40; ++index) expected.Next(255);
    random.CheckSequence(expected);
    CheckCleared();
    CHECK(VS::Menu::Loot::Live::AdvanceStagedInventory() == 0);
  }

  void QueueArmorBatch() {
    for (int actor = 0; actor < 8; ++actor) {
      enemy.id = actor + 1;
      EnableEquipmentDrop(stats.limbs[0].armor);
      EnableEquipmentDrop(stats.limbs[1].armor);
      EnableEquipmentDrop(stats.accessory);
      stats.limbs[0].armor.armor =
          EquipmentDropPart(static_cast<std::uint16_t>(149 + actor * 2));
      stats.limbs[1].armor.armor =
          EquipmentDropPart(static_cast<std::uint16_t>(150 + actor * 2));
      stats.accessory.accessory =
          EquipmentDropPart(static_cast<std::uint16_t>(223 + actor));
      Queue();
    }
    REQUIRE(VS::Items::lootListHead != nullptr);
  }

  void Stage(int flags) {
    EnableEquipmentDrop(stats.weapon);
    EnableEquipmentDrop(stats.shield);
    EnableEquipmentDrop(stats.accessory);
    EnableEquipmentDrop(stats.limbs[0].armor);
    EnableEquipmentDrop(stats.limbs[1].armor);
    stats.limbs[1].armor.armor.id = 153;
    Queue();
    REQUIRE(VS::Items::lootListHead != nullptr);
    auto& loot = VS::Items::lootListHead->loot;
    loot.weapon.header.difficulty_flags = static_cast<std::uint8_t>(flags);
    loot.shield.header.difficulty_flags = static_cast<std::uint8_t>(flags);
    loot.accessory.header.difficulty_flags = static_cast<std::uint8_t>(flags);
    for (auto& armor : loot.armor) {
      armor.header.difficulty_flags = static_cast<std::uint8_t>(flags);
    }
    VS::Menu::Loot::Live::BuildStagedInventory(VS::Items::lootListHead);
  }

  void CheckRow(const VS::Menu::Loot::LootRow& row, int index,
                bool fits) const {
    const std::array categories{
        static_cast<int>(VS::Items::ItemCategory::kWeapon),
        static_cast<int>(VS::Items::ItemCategory::kShield),
        static_cast<int>(VS::Items::ItemCategory::kArmor),
        static_cast<int>(VS::Items::ItemCategory::kArmor),
        static_cast<int>(VS::Items::ItemCategory::kArmor)};
    CHECK(row.category == categories[index]);
    CHECK(source.Check(row.item));
    CHECK(row.item.table ==
          inventory::TableForCategory(
              static_cast<items::ItemCategory>(row.category)));
    CHECK(row.slide_step == 0);
    CHECK(row.state == fits);
  }

  void Claim(int armor_count) {
    auto remaining = source.State();
    int claimed_armor = 0;
    for (int index = 0; index < 5; ++index) {
      const auto& row = rows[index];
      const bool fits =
          index < 2 || armor_count + claimed_armor <
                           Target().Policy().Capacity(InventoryTable::kArmor);
      CheckRow(row, index, fits);
      const auto target_before = Target().State();
      const auto source_before = source.State();
      const auto result =
          loot_menu::ClaimStagedItem(Target(), row.item, source);
      CHECK(result.has_value() == fits);
      CHECK(source.Check(row.item).has_value() == !fits);
      if (!fits) {
        CHECK(Target().State() == target_before);
        CHECK(source.State() == source_before);
      }
      if (index >= 2 && fits) ++claimed_armor;
      VS::Menu::Loot::Live::RefreshClaimableRows();
    }
    remaining.weapons.clear();
    remaining.shields.clear();
    remaining.blades.clear();
    remaining.grips.clear();
    remaining.gems.clear();
    std::erase_if(remaining.armor, [&](const auto& entry) {
      return entry.slot < claimed_armor;
    });
    CHECK(source.State() == remaining);
    CheckClaimedArmor(armor_count, claimed_armor);
  }

  void CheckClaimedArmor(int armor_count, int claimed_armor) const {
    for (int index = 0; index < claimed_armor; ++index) {
      const auto& expected = index < 2 ? stats.limbs[index].armor.armor
                                       : stats.accessory.accessory;
      const auto handle = InventoryHandle(Target(), InventoryTable::kArmor,
                                          armor_count + index);
      const auto* armor = Target().Armor(handle);
      if (armor == nullptr) FAIL("claimed armor is missing");
      CheckArmorDrop(*armor, expected);
      CHECK(armor->worn_limb == items::kNotWorn);
      CHECK_FALSE(InventoryValue(Target().Parent(handle)));
    }
  }

  void CheckWeaponParts() {
    const auto& model = Target();
    const auto root = InventoryHandle(model, InventoryTable::kWeapon);
    const auto* weapon = model.Weapon(root);
    if (weapon == nullptr) FAIL("claimed weapon is missing");
    const auto blade =
        InventoryHandle(model, InventoryTable::kBlade, weapon->blade);
    const auto grip =
        InventoryHandle(model, InventoryTable::kGrip, weapon->grip);
    const auto* blade_item = model.Blade(blade);
    const auto* grip_item = model.Grip(grip);
    if (!blade_item || !grip_item) FAIL("claimed weapon parts are missing");
    CHECK_FALSE(weapon->equipped);
    CHECK(weapon->name == stats.weapon.name);
    CheckBladeDrop(*blade_item, stats.weapon.blade);
    CheckGripDrop(*grip_item, stats.weapon.grip);
    CHECK(InventoryValue(model.Parent(blade)) == root);
    CHECK(InventoryValue(model.Parent(grip)) == root);
    CheckClaimedGems(*weapon, stats.weapon, root);
    CheckWeaponLoadout(root, blade, grip);
  }

  void CheckWeaponLoadout(ItemHandle root, ItemHandle blade,
                          ItemHandle grip) const {
    items::WeaponLoadout loaded;
    InventoryOk(items::LoadInventoryWeaponStats(loaded, root, Target()));
    CHECK(loaded.inventory_item == root);
    CHECK(loaded.blade.inventory_item == blade);
    CHECK(loaded.grip.inventory_item == grip);
    CHECK(loaded.blade.strength == stats.weapon.blade.strength);
  }

  void CheckShieldParts() {
    const auto& model = Target();
    const auto root = InventoryHandle(model, InventoryTable::kShield);
    const auto* shield = model.Shield(root);
    if (shield == nullptr) FAIL("claimed shield is missing");
    CHECK_FALSE(shield->equipped);
    CheckArmorDrop(shield->base, stats.shield.base);
    CheckClaimedGems(*shield, stats.shield, root);
    CHECK(VS::Items::Inventory::CountLiveItems(
              static_cast<int>(VS::Items::ItemCategory::kGem), &model) == 4);
    items::ShieldLoadout loaded;
    InventoryOk(items::LoadInventoryShieldStats(loaded, root, model));
    CHECK(loaded.inventory_item == root);
    CHECK(loaded.base.inventory_item == root);
    CHECK(loaded.base.intelligence == stats.shield.base.intelligence);
  }
};

// The production selection controller over this fixture's explicit owner.
// Prompt, row, sound and paging services remain the live implementations.
class PagingTerminalHost final : public loot_menu::LootTerminalHost {
 public:
  explicit PagingTerminalHost(loot_menu::LootTerminalWorkspace& workspace)
      : workspace_(workspace) {
    Read();
  }
  loot_menu::LootTerminalRuntime& Runtime() override { return runtime_; }
  loot_menu::LootTerminalWorkspace& Workspace() override { return workspace_; }
  void RequireBackups(bool) override {}
  const items::InventoryModel& AshleyInventory() override {
    return items::LiveInventory();
  }
  VS::Input::PadState Buttons() override {
    const auto buttons = VS::Input::LiveButtons();
    return {.pressed = buttons.pressed, .repeat = buttons.repeat, .sticks = {}};
  }
  bool RowsReady() override {
    return VS::Menu::Framework::AreLiveMenuRowsIdle() != 0;
  }
  bool InformationDone() override {
    return VS::Menu::textBoxes[7].flags.done != 0;
  }
  VS::Menu::Framework::MenuRow& Row(std::int32_t row) override {
    return VS::Menu::Framework::LiveMenuRow(row);
  }
  VS::Menu::Framework::MenuRow& SetItemsTitle(
      const VS::Menu::Framework::RowPlacement&) override {
    Unsupported();
  }
  VS::Menu::Framework::MenuRow& SetRow(const VS::Menu::Framework::RowPlacement&,
                                       loot_menu::LootTerminalText,
                                       std::int32_t) override {
    Unsupported();
  }
  void SetWeaponName(ItemHandle) override { Unsupported(); }
  void InitializeInformation(bool caution) override {
    if (caution) {
      VS::Menu::InitLiveInformationTextBox(
          VS::Menu::InformationHeader::kCaution);
    } else {
      VS::Menu::Framework::InitializeLiveInformationBox();
    }
  }
  bool SetInformation(loot_menu::LootTerminalText, std::string_view) override {
    Unsupported();
  }
  void DismissInformation() override {
    VS::Menu::Framework::DismissLiveInformationBox();
  }
  void FlyOutRight(std::int32_t row) override {
    VS::Menu::Framework::FlyOutLiveRowRight(row);
  }
  void PlaySound(loot_menu::LootTerminalSound sound) override {
    using Sound = loot_menu::LootTerminalSound;
    switch (sound) {
      case Sound::kOpen:
        VS::Menu::PlayOpenSound();
        break;
      case Sound::kSelect:
        VS::Menu::PlaySelectSound();
        break;
      case Sound::kLeave:
        VS::Menu::PlayLeaveSound();
        break;
      case Sound::kChange:
        VS::Menu::PlayChangeSound();
        break;
      case Sound::kInvalid:
        VS::Menu::PlayInvalidSound();
        break;
      case Sound::kClaim:
        VS::Audio::LivePlaySfxCentered(126, 13);
        break;
      case Sound::kDisassemble:
        VS::Audio::LivePlaySfxCentered(126, 25);
        break;
    }
  }
  std::uint8_t DrawPromptCursor(std::uint8_t step, std::int32_t row) override {
    return static_cast<std::uint8_t>(
        VS::Menu::Framework::DrawLiveMainMenuCursor(step, row));
  }
  std::uint8_t DrawLootCursor(std::uint8_t step, std::int32_t x,
                              std::int32_t y) override {
    return static_cast<std::uint8_t>(VS::Menu::Framework::DrawLiveCursor(
        step, static_cast<int>(VS::Menu::Framework::PackXy(x, y))));
  }
  void SetBackgroundFade(bool) override { Unsupported(); }
  void SetMenuCommand(bool) override { Unsupported(); }
  void HideInventoryPanels() override { Unsupported(); }
  void ClearMenu() override { Unsupported(); }
  void SetFieldRenderingEnabled(bool) override { Unsupported(); }
  void SetHudHidden(bool) override { Unsupported(); }
  void RenderAshley(VS::Menu::Framework::AshleyRenderMode) override {
    Unsupported();
  }
  std::int32_t LootInventory(bool) override { Unsupported(); }
  std::int32_t AnimationOffset(std::size_t) override { Unsupported(); }
  std::uint16_t Capacity(loot_menu::LootCategory category) override {
    const auto table = inventory::TableForCategory(category);
    if (!table) Unsupported();
    return items::LiveInventory().Policy().Capacity(*table);
  }
  std::int32_t CountItems(loot_menu::LootCategory category) override {
    return inventory::CountItems(category, items::LiveInventory());
  }
  void DrawCategoryIcons(std::uint8_t, std::uint8_t) override { Unsupported(); }
  void DrawStatusCommand(std::int32_t, std::uint8_t) override { Unsupported(); }
  void RefreshClaimableRows() override {
    Publish();
    loot_menu::Live::RefreshClaimableRows();
    Read();
  }
  void ShowDescription(std::size_t row) override {
    Publish();
    loot_menu::Live::ShowLootDescription(static_cast<int>(row));
  }
  bool ClaimItem(const loot_menu::LootRow& row) override {
    return loot_menu::ClaimStagedItem(items::LiveInventory(), row.item,
                                      workspace_.inventory)
        .has_value();
  }
  void RecordKey(std::uint16_t id) override {
    loot_menu::Live::RecordClaimedKey(id);
  }
  std::int32_t LeaveMenu(bool initialize) override {
    Publish();
    return loot_menu::Live::UpdateLeaveConfirmation(initialize ? 1 : 0);
  }
  std::int32_t OrganizeMenu(std::optional<std::size_t>) override {
    Unsupported();
  }
  std::int32_t InventoryTransition(
      std::optional<loot_menu::LootCategory>) override {
    Unsupported();
  }
  std::int32_t Disassemble(std::optional<std::size_t>) override {
    Unsupported();
  }
  std::int32_t Consolidate(std::optional<std::size_t>) override {
    Unsupported();
  }
  bool AdvanceBatch() override {
    Publish();
    const bool advanced = loot_menu::Live::AdvanceStagedInventory() != 0;
    Read();
    return advanced;
  }
  void PopulateBaseStats(std::int32_t) override { Unsupported(); }
  void RebuildInventory(loot_menu::LootCategory) override { Unsupported(); }
  void AcquireWorkspace() override { Unsupported(); }
  void ReleaseWorkspace() override { Unsupported(); }
  void ResetPaging() override { loot_menu::Live::ResetPaging(); }
  void BuildStagedInventory() override { Unsupported(); }
  bool HaveRoomLoot() override { return items::lootListHead != nullptr; }
  void ClearRoomLoot() override { items::ClearLiveRoomLootList(); }
  bool LoadItemText(bool) override { Unsupported(); }
  bool UnloadItemText() override { Unsupported(); }
  bool DismissScreenText() override { Unsupported(); }
  std::int32_t Selection(bool) override { Unsupported(); }
  void RenderCapacities(std::int32_t) override { Unsupported(); }
  void RenderLoot(std::int32_t) override { Unsupported(); }
  [[noreturn]] void Refuse(std::string_view reason) override {
    throw std::runtime_error(std::string(reason));
  }

  void Publish() const {
    loot_menu::lootListCount = runtime_.cursor.count;
    loot_menu::lootListOffset = runtime_.cursor.offset;
    loot_menu::selectedLoot = runtime_.cursor.selected;
    loot_menu::lootClaimed = runtime_.claimed;
    loot_menu::ScreenControls().controls_enabled = runtime_.controls_enabled;
    loot_menu::showLoot = runtime_.show_loot;
    loot_menu::lootLeftEdge = runtime_.loot_step;
    loot_menu::previewedLoot = runtime_.previewed;
  }

 private:
  [[noreturn]] static void Unsupported() {
    throw std::logic_error(
        "paging property called an unrelated terminal service");
  }
  void Read() {
    runtime_.cursor = {loot_menu::lootListCount, loot_menu::lootListOffset,
                       loot_menu::selectedLoot};
    runtime_.claimed = loot_menu::lootClaimed;
    runtime_.controls_enabled = loot_menu::ScreenControls().controls_enabled;
    runtime_.show_loot = loot_menu::showLoot;
    runtime_.loot_step = loot_menu::lootLeftEdge;
    runtime_.previewed = loot_menu::previewedLoot;
    runtime_.information_shown =
        static_cast<std::uint8_t>(VS::Input::LiveSettings().information);
  }
  loot_menu::LootTerminalWorkspace& workspace_;
  loot_menu::LootTerminalRuntime runtime_;
};

struct LootPagingMenuFixture : EquipmentStagingFixture {
  VS::Content::DataStore::ScopedOverride catalog;
  VS::Render::ScopedLiveVariableFont font{test_items::StockFonts().advances};
  VS::Input::Settings saved_settings = VS::Input::LiveSettings();
  decltype(VS::Input::LiveControllerState().buttons.pressed) saved_buttons =
      VS::Input::LiveControllerState().buttons.pressed;
  decltype(VS::Input::LiveControllerState().buttons.repeat) saved_repeat =
      VS::Input::LiveControllerState().buttons.repeat;
  std::span<VS::Menu::Framework::MenuRow> saved_menu_rows =
      VS::Menu::Framework::SessionWorkspace().rows;
  decltype(VS::Battle::stringContext) saved_string_context =
      VS::Battle::stringContext;
  VS::Menu::TextBoxState saved_box = VS::Menu::textBoxes[7];
  VS::Render::FrameScratch saved_frame = VS::Render::FrameScratchpad();
  void* saved_buffer = VS::Render::legacyPrimitiveBuffers[0];
  void* saved_ordering = VS::Render::legacyOrderingTables[0];
  int saved_framebuffer = VS::Render::frameBuf;
  int saved_sound_group = VS::Audio::nextSfxChannelGroup7E;
  decltype(VS::Menu::Loot::lootClaimed) saved_claimed =
      VS::Menu::Loot::lootClaimed;
  decltype(VS::Menu::Loot::ScreenControls().controls_enabled) saved_controls =
      VS::Menu::Loot::ScreenControls().controls_enabled;
  decltype(VS::Menu::Loot::showLoot) saved_show = VS::Menu::Loot::showLoot;
  decltype(VS::Menu::Loot::previewedLoot) saved_preview =
      VS::Menu::Loot::previewedLoot;
  decltype(VS::Menu::Loot::lootLeftEdge) saved_edge =
      VS::Menu::Loot::lootLeftEdge;
  std::array<VS::Menu::Framework::MenuRow, 40> menu_rows{};
  std::vector<std::uint32_t> storage =
      std::vector<std::uint32_t>(0x20000 / 4 + 2);
  std::array<std::uint32_t, 32> ordering{};
  std::array<std::uint32_t, 0x180> sfx_offsets{};
  std::array<std::uint16_t, 0x180> sfx_selectors{};
  loot_menu::LootSelectionState selection;
  VS::Audio::Playback::ScopedLiveEffectTables sfx_tables{
      {.program_offsets = sfx_offsets,
       .bank_selectors = sfx_selectors,
       .program_data = {}}};

  LootPagingMenuFixture() {
    const auto opened = VS::Content::DataStore::OpenShared(R"(Native\data)");
    if (!opened) FAIL(opened.error());
    const auto* store = VS::Content::DataStore::Get();
    if (!store || !store->Items()) FAIL("missing paging item catalog");
    const auto create = [store] {
      return InventoryValue(items::InventoryModel::Create(
          store->ItemsShared(), items::kCarriedPolicy));
    };
    items::ReplaceLiveInventory(create());
    source = create();
    VS::Menu::Inventory::ResetInventoryTerminalSession();
    VS::Menu::Framework::EndProgramState(
        VS::Menu::Framework::MenuProgram::kMenuB);
    VS::Menu::Framework::SessionWorkspace().rows = menu_rows;
    VS::Menu::textBoxes[7] = {};
    VS::Menu::InitLiveInformationTextBox(
        VS::Menu::InformationHeader::kInformation);
    sfx_offsets.fill(UINT32_MAX);
    VS::Input::LiveSettings().information = 0;
    VS::Menu::Loot::lootClaimed = 0;
    VS::Menu::Loot::lootLeftEdge = 0;
    VS::Render::frameBuf = 0;
    VS::Render::legacyPrimitiveBuffers[0] = storage.data() + 1;
    VS::Render::legacyOrderingTables[0] = ordering.data();
    VS::Render::packetScratch.primitive_cursor = storage.data() + 1;
    VS::Render::packetScratch.overlay_ordering_table = ordering.data() + 2;
    VS::Render::packetScratch.ordering_table = ordering.data() + 18;
    ClearOTagR(ordering.data(), static_cast<int>(ordering.size()));
    PagingTerminalHost host(workspace);
    static_cast<void>(loot_menu::UpdateLootSelection(selection, host, true));
    host.Publish();
  }

  ~LootPagingMenuFixture() {
    VS::Menu::Framework::EndProgramState(
        VS::Menu::Framework::MenuProgram::kMenuB);
    VS::Menu::Inventory::ResetInventoryTerminalSession();
    VS::Input::LiveSettings() = saved_settings;
    VS::Input::LiveControllerState().buttons.pressed = saved_buttons;
    VS::Input::LiveControllerState().buttons.repeat = saved_repeat;
    VS::Menu::Framework::SessionWorkspace().rows = saved_menu_rows;
    VS::Battle::stringContext = saved_string_context;
    VS::Menu::textBoxes[7] = saved_box;
    VS::Render::FrameScratchpad() = saved_frame;
    VS::Render::legacyPrimitiveBuffers[0] = saved_buffer;
    VS::Render::legacyOrderingTables[0] = saved_ordering;
    VS::Render::frameBuf = saved_framebuffer;
    VS::Audio::nextSfxChannelGroup7E = saved_sound_group;
    VS::Menu::Loot::lootClaimed = saved_claimed;
    VS::Menu::Loot::ScreenControls().controls_enabled = saved_controls;
    VS::Menu::Loot::showLoot = saved_show;
    VS::Menu::Loot::previewedLoot = saved_preview;
    VS::Menu::Loot::lootLeftEdge = saved_edge;
  }

  int Tick(int buttons = 0) {
    VS::Input::LiveControllerState().buttons.pressed =
        static_cast<std::uint16_t>(buttons);
    VS::Input::LiveControllerState().buttons.repeat =
        static_cast<std::uint16_t>(buttons);
    PagingTerminalHost host(workspace);
    const auto result = loot_menu::UpdateLootSelection(selection, host);
    host.Publish();
    return result;
  }

  void Step(int buttons = 0) { CHECK(Tick(buttons) == 0); }

  static void CheckClaims(int claimed, int bag_count) {
    CHECK(std::cmp_equal(VS::Menu::Loot::lootClaimed, claimed));
    CHECK(VS::Items::Inventory::CountLiveItems(
              static_cast<int>(VS::Items::ItemCategory::kArmor), nullptr) ==
          bag_count);
  }

  static void CheckNextArmorPage() {
    CHECK(VS::Menu::Loot::lootListCount == 8);
    CHECK(VS::Menu::Loot::selectedLoot == 0);
    CHECK(VS::Menu::Loot::lootListOffset == 0);
    CHECK(VS::Menu::Loot::ScreenControls().controls_enabled == 0);
    CHECK(VS::Menu::Loot::showLoot == 1);
  }

  void OpenLeaveConfirmation() {
    Step(VS::Input::Cross);
    Step();
    Step();
    REQUIRE(VS::Menu::LiveInformationHelp() != nullptr);
    SettleRows();
    Step();
  }

  void SettleRows() {
    using VS::Menu::Framework::RowState;
    for (auto& row : menu_rows) {
      if (row.state > RowState::kIdle) row.state = RowState::kIdle;
    }
  }
};

struct EquipmentLootFixture : LootInventoryFixture {
  bool shield;
  unsigned gem_mask;
  int attached;
  EquipmentCapacity occupied;
  ItemHandle source_item;

  EquipmentLootFixture(bool is_shield, unsigned sockets,
                       EquipmentCapacity counts)
      : shield(is_shield),
        gem_mask(sockets),
        attached(std::popcount(sockets)),
        occupied(counts) {
    items::ReplaceLiveInventory(test_items::EmptyInventory());
    source = test_items::EmptyInventory();
    PrepareSource();
    FillTarget(Target(), shield, occupied);
  }

  void PrepareSource() {
    const auto loot = EquipmentBundle(gem_mask);
    source_item =
        InventoryValue(shield ? loot_menu::StageShield(loot.shield, source)
                              : loot_menu::StageWeapon(loot.weapon, source));
    InventoryOk(source.SetEquipped(source_item, true));
  }

  static void FillTarget(items::InventoryModel& target, bool shield,
                         EquipmentCapacity occupied) {
    items::InventoryState state;
    for (int index = 0; index < occupied.parents; ++index) {
      const auto slot = static_cast<std::uint16_t>(index);
      if (shield) {
        state.shields.push_back(
            {slot, {.base = test_items::InventoryArmor(127)}});
      } else {
        state.weapons.push_back({slot, {.blade = slot, .grip = slot}});
      }
    }
    for (int index = 0; index < occupied.blades; ++index) {
      state.blades.push_back(
          {static_cast<std::uint16_t>(index), test_items::InventoryBlade(14)});
    }
    for (int index = 0; index < occupied.grips; ++index) {
      state.grips.push_back(
          {static_cast<std::uint16_t>(index), test_items::InventoryGrip(96)});
    }
    for (int index = 0; index < occupied.gems; ++index) {
      state.gems.push_back(
          {static_cast<std::uint16_t>(index), test_items::InventoryGem(300)});
    }
    target = InventoryValue(items::InventoryModel::FromState(
        target.SharedCatalog(), target.Policy(), std::move(state)));
  }

  items::GemSockets ExpectedGems(items::InventoryState& expected,
                                 const items::GemSockets& sockets) const {
    items::GemSockets placed{};
    for (std::size_t socket = 0; socket < sockets.size(); ++socket) {
      if (!sockets[socket]) continue;
      const auto gem =
          InventoryHandle(source, InventoryTable::kGem, *sockets[socket]);
      const auto* item = source.Gem(gem);
      if (item == nullptr) FAIL("source gem missing");
      const auto slot = static_cast<std::uint16_t>(expected.gems.size());
      expected.gems.push_back({slot, *item});
      placed[socket] = slot;
    }
    return placed;
  }

  items::InventoryState ExpectedInventory(
      const items::InventoryState& before) const {
    auto expected = before;
    const auto slot = static_cast<std::uint16_t>(occupied.parents);
    if (shield) {
      const auto* original = source.Shield(source_item);
      if (original == nullptr) FAIL("source shield missing");
      auto item = *original;
      item.equipped = false;
      item.gems = ExpectedGems(expected, original->gems);
      expected.shields.push_back({slot, std::move(item)});
    } else {
      const auto* original = source.Weapon(source_item);
      if (original == nullptr) FAIL("source weapon missing");
      const auto blade =
          InventoryHandle(source, InventoryTable::kBlade, original->blade);
      const auto grip =
          InventoryHandle(source, InventoryTable::kGrip, original->grip);
      const auto* blade_item = source.Blade(blade);
      const auto* grip_item = source.Grip(grip);
      if (!blade_item || !grip_item) FAIL("source weapon parts missing");
      auto item = *original;
      item.equipped = false;
      item.blade = static_cast<std::uint16_t>(occupied.blades);
      item.grip = static_cast<std::uint16_t>(occupied.grips);
      item.gems = ExpectedGems(expected, original->gems);
      expected.blades.push_back({item.blade, *blade_item});
      expected.grips.push_back({item.grip, *grip_item});
      expected.weapons.push_back({slot, std::move(item)});
    }
    return expected;
  }

  static void CheckInventory(const items::InventoryModel& actual,
                             const items::InventoryState& expected) {
    CHECK(actual.State() == expected);
  }

  void CheckTransfer(bool transfer) {
    const auto before = Target().State();
    const auto source_before = source.State();
    const auto held = HeldHandles(Target());
    const auto original_handles = HeldHandles(source);
    const auto& policy = Target().Policy();
    const bool fits =
        occupied.parents < policy.Capacity(source_item.table) &&
        occupied.gems + attached <= policy.Capacity(InventoryTable::kGem) &&
        (shield || (occupied.blades < policy.Capacity(InventoryTable::kBlade) &&
                    occupied.grips < policy.Capacity(InventoryTable::kGrip)));
    const auto expected = fits ? ExpectedInventory(before) : before;
    CHECK(loot_menu::CanClaimStagedItem(Target(), source_item, source)
              .has_value() == fits);
    CheckInventory(Target(), before);
    CheckInventory(source, source_before);
    const auto result =
        transfer ? loot_menu::ClaimStagedItem(Target(), source_item, source)
                 : inventory::CopyLiveItem(Target(), source_item, source);
    CHECK(result.has_value() == fits);
    CheckInventory(Target(), expected);
    CheckInventory(source,
                   fits && transfer ? items::InventoryState{} : source_before);
    CheckHeldHandles(Target(), held);
    CHECK(std::ranges::all_of(original_handles, [&](ItemHandle handle) {
      return source.Check(handle).has_value() == (!fits || !transfer);
    }));
    if (result) CheckAssembly(Target(), *result);
  }

  static void CheckAssembly(const items::InventoryModel& model,
                            ItemHandle root) {
    CHECK(model.Check(root));
    const items::GemSockets* sockets = nullptr;
    if (const auto* weapon = model.Weapon(root)) {
      CHECK_FALSE(weapon->equipped);
      const auto blade =
          InventoryHandle(model, InventoryTable::kBlade, weapon->blade);
      const auto grip =
          InventoryHandle(model, InventoryTable::kGrip, weapon->grip);
      CHECK(InventoryValue(model.Parent(blade)) == root);
      CHECK(InventoryValue(model.Parent(grip)) == root);
      sockets = &weapon->gems;
    } else if (const auto* shield = model.Shield(root)) {
      CHECK_FALSE(shield->equipped);
      sockets = &shield->gems;
    }
    if (sockets == nullptr) FAIL("copied root is not equipment");
    for (const auto& socket : *sockets) {
      if (!socket) continue;
      const auto gem = InventoryHandle(model, InventoryTable::kGem, *socket);
      CHECK(InventoryValue(model.Parent(gem)) == root);
    }
  }
};

struct LootPresentationFixture : EnemyLootFixture {
  std::uint8_t saved_intro = VS::State::LiveScriptFlag(0xAB);
  std::uint32_t saved_control = VS::Field::controlMode;
  std::uint32_t saved_flow = VS::Battle::actionFlowMode;
  VS::Actors::ActorRecord* saved_player = VS::Actors::actorRecords[0];
  VS::Items::LootListNode* saved_menu_list =
      VS::Menu::Framework::SessionLootLists();
  VS::Items::BattleLoot* saved_menu_entry =
      VS::Menu::Framework::SessionLootEntry();
  VS::Actors::ActorRecord locked_player_pose{};

  LootPresentationFixture() {
    // A locked pose keeps this presentation-gate test independent of model I/O.
    locked_player_pose.animation_id = 0x63;
    VS::Actors::actorRecords[0] = &locked_player_pose;
    VS::Menu::Framework::SetSessionLootLists(nullptr);
    VS::Menu::Framework::SetSessionLootEntry(nullptr);
    VS::Field::controlMode = 1;
    VS::Battle::actionFlowMode = 11;
  }

  ~LootPresentationFixture() {
    VS::State::SetLiveScriptFlag(0xAB, saved_intro);
    VS::Field::controlMode = saved_control;
    VS::Battle::actionFlowMode = saved_flow;
    VS::Actors::actorRecords[0] = saved_player;
    VS::Menu::Framework::SetSessionLootLists(saved_menu_list);
    VS::Menu::Framework::SetSessionLootEntry(saved_menu_entry);
  }
};

struct AbilityUnlockFixture : AbilityFixture {
  VS::State::ArtsStatus saved_progress = VS::State::artsStatus;
  VS::test_support::LearningRoot learning;

  AbilityUnlockFixture() {
    VS::State::artsStatus = {};
    std::fill_n(VS::State::artsStatus.arts_learned, 12, 4);
    for (auto& ability : learning.definitions.battle_abilities) {
      ability.required_ability_points =
          kAbilityThresholds.at(ability.choice_order - 1);
    }
    for (auto& art : learning.definitions.break_arts) {
      art.required_weapon_kills =
          kBreakArtThresholds.at(art.weapon_category).at(art.tier - 1);
    }
    learning.Publish();
  }

  ~AbilityUnlockFixture() { VS::State::artsStatus = saved_progress; }
};

struct ChainCreditFixture : AbilityUnlockFixture {
  std::uint8_t saved_story = VS::State::LiveScriptFlag(0x82);
  std::uint32_t saved_flow = VS::Battle::actionFlowMode;
  std::uint32_t saved_control = VS::Field::controlMode;
  int saved_reward = VS::Battle::recoveryRewardMode;

  ChainCreditFixture() {
    VS::State::SetLiveScriptFlag(0x82, 10);
    action.ability_input_succeeded = 1;
    action.chain_ability_slot = 1;
    stats[1].current_hp = 0;
    records[0].animation_id = 0x63;
  }

  ~ChainCreditFixture() {
    VS::State::SetLiveScriptFlag(0x82, saved_story);
    VS::Battle::actionFlowMode = saved_flow;
    VS::Field::controlMode = saved_control;
    VS::Battle::recoveryRewardMode = saved_reward;
  }

  void CheckTerminated() const {
    CHECK(VS::Battle::actionFlowMode == 9);
    CHECK(action.queue_index == 0);
    CHECK(action.chain_step == 0);
  }
};

enum class KillGate {
  kPreview,
  kPositionSource,
  kEnemySource,
  kPositionTarget,
  kDummy,
  kSpell,
  kItem,
  kNonlethal,
  kAshleyTarget,
  kAlreadyCounted,
  kStory,
  kFourArts,
  kPendingThreshold
};

struct BreakArtKillFixture : AbilityUnlockFixture {
  std::uint8_t saved_story = VS::State::LiveScriptFlag(0x82);
  VS::Battle::HitResult source{};
  VS::Battle::HitResult target{};
  unsigned counter;
  int action_id = 184;
  int apply = 1;

  BreakArtKillFixture(unsigned category, unsigned tier)
      : counter(category % 10) {
    actors[0].equipped_weapon_category = static_cast<std::uint8_t>(category);
    VS::State::SetLiveScriptFlag(0x82, 10);
    VS::State::artsStatus.arts_learned[counter] =
        static_cast<std::uint8_t>(tier);
    VS::State::artsStatus.kills.weapon_category_kills[counter] =
        static_cast<std::uint16_t>(kBreakArtThresholds[counter][tier] - 1);
    VS::Battle::InitializeLiveActionHit(&source);
    VS::Battle::InitializeLiveActionHit(&target);
    target.target.target_actor = 1;
    target.target.hp = stats[1].current_hp;
    // Mark success without changing the pending damage used by the kill gate.
    constexpr std::array<std::pair<std::size_t, int>, 5> kKinds{{
        {1, kActionTypeBaseAttack},
        {22, kActionTypeAbility},
        {99, kActionTypeSpell},
        {160, kActionTypeItem},
        {184, kActionTypeBreakArt},
    }};
    for (const auto& [id, kind] : kKinds) {
      auto& rule = learning.actions.actions.at(id);
      rule.kind = static_cast<std::uint8_t>(kind);
      rule.hits = {VS::Content::ActionHit{
          .effect = VS::Content::HitEffect::kMarkSuccess0}};
    }
    learning.Publish();
  }

  ~BreakArtKillFixture() { VS::State::SetLiveScriptFlag(0x82, saved_story); }

  void Reject(KillGate gate) {
    switch (gate) {
      case KillGate::kPreview:
        apply = 0;
        break;
      case KillGate::kPositionSource:
        source.targets_position = 1;
        break;
      case KillGate::kEnemySource:
        source.target.target_actor = 1;
        break;
      case KillGate::kPositionTarget:
        target.targets_position = 1;
        break;
      case KillGate::kDummy:
        stats[1].actor_id = 0x80;
        break;
      case KillGate::kSpell:
        action_id = 99;
        break;
      case KillGate::kItem:
        action_id = 160;
        break;
      case KillGate::kNonlethal:
        --target.target.hp;
        break;
      case KillGate::kAshleyTarget:
        target.target.target_actor = 0;
        break;
      case KillGate::kAlreadyCounted:
        actors[1].kill_counted = 1;
        break;
      case KillGate::kStory:
        VS::State::SetLiveScriptFlag(0x82, 9);
        break;
      case KillGate::kFourArts:
        VS::State::artsStatus.arts_learned[counter] = 4;
        break;
      case KillGate::kPendingThreshold:
        ++VS::State::artsStatus.kills.weapon_category_kills[counter];
        break;
    }
  }

  void Resolve() {
    VS::Battle::ResolutionContext resolution{};
    VS::Battle::ApplyLiveActionHitEffect(VS::Battle::LiveActionRule(action_id),
                                         &source, &target, apply, 0,
                                         resolution);
  }
};

void CheckAbilityProgress(const VS::State::ArtsStatus& before) {
  CHECK(std::to_array(VS::State::artsStatus.arts_learned) ==
        std::to_array(before.arts_learned));
  CHECK(std::to_array(VS::State::artsStatus.kills.weapon_category_kills) ==
        std::to_array(before.kills.weapon_category_kills));
  CHECK(VS::State::artsStatus.kills.battle_abilities_unlocked ==
        before.kills.battle_abilities_unlocked);
  CHECK(VS::State::artsStatus.kills.total_kills == before.kills.total_kills);
}
}  // namespace

TEST_CASE(
    "Combat sandbox applies matching target HP and MP effects with clamping",
    "[combat][sandbox]") {
  VS::test_support::BattleCatalogRoot catalogs;
  catalogs.actions = VS::test_support::SyntheticActions().definitions;
  catalogs.Publish();
  REQUIRE(Tests_CombatTargetResults() == 1);
}

TEST_CASE("Every matching limb result contributes once to its actor",
          "[combat][sandbox][multi-limb]") {
  const int limb_count = GENERATE(0, 1, 2, 6);
  const unsigned queue_index = GENERATE(0U, 5U, 7U);
  const bool filtered_entries = GENERATE(false, true);
  CAPTURE(limb_count, queue_index, filtered_entries);
  AbilityFixture fixture;
  fixture.PrepareLimbResults(limb_count, queue_index, filtered_entries);
  auto& target = fixture.stats[1];
  VS::Battle::ApplyLiveActionTargetEffects(1, nullptr);

  const int total = limb_count * (limb_count + 1) / 2;
  CHECK(target.current_hp == 63 - total);
  CHECK(target.current_mp == 40 - total);
  for (std::size_t limb = 0; limb < std::size(target.limbs); ++limb) {
    const int damage = limb < static_cast<std::size_t>(limb_count)
                           ? static_cast<int>(limb) + 1
                           : 0;
    CHECK(target.limbs[limb].hp == 20 - damage);
  }
  CHECK(fixture.stats[0].current_hp == 600);
  CHECK(fixture.stats[0].current_mp == 120);
}

TEST_CASE("Indestructible gimmick hit applies without an actor record",
          "[combat][sandbox][gimmick]") {
  AbilityFixture fixture;
  fixture.PublishTargetRules();
  auto& hit = fixture.Request().targets[0];
  hit.target.impact_kind = 4;
  fixture.actors[1].room_spawn_index = 0x80;
  auto& target = fixture.stats[1];
  target.actor_id = 0x80;
  target.cancels_hit_results = 1;
  target.current_hp = target.max_hp = 1;
  // Field_CreateGimmickInstance registers VS::Field::gimmickInstances only.
  VS::Actors::actorRecords[1] = nullptr;

  VS::Battle::ApplyLiveActionTargetEffects(1, nullptr);

  CHECK(target.current_hp == 1);
  CHECK(VS::Battle::floatingLabelCount == 0);
}

TEST_CASE("Blocked hit still plays the defense reaction on a real actor",
          "[combat][sandbox][gimmick]") {
  AbilityFixture fixture;
  fixture.PublishTargetRules();
  fixture.Request().targets[0].target.impact_kind = 4;
  auto& instance = fixture.records[1].instance;
  instance.movement_mode = 1;
  instance.jump_countdown = 5;

  VS::Battle::ApplyLiveActionTargetEffects(1, nullptr);

  CHECK(static_cast<int>(instance.movement_mode) == 0);
  CHECK(static_cast<int>(instance.jump_countdown) == 0);
}

TEST_CASE("Native action category layers suppress blocked area hit reactions",
          "[combat][sandbox][gimmick][native-action-targeting]") {
  AbilityFixture fixture;
  fixture.PublishTargetRules();
  fixture.catalogs.Write(
      "catalog-layers.json",
      R"({"schema":"vs.catalog-layers","schema_version":1,"layers":["mods/area"]})");
  fixture.catalogs.Write(
      "mods/area/catalogs/battle/actions.csv",
      "id,category\n" +
          VS::test_support::SyntheticActions().definitions.actions[1].id + "," +
          VS::Content::ActionCategoryIdentity(2) + "\n");
  fixture.catalogs.Open();
  fixture.Request().targets[0].target.impact_kind = 4;
  auto& instance = fixture.records[1].instance;
  instance.movement_mode = 1;
  instance.jump_countdown = 5;

  VS::Battle::ApplyLiveActionTargetEffects(1, nullptr);

  CHECK(static_cast<int>(instance.movement_mode) == 1);
  CHECK(static_cast<int>(instance.jump_countdown) == 5);
}

TEST_CASE("Stat item effects bind plugin-local renderers, not EFFPURGE",
          "[combat][items][effects][item-plugin]") {
  const auto names = VS::Extract::EffectEntryPointBehaviors();
  for (std::size_t slot = 0; slot < names.size(); ++slot) {
    const std::string_view name = names[slot];
    CAPTURE(slot, name);
    CHECK((name.empty() || (name.starts_with("PLG") &&
                            VS::Effects::FindBehavior(name).has_value())));
  }
}

TEST_CASE("Ability rewards use all original cumulative thresholds",
          "[combat][abilities][acquisition]") {
  AbilityUnlockFixture fixture;
  const int unlocked = GENERATE(Catch::Generators::range(0, 22));
  const int delta = GENERATE(-1, 0, 1);
  auto& progress = VS::State::artsStatus;
  progress.kills.battle_abilities_unlocked =
      static_cast<std::uint16_t>(unlocked);
  progress.kills.total_kills =
      static_cast<std::uint16_t>(kAbilityThresholds[unlocked] + delta);
  const auto before = progress;
  CHECK(VS::Battle::LivePendingBattleAbilityUnlocks() == (delta >= 0 ? 1 : 0));
  CheckAbilityProgress(before);
}

TEST_CASE("Successful lethal chain timing retains ability credit",
          "[combat][abilities][acquisition][chain-credit]") {
  ChainCreditFixture fixture;
  const int unlocked = GENERATE(Catch::Generators::range(0, 22));
  auto& progress = VS::State::artsStatus;
  progress.kills.battle_abilities_unlocked =
      static_cast<std::uint16_t>(unlocked);
  progress.kills.total_kills = kAbilityThresholds[unlocked] - 1;
  auto expected = progress;
  ++expected.kills.total_kills;
  VS::Battle::LiveAdvanceBattleAbilitySequence();
  CheckAbilityProgress(expected);
  fixture.CheckTerminated();
}

TEST_CASE("Lethal chain credit preserves failure story and capacity gates",
          "[combat][abilities][acquisition][chain-credit]") {
  ChainCreditFixture fixture;
  const int gate = GENERATE(0, 1, 2, 3);
  if (gate == 0) fixture.action.ability_input_succeeded = 0;
  if (gate == 1) VS::State::SetLiveScriptFlag(0x82, 9);
  if (gate == 2) {
    VS::State::artsStatus.kills.total_kills = UINT16_MAX;
  }
  if (gate == 3) {
    VS::State::artsStatus.kills.battle_abilities_unlocked = 22;
  }
  const auto before = VS::State::artsStatus;
  VS::Battle::LiveAdvanceBattleAbilitySequence();
  CheckAbilityProgress(before);
  fixture.CheckTerminated();
}

TEST_CASE("Pending ability rewards do not discard later chain credit",
          "[combat][abilities][acquisition][chain-credit]") {
  ChainCreditFixture fixture;
  const int unlocked = GENERATE(Catch::Generators::range(0, 22));
  const int extra = GENERATE(0, 1, 500);
  auto& progress = VS::State::artsStatus;
  progress.kills.battle_abilities_unlocked =
      static_cast<std::uint16_t>(unlocked);
  progress.kills.total_kills =
      static_cast<std::uint16_t>(kAbilityThresholds[unlocked] + extra);
  auto expected = progress;
  ++expected.kills.total_kills;
  VS::Battle::LiveAdvanceBattleAbilitySequence();
  CheckAbilityProgress(expected);
  fixture.CheckTerminated();
}

TEST_CASE("Pending chain credit alone does not trigger ability learning",
          "[combat][abilities][acquisition][chain-credit]") {
  ChainCreditFixture fixture;
  VS::Battle::recoveryRewardMode = GENERATE(0, 1);
  VS::State::artsStatus.kills.total_kills = kAbilityThresholds[0];
  const auto before = VS::State::artsStatus;
  REQUIRE(VS::Battle::LivePendingBattleAbilityUnlocks() == 1);
  VS::Battle::LiveBeginPendingAbilityReward();
  CHECK(VS::Battle::actionFlowMode == 0);
  CheckAbilityProgress(before);
}

TEST_CASE("Pending Break Arts take priority over ability rewards",
          "[combat][abilities][acquisition]") {
  AbilityUnlockFixture fixture;
  const int category = GENERATE(Catch::Generators::range(0, 10));
  const int tier = GENERATE(Catch::Generators::range(0, 4));
  const int category_offset = GENERATE(0, 10);
  const int delta = GENERATE(-1, 0);
  const int unlocked = GENERATE(0, 21, 22);
  fixture.actors[0].equipped_weapon_category =
      static_cast<std::uint8_t>(category + category_offset);
  auto& progress = VS::State::artsStatus;
  progress.arts_learned[category] = static_cast<std::uint8_t>(tier);
  progress.kills.weapon_category_kills[category] =
      static_cast<std::uint16_t>(kBreakArtThresholds[category][tier] + delta);
  progress.kills.total_kills = 65535;
  progress.kills.battle_abilities_unlocked =
      static_cast<std::uint16_t>(unlocked);
  const auto before = progress;
  CHECK(VS::Battle::LivePendingBattleAbilityUnlocks() ==
        (delta == 0 ? 0x10000 : (unlocked < 22 ? 1 : 0)));
  CheckAbilityProgress(before);
}

TEST_CASE("Ability reward cap prevents further pending unlocks",
          "[combat][abilities][acquisition]") {
  AbilityUnlockFixture fixture;
  auto& progress = VS::State::artsStatus;
  progress.kills.battle_abilities_unlocked =
      static_cast<std::uint16_t>(GENERATE(22, 23, 65535));
  progress.kills.total_kills = 65535;
  const auto before = progress;
  CHECK(VS::Battle::LivePendingBattleAbilityUnlocks() == 0);
  CheckAbilityProgress(before);
}

TEST_CASE("Ineligible ability reward menus leave progression unchanged",
          "[combat][abilities][acquisition]") {
  AbilityUnlockFixture fixture;
  const int unlocked = GENERATE(Catch::Generators::range(0, 23));
  auto& progress = VS::State::artsStatus;
  progress.kills.battle_abilities_unlocked =
      static_cast<std::uint16_t>(unlocked);
  progress.kills.total_kills = static_cast<std::uint16_t>(
      unlocked == 22 ? 65535 : kAbilityThresholds[unlocked] - 1);
  const auto before = progress;
  using menu_unlock_tests::UnlockNotifications;
  const UnlockNotifications unlock(false, true);
  REQUIRE(UnlockNotifications::Advance() == UnlockNotifications::kCheckAbility);
  CHECK(UnlockNotifications::Advance() == UnlockNotifications::kDismiss);
  CheckAbilityProgress(before);
}

TEST_CASE("Qualifying lethal actions count once at every Break Art threshold",
          "[combat][break-arts][acquisition]") {
  const unsigned category = GENERATE(Catch::Generators::range(1u, 11u));
  const unsigned tier = GENERATE(Catch::Generators::range(0u, 4u));
  const int action_id = GENERATE(1, 22, 184);
  BreakArtKillFixture fixture(category, tier);
  fixture.action_id = action_id;
  auto expected = VS::State::artsStatus;
  ++expected.kills.weapon_category_kills[fixture.counter];
  fixture.Resolve();
  CHECK(fixture.actors[1].kill_counted == 1);
  CheckAbilityProgress(expected);
  fixture.Resolve();
  CheckAbilityProgress(expected);
}

TEST_CASE(
    "Live weapon learning refuses overflowing catalog credit without partial "
    "progress",
    "[combat][break-arts][learning-catalog]") {
  BreakArtKillFixture fixture(1, 0);
  fixture.learning.Write(
      "catalog-layers.json",
      R"({"schema":"vs.catalog-layers","schema_version":1,"layers":["mod"]})");
  fixture.learning.Write(
      "mod/catalogs/battle/break-art-learning.csv",
      "id,required_weapon_kills\nlearning.whistle-sting,70000\n");
  fixture.learning.Open();
  VS::State::artsStatus.kills.weapon_category_kills[1] = UINT16_MAX;
  const auto before = VS::State::artsStatus;
  fixture.Resolve();
  CHECK(fixture.actors[1].kill_counted == 0);
  CheckAbilityProgress(before);
  fixture.Resolve();
  CHECK(fixture.actors[1].kill_counted == 0);
  CheckAbilityProgress(before);
}

TEST_CASE("Break Art kill points preserve original qualification and cap gates",
          "[combat][break-arts][acquisition]") {
  const unsigned category = GENERATE(Catch::Generators::range(1u, 11u));
  const auto gate = GENERATE(
      KillGate::kPreview, KillGate::kPositionSource, KillGate::kEnemySource,
      KillGate::kPositionTarget, KillGate::kDummy, KillGate::kSpell,
      KillGate::kItem, KillGate::kNonlethal, KillGate::kAshleyTarget,
      KillGate::kAlreadyCounted, KillGate::kStory, KillGate::kFourArts,
      KillGate::kPendingThreshold);
  BreakArtKillFixture fixture(category, 0);
  fixture.Reject(gate);
  const auto before = VS::State::artsStatus;
  fixture.Resolve();
  CheckAbilityProgress(before);
  const bool counted =
      gate == KillGate::kAlreadyCounted || gate == KillGate::kStory ||
      gate == KillGate::kFourArts || gate == KillGate::kPendingThreshold;
  CHECK(fixture.actors[1].kill_counted == counted);
  CHECK(fixture.actors[0].kill_counted == 0);
}

TEST_CASE("All battle abilities charge original Risk with chain growth and cap",
          "[combat][abilities][cost]") {
  AbilityFixture fixture;
  // BATTLE.PRG _getActionCost, 146C.c:13075.
  const int step = GENERATE(0, 9, 10, 31);
  const int risk = GENERATE(0, 97, 100);
  for (const auto& [id, base_cost] : kAbilityCosts) {
    CAPTURE(id, step, risk);
    fixture.action.chain_step = step;
    fixture.stats[0].risk = risk;
    const int cost =
        base_cost + (id < 40 && step >= 10 ? (step * step) / 10 : 0);
    const auto expected = static_cast<std::uint32_t>(
        (1 << 24) + (kActionTypeAbility << 16) + cost);
    CHECK(VS::Battle::LiveActionCostAndAvailability(id, &fixture.stats[0], 0) ==
          expected);
    CHECK(fixture.stats[0].risk == risk);
    CHECK(VS::Battle::LiveActionCostAndAvailability(id, &fixture.stats[0], 1) ==
          expected);
    CHECK(fixture.stats[0].risk == std::min(100, risk + cost));
    CHECK(fixture.stats[0].current_hp == 600);
    CHECK(fixture.stats[0].current_mp == 120);
  }
}

TEST_CASE("All forty Break Arts require surviving their original HP cost",
          "[combat][break-arts][cost]") {
  AbilityFixture fixture;
  const int action_id = GENERATE(Catch::Generators::range(184, 224));
  const int boundary = GENERATE(0, 1, 2, 3, 4);
  constexpr std::array<int, 4> kCosts{25, 40, 55, 75};
  const int cost = kCosts[(action_id - 184) % 4];
  const std::array<int, 5> health{0, cost - 1, cost, cost + 1, 999};
  const int hp = health[boundary];
  const bool affordable = hp > cost;
  fixture.SetRule(action_id, {kActionTypeBreakArt, cost});
  auto& actor = fixture.stats[0];
  actor.current_hp = static_cast<decltype(actor.current_hp)>(hp);
  actor.risk = 7;
  actor.weapon.current_pp = 35;
  const auto expected = static_cast<std::uint32_t>((affordable ? 1 << 24 : 0) +
                                                   (kActionTypeBreakArt << 16) +
                                                   cost + (affordable ? 0 : 1));
  CHECK(VS::Battle::LiveActionCostAndAvailability(action_id, &actor, 0) ==
        expected);
  CHECK(actor.current_hp == hp);
  CHECK(VS::Battle::LiveActionCostAndAvailability(action_id, &actor, 1) ==
        expected);
  CHECK(actor.current_hp == (affordable ? hp - cost : hp));
  CHECK(actor.current_mp == 120);
  CHECK(actor.risk == 7);
  CHECK(actor.weapon.current_pp == 35);
}

TEST_CASE(
    "Break Art menu eligibility preserves weapon status and resource gates",
    "[combat][break-arts][eligibility]") {
  AbilityFixture fixture;
  const int action_id = GENERATE(Catch::Generators::range(184, 224));
  const int gate = GENERATE(0, 1, 2, 3, 4, 5, 6);
  constexpr std::array<int, 4> kCosts{25, 40, 55, 75};
  const int cost = kCosts[(action_id - 184) % 4];
  fixture.SetRule(action_id, {kActionTypeBreakArt, cost});
  fixture.SetSemanticUnlock(action_id, gate != 1);
  fixture.actors[0].weapon_drawn = gate != 2;
  auto& actor = fixture.stats[0];
  actor.statuses = gate == 3 ? 0x2000 : (gate == 4 ? 0x1000 : 0);
  actor.action_recovery_timer = gate == 5 ? 1 : 0;
  actor.current_hp =
      static_cast<decltype(actor.current_hp)>(gate == 6 ? cost : 999);
  actor.current_mp = 0;
  constexpr std::array<int, 7> kFlags{0, 4, 4, 4, 0, 1, 2};
  const auto before = actor;
  CHECK(VS::Battle::LiveActorActionRestrictionFlags(0, action_id) ==
        kFlags[gate]);
  CHECK(actor.current_hp == before.current_hp);
  CHECK(actor.current_mp == before.current_mp);
  CHECK(actor.statuses == before.statuses);
  CHECK(actor.action_recovery_timer == before.action_recovery_timer);
}

TEST_CASE("Ability eligibility requires mapped input",
          "[combat][abilities][eligibility]") {
  AbilityFixture fixture;
  REQUIRE(VS::Battle::LiveCanTriggerBattleAbility(0) == 1);
  REQUIRE(VS::Battle::LiveCanTriggerBattleAbility(1) == 1);

  SECTION("no mapped offensive buttons") {
    std::fill_n(VS::Input::LiveSettings().mapped_chain_abilities.begin(), 3, 0);
    CHECK(VS::Battle::LiveCanTriggerBattleAbility(0) == 0);
  }
  SECTION("no mapped defensive buttons") {
    fixture.Prepare(true);
    REQUIRE(VS::Battle::LiveCanTriggerBattleAbility(0) == 1);
    std::fill_n(VS::Input::LiveSettings().mapped_defense_abilities.begin(), 3,
                0);
    CHECK(VS::Battle::LiveCanTriggerBattleAbility(0) == 0);
  }
}

TEST_CASE("Ability eligibility requires a fresh and distinct input",
          "[combat][abilities][eligibility]") {
  AbilityFixture fixture;
  REQUIRE(VS::Battle::LiveCanTriggerBattleAbility(0) == 1);
  REQUIRE(VS::Battle::LiveCanTriggerBattleAbility(1) == 1);
  SECTION("consecutive buttons must differ") {
    fixture.action.previous_chain_input = 1;
    CHECK(VS::Battle::LiveCanTriggerBattleAbility(1) == 0);
    CHECK(VS::Battle::LiveCanTriggerBattleAbility(2) == 1);
  }
  SECTION("only one attempt per action") {
    fixture.action.ability_input_attempted = 1;
    CHECK(VS::Battle::LiveCanTriggerBattleAbility(0) == 0);
    CHECK(VS::Battle::LiveCanTriggerBattleAbility(2) == 0);
  }
}

TEST_CASE("Ability eligibility requires real non-dummy actor targets",
          "[combat][abilities][eligibility]") {
  AbilityFixture fixture;
  REQUIRE(VS::Battle::LiveCanTriggerBattleAbility(0) == 1);
  SECTION("source is a position") {
    fixture.Request().primary_target.targets_position = 1;
    CHECK(VS::Battle::LiveCanTriggerBattleAbility(0) == 0);
  }
  SECTION("target is a position") {
    fixture.Request().targets[0].targets_position = 1;
    CHECK(VS::Battle::LiveCanTriggerBattleAbility(0) == 0);
  }
  SECTION("no target") {
    fixture.Request().target_count = 0;
    CHECK(VS::Battle::LiveCanTriggerBattleAbility(0) == 0);
  }
  SECTION("training dummy") {
    fixture.actors[1].room_spawn_index = 0x80;
    CHECK(VS::Battle::LiveCanTriggerBattleAbility(0) == 0);
  }
}

TEST_CASE("Ability eligibility requires an appropriate combat relationship",
          "[combat][abilities][eligibility]") {
  AbilityFixture fixture;
  REQUIRE(VS::Battle::LiveCanTriggerBattleAbility(0) == 1);
  SECTION("self target") {
    fixture.Request().targets[0].target.target_actor = 0;
    CHECK(VS::Battle::LiveCanTriggerBattleAbility(0) == 0);
  }
  SECTION("enemy action does not target Ashley") {
    fixture.Prepare(true);
    fixture.Request().targets[0].target.target_actor = 1;
    CHECK(VS::Battle::LiveCanTriggerBattleAbility(0) == 0);
  }
  SECTION("Ashley cannot chain from magic") {
    fixture.Request().action_id = 99;
    CHECK(VS::Battle::LiveCanTriggerBattleAbility(0) == 0);
  }
  SECTION("defenses cannot continue") {
    for (int id = 40; id <= 53; ++id) {
      CAPTURE(id);
      fixture.Prepare(true);
      fixture.Request().action_id = id;
      CHECK(VS::Battle::LiveCanTriggerBattleAbility(0) == 0);
    }
  }
}

TEST_CASE("Ability timing honors exact difficulty and chain-depth boundaries",
          "[combat][abilities][timing]") {
  // BATTLE.PRG func_80078AB4, 146C.c:7147.
  const int role = GENERATE(0, 1, 2, 3, 4);
  const bool defense = role != 0;
  constexpr std::array kActions{1, 1, 54, 99, 141};
  const int action_id = kActions[role];
  const int difficulty = GENERATE(0, 1);
  const unsigned depth = GENERATE(0u, 3u, 24u, 99u);
  const int slot = GENERATE(1, 2, 3);
  const int margin =
      std::max(2, (difficulty ? 8 : 10) + (action_id >= 54 ? 4 : 0) -
                      static_cast<int>(depth / 3));
  for (int delta : {-margin, -margin + 1, 0, 1, margin, margin + 1, 2 * margin,
                    2 * margin + 1}) {
    CAPTURE(defense, action_id, difficulty, depth, slot, margin, delta);
    AbilityFixture fixture;
    fixture.Prepare(defense, action_id, depth);
    constexpr std::array kButtons{VS::Input::Circle, VS::Input::Triangle,
                                  VS::Input::Square};
    VS::Input::LiveControllerState().buttons.pressed = kButtons[slot - 1];
    VS::State::SetLiveScriptFlag(1, static_cast<char>(difficulty));
    fixture.action.ability_timer = 100 + delta;
    constexpr int kStreak = 7;
    VS::State::scoreData.chain_streak = kStreak;
    VS::Battle::LiveUpdateBattleAbilityTiming();
    const bool success = delta > 0 && delta <= margin;
    const int result = delta <= -margin      ? 0
                       : delta <= 0          ? 1
                       : delta <= margin     ? 2
                       : delta <= 2 * margin ? 3
                                             : 4;
    REQUIRE(VS::Battle::floatingLabelCount == 1);
    CHECK(fixture.labels[0].value == result);
    CHECK(fixture.action.ability_input_attempted == 1);
    fixture.CheckInputResult(success ? (defense ? 2 : 1) : 0,
                             success ? slot : 0);
    CHECK(fixture.action.ability_timer == 102 + delta);
    // A successful defense extends the streak; a missed input ends it (#448).
    CHECK(VS::State::scoreData.chain_streak ==
          (success ? kStreak + (defense ? 1 : 0) : 0));
  }
}

namespace {
struct ChainInputFixture {
  VS::Input::ControllerState saved = VS::Input::LiveControllerState();
  VS::Input::InputSystem input;
  AbilityFixture ability;

  ChainInputFixture() {
    VS::Input::ResetLivePadLinks();
    VS::Input::LiveControllerState() = {};
  }

  ~ChainInputFixture() {
    VS::Input::ResetLivePadLinks();
    VS::Input::LiveControllerState() = saved;
  }

  void Key(bool down, bool repeat = false, std::uint64_t when = 0) {
    SDL_Event event{};
    event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    event.key.scancode = SDL_SCANCODE_S;
    event.key.down = down;
    event.key.repeat = repeat;
    event.key.timestamp = when;
    input.HandleEvent(event);
  }

  void Submit() {
    VS::Input::SubmitLivePad(VS::Input::ControllerPort::kFirst, input.Update(),
                             true);
  }

  void Judge(int timer) {
    VS::Input::UpdateLiveControllers();
    ability.action.ability_timer = timer;
    VS::Battle::LiveUpdateBattleAbilityTiming();
  }
};
}  // namespace

TEST_CASE(
    "A physical tap between pad polls is graded once in its original window",
    "[combat][abilities][timing][chain-input]") {
  const auto timer = GENERATE(100, 101, 110, 111);
  ChainInputFixture f;
  f.Key(true);
  f.Key(false);
  f.Submit();
  f.Submit();
  f.Judge(timer);
  CHECK(f.ability.action.ability_input_attempted == 1);
  const bool hit = timer > 100 && timer <= 110;
  f.ability.CheckInputResult(hit ? 1 : 0, hit ? 2 : 0);
  CHECK(VS::Input::LiveButtons().held == 0);
  f.ability.Prepare();
  f.Key(true, true);
  f.Submit();
  f.Judge(102);
  CHECK(f.ability.action.ability_input_attempted == 0);
}

TEST_CASE("Late physical events cannot move into an earlier catch-up field",
          "[combat][abilities][timing][chain-input]") {
  ChainInputFixture f;
  VS::Core::FrameClock clock;
  REQUIRE(clock.AdvanceTo(34'000'000) == 2);
  f.Key(true, false, 17'000'000);
  f.Key(false, false, 20'000'000);
  for (const unsigned remaining : {1U, 0U}) {
    const auto& pad = f.input.UpdateThrough(clock.FieldBoundary(remaining));
    VS::Input::SubmitLivePad(VS::Input::ControllerPort::kFirst, pad, true);
    f.Judge(remaining == 1 ? 110 : 112);
    CHECK(f.ability.action.ability_input_attempted == (remaining == 0));
  }
  REQUIRE(VS::Battle::floatingLabelCount == 1);
  CHECK(f.ability.labels[0].value == 3);
  CHECK(f.ability.action.ability_input_succeeded == 0);
}

TEST_CASE("A physical press expires at an ordinary poll or focus break",
          "[combat][abilities][timing][chain-input]") {
  ChainInputFixture f;
  f.Key(true);
  f.Key(false);
  f.Submit();
  SECTION("an earlier poll outside the ability flow") {
    VS::Input::UpdateLiveControllers();
  }
  SECTION("a focus pause before the game reads the host sample") {
    f.input.Suspend();
    f.Key(true);
    f.Key(false);
    f.input.Resume();
  }
  SECTION("scripted input or a lab pause disables device events") {
    f.input.SetDevicesEnabled(false);
    f.Key(true);
    f.Key(false);
    f.input.SetDevicesEnabled(true);
  }
  f.Submit();
  f.Judge(102);
  CHECK(f.ability.action.ability_input_attempted == 0);
}

TEST_CASE("Unarmed windows and repeated buttons cannot start an ability",
          "[combat][abilities][timing]") {
  AbilityFixture fixture;
  fixture.action.ability_timer = 102;
  SECTION("input before a timing window") {
    fixture.action.ability_window = 0;
    VS::Battle::LiveUpdateBattleAbilityTiming();
    CHECK(fixture.action.ability_input_attempted == 1);
    REQUIRE(VS::Battle::floatingLabelCount == 1);
    CHECK(fixture.labels[0].value == 1);
  }
  SECTION("repeat previous chain button") {
    fixture.action.previous_chain_input = 1;
    VS::Battle::LiveUpdateBattleAbilityTiming();
    CHECK(fixture.action.ability_input_attempted == 1);
    CHECK(VS::Battle::floatingLabelCount == 0);
  }
  CHECK(fixture.action.ability_input_succeeded == 0);
  CHECK(fixture.action.chain_ability_slot == 0);
}

TEST_CASE("Unmapped buttons and no input cannot start an ability",
          "[combat][abilities][timing]") {
  AbilityFixture fixture;
  fixture.action.ability_timer = 102;
  SECTION("unmapped button") {
    VS::Input::LiveSettings().mapped_chain_abilities[0] = 0;
    VS::Battle::LiveUpdateBattleAbilityTiming();
    CHECK(fixture.action.ability_input_attempted == 0);
    CHECK(VS::Battle::floatingLabelCount == 0);
  }
  SECTION("no button") {
    VS::Input::LiveControllerState().buttons.pressed = 0;
    VS::Battle::LiveUpdateBattleAbilityTiming();
    CHECK(fixture.action.ability_input_attempted == 0);
    CHECK(VS::Battle::floatingLabelCount == 0);
  }
  CHECK(fixture.action.ability_input_succeeded == 0);
  CHECK(fixture.action.chain_ability_slot == 0);
}

TEST_CASE("Simultaneous ability buttons keep the original input priority",
          "[combat][abilities][timing]") {
  const auto [buttons, slot] = GENERATE(
      std::make_pair(VS::Input::Circle | VS::Input::Triangle, 2),
      std::make_pair(VS::Input::Circle | VS::Input::Square, 3),
      std::make_pair(VS::Input::Triangle | VS::Input::Square, 3),
      std::make_pair(
          VS::Input::Circle | VS::Input::Triangle | VS::Input::Square, 3));
  AbilityFixture fixture;
  fixture.action.ability_timer = 102;
  VS::Input::LiveControllerState().buttons.pressed = buttons;
  VS::Battle::LiveUpdateBattleAbilityTiming();
  fixture.CheckInputResult(1, slot);
}

TEST_CASE("Successful defensive timing saturates rather than wraps its score",
          "[combat][abilities][timing]") {
  const auto [before, after] =
      GENERATE(std::make_pair(0, 1), std::make_pair(65534, 65535),
               std::make_pair(65535, 65535));
  AbilityFixture fixture;
  fixture.Prepare(true);
  fixture.action.ability_timer = 102;
  VS::State::scoreData.chain_streak = before;
  VS::Battle::LiveUpdateBattleAbilityTiming();
  fixture.CheckInputResult(2, 1);
  CHECK(VS::State::scoreData.chain_streak == after);
}

TEST_CASE("Single-hit offensive abilities apply their original stat factors",
          "[combat][abilities][ability-effects]") {
  struct Example {
    int id;
    AbilityHit hit;
    int hp_change;
    int mp_change;
  };
  const auto examples = std::to_array<Example>({
      {22, {4, 7, VS::Battle::QueueLiveHitDamageAndEquipmentWear}, -72, 0},
      {23, {18, 3, VS::Battle::QueueLiveHpRecovery, true}, 32, 0},
      {24, {4, 3, VS::Battle::QueueLiveMpDrain}, 0, -32},
      {25, {18, 3, VS::Battle::QueueLiveMpRecovery, true}, 0, 32},
      {26, {5, 1, VS::Battle::QueueLiveHitDamageAndEquipmentWear}, -42, 0},
      {27, {11, 2, VS::Battle::QueueLiveMpDrain}, 0, -42},
  });
  for (const auto& example : examples) {
    CAPTURE(example.id);
    AbilityEffectFixture fixture;
    fixture.Queue(example.id, 0, example.hit);
    fixture.Commit();
    fixture.CheckResources(600 + (example.hit.self ? example.hp_change : 0),
                           100 + (example.hit.self ? example.mp_change : 0),
                           800 + (example.hit.self ? 0 : example.hp_change),
                           200 + (example.hit.self ? 0 : example.mp_change));
  }
}

TEST_CASE("Temper damages the target and restores weapon DP",
          "[combat][abilities][ability-effects]") {
  AbilityEffectFixture fixture;
  fixture.Queue(28, 0, {4, 4, VS::Battle::QueueLiveHitDamageAndEquipmentWear});
  fixture.Queue(28, 1, {18, 20, VS::Battle::QueueLiveWeaponDpRecovery, true});
  fixture.Commit();
  fixture.CheckResources(600, 100, 758, 200);
  CHECK(fixture.stats[0].weapon.current_dp == 304);
}

TEST_CASE("Crimson Pain applies both enemy and self HP damage",
          "[combat][abilities][ability-effects]") {
  AbilityEffectFixture fixture;
  fixture.Queue(29, 0, {6, 10, VS::Battle::QueueLiveHitDamageAndEquipmentWear});
  fixture.Queue(29, 1,
                {6, 3, VS::Battle::QueueLiveHitDamageAndEquipmentWear, true});
  fixture.Commit();
  fixture.CheckResources(580, 100, 718, 200);
}

TEST_CASE("Instill damages the target and restores weapon PP",
          "[combat][abilities][ability-effects]") {
  AbilityEffectFixture fixture;
  fixture.Queue(30, 0, {4, 1, VS::Battle::QueueLiveHitDamageAndEquipmentWear});
  fixture.Queue(30, 1, {4, 10, VS::Battle::QueueLiveWeaponPpRecovery, true});
  fixture.Commit();
  fixture.CheckResources(600, 100, 788, 200);
  CHECK(fixture.stats[0].weapon.current_pp == 173);
}

TEST_CASE("Phantom Pain converts weapon PP to damage and empties it",
          "[combat][abilities][ability-effects]") {
  AbilityEffectFixture fixture;
  fixture.Queue(31, 0, {8, 0, VS::Battle::QueueLiveHitDamageAndEquipmentWear});
  fixture.Queue(31, 1, {1, 0, VS::Battle::QueueLiveWeaponPpDrain, true});
  fixture.Commit();
  fixture.CheckResources(600, 100, 728, 200);
  CHECK(fixture.stats[0].weapon.current_pp == 0);
}

TEST_CASE("Siphon Soul restores half the incoming spell cost as MP",
          "[combat][abilities][ability-effects]") {
  const bool spell = GENERATE(false, true);
  AbilityEffectFixture fixture;
  fixture.action.selection.action_id = spell ? 99 : 1;
  fixture.Queue(41, 0, {21, 5, VS::Battle::QueueLiveMpRecovery, true});
  fixture.Commit();
  fixture.CheckResources(600, spell ? 112 : 100, 800, 200);
}

TEST_CASE("Reflect abilities return damage only for the matching action type",
          "[combat][abilities][ability-effects]") {
  const int id = GENERATE(42, 43);
  const bool spell = GENERATE(false, true);
  const int incoming_effect = GENERATE(0, 1, 2, 3);
  AbilityEffectFixture fixture;
  fixture.action.selection.action_id = spell ? 99 : 1;
  fixture.action.selection.primary_target.hp_effect = incoming_effect;
  fixture.Queue(
      id, 0,
      {id == 42 ? 9 : 10, 4, VS::Battle::QueueLiveHitDamageAndEquipmentWear});
  fixture.Commit();
  const bool applies =
      (spell == (id == 42)) && (incoming_effect == 1 || incoming_effect == 3);
  fixture.CheckResources(600, 100, applies ? 756 : 800, 200);
}

TEST_CASE("Absorb abilities recover damage only for the matching action type",
          "[combat][abilities][ability-effects]") {
  const int id = GENERATE(44, 45);
  const bool spell = GENERATE(false, true);
  const int incoming_effect = GENERATE(0, 1, 2, 3);
  AbilityEffectFixture fixture;
  fixture.action.selection.action_id = spell ? 99 : 1;
  fixture.action.selection.primary_target.hp_effect = incoming_effect;
  fixture.Queue(id, 0,
                {id == 44 ? 19 : 20, 2,
                 id == 44 ? VS::Battle::QueueLiveSpellTriggeredRecovery
                          : VS::Battle::QueueLiveNonSpellTriggeredRecovery,
                 true});
  fixture.Commit();
  const bool applies =
      (spell == (id == 44)) && (incoming_effect == 1 || incoming_effect == 3);
  fixture.CheckResources(applies ? 622 : 600, 100, 800, 200);
}

TEST_CASE("All seven affinity defenses recover only matching damage",
          "[combat][abilities][ability-effects]") {
  constexpr std::array<AbilityEffect, 7> kEffects{
      VS::Battle::QueueLivePhysicalAffinityRecovery,
      VS::Battle::QueueLiveAirAffinityRecovery,
      VS::Battle::QueueLiveFireAffinityRecovery,
      VS::Battle::QueueLiveEarthAffinityRecovery,
      VS::Battle::QueueLiveWaterAffinityRecovery,
      VS::Battle::QueueLiveLightAffinityRecovery,
      VS::Battle::QueueLiveDarkAffinityRecovery};
  const int affinity = GENERATE(0, 1, 2, 3, 4, 5, 6);
  const int incoming = GENERATE(0, 1, 2, 3, 4, 5, 6);
  const int incoming_effect = GENERATE(1, 2, 3);
  AbilityEffectFixture fixture;
  fixture.action.selection.affinity = static_cast<char>(incoming);
  fixture.action.selection.primary_target.hp_effect = incoming_effect;
  fixture.Queue(46 + affinity, 0, {22, 5, kEffects[affinity], true});
  fixture.Commit();
  const bool applies = affinity == incoming && incoming_effect != 2;
  fixture.CheckResources(applies ? 655 : 600, 100, 800, 200);
}

TEST_CASE("Phantom Shield converts shield PP to recovery only after damage",
          "[combat][abilities][ability-effects]") {
  const int incoming_effect = GENERATE(0, 1, 2, 3);
  AbilityEffectFixture fixture;
  fixture.action.selection.primary_target.hp_effect = incoming_effect;
  fixture.Queue(53, 0,
                {23, 0, VS::Battle::QueueLiveDamageTriggeredRecovery, true});
  fixture.Queue(53, 1, {1, 0, VS::Battle::QueueLiveShieldPpDrain, true});
  fixture.Commit();
  const bool applies = incoming_effect == 1 || incoming_effect == 3;
  fixture.CheckResources(applies ? 690 : 600, 100, 800, 200);
  CHECK(fixture.stats[0].shield.current_pp == (applies ? 0 : 90));
}

TEST_CASE("Offensive status abilities queue and apply their original ailments",
          "[combat][abilities][ability-effects]") {
  struct Example {
    int id;
    int mask;
    AbilityEffect apply;
  };
  constexpr auto kExamples = std::to_array<Example>({
      {32, 0x2000, VS::Battle::QueueLiveParalysis},
      {34, 0x8000, VS::Battle::QueueLiveNumbness},
      {35, 0x1000, VS::Battle::QueueLiveSilence},
      {37, 0x4000, VS::Battle::QueueLivePoison},
  });
  for (const auto& example : kExamples) {
    CAPTURE(example.id);
    AbilityEffectFixture fixture;
    fixture.Queue(example.id, 0, {0, 0, example.apply});
    CHECK(fixture.target.remove_statuses == example.mask);
    VS::Battle::InflictLiveActorStatuses(fixture.target.remove_statuses,
                                         &fixture.stats[1]);
    CHECK(fixture.stats[1].statuses == example.mask);
    CHECK(fixture.stats[0].statuses == 0);
    fixture.CheckResources(600, 100, 800, 200);
  }
}

TEST_CASE("Ward removes paralysis and numbness without curing poison",
          "[combat][abilities][ability-effects]") {
  AbilityEffectFixture fixture;
  VS::Battle::InflictLiveActorStatuses(0xE000, &fixture.stats[0]);
  fixture.Queue(40, 0, {0, 0, VS::Battle::QueueLiveParalysisCure, true});
  fixture.Queue(40, 1, {0, 0, VS::Battle::QueueLiveNumbnessCure, true});
  CHECK(fixture.source.inflict_statuses == 0xA000);
  VS::Battle::RemoveLiveActorStatuses(fixture.source.inflict_statuses,
                                      &fixture.stats[0]);
  CHECK(fixture.stats[0].statuses == 0x4000);
  CHECK(fixture.stats[0].walk_speed == 8);
  CHECK(fixture.stats[0].run_speed == 12);
  fixture.CheckResources(600, 100, 800, 200);
}

TEST_CASE("Restorative abilities respect HP MP and equipment capacity",
          "[combat][abilities][ability-effects]") {
  AbilityEffectFixture fixture;
  SECTION("Gain Life") {
    fixture.stats[0].current_hp = 995;
    fixture.Queue(23, 0, {18, 3, VS::Battle::QueueLiveHpRecovery, true});
    fixture.Commit();
    CHECK(fixture.stats[0].current_hp == 1000);
  }
  SECTION("Gain Magic") {
    fixture.stats[0].current_mp = 299;
    fixture.Queue(25, 0, {18, 3, VS::Battle::QueueLiveMpRecovery, true});
    fixture.Commit();
    CHECK(fixture.stats[0].current_mp == 300);
  }
  SECTION("Temper") {
    fixture.stats[0].weapon.current_dp = 995;
    fixture.Queue(28, 1, {18, 20, VS::Battle::QueueLiveWeaponDpRecovery, true});
    fixture.Commit();
    CHECK(fixture.stats[0].weapon.current_dp == 1000);
  }
  SECTION("Instill") {
    fixture.stats[0].weapon.current_pp = 250;
    fixture.Queue(30, 1, {4, 10, VS::Battle::QueueLiveWeaponPpRecovery, true});
    fixture.Commit();
    CHECK(fixture.stats[0].weapon.current_pp == 255);
  }
}

TEST_CASE("MP damage abilities cannot drain more MP than the target has",
          "[combat][abilities][ability-effects]") {
  const int id = GENERATE(24, 27);
  const int mp = GENERATE(0, 10, 200);
  AbilityEffectFixture fixture;
  fixture.stats[1].current_mp =
      static_cast<decltype(fixture.stats[1].current_mp)>(mp);
  fixture.Queue(
      id, 0,
      {id == 24 ? 4 : 11, id == 24 ? 3 : 2, VS::Battle::QueueLiveMpDrain});
  const int damage = std::min(mp, id == 24 ? 32 : 42);
  CHECK(fixture.target.target.mp == damage);
  CHECK(fixture.resolution.last_value == static_cast<std::uint32_t>(damage));
  fixture.Commit();
  fixture.CheckResources(600, 100, 800, mp - damage);
}

TEST_CASE("Two-hit Break Arts accumulate both original physical hit contracts",
          "[combat][break-arts][art-effects]") {
  for (const auto& art : kTwoHitArts) {
    CAPTURE(art.id);
    ArtResolutionFixture fixture;
    auto& rule = fixture.Actions().actions.at(art.id);
    rule.kind = kActionTypeBreakArt;
    for (std::size_t hit = 0; hit < 2; ++hit) {
      auto& authored = rule.hits.at(hit).emplace();
      authored.damage_type = static_cast<std::uint8_t>(art.damage_type);
      authored.affinity = static_cast<std::uint8_t>(
          hit == 0 ? art.first_affinity : art.second_affinity);
      authored.effect = VS::Content::HitEffect::kDamage;
      authored.prerequisite = hit == 0 ? 2 : 1;
      authored.hit_function = hit == 0 ? 3 : 1;
    }
    const int first_affinity = std::max(0, art.first_affinity - 1);
    const int second_affinity = std::max(0, art.second_affinity - 1);
    const int first = 150 * (100 + 10 * art.factor) / 100 - 60 -
                      6 * (art.damage_type + first_affinity);
    const int second = 150 - 60 - 6 * (art.damage_type + second_affinity);
    CHECK(first > 0);
    CHECK(second > 0);
    fixture.Queue(
        art.id, 0,
        {25, art.factor, VS::Battle::QueueLiveHitDamageAndEquipmentWear});
    CHECK(fixture.target.target.hp == first);
    fixture.Queue(art.id, 1,
                  {25, 0, VS::Battle::QueueLiveHitDamageAndEquipmentWear});
    CHECK(fixture.target.target.hp == first + second);
    fixture.CheckResolvedHits(art.id, first + second);
    fixture.Commit();
    fixture.CheckResources(600, 100, 800 - first - second, 200);
  }
}

TEST_CASE("Armor-wearing arts saturate both original DP application stages",
          "[combat][break-arts][art-effects]") {
  const int id = GENERATE(202, 214);
  const int limb = GENERATE(Catch::Generators::range(0, 6));
  const int dp = GENERATE(0, 1, 39, 40, 41, 79, 80, 81, 65535);
  AbilityEffectFixture fixture;
  for (auto& target_limb : fixture.stats[1].limbs) {
    target_limb.armor.current_dp = 1234;
  }
  auto& armor_dp = fixture.stats[1].limbs[limb].armor.current_dp;
  auto& shield_dp = fixture.stats[1].shield.current_dp;
  armor_dp = shield_dp = static_cast<std::uint16_t>(dp);
  fixture.target.target.target_limb =
      static_cast<decltype(fixture.target.target.target_limb)>(limb);
  fixture.target.target.hp = 20;
  fixture.target.hp_effect = 1;
  fixture.Queue(id, 1, {0, 0, VS::Battle::QueueLiveDamageBasedArmorWear});
  CHECK(fixture.target.armor_dp_change == 40);
  CHECK(fixture.target.limbs[limb].effects.armor_dp_change == 40);
  fixture.Commit();
  CHECK(armor_dp == std::max(0, dp - 80));
  CHECK(shield_dp == std::max(0, dp - 40));
  for (int index = 0; index < 6; ++index) {
    if (index != limb) {
      CHECK(fixture.stats[1].limbs[index].armor.current_dp == 1234);
    }
  }
  fixture.CheckResources(600, 100, 780, 200);
}

TEST_CASE("Rejected loot transfers leave partial misc stacks unchanged",
          "[combat][loot][inventory-capacity]") {
  LootInventoryFixture fixture;
  fixture.CheckQueryUnchanged(false);
  static_cast<void>(fixture.CheckWrite(false, true));
  auto& target = fixture.Target();
  const auto incoming = fixture.SourceItem();
  const auto last = target.Policy().Capacity(InventoryTable::kMisc) - 1U;
  const auto vacated = InventoryHandle(target, InventoryTable::kMisc, last);
  InventoryOk(target.Remove(vacated));
  const auto received = InventoryValue(
      loot_menu::ClaimStagedItem(target, incoming, fixture.source));
  CHECK(received.slot == last);
  CHECK(MiscCount(target, 0) + MiscCount(target, last) == 101);
  CHECK_FALSE(target.Check(vacated));
  CHECK_FALSE(fixture.source.Check(incoming));
}

TEST_CASE("Misc loot capacity queries and writes preserve stack limits",
          "[combat][loot][inventory-capacity]") {
  const bool free_slot = GENERATE(false, true);
  const int first = GENERATE(1, 98, 99, 100);
  const int second = GENERATE(-1, 1, 99, 100);
  const int incoming = GENERATE(1, 2, 100);
  const bool reverse_order = GENERATE(false, true);
  const bool transfer = GENERATE(false, true);
  LootInventoryFixture fixture;
  fixture.Configure(first, second, incoming, free_slot, reverse_order);
  const int stack_space = 100 - first + (second >= 0 ? 100 - second : 0);
  const int capacity = stack_space + (free_slot ? 100 : 0);
  const bool fits = incoming <= capacity;
  fixture.CheckQueryUnchanged(fits);
  const auto received = fixture.CheckWrite(fits, transfer);
  if (!received) return;
  const int second_space = second >= 0 ? 100 - second : 0;
  const int first_gain =
      std::min(100 - first,
               reverse_order ? std::max(0, incoming - second_space) : incoming);
  const int second_gain = std::min(
      second_space,
      reverse_order ? incoming : std::max(0, incoming - (100 - first)));
  CHECK(MiscCount(fixture.Target(), 0) == first + first_gain);
  if (second >= 0) {
    CHECK(MiscCount(fixture.Target(), 1) == second + second_gain);
  }
  const int remaining = incoming - first_gain - second_gain;
  if (remaining != 0) {
    const auto last =
        fixture.Target().Policy().Capacity(InventoryTable::kMisc) - 1U;
    CHECK(received->slot == last);
    CHECK(MiscCount(fixture.Target(), last) == remaining);
  } else {
    CHECK(received->slot == (reverse_order && second_gain != 0 ? 1
                             : first_gain != 0                 ? 0
                                                               : 1));
  }
}

TEST_CASE("Unmatched misc loot uses only available stock slots",
          "[combat][loot][inventory-capacity]") {
  const int occupied = GENERATE(0, 1, 63, 64);
  const bool transfer = GENERATE(false, true);
  LootInventoryFixture fixture;
  fixture.FillMiscStock(occupied);
  const bool fits =
      occupied < fixture.Target().Policy().Capacity(InventoryTable::kMisc);
  fixture.CheckQueryUnchanged(fits);
  const auto received = fixture.CheckWrite(fits, transfer);
  if (received) CHECK(received->slot == occupied);
}

TEST_CASE("Guaranteed enemy items retain both entries without random draws",
          "[combat][loot][drop-rules]") {
  const int present = GENERATE(0, 1, 2, 3);
  LootRandomFixture fixture;
  VS::Core::Random expected;
  std::array<VS::Items::MiscItemStack, 2> source{};
  source[0].id = (present & 1) != 0 ? 323 : 0;
  source[0].count = 2;
  source[1].id = (present & 2) != 0 ? 324 : 0;
  source[1].count = 3;
  VS::Items::BattleLoot loot{};
  loot.misc[2] = {2, MiscValue(325, 1)};
  CHECK(CopyGuaranteedDrops(loot, source) == (present != 0));
  CheckLootItem(loot.misc[0], source[0].id, source[0].id != 0 ? 2 : 0,
                source[0].id != 0 ? 3 : 0);
  CheckLootItem(loot.misc[1], source[1].id, source[1].id != 0 ? 3 : 0,
                source[1].id != 0 ? 3 : 0);
  CheckLootItem(loot.misc[2], 325, 1, 2);
  fixture.CheckSequence(expected);
}

TEST_CASE("Random enemy items use the strict original 255-value threshold",
          "[combat][loot][drop-rules]") {
  const int roll = GENERATE(Catch::Generators::range(0, 255));
  const int rate = GENERATE_COPY(0, roll, roll + 1, 255);
  LootRandomFixture fixture;
  fixture.ForceFirstRoll(roll);
  VS::Items::MiscItemDrop source{};
  source.id = 325;
  source.drop_rate = static_cast<decltype(source.drop_rate)>(rate);
  VS::Items::BattleLoot loot{};
  const bool success = roll < rate;
  CHECK(RollItemDrop(loot, source) == success);
  CheckLootItem(loot.misc[2], 325, success ? 1 : 0, success ? 3 : 0);
  fixture.CheckOneForcedDraw();
}

TEST_CASE("Absent random enemy items consume no draw",
          "[combat][loot][drop-rules]") {
  LootRandomFixture fixture;
  VS::Core::Random expected;
  VS::Items::MiscItemDrop source{};
  source.drop_rate = static_cast<decltype(source.drop_rate)>(255);
  VS::Items::BattleLoot loot{};
  CHECK(!RollItemDrop(loot, source));
  CheckLootItem(loot.misc[2], 0, 0, 0);
  fixture.CheckSequence(expected);
}

TEST_CASE("Enemy loot rolls equipment before its optional item candidate",
          "[combat][loot][drop-rules]") {
  const int guaranteed = GENERATE(0, 1, 2);
  const bool candidate = GENERATE(false, true);
  const int armor_count = GENERATE(0, 1, 3, 6);
  const int above_roll = GENERATE(0, 1);
  EnemyLootFixture fixture;
  fixture.SetGuaranteed(guaranteed);
  for (int index = 0; index < armor_count; ++index) {
    fixture.stats.limbs[index].armor.armor =
        EquipmentDropPart(static_cast<std::uint16_t>(149 + index));
  }
  VS::Core::Random expected;
  for (int index = 0; index < 3 + armor_count; ++index) expected.Next(255);
  if (candidate) {
    fixture.stats.random_drop_item.id = 325;
    fixture.stats.random_drop_item.drop_rate =
        static_cast<decltype(fixture.stats.random_drop_item.drop_rate)>(
            expected.Next(255) + above_roll);
  }
  const bool success = candidate && above_roll != 0;
  fixture.Queue();
  CHECK((VS::Items::lootListHead != nullptr) == (guaranteed != 0 || success));
  if (VS::Items::lootListHead != nullptr) {
    fixture.CheckQueued(guaranteed, candidate, success);
    VS::Menu::Loot::Live::BuildStagedInventory(VS::Items::lootListHead);
    fixture.DeliverRows(guaranteed + (success ? 1 : 0));
  }
  CHECK(LootInventoryFixture::Quantity(323) == (guaranteed > 0 ? 2 : 0));
  CHECK(LootInventoryFixture::Quantity(324) == (guaranteed > 1 ? 3 : 0));
  CHECK(LootInventoryFixture::Quantity(325) == (success ? 1 : 0));
  fixture.CheckCleared();
  fixture.CheckCleared();
  fixture.random.CheckSequence(expected);
}

TEST_CASE("Defeat eligibility prevents repeat item rewards and random draws",
          "[combat][loot][drop-rules][action-outcomes][F00048]") {
  const int guard = GENERATE(0, 1, 2);
  const int guaranteed = GENERATE(0, 1);
  const bool retained = GENERATE(false, true);
  EnemyLootFixture fixture;
  fixture.SetGuaranteed(guaranteed);
  fixture.enemy.retain_after_defeat = retained ? 1 : 0;
  fixture.enemy.room_spawn_index = guard == 1 ? 0x80 : 1;
  fixture.enemy.defeated = guard == 2 ? 1 : 0;
  VS::Core::Random expected;
  if (guard == 0) {
    for (int index = 0; index < 3; ++index) expected.Next(255);
  }
  VS::Battle::ResolveLiveEnemyDefeat(0, 1, 0);
  auto* const first = VS::Items::lootListHead;
  VS::Battle::ResolveLiveEnemyDefeat(0, 1, 0);
  CHECK(VS::Items::lootListHead == first);
  CHECK((first != nullptr) == (guard == 0 && guaranteed != 0));
  CHECK(fixture.enemy.defeated == (guard != 1));
  fixture.random.CheckSequence(expected);
  fixture.CheckCleared();
}

void PrepareScoredEnemyDefeat(AbilityFixture& ability, EnemyLootFixture& loot) {
  VS::State::StoreLiveKillScore(
      {.weapon_kill_streak_blade_category = 3, .weapon_kill_streak = 4});
  ability.action.selection.action_id = 1;
  ability.stats[0].weapon.blade.category = 3;
  loot.enemy.kind = 4;
  loot.enemy.sub_type = 7;
  loot.stats.enemy_class = 2;
  loot.stats.max_hp = 100;
  loot.SetGuaranteed(1);
}

TEST_CASE(
    "F00048 production defeat combines score streak and loot exactly once",
    "[combat][loot][action-outcomes][F00048]") {
  AbilityFixture ability;
  EnemyLootFixture loot;
  PrepareScoredEnemyDefeat(ability, loot);
  VS::Battle::ResolveLiveEnemyDefeat(0, 1, -1);
  const auto score = VS::State::LiveKillScore();
  auto* const first = VS::Items::lootListHead;
  CHECK(score.enemy_kills.at(2) == 1);
  CHECK(score.enemy_kill_flags.at(0) == 128);
  CHECK(score.streak_score == 300);
  CHECK(score.weapon_kill_streak == 5);
  CHECK(first != nullptr);
  CHECK(loot.enemy.defeated == 1);
  VS::Battle::ResolveLiveEnemyDefeat(0, 1, 1);
  CHECK(VS::State::LiveKillScore() == score);
  CHECK(VS::Items::lootListHead == first);
}

TEST_CASE("Direct duplicate loot queues release rejected nodes after rolling",
          "[combat][loot][drop-rules]") {
  EnemyLootFixture fixture;
  fixture.SetGuaranteed(1);
  VS::Core::Random expected;
  fixture.Queue();
  REQUIRE(VS::Items::lootListHead != nullptr);
  auto* const first = VS::Items::lootListHead;
  const auto free_units = VS::Core::Memory::GameHeap().FreeUnits();
  fixture.Queue();
  CHECK(VS::Items::lootListHead == first);
  CHECK(first->next == nullptr);
  CHECK(VS::Core::Memory::GameHeap().FreeUnits() == free_units);
  fixture.QueueSecondEnemy();
  REQUIRE(VS::Items::lootListHead != first);
  CHECK(VS::Items::lootListHead->actor_id == 2);
  CHECK(VS::Items::lootListHead->next == first);
  for (int index = 0; index < 9; ++index) expected.Next(255);
  fixture.random.CheckSequence(expected);
  fixture.CheckCleared();
}

TEST_CASE("Loot staging filters difficulty and incomplete misc candidates",
          "[combat][loot][drop-rules]") {
  const int difficulty = GENERATE(0, 1);
  const int flags = GENERATE(0, 1, 2, 3);
  const bool has_id = GENERATE(false, true);
  const bool has_count = GENERATE(false, true);
  EnemyLootFixture fixture;
  VS::State::stateFlags.difficulty = static_cast<char>(difficulty);
  VS::Items::BattleLoot loot{};
  loot.misc[0] = {static_cast<std::uint8_t>(flags),
                  MiscValue(has_id ? 323 : 0, has_count ? 2 : 0)};
  loot.misc[1] = {3, MiscValue(324, 3)};
  loot.misc[2].item = MiscValue(325, 0);
  const bool eligible = has_id && has_count && (flags & (difficulty + 1)) != 0;
  VS::Menu::Loot::Live::StageDropRecord(&loot);
  fixture.DeliverRows(eligible ? 2 : 1);
  CHECK(LootInventoryFixture::Quantity(323) == (eligible ? 2 : 0));
  CHECK(LootInventoryFixture::Quantity(324) == 3);
  CHECK(LootInventoryFixture::Quantity(325) == 0);
  VS::Core::Random expected;
  fixture.random.CheckSequence(expected);
}

TEST_CASE("Prologue progression suppresses presentation without losing loot",
          "[combat][loot][drop-rules]") {
  const int intro = GENERATE(0, 1, 2);
  const int guaranteed = GENERATE(0, 1);
  LootPresentationFixture fixture;
  fixture.SetGuaranteed(guaranteed);
  VS::State::SetLiveScriptFlag(0xAB, static_cast<char>(intro));
  fixture.Queue();
  auto* const queued = VS::Items::lootListHead;
  VS::Items::OpenLivePendingEnemyLoot();
  CHECK(VS::Field::controlMode == 12);
  CHECK(VS::Battle::actionFlowMode == 0);
  CHECK(VS::Menu::Framework::SessionLootLists() == nullptr);
  CHECK(VS::Menu::Framework::SessionLootEntry() == nullptr);
  CHECK(VS::Items::lootListHead == queued);
  if (queued != nullptr) fixture.CheckQueued(1, false, false);
  fixture.CheckCleared();
}

TEST_CASE("Composite equipment loot respects component capacities atomically",
          "[combat][loot][equipment-drops]") {
  const bool shield = GENERATE(false, true);
  const int parents = GENERATE(0, 7, 8);
  const int blades = GENERATE_COPY(shield ? 0 : parents, 15, 16);
  const int grips = GENERATE_COPY(shield ? 0 : parents, 15, 16);
  const int gems = GENERATE(0, 45, 46, 47, 48);
  const unsigned sockets = GENERATE(0U, 1U, 2U, 3U, 4U, 5U, 6U, 7U);
  const bool transfer = GENERATE(false, true);
  EquipmentLootFixture fixture(shield, sockets, {parents, blades, grips, gems});
  fixture.CheckTransfer(transfer);
}

TEST_CASE("Loot copies and claims reject handles issued by another owner",
          "[combat][loot][inventory-capacity]") {
  const auto category =
      static_cast<items::ItemCategory>(GENERATE(0, 1, 2, 3, 4, 5, 6));
  const bool transfer = GENERATE(false, true);
  auto source = test_items::EmptyInventory();
  const auto handle =
      InventoryValue(StageCategory(category, EquipmentBundle(5), source));
  auto foreign = source;
  auto target = test_items::EmptyInventory();
  const auto held = InventoryValue(target.Add(MiscValue(324, 1)));
  const auto before = target.State();
  const auto original = foreign.State();
  CHECK_FALSE(inventory::CanCopyItem(target, handle, foreign));
  const auto result = transfer
                          ? loot_menu::ClaimStagedItem(target, handle, foreign)
                          : inventory::CopyItem(target, handle, foreign);
  CHECK_FALSE(result);
  CHECK(target.State() == before);
  CHECK(foreign.State() == original);
  CHECK(target.Check(held));
  CHECK(source.Check(handle));
}

TEST_CASE("Removed loot handles cannot address replacement instances",
          "[combat][loot][inventory-capacity]") {
  const auto category =
      static_cast<items::ItemCategory>(GENERATE(0, 1, 2, 3, 4, 5, 6));
  const bool transfer = GENERATE(false, true);
  auto source = test_items::EmptyInventory();
  const auto value = EquipmentBundle(5);
  const auto old = InventoryValue(StageCategory(category, value, source));
  InventoryOk(source.Remove(old));
  const auto replacement =
      InventoryValue(StageCategory(category, value, source));
  auto target = test_items::EmptyInventory();
  const auto before = source.State();
  const auto result = transfer ? loot_menu::ClaimStagedItem(target, old, source)
                               : inventory::CopyItem(target, old, source);
  CHECK_FALSE(result);
  CHECK(target.State() == items::InventoryState{});
  CHECK(source.State() == before);
  CHECK(source.Check(replacement));
  CHECK(replacement.slot == old.slot);
  CHECK(replacement.owner == old.owner);
}

TEST_CASE("Attached loot components refuse transfer before native detachment",
          "[combat][loot][equipment-drops]") {
  const bool shield = GENERATE(false, true);
  auto source = test_items::EmptyInventory();
  const auto value = EquipmentBundle(5);
  const auto root = InventoryValue(StageCategory(
      shield ? items::ItemCategory::kShield : items::ItemCategory::kWeapon,
      value, source));
  const auto gem = InventoryHandle(source, InventoryTable::kGem);
  auto target = test_items::EmptyInventory();
  const auto original = source.State();
  CHECK_FALSE(loot_menu::CanClaimStagedItem(target, gem, source));
  CHECK_FALSE(loot_menu::ClaimStagedItem(target, gem, source));
  CHECK(target.State() == items::InventoryState{});
  CHECK(source.State() == original);
  InventoryOk(shield ? source.SetGems(root, {}) : source.Disassemble(root));
  const auto received =
      InventoryValue(loot_menu::ClaimStagedItem(target, gem, source));
  CHECK(target.Gem(received) != nullptr);
  CHECK_FALSE(InventoryValue(target.Parent(received)));
  CHECK_FALSE(source.Check(gem));
}

TEST_CASE("Wide native gem sockets survive equipment stats and transfers",
          "[combat][loot][equipment-drops]") {
  const bool shield = GENERATE(false, true);
  const auto slot =
      static_cast<std::uint16_t>(GENERATE(127, 128, 255, 256, 299));
  const auto bundle = EquipmentBundle(4);
  auto source = WideSocketInventory(bundle, shield, slot);
  const auto root = InventoryHandle(
      source, shield ? InventoryTable::kShield : InventoryTable::kWeapon);
  const auto gem = InventoryHandle(source, InventoryTable::kGem, slot);
  CHECK(LoadedLastGem(source, root) == gem);
  auto target = test_items::EmptyInventory();
  const auto received =
      InventoryValue(loot_menu::ClaimStagedItem(target, root, source));
  if (const auto& expected = bundle.weapon.gems.at(2)) {
    CheckTransferredWideGem(target, received, *expected);
  } else {
    FAIL("fixture socket is missing");
  }
  CHECK_FALSE(source.Check(root));
  CHECK_FALSE(source.Check(gem));
}

TEST_CASE("Weapon drops preserve properties at every original rate boundary",
          "[combat][loot][equipment-drops]") {
  const int roll = GENERATE(Catch::Generators::range(0, 255));
  const int rate = GENERATE_COPY(0, roll, roll + 1, 255);
  CheckEquipmentRoll(roll, rate,
                     RollDrop<VS::Items::LootedWeapon, VS::Items::WeaponLoadout,
                              &VS::Items::RollEnemyWeaponDrop>);
}

TEST_CASE("Shield drops preserve properties at every original rate boundary",
          "[combat][loot][equipment-drops]") {
  const int roll = GENERATE(Catch::Generators::range(0, 255));
  const int rate = GENERATE_COPY(0, roll, roll + 1, 255);
  CheckEquipmentRoll(roll, rate,
                     RollDrop<VS::Items::LootedShield, VS::Items::ShieldLoadout,
                              &VS::Items::RollEnemyShieldDrop>);
}

TEST_CASE("Armor drops preserve properties at every original rate boundary",
          "[combat][loot][equipment-drops]") {
  const int roll = GENERATE(Catch::Generators::range(0, 255));
  const int rate = GENERATE_COPY(0, roll, roll + 1, 255);
  CheckEquipmentRoll(roll, rate, RollArmorDrop);
}

TEST_CASE("Accessory drops preserve properties at every original rate boundary",
          "[combat][loot][equipment-drops]") {
  const int roll = GENERATE(Catch::Generators::range(0, 255));
  const int rate = GENERATE_COPY(0, roll, roll + 1, 255);
  CheckEquipmentRoll(
      roll, rate,
      RollDrop<VS::Items::LootedArmor, VS::Items::AccessorySpawnLoadout,
               &VS::Items::RollEnemyAccessoryDrop>);
}

TEST_CASE("Six limb rolls retain only the first two successful armor drops",
          "[combat][loot][equipment-drops]") {
  const int present = GENERATE(0, 1, 2, 3, 0x15, 0x3F);
  const int eligible = GENERATE(0, 0x2A, 0x3F);
  EnemyLootFixture fixture;
  VS::Core::Random expected;
  for (int index = 0; index < 3; ++index) expected.Next(255);
  std::vector<int> selected;
  for (int index = 0; index < 6; ++index) {
    auto& source = fixture.stats.limbs[index].armor;
    if ((present & (1 << index)) != 0) {
      source.armor = EquipmentDropPart(static_cast<std::uint16_t>(149 + index));
      expected.Next(255);
    }
    if ((eligible & (1 << index)) != 0) {
      source.drop_rate = 255;
      if (source.armor.id != 0 && selected.size() < 2) {
        selected.push_back(index);
      }
    }
  }
  fixture.Queue();
  CHECK((VS::Items::lootListHead != nullptr) == !selected.empty());
  if (VS::Items::lootListHead != nullptr) {
    const auto& loot = VS::Items::lootListHead->loot;
    for (std::size_t index = 0; index < selected.size(); ++index) {
      CheckEquipmentDrop(loot.armor[index],
                         fixture.stats.limbs[selected[index]].armor);
    }
    if (selected.size() == 1) CheckEmptyDrop(loot.armor[1]);
  }
  fixture.random.CheckSequence(expected);
  fixture.CheckCleared();
}

TEST_CASE("Armor and accessory claims honor the original shared bag capacity",
          "[combat][loot][equipment-drops]") {
  const int count = GENERATE(0, 15, 16);
  const int id = GENERATE(149, 237);
  const bool transfer = GENERATE(false, true);
  LootInventoryFixture fixture;
  auto& target = fixture.Target();
  ClearInventory(target);
  ClearInventory(fixture.source);
  const auto part = EquipmentDropPart(static_cast<std::uint16_t>(id));
  const auto armor =
      NativeDropPart<items::ArmorItem>(part, items::WriteInventoryArmorStats);
  const auto incoming = InventoryValue(fixture.source.Add(armor));
  for (int index = 0; index < count; ++index) {
    InventoryValue(target.Add(test_items::InventoryArmor(150)));
  }
  const bool fits = count < target.Policy().Capacity(InventoryTable::kArmor);
  auto expected = target.State();
  const auto source_before = fixture.source.State();
  const auto held = HeldHandles(target);
  CHECK(loot_menu::CanClaimStagedItem(target, incoming, fixture.source)
            .has_value() == fits);
  EquipmentLootFixture::CheckInventory(target, expected);
  const auto received =
      transfer ? loot_menu::ClaimStagedItem(target, incoming, fixture.source)
               : inventory::CopyLiveItem(target, incoming, fixture.source);
  CHECK(received.has_value() == fits);
  if (fits) {
    expected.armor.push_back({static_cast<std::uint16_t>(count), armor});
  }
  EquipmentLootFixture::CheckInventory(target, expected);
  EquipmentLootFixture::CheckInventory(
      fixture.source,
      transfer && fits ? items::InventoryState{} : source_before);
  CheckHeldHandles(target, held);
  CHECK(fixture.source.Check(incoming).has_value() == (!transfer || !fits));
}

TEST_CASE(
    "Equipment loot staging preserves rows and refreshes bag availability",
    "[combat][loot][equipment-drops]") {
  const int difficulty = GENERATE(0, 1);
  const int flags = GENERATE(0, 1, 2, 3);
  const int armor_count = GENERATE(0, 15, 16);
  EquipmentStagingFixture fixture;
  VS::State::stateFlags.difficulty = static_cast<char>(difficulty);
  for (int index = 0; index < armor_count; ++index) {
    InventoryValue(fixture.Target().Add(test_items::InventoryArmor(150)));
  }
  fixture.Stage(flags);
  const bool allowed = (flags & (difficulty + 1)) != 0;
  REQUIRE(VS::Menu::Loot::lootListCount == (allowed ? 5 : 0));
  if (allowed) {
    fixture.Claim(armor_count);
    fixture.CheckWeaponParts();
    fixture.CheckShieldParts();
  } else {
    CHECK(fixture.source.State() == items::InventoryState{});
  }
  VS::Core::Random expected;
  for (int index = 0; index < 5; ++index) expected.Next(255);
  fixture.random.CheckSequence(expected);
  fixture.CheckCleared();
}

TEST_CASE("Loot staging uses every slot of the original inventory capacities",
          "[combat][loot][staging-capacity]") {
  const int category = GENERATE(0, 1, 2, 3, 4, 5, 6);
  EnemyLootFixture fixture;
  const auto loot = EquipmentBundle(0);
  const auto table =
      inventory::TableForCategory(static_cast<items::ItemCategory>(category));
  if (!table) FAIL("fixture category has no inventory table");
  const auto capacity = fixture.source.Policy().Capacity(*table);
  const std::array<std::optional<ItemHandle> (*)(const items::BattleLoot&), 7>
      stage{[](const items::BattleLoot& value) {
              return VS::Menu::Loot::Live::StageWeapon(&value.weapon);
            },
            [](const items::BattleLoot& value) {
              return VS::Menu::Loot::Live::StageBlade(&value.blade.blade);
            },
            [](const items::BattleLoot& value) {
              return VS::Menu::Loot::Live::StageGrip(&value.grip.grip);
            },
            [](const items::BattleLoot& value) {
              return VS::Menu::Loot::Live::StageShield(&value.shield);
            },
            [](const items::BattleLoot& value) {
              return VS::Menu::Loot::Live::StageArmor(&value.armor[0].armor);
            },
            [](const items::BattleLoot& value) {
              return VS::Menu::Loot::Live::StageGem(&value.gem.gem);
            },
            [](const items::BattleLoot& value) {
              return VS::Menu::Loot::Live::StageMiscItem(&value.misc[0]);
            }};
  std::vector<ItemHandle> staged;
  for (std::size_t index = 0; index < capacity; ++index) {
    CAPTURE(category, index);
    const auto item = stage[category](loot);
    if (!item) FAIL("staging refused an available native slot");
    staged.push_back(*item);
    CHECK(item->slot == index);
    CHECK(item->table == *table);
    CHECK(std::cmp_equal(
        VS::Items::Inventory::CountLiveItems(category, &fixture.source),
        index + 1));
    CheckHeldHandles(fixture.source, staged);
  }
  const auto full = fixture.source.State();
  CHECK_FALSE(stage[category](loot));
  EquipmentLootFixture::CheckInventory(fixture.source, full);
  CheckHeldHandles(fixture.source, staged);
}

TEST_CASE("Composite loot staging preflights all component storage",
          "[combat][loot][staging-capacity]") {
  const bool shield = GENERATE(false, true);
  const int parents = GENERATE(0, 7, 8);
  const int blades = GENERATE_COPY(shield ? 0 : parents, 15, 16);
  const int grips = GENERATE_COPY(shield ? 0 : parents, 15, 16);
  const int gems = GENERATE(0, 45, 46, 47, 48);
  const unsigned sockets = GENERATE(0U, 1U, 2U, 3U, 4U, 5U, 6U, 7U);
  const int attached = std::popcount(sockets);
  EnemyLootFixture fixture;
  EquipmentLootFixture::FillTarget(fixture.source, shield,
                                   {parents, blades, grips, gems});
  const auto loot = EquipmentBundle(sockets);
  const auto before = fixture.source.State();
  const auto held = HeldHandles(fixture.source);
  const auto input_before = loot;
  const auto& policy = fixture.source.Policy();
  const bool fits =
      parents < policy.Capacity(shield ? InventoryTable::kShield
                                       : InventoryTable::kWeapon) &&
      gems + attached <= policy.Capacity(InventoryTable::kGem) &&
      (shield || (blades < policy.Capacity(InventoryTable::kBlade) &&
                  grips < policy.Capacity(InventoryTable::kGrip)));
  const auto result = shield ? VS::Menu::Loot::Live::StageShield(&loot.shield)
                             : VS::Menu::Loot::Live::StageWeapon(&loot.weapon);
  CHECK(result.has_value() == fits);
  CHECK(loot == input_before);
  if (!fits) EquipmentLootFixture::CheckInventory(fixture.source, before);
  CheckHeldHandles(fixture.source, held);
  if (result) {
    CHECK(result->slot == parents);
    EquipmentLootFixture::CheckAssembly(fixture.source, *result);
  }
  CHECK(VS::Items::Inventory::CountLiveItems(
            static_cast<int>(VS::Items::ItemCategory::kGem), &fixture.source) ==
        gems + (fits ? attached : 0));
}

TEST_CASE(
    "Oversized enemy armor batches retain deferred loot without duplicates",
    "[combat][loot][staging-capacity]") {
  const bool claim_first = GENERATE(false, true);
  EquipmentStagingFixture fixture;
  fixture.QueueArmorBatch();
  VS::Menu::Loot::Live::BuildStagedInventory(VS::Items::lootListHead);
  REQUIRE(VS::Menu::Loot::lootListCount == 16);
  std::vector<int> seen;
  fixture.CollectArmorPage(seen, claim_first);
  fixture.AdvanceArmorPage(claim_first);
  fixture.CollectArmorPage(seen, true);
  fixture.CheckArmorBatchComplete(seen);
}

TEST_CASE("Pending loot pages reset safely before source release and reopen",
          "[combat][loot][staging-capacity]") {
  EquipmentStagingFixture fixture;
  fixture.QueueArmorBatch();
  VS::Menu::Loot::Live::BuildStagedInventory(VS::Items::lootListHead);
  REQUIRE(VS::Menu::Loot::lootListCount == 16);
  const auto first = VS::Items::lootListHead->loot;
  VS::Menu::Loot::Live::ResetPaging();
  CHECK(VS::Menu::Loot::Live::AdvanceStagedInventory() == 0);
  CHECK(VS::Items::lootListHead->loot == first);
  VS::Menu::Loot::Live::BuildStagedInventory(VS::Items::lootListHead);
  REQUIRE(VS::Menu::Loot::lootListCount == 16);
  fixture.CheckCleared();
  CHECK(VS::Menu::Loot::Live::AdvanceStagedInventory() == 0);

  fixture.stats = {};
  fixture.SetGuaranteed(1);
  fixture.Queue();
  VS::Menu::Loot::Live::BuildStagedInventory(VS::Items::lootListHead);
  fixture.DeliverRows(1);
  CHECK(VS::Menu::Loot::Live::AdvanceStagedInventory() == 0);
  fixture.CheckCleared();
}

TEST_CASE("Single chest loot remains intact when staging is abandoned",
          "[combat][loot][staging-capacity]") {
  EnemyLootFixture fixture;
  VS::Items::BattleLoot chest{};
  chest.misc[0] = {3, MiscValue(323, 2)};
  chest.misc[1] = {3, MiscValue(467, 1)};
  VS::Menu::Framework::SetSessionLootEntry(&chest);
  const auto before = chest;
  VS::Menu::Loot::Live::BuildStagedInventory(nullptr);
  REQUIRE(VS::Menu::Loot::lootListCount == 2);
  CHECK(VS::Menu::Loot::Live::AdvanceStagedInventory() == 0);
  VS::Menu::Loot::Live::ResetPaging();
  CHECK(chest == before);
  VS::Menu::Loot::Live::BuildStagedInventory(nullptr);
  fixture.DeliverRows(2);
  CHECK(chest == before);
}

TEST_CASE("Loot menu cancellation retains the page until positive confirmation",
          "[combat][loot][staging-capacity][loot-paging-ui]") {
  LootPagingMenuFixture fixture;
  fixture.QueueArmorBatch();
  VS::Menu::Loot::Live::BuildStagedInventory(VS::Items::lootListHead);
  const auto before = fixture.source.State();
  const auto queued = VS::Items::lootListHead->loot;
  fixture.OpenLeaveConfirmation();
  fixture.Step(VS::Input::Cross);
  CHECK(VS::Menu::Loot::lootListCount == 16);
  EquipmentLootFixture::CheckInventory(fixture.source, before);
  CHECK(VS::Items::lootListHead->loot == queued);
  fixture.SettleRows();
  fixture.Step();
  fixture.OpenLeaveConfirmation();
  fixture.Step(VS::Input::Up);
  fixture.Step(VS::Input::Circle);
  fixture.CheckNextArmorPage();
}

TEST_CASE("Loot menu take-all advances only after the current claims finish",
          "[combat][loot][staging-capacity][loot-paging-ui]") {
  LootPagingMenuFixture fixture;
  fixture.QueueArmorBatch();
  VS::Menu::Loot::Live::BuildStagedInventory(VS::Items::lootListHead);
  fixture.Step(VS::Input::Square);
  CHECK(VS::Menu::Loot::lootListCount == 16);
  for (int tick = 0; tick < 10 && VS::Menu::Loot::lootListCount != 8; ++tick) {
    fixture.Step();
  }
  REQUIRE(VS::Menu::Loot::lootListCount == 8);
  fixture.CheckClaims(16, 16);
  ClearInventory(fixture.Target());
  VS::Menu::Loot::Live::RefreshClaimableRows();
  fixture.Step(VS::Input::Square);
  int result = 0;
  for (int tick = 0; tick < 10 && result == 0; ++tick) {
    result = fixture.Tick();
  }
  CHECK(result == 1);
  fixture.CheckClaims(24, 8);
}

TEST_CASE("Loot menu cannot abandon a key while another page is pending",
          "[combat][loot][staging-capacity][loot-paging-ui]") {
  LootPagingMenuFixture fixture;
  fixture.QueueArmorBatch();
  VS::Items::lootListHead->loot.misc[0] = {3, {"sigil.lily-sigil", 1}};
  VS::Menu::Loot::Live::BuildStagedInventory(VS::Items::lootListHead);
  REQUIRE(VS::Menu::Loot::lootListCount == 17);
  const auto before = fixture.source.State();
  const auto queued = VS::Items::lootListHead->loot;
  CHECK(fixture.Tick(VS::Input::Cross) == 0);
  CHECK(fixture.Tick() == 0);
  REQUIRE(VS::Menu::LiveInformationHelp() != nullptr);
  CHECK(fixture.Tick(VS::Input::Cross) == 0);
  CHECK(VS::Menu::Loot::lootListCount == 17);
  EquipmentLootFixture::CheckInventory(fixture.source, before);
  CHECK(VS::Items::lootListHead->loot == queued);
  CHECK(VS::Menu::Loot::lootClaimed == 0);
}
