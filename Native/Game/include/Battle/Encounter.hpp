#pragma once

#include <array>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <vector>

#include "Event/RoomTriggers.hpp"

namespace VS::Game {

[[nodiscard]] Event::RoomEventLoad LoadEncounterRoomEvents();

struct EncounterLimits {
  static constexpr int kEnemies = 8;
  static constexpr int kActorSlots = 16;
  static constexpr int kTiles = 32;
  static constexpr int kFacings = 4;
  static constexpr int kEnemyIdEnd = 127;
  static constexpr int kLastZone = 255;
  static constexpr int kLastExternalEvent = 9999;
  // Room-local event selectors: the original rooms' 16 door script entries
  // (RoomEventSections::HasDoorScript).
  static constexpr int kLastRoomLocalEvent = 15;
  // Last index of the original 200-entry music -> wave bank map.
  static constexpr int kLastMusic = 199;
  static constexpr int kStatusTimers = 8;
  static constexpr int kPositionAxes = 3;
  static constexpr int kMinPlayerStat = 1;
  static constexpr int kMaxPlayerStat = 999;
};

// A start tile in the original placement encoding: facing is the quarter turn
// the actor faces (0..3) and surface is the collision layer it stands on.
// Configured placements use only the static layers (0 or 1); a door's
// destination keeps its arrival surface, which can also name a moving platform
// (2..6) or a drop (7), as in ActorPlacement.cpp's PlaceOnLayer.
struct EncounterPosition {
  int x = 0;
  int z = 0;
  int facing = 0;
  int surface = 0;
  bool operator==(const EncounterPosition&) const = default;
};

struct EncounterEnemy {
  int index = 0;
  std::string name;
  int hp = 0;
  int mp = 0;
  bool secondary_model = false;
  std::string unavailable_reason;
  std::string spawn_asset;
  int spawn_index = -1;
  bool operator==(const EncounterEnemy&) const = default;
};

enum class EncounterFloor { kSupported, kBlocked, kPit, kNoFloor };

struct EncounterDoor {
  int index = 0;
  int destination_zone = 0;
  int destination_room = 0;
  int tile_x = 0;
  int tile_z = 0;
  int layer = 0;
  EncounterPosition destination;
  int required_flag = 0;
  int required_value = 0;
  int door_id = 0;
  bool entry_step = false;
  bool operator==(const EncounterDoor&) const = default;
};

struct EncounterRoom {
  int index = 0;
  std::string asset;
  int width = 0;
  int depth = 0;
  EncounterPosition entrance;
  std::string unavailable_reason;
  std::vector<EncounterFloor> floor;
  std::vector<EncounterDoor> doors;
  bool operator==(const EncounterRoom&) const = default;
};

struct EncounterZone {
  int id = 0;
  std::string asset;
  int music = 0;
  std::vector<EncounterRoom> rooms;
  std::vector<EncounterEnemy> enemies;
  bool operator==(const EncounterZone&) const = default;
};

struct EncounterSpawn {
  int enemy = 0;
  EncounterPosition position;
};

enum class EncounterProfile {
  kPrologue,
  kPostPrologue,
  kPostMinotaur,
  kAllItemsA,
  kAllItemsB,
  kAllSpells,
  kAllAbilities,
  kAllBreakArts,
  kCount
};
const char* EncounterProfileId(EncounterProfile profile);
// Lab startup only, after normal New Game initialization and overlay loading.
void InitializeEncounterPlayerProfile(EncounterProfile profile);
// Lab script startup only: restores the event VM selector's fresh-boot value.
void RestoreBootEventSelector();

enum class EncounterWeapon {
  kDefault,
  kDagger,
  kSword,
  kGreatsword,
  kAxeMace,
  kGreataxe,
  kStaff,
  kHeavyMace,
  kPolearm,
  kCrossbow,
  kBareHands,
  kCount
};
const char* EncounterWeaponId(EncounterWeapon weapon);
// Lab startup only, after New Game inventory initialization, before
// profiles/spawn.
void InitializeEncounterPlayerWeapon(EncounterWeapon weapon);

struct EncounterStatOverrides {
  std::optional<int> max_hp;
  std::optional<int> max_mp;
  std::optional<int> strength;
  std::optional<int> intelligence;
  std::optional<int> agility;
  bool Valid() const;
  bool operator==(const EncounterStatOverrides&) const = default;
};

// Lab startup only, after Ashley's normal actor/equipment initialization.
void InitializeEncounterPlayerStats(const EncounterStatOverrides& overrides);

enum class EncounterRoomPolicy { kIsolatedCombat, kOriginalRoom };

struct EncounterSetup {
  int zone = 0;
  int room = 0;
  std::uint32_t seed = 1;
  EncounterPosition player;
  std::vector<EncounterSpawn> enemies;
  EncounterProfile profile = EncounterProfile::kPrologue;
  EncounterStatOverrides stat_overrides;
  EncounterWeapon weapon = EncounterWeapon::kDefault;
  EncounterRoomPolicy room_policy = EncounterRoomPolicy::kIsolatedCombat;
  std::optional<int> external_event;
  // Room-local scene selector (0..15) started once at the first free-control
  // frame in the configured production room, as a room trigger would queue it,
  // without evaluating that trigger's gameplay conditions.
  std::optional<int> room_local_event;
  // Declared campaign story-progress value (script flag 0x82), applied after
  // New Game initialization and before the first room load.
  std::optional<int> story_progress;
  // Declared completed-game count (vs_main_flags_t.clearCount, script flag 0),
  // the value a cleared save carries into New Game+. Applied after New Game
  // initialization and before the first room load.
  std::optional<int> clear_count;
  // Declared puzzle rooms already crossed once (their time-trial unlock script
  // flags, 221..242), which room scripts set when Ashley reaches the far room
  // after a pass. Applied with the other declared start state.
  std::vector<int> crossed_puzzles;
  // Title idle-timeout exit cause (3 = attract cutscene 1, 4 = cutscene 2).
  // Starts through the original VS::Title::PrepareExit and entry mode, so the
  // original game loop returns to title when the demo ends or on any button.
  std::optional<int> attract_demo;
  // Declared predecessor music id whose mapped wave bank the original route
  // left loaded. Only valid for zones whose ZND music id is 0, which keep the
  // previous zone's bank instead of loading one (_finishLoadZnd).
  std::optional<int> inherited_music;
};

inline constexpr int kAttractDemoCutscene1 = 3;
inline constexpr int kAttractDemoCutscene2 = 4;

// Reads each extracted zone's ZND and its rooms' converted records, as the
// room loader does; a content-keyed derived cache avoids repeated decoding.
// The zones are in id order. Does not initialize gameplay or edit definitions.
std::expected<std::vector<EncounterZone>, std::string> ReadEncounterCatalog(
    bool strict = false);
std::vector<std::string> ValidateEncounter(const EncounterSetup& setup,
                                           const EncounterZone& zone);

enum class EncounterDoorRequestStatus { kAccepted, kBusy, kBlocked, kInvalid };
struct EncounterDoorRequest {
  EncounterDoorRequestStatus status;
  std::string reason;
};
// Queue a gated loader handoff on the game fiber, without changing progress
// flags. Diagnostic original-room sessions only, not physical traversal proof.
EncounterDoorRequest RequestEncounterDoorTransition(int index);

struct EncounterActorState {
  int slot = 0;
  int hp = 0;
  int mp = 0;
  int max_hp = 0;
  int max_mp = 0;
  int risk = 0;
  int strength = 0;
  int intelligence = 0;
  int agility = 0;
  int total_strength = 0;
  int total_intelligence = 0;
  int total_agility = 0;
  std::uint32_t walk_speed = 0;
  std::uint32_t run_speed = 0;
  std::uint32_t statuses = 0;
  std::array<std::uint8_t, EncounterLimits::kStatusTimers> status_timers{};
  int command = 0;
  int command_state = 0;
  int weapon_drawn = 0;
  int weapon_category = 0;
  int weapon_blade = 0;
  int weapon_grip = 0;
  std::string weapon_blade_definition{};
  std::string weapon_grip_definition{};
  int weapon_model = 0;
  int shield_model = 0;
  std::uint32_t actor_flags = 0;
  std::uint32_t recovery = 0;
  int x = 0;
  int y = 0;
  int z = 0;
  int spawn_index = 0;
  bool defeated = false;
  bool ai_present = false;
  int ai_target = -1;
  int ai_candidates = 0;
  int ai_engagement_frames = 0;
  int ai_movement_mode = 0;
  int ai_destination_x = 0;
  int ai_destination_z = 0;
  int awareness_marker = 0;
};

struct EncounterItemState {
  int slot = 0;
  int id = 0;
  int count = 0;
  // Native-only items have no numeric id; preserve the original trace
  // otherwise.
  std::string definition{};
};

struct EncounterLootState {
  int source_actor = 0;
  std::vector<EncounterItemState> items;
};

struct EncounterFloorTriggerState {
  int kind = 0;
  int tile_x = 0;
  int tile_z = 0;
  int activation = 0;
  int marker_fade = 0;
};

struct EncounterTargetState {
  int actor = 0;
  int limb = 0;
  std::array<int, EncounterLimits::kPositionAxes> position{};
};

// BATTLE.PRG D_800EB9B8 volumes: each kind's horizontal semi-axis is
// extents[axis] * 32 world units (func_800C1034..func_800C1384).
struct EncounterTargetVolumeState {
  int kind = 0;
  int half_x = 0;
  int half_z = 0;
  int angle = 0;
  std::array<int, EncounterLimits::kPositionAxes> position{};
};

struct EncounterTargetPageState {
  int total = 0;
  int page = 0;
  int pages = 0;
  int first = 0;
  int visible = 0;
  int selected = -1;
};

struct EncounterRouletteState {
  int entry_phase = 0;
  int screen_state = 0;
  int timer = 0;
  unsigned animation = 0;
  int reel = 0;
  unsigned selection = 0;
  std::uint32_t bios_state = 0;
};

struct EncounterState {
  bool ready = false;
  int zone = 0;
  int room = 0;
  std::uint32_t control_mode = 0;
  bool game_over = false;
  bool field_rendering_enabled = false;
  int menu_state = -1;
  int menu_highlighted_row = -1;
  std::optional<EncounterRouletteState> roulette;
  // MENUF submenu (StateFlags 0xB6) while the Results menu is open, else -1.
  int results_screen = -1;
  int frame_buffer = 0;
  std::uint32_t transition = 0;
  std::uint32_t native_buttons = 0;
  std::uint32_t native_pressed = 0;
  unsigned action_phase = 0;
  int action = 0;
  int source_actor = 0;
  int target_count = 0;
  std::array<int, EncounterLimits::kPositionAxes> area_center{};
  bool area_positioning = false;
  std::vector<EncounterTargetVolumeState> area_volumes;
  std::vector<EncounterTargetState> target_previews;
  EncounterTargetPageState target_page;
  bool rewards_available = false;
  std::vector<EncounterActorState> actors;
  std::vector<std::string> learned_actions;
  std::vector<EncounterItemState> items;
  std::vector<EncounterLootState> pending_loot;
  std::vector<EncounterFloorTriggerState> floor_triggers;
};

// Shared read-only field inspection. Empty while loading, outside gameplay,
// or after room/session teardown; does not require a Combat Lab setup.
EncounterState InspectGameplay();

enum class EncounterAdjustment {
  kLowerHp,
  kLowerMp,
  kRaiseRisk,
  kPoison,
  kParalysis,
  kNumbness,
  kCurse,
  kSilence,
  kStrengthDown,
  kIntelligenceDown,
  kAgilityDown,
  kEquipmentDown,
  kRestoreMp,
  kCount
};

struct EncounterAdjustmentResult {
  EncounterActorState before;
  EncounterActorState after;
};

const char* EncounterAdjustmentName(EncounterAdjustment adjustment);
// Lab-only preconditions, never item results. Refuses normal game sessions,
// loading, menus, active actions, and dead/missing Ashley.
std::expected<EncounterAdjustmentResult, std::string> AdjustEncounterPlayer(
    EncounterAdjustment adjustment);

// A single production session can be active: existing gameplay owns globals.
// RunEncounter must execute on a Platform::GameFiber, like
// VS::Boot::RunLiveGame.
std::expected<void, std::string> ConfigureEncounter(const EncounterSetup& setup,
                                                    const EncounterZone& zone);
void RunEncounter();
void RequestEncounterStop();
EncounterState InspectEncounter();

}  // namespace VS::Game
