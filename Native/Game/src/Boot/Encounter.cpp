#include "Battle/Encounter.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <ranges>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "Actors/ActorMotionLive.hpp"
#include "Actors/ActorRecord.hpp"
#include "Actors/ActorSpawningLive.hpp"
#include "Actors/ActorStateLive.hpp"
#include "Actors/Location.hpp"
#include "Actors/ShpModel.hpp"
#include "Audio/Seq/Channel.hpp"
#include "Audio/SoundBanksLive.hpp"
#include "Audio/SoundState.hpp"
#include "Battle/Action.hpp"
#include "Battle/ActionCatalogLive.hpp"
#include "Battle/ActionFlow.hpp"
#include "Battle/ActionMenu.hpp"
#include "Battle/ActionOutcomesLive.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/ActorState.hpp"
#include "Battle/Ai/ActorStateStore.hpp"
#include "Battle/Ai/AiState.hpp"
#include "Battle/Damage.hpp"
#include "Battle/EncounterHooks.hpp"
#include "Battle/Feedback.hpp"
#include "Battle/Sphere.hpp"
#include "Battle/StatValues.hpp"
#include "Battle/StatusCatalogLive.hpp"
#include "Battle/StatusLifecycleLive.hpp"
#include "Battle/StatusQueueLive.hpp"
#include "Battle/TargetPages.hpp"
#include "Battle/TargetVolume.hpp"
#include "Boot/PlayerSettings.hpp"
#include "Boot/SessionLive.hpp"
#include "Content/DataStore.hpp"
#include "Content/EventScript.hpp"
#include "Content/EventScriptLoading.hpp"
#include "Content/RoomGameplay.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/Log.hpp"
#include "Core/RandomLive.hpp"
#include "Diagnostics/GameplayTrace.hpp"
#include "Diagnostics/SceneTrace.hpp"
#include "Effects/Instance.hpp"
#include "Effects/OutputTrace.hpp"
#include "Effects/Runtime.hpp"
#include "Effects/Timeline.hpp"
#include "Ending/EndingLive.hpp"
#include "Event/CutsceneLifecycleLive.hpp"
#include "Event/RoomTriggerEntryLive.hpp"
#include "Event/ScriptVmLive.hpp"
#include "Event/ScriptVmLiveState.hpp"
#include "Event/Triggers.hpp"
#include "Event/TriggersLive.hpp"
#include "Field/CameraLiveState.hpp"
#include "Field/ChestInteractionsLive.hpp"
#include "Field/DoorRecord.hpp"
#include "Field/EncounterSpawnProfile.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/Interactions.hpp"
#include "Field/LoadedRoom.hpp"
#include "Field/Mpd.hpp"
#include "Field/RoomLoadingLiveState.hpp"
#include "Field/RoomRenderingLive.hpp"
#include "Field/TransitionsLive.hpp"
#include "Field/TransitionsLiveState.hpp"
#include "Field/Zone.hpp"
#include "Input/ControllerLive.hpp"
#include "Items/EquipmentLive.hpp"
#include "Items/EquipmentStats.hpp"
#include "Items/InventoryLive.hpp"
#include "Items/ItemRecords.hpp"
#include "Items/LootLiveState.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/ItemRowsLiveState.hpp"
#include "Menu/Framework/OwnedScreensLive.hpp"
#include "Menu/Results/GameClearLifecycle.hpp"
#include "Render/Display.hpp"
#include "Render/Render.hpp"
#include "Render/UiPrimitives.hpp"
#include "State/Location.hpp"
#include "State/Progress.hpp"
#include "State/ScriptFlagsLive.hpp"
#include "State/StateFlags.hpp"
#include "Title/TitleMenuLive.hpp"

using VS::Battle::ActionState;
using VS::Battle::kActionTypeBreakArt;
using VS::Battle::kWarlockSpellExplosion;
using VS::Battle::kWarlockSpellMeteor;

namespace VS::Game {
namespace {
EncounterSetup configuration;
std::vector<VS::Content::RoomPlacement> placements;
std::atomic<bool> stopRequested{false};
bool configured = false;
bool active = false;
bool entered = false;
bool roomPrepared = false;
bool gameplayInspectionReady = false;
bool playerStatsInitialized = false;
bool externalEventStarted = false;
bool roomLocalEventStarted = false;

std::optional<EncounterRouletteState> InspectRoulette(int menu) {
  constexpr int kResultsMenu = 15;
  if (menu != kResultsMenu || VS::State::stateFlags.menu_f_submenu != 0) {
    return std::nullopt;
  }
  // The framework's results screen once it has run; a fresh record before.
  const auto* const owned = VS::Menu::Framework::LiveResultsScreen();
  const VS::Menu::Results::GameClearScreen screen =
      owned != nullptr ? owned->record.screen
                       : VS::Menu::Results::GameClearScreen{};
  return EncounterRouletteState{
      .entry_phase =
          VS::Menu::Framework::SessionState().submenu_states[kResultsMenu],
      .screen_state = screen.phase,
      .timer = screen.timer,
      .animation = screen.reel.speed,
      .reel = screen.reel.reel_index,
      .selection = screen.reel.selection,
      .bios_state = VS::Core::BiosRand().State()};
}
constexpr int kDirectEventTrigger = 0x40;
int pendingDoor = -1;
int pendingDoorZone = 0;
int pendingDoorRoom = 0;

int ResumeEncounter() {
  VS::Boot::LiveSessionState().gameplay_active = true;
  VS::Boot::RunGameplayLoopLive();
  return 0;
}

int EnterOrFinishEncounter() {
  if (entered) return 0;
  entered = true;
  // Reuse _sysReinit and _initGameData rather than manufacturing player stats.
  // Provenance: SLUS main.c:8309; TITLE/22C.c:4698.
  VS::Boot::InitializeTitleSessionLive();
  VS::Boot::InitializePlayerSettings();
  VS::Title::InitializeLiveNewGameData();
  // VS::Title::Run follows _initGameData with _initEnvironment (TITLE.PRG
  // 22C.c:4463, VS::Title::InitializeSettings), whose state writes are
  // applied here without its publisher screens or audio setup.
  VS::State::stateFlags.difficulty = 1;
  VS::State::stateFlags.puzzle_mode = 1;
  VS::State::savedEntryDoor.destination_zone_id = configuration.zone;
  VS::State::savedEntryDoor.destination_room_id = configuration.room;
  VS::State::savedEntryDoor.entry_tile_x = configuration.player.x;
  VS::State::savedEntryDoor.entry_tile_z = configuration.player.z;
  VS::State::savedEntryDoor.entry_facing = configuration.player.facing;
  VS::State::savedEntryDoor.tile_location.entry_surface =
      configuration.player.surface;
  VS::Boot::LiveSessionState().game_entry_mode = 0;
  RestoreBootEventSelector();
  if (configuration.attract_demo) {
    // VS::Title::Run's idle timeout: _setTitleExitFlags (TITLE.PRG 22C.c:4741)
    // sets the demo flags and door; its cause becomes vs_battle_exec's entry
    // mode (SLUS main.c:8344), which returns to title (146C.c:7558).
    VS::Title::PrepareLiveExit(*configuration.attract_demo);
    VS::Boot::LiveSessionState().game_entry_mode = *configuration.attract_demo;
  }
  VS::Boot::LoadBattleOverlaysLive();
  InitializeEncounterPlayerWeapon(configuration.weapon);
  InitializeEncounterPlayerProfile(configuration.profile);
  if (configuration.story_progress) {
    // Script flag 0x82 is the campaign progress counter tested by MPD enemy
    // placements (VS::Field::SpawnRoomActors, BATTLE.PRG func_80089114,
    // 146C.c:14901). Declared Lab fixture state, written before any room
    // loads; never changed during play.
    constexpr std::int16_t kStoryProgressFlag = 0x82;
    VS::State::SetLiveScriptFlag(
        kStoryProgressFlag, static_cast<char>(*configuration.story_progress));
    VS::Core::LogInfo("encounter", "declared story progress={}",
                      *configuration.story_progress);
  }
  if (configuration.clear_count) {
    // New Game+ starts from a cleared save, whose stateFlags block (including
    // clearCount, incremented by the ending at ENDING.PRG _clearCount) is
    // restored wholesale. Room scripts test it as script flag 0, e.g. the
    // MAP029 entry's jumpFwdIfFlag 0 >= 1. Declared Lab fixture state, written
    // before any room loads; never changed during play.
    VS::State::stateFlags.clear_count =
        static_cast<char>(*configuration.clear_count);
    VS::Core::LogInfo("encounter", "declared clear count={}",
                      *configuration.clear_count);
  }
  for (const int flag : configuration.crossed_puzzles) {
    // Persistent puzzle time-trial unlock flags (e.g. MAP241 entry sets 223
    // when flag 286 == 2, after a MAP291 pass). Declared Lab fixture state,
    // written before any room loads; never changed during play.
    VS::State::SetLiveScriptFlag(static_cast<std::int16_t>(flag), 1);
    VS::Core::LogInfo("encounter", "declared crossed puzzle flag={}", flag);
  }
  if (configuration.inherited_music) {
    // Zones whose ZND music id is 0 keep the wave bank an earlier zone or
    // event left loaded (_finishLoadZnd, BATTLE.PRG 146C.c:14826). Load the
    // declared predecessor's mapped bank with the original
    // vs_main_loadAndWaitSoundSlot (SLUS main.c:10439); no music slot is
    // loaded or played.
    VS::Audio::LiveLoadWaveBankBlocking(*configuration.inherited_music);
    VS::Core::LogInfo(
        "encounter", "declared inherited music={} wave bank={}",
        *configuration.inherited_music,
        static_cast<int>(
            VS::Audio::kWaveBankFileMap[*configuration.inherited_music]));
  }
  // The original shuffle initialization always seeds with 1. Initialize that
  // same table from the requested seed; combat still calls its real RNG.
  VS::Core::SeedBiosRand(configuration.seed);
  for (auto& value : VS::Core::randomShuffleTable) {
    value = VS::Core::NextBiosRand();
  }
  VS::Core::randomShuffleIndex =
      static_cast<int>(std::size(VS::Core::randomShuffleTable)) - 1;
  VS::Core::interfaceRandomState = configuration.seed;
  VS::Core::LogInfo("encounter", "starting zone={} room={} enemies={} seed={}",
                    configuration.zone, configuration.room,
                    configuration.enemies.size(), configuration.seed);
  return ResumeEncounter();
}

EncounterActorState InspectActor(
    int slot, const VS::Battle::Actor& actor,
    const VS::Battle::Ai::ActorStateStore& ai_states) {
  const auto& stats = *actor.stats;
  EncounterActorState snapshot;
  snapshot.slot = slot;
  snapshot.hp = stats.current_hp;
  snapshot.mp = stats.current_mp;
  snapshot.max_hp = stats.max_hp;
  snapshot.max_mp = stats.max_mp;
  snapshot.risk = stats.risk;
  snapshot.strength = stats.strength;
  snapshot.intelligence = stats.intelligence;
  snapshot.agility = stats.agility;
  snapshot.total_strength = stats.total_strength;
  snapshot.total_intelligence = stats.total_intelligence;
  snapshot.total_agility = stats.total_agility;
  snapshot.walk_speed = stats.walk_speed;
  snapshot.run_speed = stats.run_speed;
  snapshot.statuses = static_cast<std::uint32_t>(stats.statuses);
  std::ranges::copy(stats.status_timers, snapshot.status_timers.begin());
  snapshot.command = actor.command_opcode;
  snapshot.command_state = actor.command_state;
  snapshot.weapon_drawn = actor.weapon_drawn;
  snapshot.weapon_category = actor.equipped_weapon_category;
  snapshot.weapon_blade = stats.weapon.blade.id;
  snapshot.weapon_grip = stats.weapon.grip.id;
  if (stats.weapon.blade.id == 0) {
    snapshot.weapon_blade_definition = stats.weapon.blade.definition;
  }
  if (stats.weapon.grip.id == 0) {
    snapshot.weapon_grip_definition = stats.weapon.grip.definition;
  }
  snapshot.weapon_model =
      static_cast<unsigned char>(stats.weapon.weapon_model_id);
  snapshot.shield_model =
      static_cast<unsigned char>(stats.shield.weapon_model_id);
  snapshot.actor_flags = VS::Actors::LiveActorStateFlags(slot);
  snapshot.recovery = stats.action_recovery_timer;
  VS::Actors::ActorLocationQuery location{};
  VS::Actors::LiveActorPlacement(slot, &location);
  snapshot.x = location.location.position.vx;
  snapshot.y = location.location.position.vy;
  snapshot.z = location.location.position.vz;
  snapshot.spawn_index = actor.room_spawn_index;
  snapshot.defeated = actor.defeated != 0;
  snapshot.awareness_marker =
      static_cast<unsigned char>(VS::Battle::actorMarkers[slot]);
  const auto* ai = ai_states.Find(VS::Actors::LiveActorIdentity(&actor));
  if (ai != nullptr) {
    snapshot.ai_present = true;
    snapshot.ai_candidates = ai->candidate_count;
    snapshot.ai_engagement_frames = ai->engagement_frames;
    snapshot.ai_movement_mode = ai->requested_movement_mode;
    snapshot.ai_destination_x = ai->destination.tile.tile_x;
    snapshot.ai_destination_z = ai->destination.tile.tile_z;
    if (ai->candidate_count > 0 && ai->candidate_order[0] != nullptr) {
      snapshot.ai_target = ai->candidate_order[0]->target_id;
    }
  }
  return snapshot;
}

void InspectTargeting(EncounterState& state, const ActionState& action) {
  state.action = action.selection.action_id;
  state.source_actor = action.selection.primary_target.target.target_actor;
  state.target_count = action.selection.target_count;
  const auto page = VS::Battle::GetTargetPageInfo();
  state.target_page = {page.total, page.page,    page.pages,
                       page.first, page.visible, page.selected};
  constexpr unsigned kTargetingControl = 2;
  constexpr unsigned kFirstTargetPhase = 1, kLastTargetPhase = 3;
  if (state.control_mode != kTargetingControl ||
      state.action_phase < kFirstTargetPhase ||
      state.action_phase > kLastTargetPhase) {
    return;
  }
  const auto& center = action.area_center;
  state.area_center = {center.vx, center.vy, center.vz};
  if (action.preview_count > std::size(action.previews)) {
    throw std::runtime_error("encounter target previews exceed storage");
  }
  // BATTLE.PRG func_800C4794 positioning mode (sphere +0x3E): D-pad moves the
  // area cursor; a second Circle confirms it.
  const auto* sphere = reinterpret_cast<const VS::Battle::TargetSphereRecord*>(
      VS::Battle::targetSphere);
  state.area_positioning = sphere != nullptr && sphere->cursor_locked != 0;
  if (sphere != nullptr) {
    constexpr int kExtentUnits = 32;
    for (const auto& volume : sphere->volumes) {
      state.area_volumes.push_back(
          {volume.kind,
           volume.scale.extents[0] * kExtentUnits,
           volume.scale.extents[2] * kExtentUnits,
           volume.angle,
           {volume.position[0], volume.position[1], volume.position[2]}});
    }
  }
  for (unsigned index = 0; index < action.preview_count; ++index) {
    const auto& target = action.previews[index];
    state.target_previews.push_back(
        {target.actor_id,
         target.limb,
         {target.position.vx, target.position.vy, target.position.vz}});
  }
}

void LearnAction(unsigned action) {
  const auto* rule = VS::Battle::LiveActionRule(static_cast<int>(action));
  if (action == 0 || rule == nullptr) {
    throw std::runtime_error("encounter profile references an invalid action");
  }
  VS::Battle::SetLiveActionUnlocked(static_cast<int>(action), true);
  VS::Core::LogInfo("encounter.profile", "learned_action={}", rule->id);
}

int EquippedBreakArtCategory() {
  constexpr unsigned kWeaponFamilies = 9;
  const auto& inventory = Items::LiveInventory();
  for (const auto& weapon : inventory.State().weapons) {
    if (!weapon.item.equipped) continue;
    const auto handle =
        inventory.HandleAt(Items::InventoryTable::kBlade, weapon.item.blade);
    const auto* blade = handle ? inventory.Blade(*handle) : nullptr;
    if (blade == nullptr) {
      throw std::runtime_error("encounter profile has no valid equipped blade");
    }
    const int category = blade->category;
    if (category < 1 || static_cast<unsigned>(category) > kWeaponFamilies) {
      throw std::runtime_error(
          "encounter profile has an invalid weapon family");
    }
    return category;
  }
  return 0;
}

std::vector<unsigned> ProfileBreakArts(EncounterProfile profile) {
  const bool all = profile == EncounterProfile::kAllBreakArts;
  if (!all && profile != EncounterProfile::kPostMinotaur) return {};
  const auto* store = Content::DataStore::Get();
  const auto* learning = store ? store->Learning() : nullptr;
  if (!learning) {
    throw std::runtime_error("encounter profile requires the learning catalog");
  }
  const int category = all ? 0 : EquippedBreakArtCategory();
  std::vector<unsigned> actions;
  for (const auto& art : learning->break_arts) {
    if (!all && (art.weapon_category != category || art.tier != 1)) continue;
    const auto index = Battle::LiveActionRuntimeIndex(art.action);
    const auto* rule = index ? Battle::LiveActionRule(*index) : nullptr;
    if (!index || *index <= 0 || !rule || rule->kind != kActionTypeBreakArt) {
      throw std::runtime_error("invalid encounter Break Art: " + art.action);
    }
    actions.push_back(static_cast<unsigned>(*index));
  }
  if (actions.empty()) {
    throw std::runtime_error("encounter profile has no matching Break Art");
  }
  return actions;
}

void StockEncounterItems(EncounterProfile profile) {
  // Named misc IDs from ITEMNAME.BIN.yaml, checked against the original
  // MAINMENU/2D10.c misc-action map. Exclude equipment and unnamed holes.
  constexpr auto kItems = std::to_array<std::uint16_t>(
      {323, 324, 325, 326, 327, 328, 329, 330, 331, 332, 333, 334, 335,
       336, 337, 338, 339, 340, 341, 342, 343, 344, 345, 346, 347, 348,
       349, 350, 351, 352, 353, 354, 355, 356, 386, 387, 388, 389, 390,
       391, 392, 393, 394, 395, 399, 403, 407, 411, 415, 419, 423, 424,
       425, 426, 427, 428, 429, 430, 431, 432, 433, 434, 435, 436, 437,
       438, 439, 440, 441, 442, 443, 444, 445, 446, 447, 448, 449, 450,
       451, 452, 453, 454, 455, 456, 458, 459, 460, 461, 462, 463, 464,
       465, 466, 467, 468, 469, 470, 471, 472, 473, 474, 475, 476, 477,
       478, 479, 480, 481, 482, 483, 484, 485, 486, 487, 488, 489});
  constexpr std::size_t kHalf = kItems.size() / 2;
  constexpr std::uint8_t kStack = 10;
  static_assert(kItems.size() % 2 == 0);
  auto inventory = Items::LiveInventory();
  if (kHalf > inventory.Policy().Capacity(Items::InventoryTable::kMisc)) {
    throw std::runtime_error(
        "encounter profile exceeds misc inventory capacity");
  }
  while (!inventory.State().misc.empty()) {
    const auto item = inventory.HandleAt(Items::InventoryTable::kMisc,
                                         inventory.State().misc.back().slot);
    if (!item) throw std::runtime_error("encounter misc item is missing");
    const auto removed = inventory.Remove(*item);
    if (!removed) throw std::runtime_error(removed.error());
  }
  const auto first = profile == EncounterProfile::kAllItemsA ? 0 : kHalf;
  for (std::size_t slot = 0; slot < kHalf; ++slot) {
    const auto ref = inventory.Items().FindLegacy(kItems[first + slot]);
    const auto* definition = ref ? inventory.Items().Get(*ref) : nullptr;
    if (definition == nullptr) {
      throw std::runtime_error("encounter misc item has no catalog definition");
    }
    const auto added = inventory.Add(Items::MiscItem{definition->id, kStack});
    if (!added) throw std::runtime_error(added.error());
  }
  const auto listed = inventory.RebuildOrder(Items::InventoryTable::kMisc);
  if (!listed) throw std::runtime_error(listed.error());
  Items::ReplaceLiveInventory(std::move(inventory));
  VS::Core::LogInfo("encounter.profile", "misc_stacks={} count_each={}", kHalf,
                    static_cast<int>(kStack));
}

struct AdjustmentDefinition {
  const char* name;
  int status_parameter;
};

// Status parameter indices from BATTLE/146C.c _setApplicableStatuses callers.
constexpr std::array<AdjustmentDefinition, 13> kAdjustments = {
    {{"HP -50 (MIN 1)", -1},
     {"MP -25 (MIN 0)", -1},
     {"RISK +25 (MAX 100)", -1},
     {"POISON", 14},
     {"PARALYSIS", 13},
     {"NUMBNESS", 15},
     {"CURSE", 16},
     {"SILENCE", 12},
     {"STRENGTH DOWN", 5},
     {"INTELLIGENCE DOWN", 7},
     {"AGILITY DOWN", 9},
     {"EQUIPMENT DOWN", 19},
     {"RESTORE MP TO CURRENT MAXIMUM", -1}},
};
static_assert(kAdjustments.size() ==
              static_cast<std::size_t>(EncounterAdjustment::kCount));

std::expected<void, std::string> ApplyAdjustment(
    EncounterAdjustment adjustment, VS::Battle::ActorStats& stats) {
  constexpr int kHpStep = 50, kMpStep = 25, kRiskStep = 25, kMaxRisk = 100;
  switch (adjustment) {
    case EncounterAdjustment::kLowerHp:
      stats.current_hp = std::max<VS::Battle::StatValue>(
          1,
          VS::Battle::SaturateStat(std::int64_t{stats.current_hp} - kHpStep));
      return {};
    case EncounterAdjustment::kLowerMp:
      stats.current_mp = std::max<VS::Battle::StatValue>(
          0,
          VS::Battle::SaturateStat(std::int64_t{stats.current_mp} - kMpStep));
      return {};
    case EncounterAdjustment::kRestoreMp:
      stats.current_mp = stats.max_mp;
      return {};
    case EncounterAdjustment::kRaiseRisk:
      stats.risk = static_cast<std::uint16_t>(
          std::min(kMaxRisk, stats.risk + kRiskStep));
      return {};
    default:
      break;
  }
  const auto parameter =
      kAdjustments[static_cast<std::size_t>(adjustment)].status_parameter;
  const auto* catalog = VS::Battle::LiveStatusCatalog();
  if (catalog == nullptr || catalog->Rule(parameter) == nullptr) {
    return std::unexpected("STATUS DEFINITIONS NOT LOADED");
  }
  VS::Battle::HitResult hit{};
  hit.target.target_actor = 0;
  VS::Battle::ResolutionContext resolution{};
  if (VS::Battle::QueueLiveApplicableStatusChanges(parameter, &hit,
                                                   resolution) == 0) {
    return std::unexpected("STATUS ALREADY ACTIVE, BLOCKED OR IMMUNE");
  }
  // These original hit-result names are inverted: inflict_statuses cures;
  // remove_statuses applies. Use the same order as production hit resolution.
  if (hit.inflict_statuses != 0) {
    VS::Battle::RemoveLiveActorStatuses(hit.inflict_statuses, &stats);
  }
  if (hit.remove_statuses != 0) {
    VS::Battle::InflictLiveActorStatuses(hit.remove_statuses, &stats);
  }
  return {};
}
void LearnProfileBattleAbilities(bool all_abilities) {
  constexpr unsigned kMappedAbilities = 3;
  // Original BATTLE.PRG 5BF94.c:3657 scans 14 entries in each ability list.
  constexpr unsigned kAbilityCount = 14;
  constexpr unsigned kFirstChainAbility = 22;
  constexpr unsigned kFirstDefenseAbility = 40;
  constexpr unsigned kAfterLastDefenseAbility = 54;
  const unsigned count = all_abilities ? kAbilityCount : kMappedAbilities;
  for (unsigned slot = 0; slot < count; ++slot) {
    const auto chain =
        static_cast<unsigned char>(VS::Battle::chainAbilityActionIds[slot]);
    const auto defense =
        static_cast<unsigned char>(VS::Battle::defenseAbilityActionIds[slot]);
    if (chain < kFirstChainAbility || chain >= kFirstDefenseAbility ||
        defense < kFirstDefenseAbility || defense >= kAfterLastDefenseAbility) {
      throw std::runtime_error(
          "encounter profile ability table is unavailable");
    }
    LearnAction(chain);
    LearnAction(defense);
    if (slot < kMappedAbilities) {
      VS::Input::LiveSettings().mapped_chain_abilities[slot] =
          static_cast<char>(chain);
      VS::Input::LiveSettings().mapped_defense_abilities[slot] =
          static_cast<char>(defense);
    }
  }
}

void LearnProfileSpells(bool all_spells) {
  for (unsigned spell_class = 0;
       spell_class < std::size(VS::Battle::spellClassCounts); ++spell_class) {
    if (VS::Battle::spellClassCounts[spell_class] == 0 ||
        VS::Battle::spellClassSpellIds[spell_class] == nullptr) {
      throw std::runtime_error("encounter profile spell table is unavailable");
    }
    const unsigned count =
        all_spells ? VS::Battle::spellClassCounts[spell_class] : 1;
    for (unsigned index = 0; index < count; ++index) {
      const unsigned action =
          VS::Battle::spellClassSpellIds[spell_class][index];
      LearnAction(action);
      // MAINMENU/2D10.c and MENU0/84.c use four consecutive action IDs per
      // rank.
      constexpr unsigned kSpellRanks = 4;
      if (all_spells && action >= kWarlockSpellExplosion &&
          action <= kWarlockSpellMeteor &&
          (action - kWarlockSpellExplosion) % kSpellRanks == 0) {
        for (unsigned rank = 1; rank < kSpellRanks; ++rank) {
          LearnAction(action + rank);
        }
      }
    }
  }
  Battle::ApplyLearnedActionUnlocks();
}
}  // namespace

const char* EncounterProfileId(EncounterProfile profile) {
  switch (profile) {
    case EncounterProfile::kPrologue:
      return "prologue";
    case EncounterProfile::kPostPrologue:
      return "post-prologue";
    case EncounterProfile::kPostMinotaur:
      return "post-minotaur";
    case EncounterProfile::kAllItemsA:
      return "all-items-a";
    case EncounterProfile::kAllItemsB:
      return "all-items-b";
    case EncounterProfile::kAllSpells:
      return "all-spells";
    case EncounterProfile::kAllAbilities:
      return "all-abilities";
    case EncounterProfile::kAllBreakArts:
      return "all-break-arts";
    case EncounterProfile::kCount:
      break;
  }
  throw std::runtime_error("invalid encounter Ashley profile");
}

void RestoreBootEventSelector() {
  // Room-entry triggers (Event_EvaluateRoomEventTriggers type 1, BATTLE.PRG
  // func_800BEC58, 4A0A8.c:4302) select source 1 without writing the event
  // id, so a fresh boot leaves its BSS zero. Restore that per Lab script
  // instead of carrying the previous script's last event id into the next
  // scene label.
  VS::Event::eventId = 0;
}

void InitializeEncounterPlayerProfile(EncounterProfile profile) {
  (void)EncounterProfileId(profile);
  if (profile == EncounterProfile::kPrologue) return;
  const auto arts = ProfileBreakArts(profile);
  // Lab-only startup state. Original 5BF94.c:3618 enables Map/Score at 3.
  constexpr int kPostPrologueStage = 3;
  constexpr unsigned kPostPrologueMenus = 0x120;
  VS::State::stateFlags.intro_state = kPostPrologueStage;
  VS::Input::LiveSettings().menu_flags |= kPostPrologueMenus;
  if (profile == EncounterProfile::kAllItemsA ||
      profile == EncounterProfile::kAllItemsB) {
    StockEncounterItems(profile);
  }
  const bool all_spells = profile == EncounterProfile::kAllSpells;
  const bool all_abilities = profile == EncounterProfile::kAllAbilities;
  const bool all_break_arts = profile == EncounterProfile::kAllBreakArts;
  if (profile == EncounterProfile::kPostMinotaur || all_abilities) {
    LearnProfileBattleAbilities(all_abilities);
  }
  for (const auto action : arts) LearnAction(action);
  if (profile == EncounterProfile::kPostMinotaur || all_spells) {
    LearnProfileSpells(all_spells);
  } else if (all_abilities || all_break_arts) {
    Battle::ApplyLearnedActionUnlocks();
  }
  VS::Core::LogInfo("encounter.profile",
                    "Ashley={} representative_test_actions={} all_spells={} "
                    "all_abilities={} all_break_arts={}",
                    EncounterProfileId(profile),
                    profile == EncounterProfile::kPostMinotaur, all_spells,
                    all_abilities, all_break_arts);
}

const char* EncounterWeaponId(EncounterWeapon weapon) {
  constexpr auto kIds = std::to_array<const char*>({
      "default",
      "dagger",
      "sword",
      "greatsword",
      "axe-mace",
      "greataxe",
      "staff",
      "heavy-mace",
      "polearm",
      "crossbow",
      "bare-hands",
  });
  static_assert(kIds.size() ==
                static_cast<std::size_t>(EncounterWeapon::kCount));
  if (weapon < EncounterWeapon::kDefault || weapon >= EncounterWeapon::kCount) {
    throw std::runtime_error("invalid encounter Ashley weapon");
  }
  return kIds[static_cast<std::size_t>(weapon)];
}

void InitializeEncounterPlayerWeapon(EncounterWeapon choice) {
  (void)EncounterWeaponId(choice);
  if (choice == EncounterWeapon::kDefault) return;
  const auto& inventory = Items::LiveInventory();
  auto state = inventory.State();
  const auto publish = [&] {
    auto configured = Items::InventoryModel::FromState(
        inventory.SharedCatalog(), inventory.Policy(), std::move(state));
    if (!configured) throw std::runtime_error(configured.error());
    Items::ReplaceLiveInventory(std::move(*configured));
  };
  if (choice == EncounterWeapon::kBareHands) {
    for (auto& weapon : state.weapons) weapon.item.equipped = false;
    publish();
    return;
  }
  auto source = ReadEncounterWeapon(choice);
  if (!source) throw std::runtime_error(source.error());
  const auto equipped = [](const auto& weapon) { return weapon.item.equipped; };
  if (std::ranges::count_if(state.weapons, equipped) != 1) {
    throw std::runtime_error(
        "weapon setup requires one New Game equipped weapon");
  }
  auto& weapon = *std::ranges::find_if(state.weapons, equipped);
  if (std::ranges::any_of(weapon.item.gems,
                          [](const auto& gem) { return gem.has_value(); })) {
    throw std::runtime_error(
        "weapon setup requires valid gem-free stock parts");
  }
  VS::Items::WeaponLoadout stats{};
  const auto built = Items::BuildWeaponStatsFromParts(stats, *source);
  if (built != Items::ItemsStatus::kOk) {
    throw std::runtime_error(std::string(Items::Describe(built)));
  }
  const auto blade = std::ranges::find(state.blades, weapon.item.blade,
                                       &Items::Slotted<Items::BladeItem>::slot);
  const auto grip = std::ranges::find(state.grips, weapon.item.grip,
                                      &Items::Slotted<Items::GripItem>::slot);
  if (blade == state.blades.end() || grip == state.grips.end()) {
    throw std::runtime_error("encounter equipped weapon parts are missing");
  }
  auto copied = Items::WriteInventoryBladeStats(blade->item, stats.blade,
                                                inventory.Items());
  if (copied) {
    copied = Items::WriteInventoryGripStats(grip->item, stats.grip,
                                            inventory.Items());
  }
  if (!copied) throw std::runtime_error(copied.error());
  weapon.item.name = stats.name;
  // Match MAINMENU/2D10.c's weapon equip restriction (staves are one-handed).
  if (VS::Menu::Framework::BladeCategoryHands()
          [static_cast<std::size_t>(choice) - 1] != 0) {
    for (auto& shield : state.shields) shield.item.equipped = false;
  }
  publish();
}

std::expected<void, std::string> ConfigureEncounter(const EncounterSetup& setup,
                                                    const EncounterZone& zone) {
  if (active) return std::unexpected("an encounter is already active");
  configured = false;
  const auto errors = ValidateEncounter(setup, zone);
  if (!errors.empty()) {
    std::ostringstream message;
    for (const auto& error : errors) message << error << "; ";
    return std::unexpected(message.str());
  }
  if (setup.external_event) {
    const auto* store = Content::DataStore::Get();
    const auto id =
        Content::EventId(static_cast<std::uint32_t>(*setup.external_event));
    if (store == nullptr) {
      return std::unexpected("External event is unavailable: " + id +
                             ": no data store is open");
    }
    const auto script = Content::LoadEventScript(*store, id);
    if (!script) {
      return std::unexpected("External event is unavailable: " +
                             script.error());
    }
  }
  if (setup.weapon >= EncounterWeapon::kDagger &&
      setup.weapon <= EncounterWeapon::kCrossbow) {
    const auto weapon = ReadEncounterWeapon(setup.weapon);
    if (!weapon) return std::unexpected(weapon.error());
  }
  std::vector<VS::Content::RoomPlacement> staged_placements;
  staged_placements.reserve(setup.enemies.size());
  for (std::size_t index = 0; index < setup.enemies.size(); ++index) {
    const auto& spawn = setup.enemies[index];
    const auto definition =
        std::ranges::find(zone.enemies, spawn.enemy, &EncounterEnemy::index);
    const auto source = ReadEncounterSpawnProfile(*definition);
    if (!source) return std::unexpected(source.error());
    const auto placement = PrepareEncounterSpawn(*source, spawn, index);
    if (!placement) return std::unexpected(placement.error());
    staged_placements.emplace_back(*placement);
    VS::Core::LogDebug(
        "encounter.spawn",
        "instance={} definition={} source={} row={} "
        "source_retains_after_defeat={} isolated_retains_after_defeat={}",
        index, spawn.enemy, definition->spawn_asset, definition->spawn_index,
        source->retain_after_defeat, placement->retain_after_defeat);
  }
  configuration = setup;
  placements = std::move(staged_placements);
  stopRequested = false;
  entered = false;
  roomPrepared = false;
  playerStatsInitialized = false;
  externalEventStarted = false;
  roomLocalEventStarted = false;
  pendingDoor = -1;
  configured = true;
  return {};
}

void InitializeEncounterPlayerStats(const EncounterStatOverrides& overrides) {
  if (!overrides.Valid()) {
    throw std::runtime_error("Ashley stat overrides must be in 1..999");
  }
  if (overrides == EncounterStatOverrides{}) return;
  auto* actor = VS::Battle::actors[0];
  if (actor == nullptr || actor->stats == nullptr) {
    throw std::runtime_error("Ashley is unavailable for encounter stat setup");
  }
  auto& stats = *actor->stats;
  if (overrides.max_hp) stats.current_hp = stats.max_hp = *overrides.max_hp;
  if (overrides.max_mp) stats.current_mp = stats.max_mp = *overrides.max_mp;
  if (overrides.strength) {
    stats.strength = stats.total_strength = *overrides.strength;
  }
  if (overrides.intelligence) {
    stats.intelligence = stats.total_intelligence = *overrides.intelligence;
  }
  if (overrides.agility) {
    stats.agility = stats.total_agility = *overrides.agility;
  }
  VS::Core::LogInfo(
      "encounter.stats", "starting HP={}/{} MP={}/{} STR={} INT={} AGI={}",
      stats.current_hp, stats.max_hp, stats.current_mp, stats.max_mp,
      stats.strength, stats.intelligence, stats.agility);
}

namespace {
// The encounter's lifetime: ends it on every exit, including the unwind of a
// cancelled or failed encounter fiber, so the next one starts clean.
class EncounterScope {
 public:
  EncounterScope() { active = true; }
  ~EncounterScope() {
    VS::Battle::ResetTargetPages();
    active = false;
    externalEventStarted = false;
    roomLocalEventStarted = false;
    pendingDoor = -1;
    gameplayInspectionReady = false;
    configured = false;
    roomPrepared = false;
  }
  EncounterScope(const EncounterScope&) = delete;
  EncounterScope& operator=(const EncounterScope&) = delete;
  EncounterScope(EncounterScope&&) = delete;
  EncounterScope& operator=(EncounterScope&&) = delete;
};
}  // namespace

void RunEncounter() {
  if (!configured || active) {
    VS::Core::LogError("encounter", "invalid encounter lifecycle entry");
    return;
  }
  {
    const EncounterScope encounter;
    VS::Boot::InitializePlatformServicesLive();
    VS::Boot::RunLiveSessionLoop(EnterOrFinishEncounter, ResumeEncounter);
  }
  VS::Core::LogInfo("encounter",
                    "session finished; no normal title entry invoked");
}

void RequestEncounterStop() { stopRequested = true; }

const char* EncounterAdjustmentName(EncounterAdjustment adjustment) {
  return kAdjustments.at(static_cast<std::size_t>(adjustment)).name;
}

std::expected<EncounterAdjustmentResult, std::string> AdjustEncounterPlayer(
    EncounterAdjustment adjustment) {
  const auto reject = [](const char* reason)
      -> std::expected<EncounterAdjustmentResult, std::string> {
    VS::Core::LogWarn("encounter.adjust", "rejected: {}", reason);
    return std::unexpected(reason);
  };
  if (static_cast<std::size_t>(adjustment) >= kAdjustments.size()) {
    return reject("UNKNOWN LAB ADJUSTMENT");
  }
  if (!active || !roomPrepared || stopRequested.load()) {
    return reject("NO READY COMBAT LAB ENCOUNTER");
  }
  constexpr int kFieldControl = 1;
  if (VS::Field::controlMode != kFieldControl ||
      VS::Battle::actionFlowMode != 0 ||
      VS::Menu::Framework::SessionState().control.current_menu !=
          VS::Menu::Framework::kMenuClosed) {
    return reject("RETURN TO IDLE FIELD BEFORE ADJUSTING ASHLEY");
  }
  auto* actor = VS::Battle::actors[0];
  if (actor == nullptr || actor->stats == nullptr || actor->defeated ||
      actor->stats->current_hp <= 0 || VS::State::stateFlags.game_over) {
    return reject("ASHLEY IS NOT ALIVE AND READY");
  }
  const auto& ai_states = VS::Battle::Ai::LiveActorStateStore();
  EncounterAdjustmentResult result{InspectActor(0, *actor, ai_states), {}};
  if (const auto applied = ApplyAdjustment(adjustment, *actor->stats);
      !applied) {
    return reject(applied.error().c_str());
  }
  result.after = InspectActor(0, *actor, ai_states);
  VS::Core::LogInfo("encounter.adjust", "applied: {}",
                    EncounterAdjustmentName(adjustment));
  return result;
}

EncounterState InspectEncounter() {
  if (!active || !roomPrepared) return {};
  return InspectGameplay();
}

namespace {
void InspectLearnedActions(EncounterState& state) {
  const auto* store = Content::DataStore::Get();
  const auto* catalog = store != nullptr ? store->Actions() : nullptr;
  if (catalog == nullptr) return;
  const auto append_unlocked = [&](const auto& actions) {
    for (const auto& action : actions) {
      if (VS::State::IsActionUnlocked(action.id)) {
        state.learned_actions.push_back(action.id);
      }
    }
  };
  append_unlocked(catalog->actions);
  append_unlocked(catalog->native_actions);
}

void InspectInventory(EncounterState& state) {
  const auto& inventory = Items::LiveInventory();
  for (const auto& entry : inventory.State().misc) {
    const auto ref = inventory.Items().Find(entry.item.definition);
    const auto* definition = ref ? inventory.Items().Get(*ref) : nullptr;
    if (definition == nullptr) {
      throw std::runtime_error("encounter misc item definition is missing");
    }
    state.items.push_back(
        {entry.slot,
         definition->legacy_id ? static_cast<int>(*definition->legacy_id) : 0,
         entry.item.count,
         definition->legacy_id ? std::string{} : definition->id});
  }
}

void InspectPendingLoot(EncounterState& state) {
  for (const auto* node = VS::Items::lootListHead; node != nullptr;
       node = node->next) {
    if (state.pending_loot.size() >= EncounterLimits::kActorSlots) {
      throw std::runtime_error("encounter loot list exceeds actor storage");
    }
    EncounterLootState loot;
    loot.source_actor = node->actor_id;
    for (std::size_t slot = 0; slot < std::size(node->loot.misc); ++slot) {
      const auto& item = node->loot.misc[slot];
      if (!item.item.definition.empty() && item.item.count != 0) {
        const auto& catalog = Items::LiveInventory().Items();
        const auto ref = catalog.Find(item.item.definition);
        const auto* definition = ref ? catalog.Get(*ref) : nullptr;
        if (definition == nullptr) {
          throw std::runtime_error("pending loot definition is missing");
        }
        loot.items.push_back(
            {static_cast<int>(slot),
             definition->legacy_id ? static_cast<int>(*definition->legacy_id)
                                   : 0,
             item.item.count,
             definition->legacy_id ? std::string{} : definition->id});
      }
    }
    state.pending_loot.push_back(std::move(loot));
  }
}

void InspectFloorTriggers(EncounterState& state) {
  const VS::Field::RoomInstance* const room = VS::Field::CurrentRoomInstance();
  if (room == nullptr) return;
  for (const VS::Field::FloorTrigger& trigger : room->floor_triggers) {
    state.floor_triggers.push_back(
        {VS::Field::TriggerKind(trigger.record), trigger.record.tile.x,
         trigger.record.tile.z, trigger.activation, trigger.marker_fade});
  }
}
}  // namespace

EncounterState InspectGameplay() {
  EncounterState state;
  state.ready = gameplayInspectionReady &&
                VS::Boot::LiveSessionState().gameplay_active &&
                VS::Field::controlMode != 0;
  if (!state.ready) return state;
  state.zone = VS::Field::zoneContext.zone_id;
  state.room = VS::Field::zoneContext.room_id;
  state.control_mode = VS::Field::controlMode;
  state.game_over = VS::State::stateFlags.game_over != 0;
  state.field_rendering_enabled =
      VS::Field::LiveRoomRenderState().field_rendering_enabled;
  state.menu_state = VS::Menu::Framework::SessionState().control.current_menu;
  if (state.menu_state != VS::Menu::Framework::kMenuClosed &&
      VS::Menu::Framework::SessionItemRows().items != nullptr) {
    state.menu_highlighted_row = VS::Menu::Framework::LiveHighlightedRow();
  }
  state.roulette = InspectRoulette(state.menu_state);
  if (constexpr int kResultsMenu = 15; state.menu_state == kResultsMenu) {
    state.results_screen =
        static_cast<unsigned char>(VS::State::stateFlags.menu_f_submenu);
  }
  state.frame_buffer = VS::Render::frameBuf;
  state.transition = VS::Field::screenTransitionStep;
  const auto buttons = VS::Input::LiveButtons();
  state.native_buttons = buttons.held;
  state.native_pressed = buttons.pressed;
  state.action_phase = VS::Battle::actionFlowMode;
  InspectLearnedActions(state);
  constexpr int kLootFlag = 0xAB;
  constexpr int kLootAvailable = 3;
  state.rewards_available =
      VS::State::LiveScriptFlag(kLootFlag) >= kLootAvailable;
  if (VS::Battle::actionState != nullptr) {
    InspectTargeting(state, *VS::Battle::actionState);
  }
  for (int slot = 0; slot < EncounterLimits::kActorSlots; ++slot) {
    const auto* actor = VS::Battle::actors[slot];
    if (actor == nullptr || actor->stats == nullptr) continue;
    state.actors.push_back(
        InspectActor(slot, *actor, VS::Battle::Ai::LiveActorStateStore()));
  }
  InspectInventory(state);
  InspectPendingLoot(state);
  InspectFloorTriggers(state);
  return state;
}

namespace {
// Canonical cursors, not process addresses: a cursor's index is relative to
// its own region's mounted program, so a trace compares across runs and builds.
nlohmann::json InspectThreads() {
  auto threads = nlohmann::json::array();
  const auto& execution = Event::LiveScriptExecution();
  for (std::size_t index = 0; index < execution.wait_frames.size(); ++index) {
    const auto cursor =
        Event::LiveScriptVm().ThreadCursor(static_cast<int>(index));
    nlohmann::json thread{{"thread", index}, {"cursor", nullptr}};
    if (cursor.Present()) {
      const auto source = Event::LeaseLiveScriptSource(cursor.region);
      thread["cursor"] = {
          {"region", ScriptRegionName(cursor.region)},
          {"index", cursor.index},
          {"generation", cursor.generation},
          {"mounted", source && source->View(cursor) != nullptr}};
    }
    thread["wait_frames"] = execution.wait_frames[index];
    thread["dialogue_wait"] = VS::Event::isTextBoxAwaitingClose[index];
    threads.push_back(std::move(thread));
  }
  return threads;
}

nlohmann::json InspectModels() {
  auto models = nlohmann::json::array();
  for (std::size_t slot = 0; slot < std::size(VS::Actors::actorRecords);
       ++slot) {
    const auto* actor = VS::Actors::actorRecords[slot];
    if (actor == nullptr) continue;
    models.push_back(
        {{"slot", slot},
         {"model", actor->model_id},
         {"bones", actor->instance.bone_count},
         {"position",
          {actor->instance.position.vx, actor->instance.position.vy,
           actor->instance.position.vz}},
         {"facing", actor->instance.facing},
         {"animation", actor->animation_id},
         {"animation_set", actor->animation_set},
         {"frame", actor->pose.frame},
         {"length", actor->animation_length},
         {"queued_animation", actor->queued_animation},
         {"holding_last_frame", actor->pose.holding_last_frame != 0},
         {"animation_locked", actor->animation_locked != 0},
         {"attached", actor->instance.is_attached != 0},
         {"attachment_parent",
          static_cast<unsigned>(actor->instance.attach_parent)},
         {"attachment_bone",
          static_cast<unsigned>(actor->instance.attach_bone)},
         {"appearance",
          static_cast<unsigned>(actor->instance.action_animation_state)}});
  }
  return models;
}

// The effect trace (#216): the effect runtime's progress counters, its
// primary and secondary instances with their timelines, the curve samples,
// the BIOS rand() state and the outputs the effect timelines asked for since
// the previous trace (Effects/OutputTrace.hpp).
// A chain holds a few dozen instances; a longer walk means a broken chain.
constexpr std::size_t kMaxTracedEffectInstances = 256;

nlohmann::json EncodeEffectTimeline(
    const VS::Effects::LiveEffectTimeline& timeline) {
  auto tracks = nlohmann::json::array();
  for (const VS::Effects::LiveTimelineTrack& track : timeline.Tracks()) {
    tracks.push_back(nlohmann::json::array({track.header.kind, track.key_index,
                                            track.curve_frame, track.key_timer,
                                            track.key_parameter}));
  }
  return {{"frame", timeline.frame},
          {"flags", timeline.flags},
          {"active", timeline.active_tracks},
          {"tracks", std::move(tracks)}};
}

nlohmann::json EncodeEffectInstance(
    const VS::Effects::LiveEffectInstance& instance) {
  auto registers = nlohmann::json::array();
  for (const char value : instance.registers) {
    registers.push_back(static_cast<int>(value));
  }
  nlohmann::json encoded{
      {"effect", instance.context.effect_id},
      {"phase", instance.context.phase},
      {"priority", static_cast<int>(instance.priority)},
      {"script", instance.script_index},
      {"frame", static_cast<unsigned>(instance.frame)},
      {"token", static_cast<unsigned>(instance.token)},
      {"children", static_cast<unsigned>(instance.child_count)},
      {"particles", static_cast<int>(instance.particle_count)},
      {"registers", std::move(registers)}};
  if (instance.context.timeline != nullptr) {
    encoded["timeline"] = EncodeEffectTimeline(*instance.context.timeline);
  }
  return encoded;
}

nlohmann::json EncodeEffectChain(const VS::Effects::LiveEffectInstance* first) {
  auto chain = nlohmann::json::array();
  for (const auto* instance = first;
       instance != nullptr && chain.size() < kMaxTracedEffectInstances;
       instance = instance->next) {
    chain.push_back(EncodeEffectInstance(*instance));
  }
  return chain;
}

nlohmann::json EncodeEffectCurves() {
  auto curves = nlohmann::json::array();
  const std::span samples(VS::Effects::curveSamples);
  for (std::size_t index = 0; index < samples.size(); ++index) {
    if (samples[index] != 0) {
      curves.push_back(nlohmann::json::array({index, samples[index]}));
    }
  }
  return curves;
}

nlohmann::json EncodeEffectOutputs(
    const VS::Effects::EffectOutputRecord& record) {
  nlohmann::json encoded = nlohmann::json::object();
  if (!record.outputs.empty()) {
    auto outputs = nlohmann::json::array();
    for (const VS::Effects::EffectOutput& output : record.outputs) {
      const auto values = std::span(output.values).first(output.count);
      outputs.push_back({{"kind", VS::Effects::EffectOutputName(output.kind)},
                         {"effect", output.effect_id},
                         {"frame", output.frame},
                         {"values", std::vector<std::int32_t>(values.begin(),
                                                              values.end())}});
    }
    encoded["outputs"] = std::move(outputs);
  }
  if (record.dropped != 0) encoded["dropped_outputs"] = record.dropped;
  return encoded;
}

nlohmann::json InspectEffects(const VS::Effects::EffectOutputRecord& outputs) {
  nlohmann::json effects{{"busy", VS::Effects::effectBusyFlags},
                         {"phase", VS::Effects::primaryPhase},
                         {"tracks", VS::Effects::trackCount},
                         {"started_tracks", VS::Effects::startedTrackCount},
                         {"pending_tracks", VS::Effects::pendingTracks},
                         {"rng", VS::Core::BiosRand().State()}};
  if (VS::Effects::primaryInstances != nullptr ||
      VS::Effects::secondaryInstances != nullptr) {
    effects["request"] = VS::Effects::actionRequest.effect_id;
    effects["secondary_request"] = VS::Effects::secondaryRequest.effect_id;
    effects["primary"] = EncodeEffectChain(VS::Effects::primaryInstances);
    effects["secondary"] = EncodeEffectChain(VS::Effects::secondaryInstances);
    effects["curves"] = EncodeEffectCurves();
  }
  effects.update(EncodeEffectOutputs(outputs));
  return effects;
}
}  // namespace

nlohmann::json InspectGameplayScene(const EncounterState& state) {
  const bool available = state.ready && gameplayInspectionReady &&
                         VS::Boot::LiveSessionState().gameplay_active &&
                         VS::Field::controlMode != 0;
  nlohmann::json scene{
      {"available", available},
      {"in_game", VS::Boot::LiveSessionState().gameplay_active}};
  // ENDING.PRG staff roll (Start skips it) and _renderCongratulationsScreen,
  // which holds until any pressed button once the credits have finished.
  const VS::Ending::EndingInspection ending =
      VS::Ending::LiveEndingInspection();
  scene["ending"] = {{"credits_finished", ending.credits_finished},
                     {"credits_skip_requested", ending.credits_skip_requested},
                     {"results_frame", ending.results_frame},
                     {"results_leaving", ending.results_leaving}};
  // Taken every tick, so each output stays with the tick that issued it.
  const VS::Effects::EffectOutputRecord outputs =
      VS::Effects::TakeEffectOutputs();
  if (!available) {
    auto issued = EncodeEffectOutputs(outputs);
    if (!issued.empty()) scene["effects"] = std::move(issued);
    return scene;
  }
  const auto& camera = VS::Field::sphericalCamera;
  const auto& execution = VS::Event::LiveScriptExecution();
  scene["id"] = VS::Field::zoneContext.scene_id;
  scene["event"] = {{"id", VS::Event::eventId},
                    {"source", VS::Event::eventSource},
                    {"phase", VS::Event::playbackPhase},
                    {"skip_state", static_cast<int>(execution.skip)},
                    {"forced_skip", execution.skip_forced},
                    {"main_thread_finished", execution.main_thread_finished},
                    {"threads", InspectThreads()}};
  auto waits = nlohmann::json::array();
  for (const std::uint8_t wait : VS::Event::isTextBoxAwaitingClose) {
    waits.push_back(wait != 0);
  }
  scene["event"]["dialogue_waits"] = std::move(waits);
  // func_800B7398 (event opcode 0x1C) holds the script until a face button
  // confirms the highlighted text-box choice.
  scene["event"]["choice_active"] = VS::Event::isTextSelectionActive != 0;
  scene["camera"] = {{"yaw", camera.values.yaw},
                     {"pitch", camera.values.pitch},
                     {"distance", camera.values.distance},
                     {"mode", camera.values.mode},
                     {"turn", camera.motion.turn},
                     {"target_yaw", camera.motion.target_yaw},
                     {"turn_speed", camera.motion.turn_speed}};
  const auto& view = VS::Render::FrameScratchpad().view_matrix;
  scene["camera"]["view_rotation"] = {
      {view.m[0][0], view.m[0][1], view.m[0][2]},
      {view.m[1][0], view.m[1][1], view.m[1][2]},
      {view.m[2][0], view.m[2][1], view.m[2][2]}};
  scene["camera"]["view_translation"] = {view.t[0], view.t[1], view.t[2]};
  scene["effects"] = InspectEffects(outputs);
  scene["models"] = InspectModels();
  return scene;
}

namespace {
EncounterDoorRequest CheckDoorRequest(int index) {
  if (!active ||
      configuration.room_policy != EncounterRoomPolicy::kOriginalRoom) {
    return {EncounterDoorRequestStatus::kInvalid,
            "original-room session required"};
  }
  if (!gameplayInspectionReady || !roomPrepared ||
      VS::Field::controlMode != 1 || VS::Event::playbackPhase != 0 ||
      VS::Field::LiveScreenTransitionPhase() != 0 ||
      VS::Actors::actorRecords[0] == nullptr) {
    return {EncounterDoorRequestStatus::kBusy,
            "source event/transition still active"};
  }
  const std::span<const VS::Content::RoomDoor> doors =
      VS::Field::CurrentRoomDoors();
  if (index < 0 || static_cast<std::size_t>(index) >= doors.size()) {
    return {EncounterDoorRequestStatus::kInvalid,
            "door index does not match inventory"};
  }
  const VS::Field::DoorRecord door =
      VS::Field::RoomDoorRecord(doors[static_cast<std::size_t>(index)]);
  const auto value = static_cast<unsigned char>(VS::State::LiveScriptFlag(
      static_cast<std::int16_t>(door.required_flag_id)));
  if (value < door.required_flag_value) {
    return {EncounterDoorRequestStatus::kBlocked,
            std::format("flag {} is {} but requires {}",
                        static_cast<unsigned>(door.required_flag_id), value,
                        static_cast<unsigned>(door.required_flag_value))};
  }
  return {EncounterDoorRequestStatus::kAccepted, {}};
}

void ApplyPendingDoorRequest() {
  if (pendingDoor < 0 || !gameplayInspectionReady || !roomPrepared) return;
  if (VS::Field::zoneContext.zone_id != pendingDoorZone ||
      VS::Field::zoneContext.room_id != pendingDoorRoom) {
    VS::Core::LogError("field.door-test",
                       "source changed before queued door {} executed",
                       pendingDoor);
    pendingDoor = -1;
    return;
  }
  const auto checked = CheckDoorRequest(pendingDoor);
  if (checked.status == EncounterDoorRequestStatus::kBusy) return;
  const int index = std::exchange(pendingDoor, -1);
  if (checked.status != EncounterDoorRequestStatus::kAccepted) {
    VS::Core::LogWarn("field.door-test", "queued door {} rejected: {}", index,
                      checked.reason);
    return;
  }
  const VS::Field::DoorRecord door = VS::Field::RoomDoorRecord(
      VS::Field::CurrentRoomDoors()[static_cast<std::size_t>(index)]);
  VS::Core::LogInfo("field.door-test",
                    "begin source={}/{} door={} destination={}/{}",
                    pendingDoorZone, pendingDoorRoom, index,
                    door.destination_zone_id, door.destination_room_id);
  // Same handoff as Field_CheckActorTriggers (146C.c), after its door gate.
  constexpr int kTransitionSpeed = 8;
  if (door.destination_zone_id == VS::Field::zoneContext.zone_id) {
    VS::Field::LiveBeginRoomTransition(door, 0, kTransitionSpeed);
  } else {
    VS::Field::LiveBeginZoneTransition(door, 0, kTransitionSpeed);
  }
  VS::Actors::ResetLiveActorRunMomentum(0);
  VS::Field::SetLiveEntranceDoor(door);
}
}  // namespace

EncounterDoorRequest RequestEncounterDoorTransition(int index) {
  if (pendingDoor >= 0) {
    return {EncounterDoorRequestStatus::kBusy, "door request already pending"};
  }
  const auto checked = CheckDoorRequest(index);
  if (checked.status != EncounterDoorRequestStatus::kAccepted) return checked;
  pendingDoor = index;
  pendingDoorZone = VS::Field::zoneContext.zone_id;
  pendingDoorRoom = VS::Field::zoneContext.room_id;
  return {EncounterDoorRequestStatus::kAccepted, {}};
}
}  // namespace VS::Game

std::optional<std::vector<VS::Content::RoomPlacement>>
VS::Boot::EncounterRoomPlacements() {
  if (!VS::Game::active) return std::nullopt;
  VS::Game::roomPrepared = false;
  if (!VS::Game::UsesConfiguredEncounterPlacements(
          VS::Game::configuration, VS::Field::zoneContext.zone_id,
          VS::Field::zoneContext.room_id, VS::Game::externalEventStarted)) {
    VS::Core::LogDebug(
        "encounter.spawn", "using original placements zone={} room={}",
        VS::Field::zoneContext.zone_id, VS::Field::zoneContext.room_id);
    return std::nullopt;
  }
  VS::Core::LogDebug("encounter.spawn", "installing {} room placements",
                     VS::Game::placements.size());
  return VS::Game::placements;
}

int VS::Boot::EncounterUsesRoomEvents() {
  return !VS::Game::active ||
         VS::Game::UsesEncounterRoomEvents(VS::Game::configuration,
                                           VS::Game::externalEventStarted);
}

VS::Event::RoomEventLoad VS::Game::LoadEncounterRoomEvents() {
  return Event::LoadLiveRoomEventSections({});
}

void VS::Boot::EncounterPollStop() {
  VS::Game::gameplayInspectionReady = true;
  if (VS::Game::active) {
    if (!VS::Game::playerStatsInitialized) {
      VS::Game::InitializeEncounterPlayerStats(
          VS::Game::configuration.stat_overrides);
      VS::Game::playerStatsInitialized = true;
    }

    VS::Game::roomPrepared = true;
    if (VS::Game::stopRequested.load()) {
      VS::Game::pendingDoor = -1;
      VS::Boot::ResetToTitleLive();
    } else {
      VS::Game::ApplyPendingDoorRequest();
      // External and room-local components start at the first free-control
      // frame in the configured room, after any production entry events.
      const bool configured_room_ready =
          VS::Event::playbackPhase == 0 && VS::Field::controlMode == 1 &&
          VS::Field::zoneContext.zone_id == VS::Game::configuration.zone &&
          VS::Field::zoneContext.room_id == VS::Game::configuration.room;
      if (VS::Game::configuration.external_event &&
          !VS::Game::externalEventStarted && configured_room_ready) {
        const int event = *VS::Game::configuration.external_event;
        // Original 4A0A8.c:4302 direct-event request; no story flag mutation.
        const int result = VS::Event::EvaluateRoomEventTriggersEntry(
            VS::Game::kDirectEventTrigger, event, nullptr, 0);
        if (result != 1) {
          VS::Core::Errorf("encounter.event",
                           "Cannot queue external event %d: result=%d", event,
                           result);
          std::abort();
        }
        VS::Game::externalEventStarted = true;
        VS::Core::LogInfo("encounter.event",
                          "Starting external event {} in zone {} room {}; "
                          "component fixture, not story progression",
                          event, VS::Field::zoneContext.zone_id,
                          VS::Field::zoneContext.room_id);
        VS::Event::BeginLiveQueuedCutscene();
      } else if (VS::Game::configuration.room_local_event &&
                 !VS::Game::roomLocalEventStarted && configured_room_ready) {
        const int selector = *VS::Game::configuration.room_local_event;
        const auto room = VS::Event::LiveRoomScriptSections();
        if (selector < 0 || !room ||
            !room->HasDoorScript(static_cast<std::size_t>(selector))) {
          VS::Core::Errorf("encounter.event",
                           "Room %d/%d has no local event %d",
                           VS::Field::zoneContext.zone_id,
                           VS::Field::zoneContext.room_id, selector);
          std::abort();
        }
        // Same queue state as a satisfied local room trigger (0x8000 event id)
        // in func_800BEC58 (4A0A8.c:4302); the trigger conditions are skipped.
        VS::Event::eventId = static_cast<int16_t>(selector);
        VS::Event::eventSource = 2;
        VS::Event::playbackPhase = 1;
        VS::Event::isDirectEventRequest = 0;
        VS::Game::roomLocalEventStarted = true;
        VS::Core::LogInfo("encounter.event",
                          "Starting room-local event {} in zone {} room {}; "
                          "trigger conditions not evaluated",
                          selector, VS::Field::zoneContext.zone_id,
                          VS::Field::zoneContext.room_id);
        VS::Event::BeginLiveQueuedCutscene();
      }
    }
  }
}

void VS::Boot::ResetGameplayInspection() {
  VS::Game::gameplayInspectionReady = false;
}
