#include "Diagnostics/PlayerObservation.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <format>
#include <ranges>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>

#include "Actors/ActorRecord.hpp"
#include "Actors/ActorSpawningLive.hpp"
#include "Actors/ActorStateLive.hpp"
#include "Actors/Location.hpp"
#include "Actors/Movement.hpp"
#include "Battle/AbilitiesLive.hpp"
#include "Battle/AbilityState.hpp"
#include "Battle/Action.hpp"
#include "Battle/ActionCatalogLive.hpp"
#include "Battle/ActionCostsLive.hpp"
#include "Battle/ActionFlow.hpp"
#include "Battle/ActionMenu.hpp"
#include "Battle/ActionResolution.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/ActionRecords.hpp"
#include "Battle/Ai/ActorState.hpp"
#include "Battle/Ai/ActorStateStore.hpp"
#include "Battle/Ai/AiState.hpp"
#include "Battle/Damage.hpp"
#include "Battle/EncounterHooks.hpp"
#include "Battle/LearningLive.hpp"
#include "Battle/StatusCatalogLive.hpp"
#include "Battle/TargetingLive.hpp"
#include "Battle/TargetingState.hpp"
#include "Content/DataStore.hpp"
#include "Content/NativeText.hpp"
#include "Content/RoomGameplay.hpp"
#include "Content/RoomNavigation.hpp"
#include "Core/Text/TextCode.hpp"
#include "Diagnostics/GameplayTrace.hpp"
#include "Event/ScriptVmLiveState.hpp"
#include "Field/ChestInteractionsLive.hpp"
#include "Field/CollisionMapLive.hpp"
#include "Field/CollisionSampling.hpp"
#include "Field/DoorRecord.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/Interactions.hpp"
#include "Field/LoadedRoom.hpp"
#include "Input/ControllerLive.hpp"
#include "Items/InventoryLive.hpp"
#include "Items/LootLive.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/BreakArts.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/OwnedScreensLive.hpp"
#include "Menu/Inventory/ItemListRows.hpp"
#include "Menu/Loot/LootScreen.hpp"
#include "Menu/Magic.hpp"
#include "State/ScriptFlagsLive.hpp"
#include "State/Timers.hpp"

using VS::Core::Math::SVECTOR;

using VS::Battle::ActionRequestRecord;
using VS::Battle::ActionState;
using VS::Battle::kActionTypeSpell;
using VS::Battle::kWarlockSpellAvalanche;
using VS::Battle::kWarlockSpellExplosion;
using VS::Battle::kWarlockSpellFlameSphere;
using VS::Battle::kWarlockSpellGaeaStrike;
using VS::Battle::kWarlockSpellMeteor;
using VS::Battle::kWarlockSpellRadialSurge;
using VS::Battle::kWarlockSpellThunderburst;

namespace VS::Game {
namespace {
constexpr int kFootprintClearFlag = 4;

// The current room's collision grid; null when no room is loaded, it has no
// collision or its records were refused.
const VS::Field::CollisionMapHeader* LiveCollisionGrid() {
  const VS::Field::RoomInstance* const room = VS::Field::CurrentRoomInstance();
  if (room == nullptr || !room->heights || !room->heights->Header()) {
    return nullptr;
  }
  return &*room->heights->Header();
}

// Whether a cell's passability is one room content can author: a door toggle
// can also leave the runtime-only kToggled states.
bool KnownPassability(const VS::Content::RoomTileCell& cell) {
  return cell.passability <= VS::Content::RoomPassability::kClosed;
}
void InspectActorActions(const VS::Battle::Actor& actor,
                         const VS::Battle::ActorStats& stats,
                         PlayerActorObservation& snapshot) {
  for (std::size_t limb = 0; limb < stats.limbs.size(); ++limb) {
    const auto count = VS::Actors::LiveActorLimbActionCount(&actor, limb);
    if (!count) {
      throw std::runtime_error("diagnostic actor action list is unavailable");
    }
    for (std::size_t index = 0; index < *count; ++index) {
      const auto action = VS::Actors::LiveActorLimbAction(&actor, limb, index);
      if (!action) {
        throw std::runtime_error("diagnostic actor action slot is unavailable");
      }
      if (action->action_id == 0) continue;
      if (action->action_id < 0) {
        throw std::runtime_error("diagnostic actor action ID is negative");
      }
      const auto* const rule = VS::Battle::LiveActionRule(action->action_id);
      if (rule == nullptr) {
        throw std::runtime_error(
            "diagnostic actor action has no published catalog rule");
      }
      if (std::ranges::find(snapshot.action_ids, action->action_id) !=
          snapshot.action_ids.end()) {
        continue;
      }
      snapshot.action_ids.push_back(action->action_id);
      if (rule->kind == kActionTypeSpell) {
        snapshot.spell_action_ids.push_back(action->action_id);
      }
    }
  }
}

PlayerActorObservation InspectPlayerActor(
    const EncounterActorState& base,
    const VS::Battle::Ai::ActorStateStore& ai_states) {
  PlayerActorObservation snapshot;
  static_cast<EncounterActorState&>(snapshot) = base;
  const int slot = base.slot;
  const auto* actor = VS::Battle::actors[slot];
  if (actor == nullptr || actor->stats == nullptr) {
    throw std::runtime_error("diagnostic actor vanished within a frame");
  }
  const auto& stats = *actor->stats;
  if (VS::Actors::actorRecords[slot] != nullptr) {
    snapshot.model = VS::Actors::actorRecords[slot]->model_id;
  }
  snapshot.status_immunities =
      static_cast<std::uint32_t>(stats.status_immunities);
  InspectActorActions(*actor, stats, snapshot);
  snapshot.base_attack_type = stats.weapon.action_type;
  snapshot.shield_pp = stats.shield.current_pp;
  snapshot.weapon_pp = stats.weapon.current_pp;
  // Original 7CD68.c:437 reads this four-byte range shape without modifying it.
  constexpr int kRangeUnit = 32;
  VS::Battle::Ai::ActionRangeShape range{};
  range.range_y =
      std::bit_cast<char>(static_cast<std::uint8_t>(stats.current_range_y));
  range.range_z =
      std::bit_cast<char>(static_cast<std::uint8_t>(stats.current_range_z));
  range.shape = stats.current_attack_shape;
  range.angle = stats.current_attack_shape_angle;
  snapshot.weapon_range = {
      {static_cast<int>(stats.current_range) * kRangeUnit,
       static_cast<int>(stats.current_range_y) * kRangeUnit,
       static_cast<int>(stats.current_range_z) * kRangeUnit},
      static_cast<int>(stats.current_attack_shape),
      static_cast<int>(stats.current_attack_shape_angle),
      VS::Battle::LiveCalculateRangeShapeExtent(&range)};
  if (const auto* ai = ai_states.Find(VS::Actors::LiveActorIdentity(actor));
      ai != nullptr) {
    constexpr unsigned kHostileRelation = 3;
    const auto& relation = ai->relations[0];
    snapshot.relation_to_player = static_cast<int>(relation.classification);
    snapshot.relation_active = relation.active != 0;
    snapshot.player_visible = relation.visible != 0;
    snapshot.hostile_to_player = relation.classification == kHostileRelation;
  }
  return snapshot;
}

std::string InspectGameText(std::span<const std::byte> bytes) {
  constexpr std::string_view kLetters =
      "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
  std::string result;
  for (std::size_t index = 0; index < bytes.size(); ++index) {
    const auto value = std::to_integer<unsigned char>(bytes[index]);
    if (value == VS::Core::TextCode::kTerminator) break;
    if (value >= VS::Core::TextCode::kChunkSize) {
      if (++index >= bytes.size()) break;
    } else if (value < kLetters.size()) {
      result += kLetters[value];
    } else if (value == VS::Core::TextCode::kSpace) {
      result += ' ';
    } else if (value == VS::Core::TextCode::kHyphen) {
      result += '-';
    } else {
      result += std::format("[{:02X}]", value);
    }
  }
  return result;
}

// Ranks _warlockMagicMenu offers for a learned spell (MENU0.PRG 84.c:164,
// HandleInput and LevelledSpellInit): a levelled spell with its LV2 action
// unlocked opens the rank selector with 2..4 rows; anything else casts as is.
int WarlockSpellRankCount(int action) {
  constexpr std::array kLevelledSpells{
      kWarlockSpellExplosion,   kWarlockSpellThunderburst,
      kWarlockSpellFlameSphere, kWarlockSpellGaeaStrike,
      kWarlockSpellAvalanche,   kWarlockSpellRadialSurge,
      kWarlockSpellMeteor};
  if (std::ranges::find(kLevelledSpells, action) == kLevelledSpells.end() ||
      !VS::Battle::LiveActionUnlocked(action + 1)) {
    return 1;
  }
  if (!VS::Battle::LiveActionUnlocked(action + 2)) return 2;
  constexpr int kThirdRank = 3;
  constexpr int kFourthRank = 4;
  return VS::Battle::LiveActionUnlocked(action + kThirdRank) ? kFourthRank
                                                             : kThirdRank;
}

void InspectActionOptions(PlayerObservationState& state) {
  const auto* player = VS::Battle::actors[0];
  if (player == nullptr || player->stats == nullptr ||
      VS::Battle::actionState == nullptr) {
    return;
  }
  const auto append = [&](const auto& ids, std::size_t count,
                          std::string_view family) {
    if (count > std::size(ids)) {
      throw std::runtime_error("action inspection exceeds the native list");
    }
    int menu_order = 0;
    for (std::size_t index = 0; index < count; ++index) {
      const auto id = static_cast<unsigned char>(ids[index]);
      if (id == 0 || !VS::Battle::LiveActionUnlocked(id)) continue;
      const int ranks = family == "warlock" ? WarlockSpellRankCount(id) : 1;
      for (int rank = 0; rank < ranks; ++rank) {
        const int action = id + rank;
        const auto& rule = VS::Battle::RequireLiveActionRule(action);
        const auto* name = VS::Battle::LiveActionName(action);
        if (name == nullptr) {
          throw std::runtime_error("observed action has no catalog name");
        }
        state.action_options.push_back(
            {action, InspectGameText(*name), std::string(family), menu_order,
             static_cast<int>(rule.kind), static_cast<int>(rule.cost),
             VS::Battle::LiveActorActionRestrictionFlags(0, action),
             static_cast<std::uint16_t>(rule.behavior &
                                        Content::kBehaviorAiMask),
             rank, ranks});
      }
      ++menu_order;
    }
  };
  // Counts are the original menu loops, not the overbroad SDK array extents.
  constexpr std::size_t kWarlockRows = 18, kShamanRows = 6;
  constexpr std::size_t kSorcererRows = 18, kEnchanterRows = 8;
  constexpr std::size_t kBattleAbilityRows = 14;
  append(VS::Menu::Magic::warlockSpellIds, kWarlockRows, "warlock");
  append(VS::Menu::Magic::shamanSpellIds, kShamanRows, "shaman");
  append(VS::Menu::Magic::sorcererSpellIds, kSorcererRows, "sorcerer");
  append(VS::Menu::Magic::enchanterSpellIds, kEnchanterRows, "enchanter");
  append(VS::Battle::chainAbilityActionIds, kBattleAbilityRows, "chain");
  append(VS::Battle::defenseAbilityActionIds, kBattleAbilityRows, "defense");

  if (VS::Battle::characterState == nullptr) {
    throw std::runtime_error(
        "Break Art inspection requires the live character state");
  }
  const auto weapon_type =
      VS::Menu::break_arts::MenuWeaponTypeFromEquippedCategory(
          VS::Battle::characterState->equipped_weapon_category);
  if (!weapon_type) {
    throw std::runtime_error(
        "Break Art inspection has no equipped weapon category");
  }
  int menu_order = 0;
  for (int tier = 1; tier <= 4; ++tier) {
    const auto action = VS::Battle::LiveBreakArtAction(
        VS::Menu::break_arts::LearningCategory(*weapon_type), tier);
    if (!action) {
      throw std::runtime_error(
          "Break Art inspection has no learning-catalog action");
    }
    if (!VS::Battle::LiveActionUnlocked(*action)) continue;
    const auto* const rule = VS::Battle::LiveActionRule(*action);
    if (rule == nullptr) {
      throw std::runtime_error(
          "Break Art inspection has no published action rule");
    }
    state.action_options.push_back(
        {.id = *action,
         .name = rule->name,
         .family = "break-art",
         .menu_order = menu_order++,
         .type = rule->kind,
         .cost = static_cast<int>(rule->cost),
         .restrictions =
             VS::Battle::LiveActorActionRestrictionFlags(0, *action),
         .ai_flags = rule->behavior & VS::Content::kBehaviorAiMask,
         .rank = 0,
         .rank_count = 1});
  }
}

void InspectItemOptions(PlayerObservationState& state) {
  const auto* player = VS::Battle::actors[0];
  if (player == nullptr || player->stats == nullptr) return;
  if (state.items.empty()) return;
  const auto& inventory = Items::LiveInventory();
  for (const auto& item : state.items) {
    if (item.count <= 0) continue;
    const auto ref = item.definition.empty()
                         ? inventory.Items().FindLegacy(item.id)
                         : inventory.Items().Find(item.definition);
    const auto* definition = ref ? inventory.Items().Get(*ref) : nullptr;
    if (definition == nullptr) {
      throw std::runtime_error("observed item definition is missing");
    }
    if (definition->use_action.empty()) continue;
    const auto base = Battle::LiveActionRuntimeIndex(definition->use_action);
    if (!base) throw std::runtime_error("observed item use action is missing");
    const int action =
        Menu::Inventory::RankedItemAction(*base, Battle::LiveActionUnlocked);
    const auto* rule = VS::Battle::LiveActionRule(action);
    const auto* name = VS::Battle::LiveActionName(action);
    if (rule == nullptr || name == nullptr) {
      throw std::runtime_error(
          "observed item action exceeds the action catalog");
    }
    const Content::ActionHit hit = Content::HitAt(*rule, 0);
    state.item_options.push_back(
        {item.id, action, item.count, InspectGameText(*name),
         VS::Battle::LiveActorActionRestrictionFlags(0, action),
         static_cast<int>(hit.effect), static_cast<int>(hit.stat_calculator),
         static_cast<int>(hit.stat_factor)});
  }
}

void InspectItemMenuRow(EncounterMenuRowState& row) {
  const auto& inventory = Items::LiveInventory();
  const auto& order = inventory.State().order.misc;
  if (row.index < 0 || static_cast<std::size_t>(row.index) >= order.size()) {
    throw std::runtime_error("item menu row exceeds inventory index storage");
  }
  const auto handle = inventory.HandleAt(
      Items::InventoryTable::kMisc, order[static_cast<std::size_t>(row.index)]);
  const auto* item = handle ? inventory.Misc(*handle) : nullptr;
  if (item == nullptr) {
    throw std::runtime_error(
        "item menu row has an invalid native inventory index");
  }
  const auto reference = inventory.Items().Find(item->definition);
  const auto* definition =
      reference ? inventory.Items().Get(*reference) : nullptr;
  if (definition == nullptr) {
    throw std::runtime_error("item menu row has no inventory definition");
  }
  row.item_id = definition->legacy_id.value_or(0);
  row.item_definition = definition->legacy_id ? std::string{} : definition->id;
  row.item_count = item->count;
}

std::string InspectNativeLabel(std::span<const Content::TextToken> text) {
  std::string result;
  for (const auto& token : text) {
    if (token.kind == Content::TextTokenKind::kGlyph) result += token.identity;
    if (token.kind == Content::TextTokenKind::kSpacing && token.advance != 0) {
      result += ' ';
    }
  }
  return result;
}

std::string InspectListLabel(std::size_t index,
                             const VS::Menu::Framework::ItemText& row) {
  const auto& labels = VS::Menu::Framework::SessionState().main_menu.list_text;
  if (index >= labels.size() || labels[index].name.empty()) {
    return InspectGameText(std::as_bytes(std::span(row.name)));
  }
  if (!labels[index].name_markup.empty()) {
    const auto text =
        Content::ParseNativeText(labels[index].name_markup, labels[index].name);
    if (!text) throw std::runtime_error(text.error());
    return InspectNativeLabel(*text);
  }
  const auto* store = Content::DataStore::Get();
  if (!store || !store->SaveText()) {
    throw std::runtime_error("menu inspection needs the native text catalog");
  }
  const auto text = store->SaveText()->catalog.Find(labels[index].name);
  if (!text) throw std::runtime_error(text.error());
  return InspectNativeLabel(*text);
}

EncounterMenuState InspectPlayerMenu(const EncounterState& state) {
  EncounterMenuState result;
  constexpr unsigned kMenuControl = 5, kMenuIdMask = 0x3F;
  constexpr unsigned kCombatControl = 2, kAbilityUnlockPhase = 14,
                     kLootPhase = 12;
  constexpr unsigned kEventControl = 3;
  // Field_BeginChestInteraction / Field_OpenChestContents (BATTLE.PRG
  // func_80074050 / func_800743E0) open the same loot menu at mode 9, flow 3.
  constexpr unsigned kChestControl = 9, kChestContentsPhase = 3;
  constexpr unsigned kSubmenuStateMask = 0xF;
  constexpr int kMainMenuEntries = 10;
  result.event_owned = state.control_mode == kEventControl &&
                       VS::Event::isMenuTransitionActive != 0;
  if ((state.control_mode != kMenuControl && !result.event_owned &&
       !(state.control_mode == kCombatControl &&
         (state.action_phase == kAbilityUnlockPhase ||
          state.action_phase == kLootPhase)) &&
       !(state.control_mode == kChestControl &&
         state.action_phase == kChestContentsPhase)) ||
      VS::Menu::Framework::SessionWorkspace().rows.empty()) {
    return result;
  }
  result.available = true;
  result.loading = VS::Menu::Framework::SessionState().control.loading != 0;
  result.shortcut = VS::Menu::Framework::SessionState().shortcut_invoked;
  if ((state.menu_state & kMenuIdMask) == kLootPhase) {
    result.loot_input_ready =
        VS::Menu::Loot::ScreenControls().controls_enabled != 0;
    result.loot_count = VS::Menu::Loot::lootListCount;
  }
  result.selected_menu = static_cast<int>(state.menu_state & kMenuIdMask);
  result.submenu_phase = static_cast<unsigned char>(
      VS::Menu::Framework::SessionState()
          .submenu_states[state.menu_state & kSubmenuStateMask]);
  result.selected_row = state.menu_highlighted_row;
  result.list_phase =
      VS::Menu::Framework::SessionState().main_menu.items_list_row;
  if (const auto* abilities =
          VS::Menu::Framework::LiveBattleAbilitiesScreen()) {
    const auto& rows = abilities->ability_rows;
    result.assignment_phase = static_cast<int>(rows.menu_state);
    result.assignment_type = static_cast<int>(rows.type);
    result.assignment_selected = rows.cursor.highlighted + rows.cursor.first;
  }
  // The rank selector's cursor and row count (menu memories 12 and 13) persist
  // after the selector closes; consumers pair them with a levelled option.
  constexpr int kRankCursorMemory = 12;
  constexpr int kRankCountMemory = 13;
  result.spell_level = VS::Menu::Framework::SessionMenuMemory()
                           .cursor_memories[kRankCursorMemory];
  result.spell_level_count = VS::Menu::Framework::SessionMenuMemory()
                                 .cursor_memories[kRankCountMemory];
  if (result.selected_menu == 0) {
    for (int index = 0; index < kMainMenuEntries; ++index) {
      if ((VS::Input::LiveSettings().menu_flags & (1u << index)) == 0) continue;
      const auto& row = VS::Menu::Framework::SessionWorkspace()
                            .rows[static_cast<std::size_t>(index)];
      result.rows.push_back(
          {index,
           InspectGameText(std::as_bytes(VS::Menu::Framework::MenuRowText(
               VS::Menu::Framework::SessionState(), row))),
           row.unselectable != 0, row.selected != 0});
      if (row.selected != 0) result.selected_row = index;
    }
  } else if (!result.loading &&
             VS::Menu::Framework::SessionItemRows().items != nullptr) {
    const int count =
        VS::Menu::Framework::SessionState().main_menu.sub_menu_row_count;
    if (count < 0 || static_cast<std::size_t>(count) >
                         VS::Menu::Framework::SessionItemRows().count) {
      throw std::runtime_error("menu inspection exceeds its owned row list");
    }
    const auto* text = VS::Menu::Framework::SessionItemRows().items;
    for (int index = 0; index < count; ++index) {
      result.rows.push_back(
          {static_cast<int>(index),
           InspectListLabel(static_cast<std::size_t>(index), text[index]),
           (text[index].flags & VS::Menu::Framework::kRowDisabled) != 0,
           static_cast<int>(index) == result.selected_row});
      constexpr int kInventoryMenu = 4, kItemShortcut = 5, kInputReady = 17;
      if (result.selected_menu == kInventoryMenu &&
          result.shortcut == kItemShortcut &&
          result.list_phase == kInputReady) {
        InspectItemMenuRow(result.rows.back());
      }
    }
  }
  return result;
}

void InspectIncomingEffect(const ActionState& action,
                           const ActionRequestRecord& queued,
                           EncounterReactionTimingState& snapshot) {
  constexpr unsigned kHpDamage = 1, kCombinedDamage = 3;
  const auto incoming_id = action.selection.action_id;
  if (const auto* rule = VS::Battle::LiveActionRule(incoming_id)) {
    snapshot.incoming_type = rule->kind;
    snapshot.incoming_cost = static_cast<int>(rule->cost);
    snapshot.incoming_affinity =
        static_cast<unsigned char>(action.selection.affinity);
  }
  if (queued.target_count > std::size(queued.targets)) {
    throw std::runtime_error(
        "reaction inspection exceeds native target storage");
  }
  for (unsigned index = 0; index < queued.target_count; ++index) {
    const auto& hit = queued.targets[index];
    if (hit.targets_position != 0 || hit.target.target_actor != 0) continue;
    if (hit.hp_effect == kHpDamage || hit.hp_effect == kCombinedDamage) {
      snapshot.incoming_hp_damage +=
          std::max(0, static_cast<int>(hit.target.hp));
    }
    if (hit.mp_effect == kHpDamage || hit.mp_effect == kCombinedDamage) {
      snapshot.incoming_mp_damage +=
          std::max(0, static_cast<int>(hit.target.mp));
    }
    snapshot.incoming_statuses |=
        static_cast<std::uint32_t>(hit.remove_statuses);
  }
}

void InspectReactionEligibility(EncounterReactionTimingState& snapshot) {
  const auto present = [](int slot) {
    return slot >= 0 && slot < EncounterLimits::kActorSlots &&
           VS::Battle::actors[slot] != nullptr &&
           VS::Battle::actors[slot]->stats != nullptr;
  };
  if (!present(snapshot.source_actor) || !present(snapshot.target_actor) ||
      VS::Battle::characterState == nullptr ||
      VS::Battle::characterState->stats == nullptr) {
    snapshot.eligibility_status = "actor_state_unavailable";
    return;
  }
  snapshot.eligibility_status = "evaluated";
  const auto& mapped = snapshot.source_actor == 0 ? snapshot.chain_actions
                                                  : snapshot.defense_actions;
  for (std::size_t slot = 0; slot < mapped.size(); ++slot) {
    if (mapped[slot] == 0) continue;
    if (VS::Battle::LiveActionRule(mapped[slot]) == nullptr) {
      snapshot.eligibility_status = "invalid_equipped_action";
      snapshot.eligible.fill(false);
      return;
    }
    snapshot.eligible[slot] = VS::Battle::LiveCanTriggerBattleAbility(
                                  static_cast<int>(slot) + 1) != 0;
  }
}

EncounterReactionTimingState InspectReactionTiming(
    const EncounterState& state) {
  EncounterReactionTimingState snapshot;
  snapshot.tick_speed = VS::State::tickSpeed;
  snapshot.story_timing = VS::State::LiveScriptFlag(1) != 0;
  for (std::size_t slot = 0; slot < snapshot.chain_actions.size(); ++slot) {
    snapshot.chain_actions[slot] = static_cast<unsigned char>(
        VS::Input::LiveSettings().mapped_chain_abilities[slot]);
    snapshot.defense_actions[slot] = static_cast<unsigned char>(
        VS::Input::LiveSettings().mapped_defense_abilities[slot]);
  }
  constexpr unsigned kAbilityTimingPhase = 7, kQueueIndexMask = 3;
  if (VS::Battle::actionState == nullptr) return snapshot;
  const auto& action = *VS::Battle::actionState;
  snapshot.active =
      state.control_mode == 2 && state.action_phase == kAbilityTimingPhase;
  snapshot.queue_index = action.queue_index;
  snapshot.chain_step = action.chain_step;
  snapshot.timer = action.ability_timer;
  snapshot.window = action.ability_window;
  snapshot.previous_slot =
      static_cast<unsigned char>(action.previous_chain_input);
  snapshot.previous_buttons =
      static_cast<unsigned char>(action.previous_chain_buttons);
  snapshot.attempted = action.ability_input_attempted != 0;
  snapshot.succeeded =
      static_cast<unsigned char>(action.ability_input_succeeded);
  const auto& queued = action.queue[action.queue_index & kQueueIndexMask];
  snapshot.action = queued.action_id;
  InspectIncomingEffect(action, queued, snapshot);
  if (queued.primary_target.targets_position != 0 || queued.target_count == 0 ||
      queued.targets[0].targets_position != 0) {
    if (snapshot.active) snapshot.eligibility_status = "not_actor_targeted";
    return snapshot;
  }
  snapshot.source_actor = queued.primary_target.target.target_actor;
  snapshot.target_actor = queued.targets[0].target.target_actor;
  if (!snapshot.active) return snapshot;
  InspectReactionEligibility(snapshot);
  return snapshot;
}

void InspectRoomDoors(PlayerObservationState& state) {
  int index = 0;
  for (const VS::Content::RoomDoor& room_door : VS::Field::CurrentRoomDoors()) {
    const VS::Field::DoorRecord door = VS::Field::RoomDoorRecord(room_door);
    state.doors.push_back(
        {index++,
         door.destination_zone_id,
         door.destination_room_id,
         door.tile_x,
         door.tile_z,
         door.floor_layer,
         {door.entry_tile_x, door.entry_tile_z, door.entry_facing, 0},
         door.required_flag_id,
         door.required_flag_value,
         door.door_id,
         door.has_entry_step});
    state.door_flag_values.push_back(
        static_cast<unsigned char>(VS::State::LiveScriptFlag(
            static_cast<std::int16_t>(door.required_flag_id))));
  }
}

// Reads the room's chests (VS::Items::LiveRoomTreasureChests) and the
// opened-flag test in Field_FindFacingUnlootedChest (func_80074950):
// openedFlag + 0x3C0.
void InspectRoomChests(PlayerObservationState& state) {
  const std::span<const VS::Items::TreasureChest> chests =
      VS::Items::LiveRoomTreasureChests();
  constexpr int kChestOpenedFlagBase = 0x3C0;
  for (std::size_t index = 0; index < chests.size(); ++index) {
    const auto& chest = chests[index];
    EncounterChestState snapshot;
    snapshot.index = static_cast<int>(index);
    snapshot.tile_x = chest.tile_x;
    snapshot.tile_z = chest.tile_z;
    snapshot.layer = chest.layer;
    snapshot.facing = chest.facing;
    snapshot.lock_level = chest.lock_level;
    snapshot.opened_flag = chest.opened_flag + kChestOpenedFlagBase;
    snapshot.opened = VS::State::LiveScriptFlag(
                          static_cast<std::int16_t>(snapshot.opened_flag)) != 0;
    for (std::size_t slot = 0; slot < std::size(chest.loot.misc); ++slot) {
      const auto& item = chest.loot.misc[slot];
      if (!item.item.definition.empty() && item.item.count != 0) {
        const auto& catalog = Items::LiveInventory().Items();
        const auto ref = catalog.Find(item.item.definition);
        const auto* definition = ref ? catalog.Get(*ref) : nullptr;
        if (definition == nullptr) {
          throw std::runtime_error("chest loot definition is missing");
        }
        snapshot.misc.push_back(
            {static_cast<int>(slot),
             definition->legacy_id ? static_cast<int>(*definition->legacy_id)
                                   : 0,
             item.item.count,
             definition->legacy_id ? std::string{} : definition->id});
      }
    }
    state.chests.push_back(std::move(snapshot));
  }
}

int NavigationSupportHeight(int x, int z) {
  const int packed = VS::Field::LiveFloorHeightAt(x, z);
  if (packed < 0) return packed;
  constexpr int kTileSize = 128, kInactiveMode = 0xFE;
  constexpr int kNoSupport = 3000, kHeightMask = 0x7FFF;
  int support = kNoSupport;
  // Match the resting-gimmick selection in original 40564.c:317.
  for (const auto* object : VS::Field::gimmickInstances) {
    if (object != nullptr && !object->is_skipped && !object->motion_state &&
        object->mode != kInactiveMode && object->tile_x == x / kTileSize &&
        object->tile_z == z / kTileSize) {
      support = std::min(support, static_cast<int>(object->position_y));
    }
  }
  support -= kTileSize;
  return support < 0 ? support & kHeightMask : packed;
}

bool NavigationPointClear(int x, int z, int floor_height, int body_height) {
  const auto* map = LiveCollisionGrid();
  constexpr int kTileSize = 128, kHeightSign = 0x4000, kHeightMask = 0x7FFF;
  if (map == nullptr || x < 0 || z < 0 || x >= map->width * kTileSize ||
      z >= map->height * kTileSize) {
    return false;
  }
  const auto* cell =
      VS::Field::LiveCollisionCellAt(x / kTileSize, z / kTileSize, 0);
  if (cell == nullptr || !KnownPassability(*cell) || cell->pit) {
    return false;
  }
  SVECTOR point{static_cast<std::int16_t>(x), 0, static_cast<std::int16_t>(z),
                0};
  if (VS::Field::FindLiveCollisionCellAtPosition(&point, 0) == nullptr) {
    return false;
  }
  const int floor = NavigationSupportHeight(x, z);
  const int ceiling = VS::Field::LiveCeilingHeightAt(x, z);
  const auto height = [](int packed) {
    const int value = packed & kHeightMask;
    return value & kHeightSign ? value - (kHeightMask + 1) : value;
  };
  constexpr int kFootprintHeightDelta = 64;
  return floor >= 0 &&
         std::abs(height(floor) - floor_height) <= kFootprintHeightDelta &&
         (ceiling < 0 || height(floor) - height(ceiling) >= body_height);
}

bool NavigationFootprintClear(int x, int z, int radius, int body_height) {
  const int packed = NavigationSupportHeight(x, z);
  constexpr int kHeightMask = 0x7FFF, kHeightSign = 0x4000;
  const int value = packed & kHeightMask;
  const int height = value & kHeightSign ? value - (kHeightMask + 1) : value;
  const int diagonal = radius * 7 / 10;
  for (const auto& offset :
       std::array<std::array<int, 2>, 9>{{{0, 0},
                                          {radius, 0},
                                          {-radius, 0},
                                          {0, radius},
                                          {0, -radius},
                                          {diagonal, diagonal},
                                          {-diagonal, diagonal},
                                          {diagonal, -diagonal},
                                          {-diagonal, -diagonal}}}) {
    if (!NavigationPointClear(x + offset[0], z + offset[1], height,
                              body_height)) {
      return false;
    }
  }
  return true;
}

EncounterNavigationState InspectNavigation() {
  EncounterNavigationState result;
  const auto* map = LiveCollisionGrid();
  const auto* player = VS::Actors::actorRecords[0];
  const std::size_t tiles = VS::Field::LiveRoomCollisionCells().size();
  if (map == nullptr || player == nullptr || tiles == 0) {
    return result;
  }
  constexpr int kPatchSide = 13, kHalfPatch = kPatchSide / 2;
  constexpr int kTileSize = 128;
  const int cells = map->width * map->height;
  if (map->width <= 0 || map->height <= 0 ||
      map->width > EncounterLimits::kTiles ||
      map->height > EncounterLimits::kTiles || map->cell_count != cells ||
      tiles < static_cast<std::size_t>(cells)) {
    throw std::runtime_error("invalid runtime navigation storage");
  }
  VS::Actors::ActorLocationQuery placement{};
  VS::Actors::LiveActorPlacement(0, &placement);
  constexpr std::size_t kFacingTileBytes = 4;
  std::array<std::uint8_t, kFacingTileBytes> facing{};
  VS::Field::TileInFrontOfActorEntry(&placement, facing.data());
  result.facing_tile = {facing[0], facing[2], facing[1]};
  result.collision_radius = player->collision_radius;
  result.collision_height = player->collision_height;
  result.movement_mode = player->instance.movement_mode;
  result.locomotion_state = player->instance.locomotion_state;
  result.route_phase = player->route_phase;
  result.jumping = player->instance.is_jumping != 0;
  result.width = std::min(kPatchSide, map->width * 2);
  result.depth = std::min(kPatchSide, map->height * 2);
  result.origin_x =
      std::clamp(placement.location.position.vx / result.spacing - kHalfPatch,
                 0, map->width * 2 - result.width) *
      result.spacing;
  result.origin_z =
      std::clamp(placement.location.position.vz / result.spacing - kHalfPatch,
                 0, map->height * 2 - result.depth) *
      result.spacing;
  // Original 146C.c:17083/17097 and 40564.c:139; queries do not move actors.
  for (int z = 0; z < result.depth; ++z) {
    for (int x = 0; x < result.width; ++x) {
      const int world_x = result.origin_x + x * result.spacing;
      const int world_z = result.origin_z + z * result.spacing;
      const auto* cell = VS::Field::LiveCollisionCellAt(world_x / kTileSize,
                                                        world_z / kTileSize, 0);
      SVECTOR point{static_cast<std::int16_t>(world_x), 0,
                    static_cast<std::int16_t>(world_z), 0};
      const bool passable =
          cell != nullptr && KnownPassability(*cell) &&
          VS::Field::FindLiveCollisionCellAtPosition(&point, 0) != nullptr;
      const bool pit = cell != nullptr && cell->pit;
      result.samples.push_back(
          {NavigationSupportHeight(world_x, world_z),
           VS::Field::LiveCeilingHeightAt(world_x, world_z),
           (passable ? 1 : 0) | (pit ? 2 : 0) |
               (NavigationFootprintClear(world_x, world_z,
                                         result.collision_radius,
                                         result.collision_height)
                    ? kFootprintClearFlag
                    : 0)});
    }
  }
  result.available = true;
  return result;
}

nlohmann::json EncodeReaction(const EncounterReactionTimingState& timing) {
  return {{"active", timing.active},
          {"eligibility_status", timing.eligibility_status},
          {"source_actor", timing.source_actor},
          {"target_actor", timing.target_actor},
          {"action", timing.action},
          {"queue_index", timing.queue_index},
          {"chain_step", timing.chain_step},
          {"timer", timing.timer},
          {"window", timing.window},
          {"tick_speed", timing.tick_speed},
          {"story_timing", timing.story_timing},
          {"previous_slot", timing.previous_slot},
          {"previous_buttons", timing.previous_buttons},
          {"attempted", timing.attempted},
          {"succeeded", timing.succeeded},
          {"chain_actions", timing.chain_actions},
          {"defense_actions", timing.defense_actions},
          {"eligible", timing.eligible},
          {"incoming_type", timing.incoming_type},
          {"incoming_affinity", timing.incoming_affinity},
          {"incoming_cost", timing.incoming_cost},
          {"incoming_hp_damage", timing.incoming_hp_damage},
          {"incoming_mp_damage", timing.incoming_mp_damage},
          {"incoming_statuses", timing.incoming_statuses}};
}

nlohmann::json EncodePlayerMenu(const EncounterMenuState& menu) {
  auto rows = nlohmann::json::array();
  for (const auto& row : menu.rows) {
    rows.push_back({{"index", row.index},
                    {"text", row.text},
                    {"disabled", row.disabled},
                    {"selected", row.selected},
                    {"item_id", row.item_id},
                    {"item_count", row.item_count}});
    if (!row.item_definition.empty()) {
      rows.back()["item_definition"] = row.item_definition;
    }
  }
  return {{"available", menu.available},
          {"event_owned", menu.event_owned},
          {"loading", menu.loading},
          {"selected_menu", menu.selected_menu},
          {"submenu_phase", menu.submenu_phase},
          {"selected_row", menu.selected_row},
          {"list_phase", menu.list_phase},
          {"assignment_phase", menu.assignment_phase},
          {"assignment_type", menu.assignment_type},
          {"assignment_selected", menu.assignment_selected},
          {"spell_level", menu.spell_level},
          {"spell_level_count", menu.spell_level_count},
          {"shortcut", menu.shortcut},
          {"loot_input_ready", menu.loot_input_ready},
          {"loot_count", menu.loot_count},
          {"rows", rows}};
}

nlohmann::json EncodePlayerDoors(const PlayerObservationState& state) {
  auto doors = nlohmann::json::array();
  if (state.doors.size() != state.door_flag_values.size()) {
    throw std::runtime_error("observed door flags do not match their records");
  }
  for (std::size_t index = 0; index < state.doors.size(); ++index) {
    const auto& door = state.doors[index];
    doors.push_back({{"index", door.index},
                     {"destination_zone", door.destination_zone},
                     {"destination_room", door.destination_room},
                     {"tile_x", door.tile_x},
                     {"tile_z", door.tile_z},
                     {"layer", door.layer},
                     {"required_flag", door.required_flag},
                     {"required_value", door.required_value},
                     {"current_flag_value", state.door_flag_values[index]},
                     {"door_id", door.door_id}});
  }
  return doors;
}

// Whole-room tile grid for crate planning; the navigation patch only spans
// ~6 tiles. Floors exclude gimmicks (exported separately). Static per room, so
// it is emitted on room change and periodically to bound frame size.
nlohmann::json EncodeRoomTiles() {
  static const void* last_map = nullptr;
  static unsigned calls = 0;
  const auto* map = LiveCollisionGrid();
  if (map == nullptr || VS::Field::LiveRoomCollisionCells().empty() ||
      map->width <= 0 || map->height <= 0 ||
      map->width > EncounterLimits::kTiles ||
      map->height > EncounterLimits::kTiles) {
    last_map = nullptr;
    return nullptr;
  }
  constexpr unsigned kResyncCalls = 120;
  if (map == last_map && ++calls % kResyncCalls != 0) return nullptr;
  last_map = map;
  calls = 0;
  constexpr int kTileSize = 128;
  auto floors = nlohmann::json::array();
  auto ceilings = nlohmann::json::array();
  auto flags = nlohmann::json::array();
  for (int z = 0; z < map->height; ++z) {
    for (int x = 0; x < map->width; ++x) {
      const int world_x = x * kTileSize + kTileSize / 2;
      const int world_z = z * kTileSize + kTileSize / 2;
      const auto* cell = VS::Field::LiveCollisionCellAt(x, z, 0);
      SVECTOR point{static_cast<std::int16_t>(world_x), 0,
                    static_cast<std::int16_t>(world_z), 0};
      const bool passable =
          cell != nullptr && KnownPassability(*cell) &&
          VS::Field::FindLiveCollisionCellAtPosition(&point, 0) != nullptr;
      const bool pit = cell != nullptr && cell->pit;
      floors.push_back(VS::Field::LiveFloorHeightAt(world_x, world_z));
      ceilings.push_back(VS::Field::LiveCeilingHeightAt(world_x, world_z));
      flags.push_back((passable ? 1 : 0) | (pit ? 2 : 0));
    }
  }
  return {{"width", map->width},
          {"depth", map->height},
          {"floor", std::move(floors)},
          {"ceiling", std::move(ceilings)},
          {"flags", std::move(flags)}};
}

// Live VS::Field::gimmickInstances (D_800F45E0). Reads fields only: the
// gameplay query Field_FindInteractableGimmickAhead (func_800A39F8) writes
// interaction globals.
nlohmann::json EncodePlayerGimmicks() {
  auto gimmicks = nlohmann::json::array();
  const auto* ashley = VS::Actors::actorRecords[0];
  const int carried = ashley != nullptr && ashley->is_carrying
                          ? ashley->instance.attach_bone
                          : -1;
  for (int slot = 0;
       slot < static_cast<int>(std::size(VS::Field::gimmickInstances));
       ++slot) {
    const auto* object = VS::Field::gimmickInstances[slot];
    if (object == nullptr) continue;
    gimmicks.push_back(
        {{"slot", slot},
         {"object_id", object->object_info.object_id},
         {"interaction", object->object_info.stack_state},
         {"falling", object->object_info.is_removed != 0},
         {"tile_x", static_cast<int>(object->tile_x)},
         {"tile_z", static_cast<int>(object->tile_z)},
         {"position",
          {object->position_x, object->position_y, object->position_z}},
         {"mode", object->mode},
         {"motion_state", object->motion_state},
         {"skipped", object->is_skipped != 0},
         {"visible", object->is_visible != 0},
         {"parent", object->parent},
         {"carrier", object->object_info.carrier},
         {"carried", slot == carried}});
  }
  return gimmicks;
}

nlohmann::json EncodePlayerChests(const PlayerObservationState& state) {
  auto chests = nlohmann::json::array();
  for (const auto& chest : state.chests) {
    auto misc = nlohmann::json::array();
    for (const auto& item : chest.misc) {
      misc.push_back(
          {{"slot", item.slot}, {"id", item.id}, {"count", item.count}});
      if (!item.definition.empty()) {
        misc.back()["definition"] = item.definition;
      }
    }
    chests.push_back({{"index", chest.index},
                      {"tile_x", chest.tile_x},
                      {"tile_z", chest.tile_z},
                      {"layer", chest.layer},
                      {"facing", chest.facing},
                      {"lock_level", chest.lock_level},
                      {"opened_flag", chest.opened_flag},
                      {"opened", chest.opened},
                      {"misc", std::move(misc)}});
  }
  return chests;
}

nlohmann::json EncodePlayerOptions(const PlayerObservationState& state) {
  auto options = nlohmann::json::array();
  for (const auto& option : state.action_options) {
    options.push_back({{"id", option.id},
                       {"name", option.name},
                       {"family", option.family},
                       {"menu_order", option.menu_order},
                       {"type", option.type},
                       {"cost", option.cost},
                       {"restrictions", option.restrictions},
                       {"ai_flags", option.ai_flags},
                       {"rank", option.rank},
                       {"rank_count", option.rank_count}});
  }
  return options;
}

nlohmann::json EncodeNavigation(const EncounterNavigationState& state) {
  return {{"available", state.available},
          {"origin", {state.origin_x, state.origin_z}},
          {"width", state.width},
          {"depth", state.depth},
          {"spacing", state.spacing},
          {"collision_radius", state.collision_radius},
          {"collision_height", state.collision_height},
          {"movement_mode", state.movement_mode},
          {"locomotion_state", state.locomotion_state},
          {"route_phase", state.route_phase},
          {"jumping", state.jumping},
          {"facing_tile", state.facing_tile},
          {"columns", {"packed_support", "packed_ceiling", "flags"}},
          {"samples", state.samples}};
}
nlohmann::json EncodePlayerActor(const PlayerActorObservation& actor) {
  auto data = EncodeActor(actor);
  data.update(
      {{"model", actor.model},
       {"status_immunities", actor.status_immunities},
       {"action_ids", actor.action_ids},
       {"spell_action_ids", actor.spell_action_ids},
       {"base_attack_type", actor.base_attack_type},
       {"shield_pp", actor.shield_pp},
       {"weapon_pp", actor.weapon_pp},
       {"weapon_range",
        {{"components_world", actor.weapon_range.components_world},
         {"shape", actor.weapon_range.shape},
         {"angle_steps", actor.weapon_range.angle_steps},
         {"native_extent_world", actor.weapon_range.native_extent_world}}},
       {"relation_to_player", actor.relation_to_player},
       {"relation_active", actor.relation_active},
       {"player_visible", actor.player_visible},
       {"hostile_to_player", actor.hostile_to_player}});
  return data;
}
}  // namespace

PlayerObservationState InspectPlayerObservation(const EncounterState& base) {
  PlayerObservationState state;
  static_cast<EncounterState&>(state) = base;
  if (!base.ready) return state;
  state.reaction_timing = InspectReactionTiming(base);
  for (std::size_t index = 0; index < state.status_masks.size(); ++index) {
    state.status_masks[index] =
        VS::Battle::RequireLiveStatusRule(static_cast<int>(index)).statuses;
  }
  InspectActionOptions(state);
  InspectItemOptions(state);
  state.menu = InspectPlayerMenu(base);
  InspectRoomDoors(state);
  InspectRoomChests(state);
  state.navigation = InspectNavigation();
  state.target_selection_step = VS::Battle::targetSelectionStep;
  for (const auto& actor : base.actors) {
    state.player_actors.push_back(
        InspectPlayerActor(actor, VS::Battle::Ai::LiveActorStateStore()));
  }
  return state;
}

namespace {
nlohmann::json EncodeTargetForecasts(const EncounterState& base) {
  auto forecasts = nlohmann::json::array();
  if (!base.ready || base.target_previews.empty()) return forecasts;
  const auto* action = VS::Battle::actionState;
  if (action == nullptr ||
      base.target_previews.size() != action->preview_count ||
      action->preview_count > std::size(action->previews)) {
    throw std::runtime_error(
        "native target forecast storage changed within a frame");
  }
  using Effect = Content::HitEffect;
  constexpr std::array kAmountEffects{Effect::kDamage, Effect::kDrainMp,
                                      Effect::kRecoverHp, Effect::kRecoverMp};
  for (std::size_t index = 0; index < base.target_previews.size(); ++index) {
    const auto& target = action->previews[index];
    const auto& observed = base.target_previews[index];
    if (target.actor_id != observed.actor || target.limb != observed.limb) {
      throw std::runtime_error(
          "native target forecast identity changed within a frame");
    }
    // Original 146C.c:3235 copies these cached values without another roll.
    const int effect = static_cast<std::uint8_t>(target.effect);
    nlohmann::json forecast = {{"actor", target.actor_id},
                               {"limb", target.limb},
                               {"effect_id", effect},
                               {"hit_threshold", target.hit_chance},
                               {"amount", nullptr}};
    if (std::ranges::find(kAmountEffects, target.effect) !=
        kAmountEffects.end()) {
      forecast["amount"] = target.preview_amount;
    }
    forecasts.push_back(std::move(forecast));
  }
  return forecasts;
}
}  // namespace

void AppendPlayerObservations(nlohmann::json& data,
                              const EncounterState& base) {
  const auto state = InspectPlayerObservation(base);
  data["player_schema"] = kPlayerObservationSchema;
  data["reaction_timing"] = EncodeReaction(state.reaction_timing);
  data["status_masks"] = state.status_masks;
  data["action_options"] = EncodePlayerOptions(state);
  data["menu"] = EncodePlayerMenu(state.menu);
  data["doors"] = EncodePlayerDoors(state);
  data["chests"] = EncodePlayerChests(state);
  data["gimmicks"] = EncodePlayerGimmicks();
  if (auto tiles = EncodeRoomTiles(); !tiles.is_null()) {
    data["room_tiles"] = std::move(tiles);
  }
  data["navigation"] = EncodeNavigation(state.navigation);
  auto items = nlohmann::json::array();
  for (const auto& item : state.item_options) {
    items.push_back({{"id", item.id},
                     {"action_id", item.action_id},
                     {"count", item.count},
                     {"name", item.name},
                     {"restrictions", item.restrictions},
                     {"effect_id", item.effect_id},
                     {"calculator_id", item.calculator_id},
                     {"stat_factor", item.stat_factor}});
  }
  data["item_options"] = std::move(items);
  data["target_page"]["selection_step"] = state.target_selection_step;
  data["target_forecasts"] = EncodeTargetForecasts(base);
  auto actors = nlohmann::json::array();
  for (const auto& actor : state.player_actors) {
    actors.push_back(EncodePlayerActor(actor));
  }
  data["actors"] = std::move(actors);
}
}  // namespace VS::Game
