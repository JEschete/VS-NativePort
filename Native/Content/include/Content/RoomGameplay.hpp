#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "Content/EmbeddedAudio.hpp"
#include "Content/EventScript.hpp"
#include "Content/JsonText.hpp"
#include "Content/MpdFile.hpp"
#include "Content/RoomReferences.hpp"

// Typed room gameplay records (#198): doors (room section 3), environment
// (10), minimap scene (14), tiled background (15), containers (18) and sound
// effects (19), and the file-level event triggers, entry script, door
// scripts, placements and loot. Meanings cite the native readers under
// Native/Game; values nothing reads stay out of the records and go to
// RoomGameplayImport for an exact rebuild.
//
// Cross-asset references keep their legacy numbers here; the JSON form names
// them through RoomReferences in the domains RoomReferences.hpp lists:
// zone-room (RoomZoneRoomKey, catalogs/world/zone-rooms.csv), item and enemy.
// The tiled background is named by its converted layout id; only the MPD
// codec maps it to its FAR file (RoomBackgroundKey), through the table the
// room converter passes.
namespace VS::Content {

// --- Doors (Field/Mpd.hpp MpdDoorRecord; Field/Doors.hpp)

// A room by its zone number and its slot in that zone (the door, fall and
// minimap targets; zone-rooms.csv).
struct RoomSlotRef {
  std::uint32_t zone = 0;
  std::uint32_t slot = 0;
  friend bool operator==(const RoomSlotRef&, const RoomSlotRef&) = default;
};

// The tile layer of a drop in: the actor falls onto layer 0 from above
// (Actors/ActorPlacement.hpp kDropPlacementLayer). Layers 0 and 1 are the
// room's; 2 + n is moving platform n.
inline constexpr std::uint32_t kRoomDropInLayer = 7;

struct RoomDoor {
  // The trigger tile in 128-unit tiles; layers 2 and up match any tile on the
  // layer (Field/DoorMatches.cpp, PlatformLayers.hpp kFirstPlatformLayer).
  std::uint32_t tile_x = 0;
  std::uint32_t tile_z = 0;
  std::uint32_t floor_layer = 0;
  RoomSlotRef target;
  // Taken only when script flag `required_flag` >= the value
  // (Field/ChestInteractions.cpp TryAshleyTileDoor).
  std::uint32_t required_flag = 0;
  std::uint32_t required_flag_value = 0;
  // Ashley's arrival in the target room (RoomLoading.cpp
  // PlaceAshleyAtRoomEntrance): tile, tile layer (0 and 1 the room's layers,
  // 2 + n moving platform n, or kRoomDropInLayer), facing quadrant (x 64 of
  // 256), a 0x40-unit step inward, and the walk-in facing rule
  // (ActorCommandsLive.cpp DoorEntryFacing).
  std::uint32_t entry_tile_x = 0;
  std::uint32_t entry_tile_z = 0;
  std::uint32_t entry_surface = 0;
  std::uint32_t entry_facing = 0;
  bool entry_step = false;
  bool walks_in = false;
  // The entry of this room's minimap door table (scene record 0) whose link
  // marks the arrival door (MinimapScene.cpp SceneDoorId).
  std::uint32_t minimap_door = 0;
  friend bool operator==(const RoomDoor&, const RoomDoor&) = default;
};

// --- Environment (Field/Mpd.hpp MpdEnvironment; Field/Environment.hpp)

struct RoomSkyColor {
  std::uint8_t red = 0;
  std::uint8_t green = 0;
  std::uint8_t blue = 0;
  friend bool operator==(const RoomSkyColor&, const RoomSkyColor&) = default;
};

// The sky dome bands (Field/Background.cpp): all five equal and not black is
// a solid fill.
inline constexpr std::size_t kRoomSkyBands = 5;

// Field/Environment.hpp kNoWeather..kEmberWeather.
enum class RoomWeatherKind : std::uint8_t {
  kNone,
  kRain,
  kSnow,
  kScreen,
  kEmbers,
};

// A weather value drifting between `base` and `limit` one step every
// {16, 32, 64, 128} ticks for interval 0-3 (Environment.cpp UpdateRoomWeather).
struct RoomWeatherDrift {
  std::int32_t base = 0;
  std::int32_t limit = 0;
  std::uint32_t interval = 0;
  friend bool operator==(const RoomWeatherDrift&,
                         const RoomWeatherDrift&) = default;
};

inline constexpr std::uint32_t kRoomWeatherIntervals = 4;

// The particle area in 128-unit cells; all zero takes the collision map's
// extent (Environment.cpp SetRoomWeather).
struct RoomWeatherArea {
  std::int32_t origin_x = 0;
  std::int32_t origin_z = 0;
  std::int32_t end_x = 0;
  std::int32_t end_z = 0;
  friend bool operator==(const RoomWeatherArea&,
                         const RoomWeatherArea&) = default;
};

// Menu/Setup/Combination.hpp kWorkshopMaterials has seven entries; 0 is no
// workshop.
inline constexpr std::uint32_t kRoomWorkshopKinds = 7;

inline constexpr std::size_t kRoomSkyRotationAxes = 3;

struct RoomEnvironment {
  // Zenith, upper ring, middle ring, lower ring, horizon.
  std::array<RoomSkyColor, kRoomSkyBands> sky{};
  // Dome angles, 4096 = 360 degrees (Background.cpp DrawSkyDome).
  std::array<std::int32_t, kRoomSkyRotationAxes> sky_rotation{};
  // A room-effect index whose updates the room toggles
  // (PlatformPlacement.cpp); nothing for none.
  std::optional<std::uint32_t> freeze_effect;
  // kWorkshopMaterials index; 0 disables repair, combine and assemble.
  std::uint32_t workshop = 0;
  // Trap damage input (TrapsLive.cpp).
  std::uint32_t trap_level = 0;
  RoomWeatherKind weather = RoomWeatherKind::kNone;
  // The particle velocity's azimuth, 4096 = 360 degrees (Effects/WeatherPool
  // WeatherVelocityOf).
  RoomWeatherDrift wind_direction;
  // Volume through a 16-entry table (Environment.cpp ApplyWeatherIntensity).
  RoomWeatherDrift intensity;
  // The particle velocity's elevation angle, 4096 = 360 degrees: its sine
  // gives the vertical speed and its cosine scales the x and z speed.
  RoomWeatherDrift wind_elevation;
  RoomWeatherArea weather_area;
  // The SMALL/SCENnnn.ARM area map (MapLoading.cpp); the scene id scheme
  // waits on #201.
  std::int32_t area_map_scene = 0;
  // Where a fall leads (RoomLoading.cpp RoomFallDestination).
  std::optional<RoomSlotRef> fall_to;
  // Flying actors stay below -value x 64 world units (RoomAiMap.cpp).
  std::int32_t flight_ceiling = 0;
  friend bool operator==(const RoomEnvironment&,
                         const RoomEnvironment&) = default;
};

// --- Minimap scene (Field/MinimapScene.hpp)

struct RoomMinimapVertex {
  std::int32_t x = 0;
  std::int32_t y = 0;
  std::int32_t z = 0;
  friend bool operator==(const RoomMinimapVertex&,
                         const RoomMinimapVertex&) = default;
};

// Door state bits (MinimapScene.cpp DrawDoor): entered draws the entry
// colour, special the special colour; any other set bit hides the door.
inline constexpr std::uint32_t kMinimapDoorHidden1 = 0x01;
inline constexpr std::uint32_t kMinimapDoorHidden2 = 0x02;
inline constexpr std::uint32_t kMinimapDoorSpecial = 0x04;
inline constexpr std::uint32_t kMinimapDoorHidden8 = 0x08;
inline constexpr std::uint32_t kMinimapDoorEntered = 0x10;
inline constexpr std::uint32_t kMinimapDoorStates = 0x1F;

struct RoomMinimapDoor {
  std::uint32_t vertex = 0;
  // The linked door's index in the target room's minimap door table.
  std::optional<std::uint32_t> links_to;
  std::uint32_t state = 0;
  // Non-zero: drawn locked while stateFlags.door_lock_states[gate] is 0.
  std::uint32_t gate = 0;
  friend bool operator==(const RoomMinimapDoor&,
                         const RoomMinimapDoor&) = default;
};

inline constexpr std::size_t kRoomMinimapTriangleCorners = 3;
inline constexpr std::size_t kRoomMinimapQuadCorners = 4;

struct RoomMinimapRoom {
  // The room this record draws; the slot is the record's map number - 1.
  std::uint32_t zone = 0;
  std::int32_t slot = 0;
  std::vector<RoomMinimapVertex> vertices;
  std::vector<std::array<std::uint32_t, kRoomMinimapTriangleCorners>> triangles;
  // Corners in the record's order; drawn 0, 1, 3, 2.
  std::vector<std::array<std::uint32_t, kRoomMinimapQuadCorners>> quads;
  // Bright lines are the only table drawn for rooms other than record 0.
  std::vector<std::array<std::uint32_t, 2>> bright_lines;
  std::vector<std::array<std::uint32_t, 2>> dim_lines;
  std::vector<RoomMinimapDoor> doors;
  friend bool operator==(const RoomMinimapRoom&,
                         const RoomMinimapRoom&) = default;
};

// --- Tiled background (Field/BackgroundLive.cpp LoadBackgroundLayout)

// The converted layout the room draws behind its geometry, by its id
// (backgrounds/*.background.json; Docs/pipeline/BACKGROUNDS.md).
struct RoomTiledBackground {
  std::string id;
  friend bool operator==(const RoomTiledBackground&,
                         const RoomTiledBackground&) = default;
};

// --- Containers (Items/ItemRecords.hpp TreasureChest)

// Field/ChestInteractions.cpp lock levels.
enum class RoomContainerLock : std::uint8_t { kNone, kKey, kBreakable, kSigil };

// opened_flag below 0x40 is a loot chest (accepting its loot sets script flag
// 0x3C0 + n); 0x40 and up a storage container opening the Data menu at save
// location n (ChestInteractions.cpp).
enum class RoomContainerKind : std::uint8_t { kLootChest, kStorage };
inline constexpr std::uint32_t kRoomFirstStorageLocation = 0x40;

struct RoomContainer {
  std::int32_t tile_x = 0;
  std::int32_t tile_z = 0;
  std::int32_t layer = 0;
  // The room tilt rotation animated as the lid (LootLive.cpp).
  std::uint32_t lid_rotation = 0;
  RoomContainerLock lock = RoomContainerLock::kNone;
  // The key or sigil item for key and sigil locks; 0 otherwise.
  std::uint32_t required_item = 0;
  RoomContainerKind kind = RoomContainerKind::kLootChest;
  // The loot chest's opened flag or the storage location.
  std::uint32_t opened_flag = 0;
  // The side it opens from (ChestInteractions.cpp facing check).
  std::int32_t facing = 0;
  friend bool operator==(const RoomContainer&, const RoomContainer&) = default;
};

// Each room-local sequence owns one sound at slot zero. Room effects
// address this list starting at one (Field/RoomEffectsLive.cpp).
using RoomSoundEffect = EmbeddedAudio;

// --- Event triggers, entry and door scripts (Event/RoomTriggers.cpp,
// Event/ScriptControl.cpp). The bytecode stays bytes until #202.

// Requests a trigger answers (Event/RoomTriggers.hpp RoomTriggerRequest;
// Boot/GameplayLoop.hpp kFieldEventTriggerRequest).
inline constexpr std::uint32_t kTriggerOnRoomEntry = 0x01;
inline constexpr std::uint32_t kTriggerOnPlayerTile = 0x02;
inline constexpr std::uint32_t kTriggerOnInteraction = 0x04;
inline constexpr std::uint32_t kTriggerOnActorState = 0x08;
inline constexpr std::uint32_t kTriggerOnSceneTimer = 0x10;
inline constexpr std::uint32_t kTriggerOnFieldFrame = 0x20;
inline constexpr std::uint32_t kTriggerRequests = 0x3F;

// RoomTriggers.cpp Condition: 1 player-tile .. 16 actor-retention.
inline constexpr std::uint32_t kTriggerConditionTypes = 16;

enum class TriggerTest : std::uint32_t {
  kPlayerTile = 1,
  kPlayerRectangle,
  kFlagImmediate,
  kActorPresence,
  kDispositionCount,
  kActorPair,
  kActorHp,
  kContextTile,
  kPlayerState,
  kInventoryCount,
  kGimmickPosition,
  kGimmickHeight,
  kActorTile,
  kActorRectangle,
  kFlagPair,
  kActorRetention,
};

enum class TriggerComparison : std::int32_t {
  kLessOrEqual,
  kGreaterOrEqual,
  kEqual,
  kNotEqual,
  kLess,
  kGreater
};

struct TriggerArguments {
  std::int32_t tile_x = 0, tile_z = 0, width = 0, height = 0;
  std::int32_t actor = 0, other_actor = 0, disposition = 0;
  std::int32_t comparison = 0, flag = 0, immediate = 0, other_flag = 0;
  std::int32_t store_flag = 0, item = 0;
  std::int32_t gimmick = 0, level = 0, facing = 0;
  friend bool operator==(const TriggerArguments&,
                         const TriggerArguments&) = default;
};

struct RoomTriggerCondition {
  std::uint32_t type = 0;
  bool negated = false;
  // A failed decode must never turn into an all-zero test, even when negated.
  std::optional<TriggerArguments> arguments;
  friend bool operator==(const RoomTriggerCondition&,
                         const RoomTriggerCondition&) = default;
};

namespace room_gameplay {
[[nodiscard]] bool ValidTriggerArguments(std::uint32_t type,
                                         const TriggerArguments& arguments);
}  // namespace room_gameplay

enum class RoomTriggerRun : std::uint8_t { kDoorScript, kEventFile };

struct RoomTrigger {
  std::uint32_t requests = 0;
  RoomTriggerRun run = RoomTriggerRun::kDoorScript;
  // The door script index, or the EVENT/NNNN.EVT number.
  std::uint32_t target = 0;
  // All must hold, in order.
  std::vector<RoomTriggerCondition> conditions;
  friend bool operator==(const RoomTrigger&, const RoomTrigger&) = default;
};

// A room entry or door script: a typed event program (EventScript.hpp, #202).
using RoomEventScript = EventScript;

// --- Placements (Field/Mpd.hpp MpdEnemySpawn and MpdObjectSpawn;
// Field/RoomLoading.cpp placement tests)

// Compares script flag 0x82, the story progress counter, with the value.
enum class RoomFlagTest : std::uint8_t { kNone, kEqual, kAtMost, kAtLeast };
// Ashley's HP, or script flag `stat_flag` against the value.
enum class RoomStatTest : std::uint8_t {
  kNone,
  kHpAtMost,
  kHpAtLeast,
  kFlagEqual,
  kFlagAtMost,
  kFlagAtLeast,
};
// Script flags 1 and 2.
enum class RoomSceneTest : std::uint8_t {
  kNone,
  kFlag1Clear,
  kFlag1Set,
  kFlag2Set,
};
// Spawn flags 0, 1 (weapon drawn) and 6 (RoomLoading.cpp EnemySpawnFlags).
enum class RoomDisposition : std::uint8_t { kPeaceful, kNeutral, kHostile };

// The enemy without a zone template (RoomLoading.cpp kUntemplatedEnemyId).
inline constexpr std::uint32_t kRoomUntemplatedEnemy = 0x7F;
// RoomEnemyPlacement::enemy of an enemy the room names only by its
// definition, with no zone template slot: an authored placement. The MPD
// form cannot hold it.
inline constexpr std::uint32_t kRoomNoTemplateSlot = 0xFFFFFFFF;
// Enemy actor slots (RoomLoading.cpp); 0 takes the first free one.
inline constexpr std::uint32_t kRoomFirstEnemySlot = 2;
inline constexpr std::uint32_t kRoomLastEnemySlot = 9;
// Battle/Ai decision table entries (Decisions.hpp).
inline constexpr std::uint32_t kRoomEnemyDecisions = 9;
// The linked group no AI group (0 to 15) matches, so the enemy follows no
// actor (Battle/Ai/Relations.cpp ResolveAiLinkedActors); the record's 17 to
// 31 read the same.
inline constexpr std::uint32_t kRoomNoLinkedGroup = 16;
// The wander radius at which the enemy roams the room and the centre goes
// unread (Battle/Ai/Wander.cpp kRoamingRange).
inline constexpr std::uint32_t kRoomWanderRoams = 63;
// The template override's 11 bits.
inline constexpr std::uint32_t kRoomSettingsOverrideMask = 0x7FF;

struct RoomItemDrop {
  std::uint32_t item = 0;
  // The count for guaranteed drops, the rate for the random drop.
  std::uint32_t amount = 0;
  std::string definition{};  // Instead of item for a native-only definition.
  friend bool operator==(const RoomItemDrop&, const RoomItemDrop&) = default;
};

// The settings words (ActorSpawning.cpp, ActorSettings.cpp).
struct RoomEnemyAi {
  std::uint32_t group = 0;
  // The decision table entry (Battle/Ai/Decisions.hpp).
  std::uint32_t decision = 0;
  // The group whose actor this one follows, or kRoomNoLinkedGroup.
  std::uint32_t linked_group = 0;
  std::uint32_t patrol_row = 0;
  // kRoomWanderRoams roams the room, with the centre 0.
  std::uint32_t wander_radius = 0;
  std::uint32_t wander_x = 0;
  std::uint32_t wander_z = 0;
  // Replaces the zone template's AI settings bits 21-31, from bit 0
  // (Battle/Ai/ActorSettings.cpp ApplySavedAiSettingsFlags).
  std::optional<std::uint32_t> settings_override{};
  bool special_mode = false;
  bool allow_fallback = false;
  bool patrol_rate = false;
  friend bool operator==(const RoomEnemyAi&, const RoomEnemyAi&) = default;
};

// The placement's AI settings word: the template override flag (bit 0) and
// its bits (1 to 11), the special mode (12), the fallback (13) and the patrol
// rate (14). The record holds it; the actor's spawn AI settings take its low
// half.
[[nodiscard]] std::uint32_t RoomEnemyAiSettingsWord(const RoomEnemyAi& ai);

struct RoomEnemyPlacement {
  // The zone template slot, kRoomUntemplatedEnemy or kRoomNoTemplateSlot.
  std::uint32_t enemy = 0;
  // The actor slot; 0 takes the first free one.
  std::uint32_t slot = 0;
  RoomFlagTest flag_test = RoomFlagTest::kNone;
  std::uint32_t flag_value = 0;
  RoomStatTest stat_test = RoomStatTest::kNone;
  // The HP or flag value compared, and the flag a flag test reads.
  std::uint32_t stat_value = 0;
  std::uint32_t stat_flag = 0;
  RoomSceneTest scene_test = RoomSceneTest::kNone;
  std::uint32_t tile_x = 0;
  std::uint32_t tile_z = 0;
  // The tile layer. A templated enemy reads bit 0 (ActorSpawning.cpp
  // RoomEnemyPlacement; the import keeps the others); an untemplated one
  // places on the whole byte, a platform layer or kRoomDropInLayer
  // (Field/RoomLoading.cpp SpawnEnemyPlacement).
  std::uint32_t surface = 0;
  std::uint32_t facing_quadrant = 0;
  RoomEnemyAi ai{};
  std::optional<RoomItemDrop> drop{};
  std::optional<RoomItemDrop> second_drop{};
  std::vector<RoomItemDrop> additional_drops{};
  std::optional<RoomItemDrop> random_drop{};
  RoomDisposition disposition = RoomDisposition::kHostile;
  // Sets spawn flag 0x80.
  bool retain_after_defeat = false;
  // The body model's palette set, 0 or 1 (ActorSpawning.cpp reads bit 0; the
  // import keeps the others).
  std::uint32_t variant = 0;
  // The pose a spawn without a remembered AI state takes, a kRoomCombatPoses
  // index (Battle/ActionAnimations.cpp SetEnemyCombatPose).
  std::uint32_t combat_pose = 0;
  // The enemy definition (catalogs/enemies/enemies.csv) the placement spawns;
  // empty for kRoomUntemplatedEnemy. The MPD decoder leaves a template's
  // empty: the converter binds it from the enemy-imports row of the zone's
  // template (BindRoomEnemies).
  std::string enemy_id{};
  friend bool operator==(const RoomEnemyPlacement&,
                         const RoomEnemyPlacement&) = default;
};

// RoomEnemyPlacement::combat_pose: idle, ready and alternate ready.
inline constexpr std::uint32_t kRoomCombatPoses = 3;

// RoomObjectPlacement::surface: the tile layer in bit 0 and, in bits 4-7, the
// 128-unit tiles the gimmick sits above its support height
// (Field/GimmickResources.cpp). The game reads no other bit.
inline constexpr std::uint32_t kRoomObjectLayerMask = 1;
inline constexpr unsigned kRoomObjectRaisedShift = 4;
inline constexpr std::uint32_t kRoomObjectRaisedMax = 15;
inline constexpr std::uint32_t kRoomObjectSurfaceBits =
    // NOLINTNEXTLINE(whitespace/indent_namespace): wrapped constant.
    kRoomObjectLayerMask | (kRoomObjectRaisedMax << kRoomObjectRaisedShift);

// The gimmick an object spawns as; its kind sets how Ashley moves it and how
// it lands (Field/GimmickPlacement.cpp, Field/GimmickDynamics.cpp). The game
// builds no model for a kind past kFixed (Field/GimmickResources.cpp).
enum class RoomGimmickKind : std::uint8_t {
  // Pushed, rolls a tile.
  kRolling,
  // Pushed, rolls a tile; each landing costs one durability, and it breaks at
  // none.
  kBreakable,
  // Pushed, slides a tile.
  kSliding,
  // Pushed, glides on tile after tile until the next is blocked or not level,
  // and tilts as it stops.
  kGliding,
  // Lifted, carried and set down.
  kCarried,
  // Carried; one landing on a gimmick of its own kind spins, one landing on
  // the other stacking kind (or kFixed) settles with another sound.
  kStackingA,
  kStackingB,
  // Neither pushed nor carried.
  kFixed,
};
inline constexpr std::uint32_t kRoomGimmickKinds = 8;
// A breakable gimmick's landings, 1 to 15: the actor id keeps it in bits 8-11
// (Actors/ActorSpawning.cpp AuxiliaryTextureSlot).
inline constexpr std::uint32_t kRoomGimmickDurabilityMax = 15;

struct RoomObjectPlacement {
  // Visible while flag_min <= script flag `flag` <= flag_max.
  std::uint32_t flag = 0;
  std::uint32_t flag_min = 0;
  std::uint32_t flag_max = 0;
  // Nothing takes the first free slot (kAnyObjectSlot).
  std::optional<std::uint32_t> slot{};
  std::uint32_t tile_x = 0;
  std::uint32_t tile_z = 0;
  // The layer and raised tiles (kRoomObjectLayerMask, kRoomObjectRaisedShift).
  std::uint32_t surface = 0;
  std::uint32_t facing_quadrant = 0;
  RoomGimmickKind gimmick = RoomGimmickKind::kRolling;
  // The breakable gimmick's landings; 0 for every other kind, whose record
  // bits the game does not read (the import keeps them).
  std::uint32_t durability = 0;
  // materials.csv code.
  std::uint32_t material = 0;
  friend bool operator==(const RoomObjectPlacement&,
                         const RoomObjectPlacement&) = default;
};

// The actor id the object spawns with: its kind in the low byte and its
// durability in the next (Actors/ActorSpawning.cpp CreateAuxiliaryActor).
[[nodiscard]] std::uint32_t RoomObjectActorId(
    const RoomObjectPlacement& object);

using RoomPlacement = std::variant<RoomEnemyPlacement, RoomObjectPlacement>;

// --- Loot (Items/ItemRecords.hpp BattleLoot): complete inventory records,
// which LootStaging.cpp copies into the chest. Staging overwrites each part's
// inventory index (but a shield's own), the assembled weapon of a blade or
// grip, a gem's set item and a shield's limb (Inventory.cpp CopyPart,
// LootStaging.cpp StageShield), so those bytes are import provenance. It
// keeps an armour piece's or accessory's limb, which would mark it worn, and
// a shield's index, so loot holds 0 there. Ratings past the classes and
// affinities EquipmentStats.cpp reads are import provenance too.

// Signed ratings per class (kEnemyClasses), affinity (kPartAffinities) and
// damage type (kDamageTypes).
inline constexpr std::size_t kRoomLootClasses = 6;
inline constexpr std::size_t kRoomLootAffinities = 7;
inline constexpr std::size_t kRoomLootTypes = 4;

// Native-only loot carries definition instead of the import item/sub_id pair.
struct RoomLootBlade {
  std::int32_t item = 0;
  std::int32_t sub_id = 0;
  std::int32_t weapon_model = 0;
  std::int32_t category = 0;
  std::int32_t max_dp = 0;
  std::int32_t max_pp = 0;
  std::int32_t dp = 0;
  std::int32_t pp = 0;
  std::int32_t strength = 0;
  std::int32_t intelligence = 0;
  std::int32_t agility = 0;
  std::int32_t cost = 0;
  std::int32_t damage_type = 0;
  std::int32_t cost_type = 0;
  std::int32_t recovery_delay = 0;
  std::int32_t range = 0;
  std::int32_t range_y = 0;
  std::int32_t range_z = 0;
  std::int32_t attack_shape = 0;
  std::int32_t attack_angle = 0;
  std::array<std::int32_t, kRoomLootClasses> classes{};
  std::array<std::int32_t, kRoomLootAffinities> affinities{};
  std::int32_t material = 0;
  std::string definition{};
  friend bool operator==(const RoomLootBlade&, const RoomLootBlade&) = default;
};

struct RoomLootGrip {
  std::int32_t item = 0;
  std::int32_t sub_id = 0;
  std::int32_t category = 0;
  std::int32_t gem_slots = 0;
  std::int32_t strength = 0;
  std::int32_t intelligence = 0;
  std::int32_t agility = 0;
  std::array<std::int32_t, kRoomLootTypes> types{};
  std::string definition{};
  friend bool operator==(const RoomLootGrip&, const RoomLootGrip&) = default;
};

struct RoomLootGem {
  std::int32_t item = 0;
  std::int32_t sub_id = 0;
  std::int32_t gem_effects = 0;
  std::int32_t strength = 0;
  std::int32_t intelligence = 0;
  std::int32_t agility = 0;
  std::array<std::int32_t, kRoomLootClasses> classes{};
  std::array<std::int32_t, kRoomLootAffinities> affinities{};
  std::string definition{};
  friend bool operator==(const RoomLootGem&, const RoomLootGem&) = default;
};

// Shields, armour and accessories.
struct RoomLootArmor {
  std::int32_t item = 0;
  std::int32_t sub_id = 0;
  std::int32_t weapon_model = 0;
  std::int32_t category = 0;
  std::int32_t max_dp = 0;
  std::int32_t max_pp = 0;
  std::int32_t dp = 0;
  std::int32_t pp = 0;
  std::int32_t gem_slots = 0;
  std::int32_t strength = 0;
  std::int32_t intelligence = 0;
  std::int32_t agility = 0;
  std::array<std::int32_t, kRoomLootTypes> types{};
  std::array<std::int32_t, kRoomLootClasses> classes{};
  std::array<std::int32_t, kRoomLootAffinities> affinities{};
  std::int32_t material = 0;
  std::string definition{};
  friend bool operator==(const RoomLootArmor&, const RoomLootArmor&) = default;
};

// A slot is offered at difficulty d when difficulty_flags & (d + 1) is
// non-zero (Menu/Loot/LootRows.cpp). Every new game and every clear plays at
// difficulty 1 (TitleMenu.cpp InitializeSettings, ClearResultsCore.cpp), which
// kRoomLootNormal serves; kRoomLootDifficulty0 serves difficulty 0, which no
// shipped path sets. A slot holds one or both; a slot with neither is empty,
// and the other bits, read only at difficulty 3 and up, are import provenance.
inline constexpr std::uint32_t kRoomLootDifficulty0 = 1;
inline constexpr std::uint32_t kRoomLootNormal = 2;
inline constexpr std::uint32_t kRoomLootDifficulties =
    // NOLINTNEXTLINE(whitespace/indent_namespace): wrapped constant.
    kRoomLootDifficulty0 | kRoomLootNormal;

struct RoomLootWeapon {
  std::uint32_t difficulty_flags = 0;
  RoomLootBlade blade;
  RoomLootGrip grip;
  // Gem slots in order; nothing for an empty slot.
  std::vector<std::optional<RoomLootGem>> gems;
  // The weapon name in game text bytes, without trailing zeros; its JSON form
  // is the text (ZoneTables.hpp ZoneNameText).
  std::vector<std::uint8_t> name;
  friend bool operator==(const RoomLootWeapon&,
                         const RoomLootWeapon&) = default;
};

template <typename Record>
struct RoomLootPart {
  std::uint32_t difficulty_flags = 0;
  Record record;
  friend bool operator==(const RoomLootPart&, const RoomLootPart&) = default;
};

struct RoomLootShield {
  std::uint32_t difficulty_flags = 0;
  RoomLootArmor shield;
  std::vector<std::optional<RoomLootGem>> gems;
  friend bool operator==(const RoomLootShield&,
                         const RoomLootShield&) = default;
};

struct RoomLootItem {
  std::uint32_t item = 0;
  std::uint32_t difficulty_flags = 0;
  std::uint32_t count = 0;
  std::string definition{};
  friend bool operator==(const RoomLootItem&, const RoomLootItem&) = default;
};

// The loot of the room's first container (Loot.cpp LoadRoomChestLoot).
struct RoomLoot {
  std::optional<RoomLootWeapon> weapon;
  std::optional<RoomLootPart<RoomLootBlade>> blade;
  std::optional<RoomLootPart<RoomLootGrip>> grip;
  std::optional<RoomLootShield> shield;
  std::vector<std::optional<RoomLootPart<RoomLootArmor>>> armor;
  std::optional<RoomLootPart<RoomLootArmor>> accessory;
  std::optional<RoomLootPart<RoomLootGem>> gem;
  std::vector<std::optional<RoomLootItem>> items;
  friend bool operator==(const RoomLoot&, const RoomLoot&) = default;
};

// --- The family

// By door event selector; nothing for an empty entry.
using RoomDoorScripts = std::vector<std::optional<RoomEventScript>>;

struct RoomGameplay {
  std::vector<RoomDoor> doors;
  std::optional<RoomEnvironment> environment;
  std::vector<RoomMinimapRoom> minimap;
  std::optional<RoomTiledBackground> tiled_background;
  std::vector<RoomContainer> containers;
  std::vector<RoomSoundEffect> sound_effects;
  std::vector<RoomTrigger> triggers;
  std::optional<RoomEventScript> entry_script;
  RoomDoorScripts door_scripts;
  std::vector<RoomPlacement> placements;
  std::optional<RoomLoot> loot;
  friend bool operator==(const RoomGameplay&, const RoomGameplay&) = default;
};

// The sections this family writes.
enum class RoomGameplaySection : std::uint8_t {
  kDoors,
  kEnvironment,
  kMinimapScene,
  kTiledBackground,
  kContainers,
  kSoundData,
  kTriggers,
  kEntryScript,
  kDoorScripts,
  kPlacements,
  kLoot,
};
inline constexpr std::size_t kRoomGameplaySections = 11;

[[nodiscard]] std::string_view RoomGameplaySectionName(
    RoomGameplaySection section);

// A byte the original section holds as `canonical ^ bits`.
struct RoomGameplayPatch {
  std::uint32_t offset = 0;
  std::uint8_t bits = 0;
  friend bool operator==(const RoomGameplayPatch&,
                         const RoomGameplayPatch&) = default;
};

// A section whose bytes differ from the canonical encoding of its records:
// its size (longer by zero bytes) and the bytes that differ. The values are
// those no reader takes (padding, reserved and unread bits, tool residue) and
// equivalent spellings (an empty door script as the section size, a fall
// destination of none as 0).
struct RoomGameplaySectionImport {
  RoomGameplaySection section = RoomGameplaySection::kDoors;
  std::uint32_t bytes = 0;
  std::vector<RoomGameplayPatch> patches;
  friend bool operator==(const RoomGameplaySectionImport&,
                         const RoomGameplaySectionImport&) = default;
};

struct RoomGameplayImport {
  // In RoomGameplaySection order, only the sections that differ.
  std::vector<RoomGameplaySectionImport> sections;
  friend bool operator==(const RoomGameplayImport&,
                         const RoomGameplayImport&) = default;
};

struct RoomGameplayDecoded {
  RoomGameplay records;
  RoomGameplayImport import;
  std::vector<ImageFile> sound_files;  // room-relative definitions and imports
};

// Decodes this family's sections of `file`; errors name the section and the
// record ("doors record 3: ..."). A placeholder room has no room sections.
// `backgrounds` names the tiled background's FAR file by its layout id; a
// background the table does not hold is refused. The converter supplies the
// semantic room id; anonymous decodes use a local placeholder for sound ids.
[[nodiscard]] std::expected<RoomGameplayDecoded, std::string>
DecodeRoomGameplay(const MpdFile& file,
                   std::span<const RoomBackgroundId> backgrounds = {},
                   std::string_view room_id = "room.unnamed");

// The semantic rules the decoder and the JSON reader share: known enums and
// flags, references inside the room, lock items and container kinds.
[[nodiscard]] std::expected<void, std::string> ValidateRoomGameplay(
    const RoomGameplay& records);

// Writes this family's sections of `file`. With the import DecodeRoomGameplay
// returned it rebuilds them byte for byte; with nullptr it writes the
// canonical encoding. `backgrounds` gives the tiled background's FAR file.
// Both forms require `read` to serve the sound imports for any effects.
// Refuses what the MPD fields cannot hold.
[[nodiscard]] std::expected<void, std::string> EncodeRoomGameplay(
    const RoomGameplay& records, const RoomGameplayImport* import,
    MpdFile& file, std::span<const RoomBackgroundId> backgrounds = {},
    const ImageFileReader& read = {});

// The authored "gameplay" member of the room document. Refuses a templated
// enemy with no enemy definition bound (BindRoomEnemies).
[[nodiscard]] std::expected<JsonDocument, std::string> RoomGameplayJson(
    const RoomGameplay& records, const RoomReferences& references);
[[nodiscard]] std::expected<RoomGameplay, std::string> RoomGameplayOf(
    const JsonDocument& json, const RoomReferences& references,
    std::string_view where, const ImageFileReader& read = {});

// The "gameplay" member of the room's import document.
[[nodiscard]] JsonDocument RoomGameplayImportJson(
    const RoomGameplayImport& import);
[[nodiscard]] std::expected<RoomGameplayImport, std::string>
RoomGameplayImportOf(const JsonDocument& json, std::string_view where);

}  // namespace VS::Content
