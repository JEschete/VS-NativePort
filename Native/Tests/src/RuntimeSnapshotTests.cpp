#include <process.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "Actors/ActorMotionLive.hpp"
#include "Actors/ActorRecord.hpp"
#include "Actors/ActorSpawningLive.hpp"
#include "Actors/ShpModel.hpp"
#include "Audio/Driver/SoundDriver.hpp"
#include "Audio/MixControlLive.hpp"
#include "Audio/Mixer/MixControl.hpp"
#include "Audio/Mixer/VoiceMixer.hpp"
#include "Audio/Seq/Channel.hpp"
#include "Audio/SoundBanksLive.hpp"
#include "Battle/AbilityState.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/ActorState.hpp"
#include "Battle/Ai/ActorStateStore.hpp"
#include "Battle/Ai/AiState.hpp"
#include "Battle/Ai/FrameUpdateLive.hpp"
#include "Battle/Ai/Movement.hpp"
#include "Battle/Damage.hpp"
#include "Boot/Session.hpp"
#include "Boot/SessionLive.hpp"
#include "Content/DataStore.hpp"
#include "Content/FieldLocationCatalog.hpp"
#include "Content/ModuleData.hpp"
#include "Content/MpdFile.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/RoomGameplay.hpp"
#include "Content/ZndFile.hpp"
#include "Content/ZoneTables.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Core/RandomLive.hpp"
#include "Ending/EndingLive.hpp"
#include "Extract/RoomConversion.hpp"
#include "Extract/ZndConversion.hpp"
#include "Field/CameraLive.hpp"
#include "Field/CameraLiveState.hpp"
#include "Field/Doors.hpp"
#include "Field/GameModeLiveState.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/Interactions.hpp"
#include "Field/LoadedRoom.hpp"
#include "Field/RoomLoadingLiveState.hpp"
#include "Input/ControllerLive.hpp"
#include "Items/EquipmentStats.hpp"
#include "Items/InventoryLive.hpp"
#include "Items/InventoryModel.hpp"
#include "Items/ItemRecords.hpp"
#include "Render/Camera.hpp"
#include "Render/UiPrimitives.hpp"
#include "Save/NativeFiles.hpp"
#include "Save/RuntimeSnapshot.hpp"
#include "State/Location.hpp"
#include "State/PlayTime.hpp"
#include "State/Progress.hpp"
#include "State/RoomMemory.hpp"
#include "State/ScriptFlagsLive.hpp"
#include "State/StateFlags.hpp"
#include "State/Timers.hpp"
#include "TestSupport/ActionRoot.hpp"
#include "TestSupport/BattleCatalogRoot.hpp"
#include "TestSupport/EndingResultsRoot.hpp"
#include "TestSupport/FieldLocationsRoot.hpp"
#include "TestSupport/ItemCatalogRoot.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/RoomInstances.hpp"
#include "TestSupport/ScratchDataRoot.hpp"
#include "TestSupport/WeaponFixture.hpp"
#include "Title/NewGame.hpp"

using Catch::Matchers::ContainsSubstring;
using VS::Core::Math::kQ12Unit;

namespace {
namespace Save = VS::Game::Save;
namespace Content = VS::Content;
namespace Items = VS::Items;
std::vector<std::string> ActionIdentities(
    std::initializer_list<std::size_t> legacy_ids);

std::filesystem::path CreateFixtureRoot() {
  static std::atomic<std::uint64_t> sequence{0};
  const auto base =
      std::filesystem::current_path() / "build" / "runtime-snapshot-tests";
  std::filesystem::create_directories(base);
  for (;;) {
    const auto root =
        base / ("process-" + std::to_string(_getpid()) + "-fixture-" +
                std::to_string(sequence.fetch_add(1)));
    std::error_code error;
    const bool created = std::filesystem::create_directory(root, error);
    REQUIRE_FALSE(error);
    if (created) return root;
  }
}

void Write(const std::filesystem::path& path,
           std::span<const std::byte> bytes) {
  std::filesystem::create_directories(path.parent_path());
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  REQUIRE(file.good());
  file.write(reinterpret_cast<const char*>(bytes.data()),
             static_cast<std::streamsize>(bytes.size()));
  REQUIRE(file.good());
}

// The room file of zone 9's room slot 0.
constexpr std::string_view kZone9Room = "MAP/MAP009.MPD";
// Zone kZones[i]'s ZND is at sector 100 + i and its room MAP0nn.MPD, nn the
// zone, at kRoomLba + i.
constexpr std::array<unsigned, 5> kZones{9, 1, 10, 11, 12};
constexpr unsigned kZoneLba = 100;
constexpr unsigned kRoomLba = 200;

// The room the fixture zones hold: a 4 x 4 grid in area map scene 37 with
// eight enemy placements.
Content::RoomDefinition FixtureRoom() {
  auto room = VS::test_support::CollisionRoom(
      VS::test_support::FlatCollision(4, 4, 0, 0, 0));
  room.gameplay.environment.emplace().area_map_scene = 37;
  room.gameplay.placements.assign(
      8, Content::RoomPlacement{Content::RoomEnemyPlacement{
             .enemy = Content::kRoomUntemplatedEnemy}});
  return room;
}

// Location 0 leads to zone 9's room slot 0 and counts toward completion; the
// room id is the one room naming gives the room file under `root`.
std::string FixtureLocations(const std::filesystem::path& root) {
  const std::string room = VS::test_support::NamedRoomId(root, kZone9Room);
  Content::FieldLocationCatalog catalog;
  catalog.locations.push_back({.id = Content::FieldLocationIdentity(room),
                               .location = 0,
                               .zone = VS::test_support::NamedZoneId(root, 9),
                               .room = room,
                               .zone_number = 9,
                               .room_slot = 0,
                               .counted = true});
  return Content::FormatFieldLocations(catalog);
}

const auto& FixtureWeapon() {
  static const auto bytes = VS::test_support::Required(
      Content::EncodeWep(VS::test_support::weapon::SampleWep()));
  return bytes;
}

void AddWeaponModels(const std::filesystem::path& root,
                     Content::ConversionManifest& conversions) {
  static const auto models = [] {
    std::vector<VS::Extract::ConvertedModel> result;
    for (const auto& [path, id] :
         {std::pair{"OBJ/01.WEP", "model.weapon.fixture-blade"},
          std::pair{"OBJ/02.WEP", "model.weapon.fixture-shield"},
          std::pair{"OBJ/10.WEP", "model.weapon.fixture-start"}}) {
      result.push_back(VS::test_support::Required(
          VS::Extract::ConvertWepModel({path, FixtureWeapon()}, id)));
    }
    return result;
  }();
  conversions.converters.emplace(Content::kWepModelConverterName,
                                 Content::kWepModelConverterVersion);
  for (const auto& model : models) {
    conversions.outputs.push_back(model.output);
    for (const auto& file : model.files) {
      Write(root / Content::kWepModelDirectory / file.name, file.bytes);
    }
  }
}

// Zones 1 and 9-12 each hold their own room, converted from `room`, in room
// slot 0 (zone 9's is MAP009); their slot 1 is empty.
struct ContentFixture {
  Content::DataStore::ScopedOverride service;
  std::filesystem::path root = CreateFixtureRoot();

  explicit ContentFixture(const Content::RoomDefinition& room = FixtureRoom()) {
    BuildIndex(room);
    Content::ConversionManifest conversions;
    AddWeaponModels(root, conversions);
    VS::test_support::AddStatusCatalog(
        root, VS::test_support::DefaultStatusCatalog(), conversions);
    VS::test_support::AddActionCategoryCatalog(
        root, VS::test_support::OriginalActionCategories(), conversions);
    VS::test_support::AddItemCatalog(root, VS::test_support::AllItemRows(),
                                     conversions);
    VS::test_support::AddEndingResultsCatalog(
        root, VS::test_support::SampleEndingResults(), conversions);
    VS::test_support::AddFieldLocationsTable(root, FixtureLocations(root),
                                             conversions);
    VS::test_support::AddActionCatalog(
        root, VS::test_support::SyntheticActions().definitions, conversions);
    const auto written =
        VS::Extract::WriteConversionManifest(root, conversions);
    INFO((written ? "conversions written" : written.error()));
    REQUIRE(written.has_value());
    static_cast<void>(
        VS::test_support::Required(VS::Extract::ConvertDiscZones(root, false)));
    static_cast<void>(
        VS::test_support::Required(VS::Extract::ConvertDiscRooms(root, false)));
    REQUIRE(Content::DataStore::Open(root).has_value());
  }

  void BuildIndex(const Content::RoomDefinition& room) {
    const auto mpd = VS::test_support::Required(Content::EncodeMpdFile(
        VS::test_support::Required(Content::EncodeRoom(room, nullptr))));
    const auto sector_bytes = Content::DataStore::kDataSectorBytes;
    std::ofstream manifest(root / Content::DataStore::ManifestName);
    REQUIRE(manifest.good());
    manifest << "lba\tsize\tform\tpath\n";
    for (unsigned index = 0; index < kZones.size(); ++index) {
      const auto zone_path = std::format("MAP/ZONE{:03}.ZND", kZones[index]);
      const auto room_path = std::format("MAP/MAP{:03}.MPD", kZones[index]);
      Content::ZndFile zone;
      zone.rooms.resize(2);
      zone.rooms[0] = {
          .sector = static_cast<std::int32_t>(kRoomLba + index),
          .bytes = static_cast<std::int32_t>(
              ((mpd.size() + sector_bytes - 1) / sector_bytes) * sector_bytes)};
      const auto zone_bytes =
          VS::test_support::Required(Content::EncodeZndFile(zone));
      Write(root / "disc" / zone_path, zone_bytes);
      Write(root / "disc" / room_path, mpd);
      manifest << kZoneLba + index << '\t' << zone_bytes.size() << "\traw\t"
               << zone_path << '\n';
      manifest << kRoomLba + index << '\t' << mpd.size() << "\traw\t"
               << room_path << '\n';
    }
    const auto& model = FixtureWeapon();
    unsigned lba = 20000;
    for (const auto* path : {"OBJ/01.WEP", "OBJ/02.WEP", "OBJ/10.WEP"}) {
      Write(root / "disc" / path, model);
      manifest << lba++ << '\t' << model.size() << "\traw\t" << path << '\n';
    }
    manifest.close();
  }

  ~ContentFixture() noexcept(false) {
    service.Restore();
    std::error_code error;
    std::filesystem::remove_all(root, error);
    CHECK_FALSE(error);
  }
};

Items::InventoryModel MakeInventory(const Items::InventoryPolicy& policy,
                                    Items::InventoryState state = {}) {
  const auto* store = Content::DataStore::Get();
  if (store == nullptr) throw std::runtime_error("missing fixture catalog");
  auto model = Items::InventoryModel::FromState(store->ItemsShared(), policy,
                                                std::move(state));
  if (!model) throw std::runtime_error(model.error());
  return std::move(*model);
}

Items::ItemHandle RequireHandle(const Items::InventoryModel& inventory,
                                Items::InventoryTable table,
                                std::uint16_t slot) {
  const auto handle = inventory.HandleAt(table, slot);
  if (!handle) throw std::runtime_error("empty fixture inventory slot");
  return *handle;
}

template <class Item, class Predicate>
std::optional<Items::ItemHandle> SelectedHandle(
    const Items::InventoryModel& inventory, Items::InventoryTable table,
    const std::vector<Items::Slotted<Item>>& entries, Predicate selected) {
  const auto found =
      std::ranges::find_if(entries, selected, &Items::Slotted<Item>::item);
  return found == entries.end() ? std::nullopt
                                : inventory.HandleAt(table, found->slot);
}

struct RuntimeFixture {
  ContentFixture content;
  decltype(VS::State::stateFlags) flags = VS::State::stateFlags;
  std::optional<Items::InventoryModel> inventory =
      std::exchange(Items::LiveInventoryOwner(), std::nullopt);
  std::uint16_t invoked_misc_slot = Items::LiveInvokedMiscSlot();
  VS::Input::Settings settings = VS::Input::LiveSettings();
  decltype(VS::State::roomVisitProgress) visits = VS::State::roomVisitProgress;
  decltype(VS::State::artsStatus) arts = VS::State::artsStatus;
  decltype(VS::State::scoreData) score = VS::State::scoreData;
  decltype(VS::State::ashleySnapshot) ashley = VS::State::ashleySnapshot;
  decltype(VS::State::savedEntryDoor) entry = VS::State::savedEntryDoor;
  decltype(VS::Field::snapshotDoorFlagSource) detached_scene =
      VS::Field::snapshotDoorFlagSource;
  decltype(VS::State::playTime) time = VS::State::playTime;
  decltype(VS::State::sceneTimer) timer = VS::State::sceneTimer;
  decltype(VS::Field::zoneContext) zone = VS::Field::zoneContext;
  decltype(VS::Field::sphericalCamera) camera = VS::Field::sphericalCamera;
  decltype(VS::Render::FrameScratchpad().camera) rendered_camera =
      VS::Render::FrameScratchpad().camera;
  decltype(std::to_array(VS::State::recentRoomEnemyStates)) caches =
      std::to_array(VS::State::recentRoomEnemyStates);
  decltype(VS::State::unlockedActionIds) unlocked_actions =
      VS::State::unlockedActionIds;
  decltype(VS::Battle::actors) actors = VS::Battle::actors;
  decltype(VS::Actors::actorRecords) models = VS::Actors::actorRecords;
  decltype(std::to_array(VS::Core::randomShuffleTable)) shuffle =
      std::to_array(VS::Core::randomShuffleTable);
  VS::Battle::Actor* character = VS::Battle::characterState;
  unsigned bios = VS::Core::BiosRand().State();
  unsigned interface_random = VS::Core::interfaceRandomState;
  int shuffle_index = VS::Core::randomShuffleIndex;
  int movement_random = VS::Battle::Ai::savedMovementRandomState;
  unsigned frame_random =
      VS::Battle::Ai::CaptureLiveFrameContinuation().work.randomState;
  int current_cache = VS::State::currentRoomStateSlot;
  bool gameplay = VS::Boot::LiveSessionState().gameplay_active;
  // The offer the last ClearGame's committed clear made to the title.
  VS::Boot::ClearSaveOffer clear_offer;
  int near_clip = VS::Render::nearClip;
  int projection = VS::Render::projectionDistance;
  int first_person = VS::Field::isFirstPersonViewEnabled;
  unsigned control_mode = VS::Field::controlMode;
  int interaction_paused = VS::Field::isInteractionPaused;
  VS::Field::CameraTransitionRecord* transition = VS::Field::cameraTransition;
  VS::Audio::DriverFlags audio_flags = VS::Audio::Driver::controlLatches;
  VS::Audio::DriverArguments audio_arguments =
      VS::Audio::Driver::commandArguments;
  VS::Audio::CommandParams audio_params = VS::Audio::Mixer::commandParams;
  VS::Audio::MusicConfig* active_music = VS::Audio::Seq::activeMusicConfig;
  VS::Audio::MusicConfig* secondary_music =
      VS::Audio::Seq::secondaryMusicConfig;
  VS::Audio::CommandHandler stereo_handler =
      VS::Audio::Mixer::kCommandHandlers[0x80];
  VS::Audio::CommandHandler mono_handler =
      VS::Audio::Mixer::kCommandHandlers[0x81];
  unsigned active_effect_voices =
      VS::Audio::Mixer::voiceScheduler.active_voices;
  VS::Audio::MusicConfig silent_music{};
  VS::Battle::Actor player{};
  VS::Battle::Actor enemy{};
  VS::Battle::ActorStats player_stats{};
  VS::Battle::ActorStats enemy_stats{};
  VS::Actors::ActorRecord player_model{};
  VS::Actors::ActorRecord enemy_model{};
  // The room instance whose environment shows the fixture's scene.
  VS::test_support::ScopedRoomInstance instance;
  VS::Field::CameraTransitionRecord camera_transition{};
  Items::InventoryModel storage = MakeInventory(Items::kStoragePolicy);

  RuntimeFixture() {
    REQUIRE_FALSE(Save::ResumePending());
    VS::Actors::ResetLiveActorHandles();
    std::fill_n(VS::Battle::actors.begin(), actors.size(), nullptr);
    std::fill_n(VS::Actors::actorRecords.begin(), models.size(), nullptr);
    VS::Battle::characterState = &player;
    VS::Actors::actorRecords[0] = &player_model;
    // The three-byte textureRowOffsets union member does not initialize the
    // high byte of momentumDistance. Match VS::Actors::PlaceActorInRoom's
    // reset.
    VS::Actors::ResetLiveActorRunMomentum(0);
    player.stats = &player_stats;
    player.model = &player_model.instance;
    REQUIRE(VS::Actors::InstallLiveActorInstance(
                0, &player, VS::Actors::ActorShape::kEquipped) !=
            VS::Actors::SpawnedActor::kNone);
    player.room_spawn_index = 0x80;
    player_model.instance.position = {193, -73, 325, 0};
    player_model.instance.facing = 2051;
    player_model.instance.current_tile_x = 1;
    player_model.instance.current_tile_z = 2;
    player_model.instance.previous_tile_x = 1;
    player_model.instance.previous_tile_z = 2;
    player_model.instance.previous_facing = 2016;
    VS::Actors::TileTarget grounded{};
    grounded.tile_x = 1;
    grounded.tile_z = 2;
    grounded.facing = 128;
    player_model.saved_placement = std::bit_cast<int>(grounded);
    player_stats.current_hp = 123;
    player_stats.max_hp = 300;
    player_stats.current_mp = 31;
    player_stats.max_mp = 77;
    player_stats.strength = 300;
    player_stats.total_strength = 330;
    player_stats.intelligence = 222;
    player_stats.total_intelligence = 225;
    player_stats.agility = 111;
    player_stats.total_agility = 119;
    player_stats.risk = 77;
    player_stats.action_recovery_timer = 19;
    player_stats.statuses = 0x21000;
    player_stats.status_timers[7] = 255;
    for (auto& limb : player_stats.limbs) {
      limb.hp = 45;
      limb.max_hp = 100;
      limb.types[3] = -29;
      limb.affinities[7] = -32768;
    }
    SetEquipment();
    SetProgress();
    SetWorld();
    SetAudio();
    SetClocksAndCaches();
    SetStorage();
  }

  void SetProgress() {
    VS::State::stateFlags = {};
    VS::State::SetLiveScriptFlag(0x43F, static_cast<char>(0xAB));
    VS::State::SetLiveScriptFlag(64, 99);
    VS::State::SetLiveScriptFlag(161, 17);
    VS::Input::LiveSettings() = {};
    VS::Input::LiveSettings().mapped_chain_abilities[3] =
        static_cast<char>(255);
    VS::State::roomVisitProgress = {};
    VS::State::roomVisitProgress.room_flags[3] = 0x10203040;
    VS::State::artsStatus = {};
    VS::State::artsStatus.kills.total_kills = 1234;
    VS::State::scoreData = {};
    VS::State::scoreData.boss_time_trial_scores[7][2].time = 0xABCDEF;
    VS::State::ClearActionUnlocks();
    for (const auto index : {0, 7, 8, 97, 255}) {
      const auto* store = Content::DataStore::Get();
      const auto* catalog = store != nullptr ? store->Actions() : nullptr;
      const auto* rule =
          catalog != nullptr ? catalog->Rule(static_cast<int>(index)) : nullptr;
      if (rule == nullptr) {
        throw std::runtime_error("runtime fixture action has no catalog rule");
      }
      VS::State::SetActionUnlocked(rule->id, true);
    }
  }

  void SetWorld() {
    VS::Field::controlMode = 1;
    VS::Field::isInteractionPaused = 0;
    VS::Field::isFirstPersonViewEnabled = 0;
    VS::Field::cameraTransition = nullptr;
    VS::Field::zoneContext = {};
    VS::Field::zoneContext.zone_id = 9;
    VS::Field::zoneContext.room_id = 0;
    VS::Field::zoneContext.scene_id = 37;
    VS::Field::zoneContext.bounds = {0, 0, 4, 4};
    VS::Content::RoomEnvironment environment;
    environment.area_map_scene = 37;
    instance.Room().gameplay.environment = environment;
    VS::Field::sphericalCamera = {};
    VS::Field::sphericalCamera.values.yaw = 1027;
    VS::Field::sphericalCamera.values.pitch = -384;
    VS::Field::sphericalCamera.values.distance = 1536;
    VS::Field::sphericalCamera.motion.target_yaw = 2050;
    VS::Field::sphericalCamera.preferred_distance = 1536;
    VS::Field::sphericalCamera.motion.zoom_mode = 1;
    VS::Render::nearClip = 64;
    VS::Render::projectionDistance = 512;
    VS::Render::FrameScratchpad().camera = {};
    VS::Render::FrameScratchpad().camera.far_clip = kQ12Unit;
    VS::Render::FrameScratchpad().camera.look_at = {100000, -200000, 300000, 0};
    VS::Render::FrameScratchpad().camera.angles = {-384, 1027, 0, 0};
    UpdateOrbitPosition();
  }

  void UpdateOrbitPosition() {
    VS::Field::LiveSetCameraPositionFromAngles(
        &VS::Field::sphericalCamera.values);
  }

  void SetAudio() {
    VS::Audio::Seq::activeMusicConfig = &silent_music;
    VS::Audio::Seq::secondaryMusicConfig = nullptr;
    VS::Audio::Mixer::voiceScheduler.active_voices = 0;
    VS::Audio::Mixer::kCommandHandlers[0x80] =
        VS::Audio::Mixer::LiveEnableStereoOutput;
    VS::Audio::Mixer::kCommandHandlers[0x81] =
        VS::Audio::Mixer::LiveEnableMonoOutput;
    VS::Audio::LiveSetMonoOutput(0);
  }

  void SetClocksAndCaches() {
    VS::State::playTime = {59, 58, 57, 12};
    VS::State::sceneTimer = {};
    VS::State::sceneTimer.mode = 2;
    VS::State::sceneTimer.reset_scope = 2;
    VS::State::sceneTimer.time.seconds = 17;
    VS::State::sceneTimer.time.frames = 29;
    VS::Core::SeedBiosRand(0x12345678);
    VS::Core::interfaceRandomState = 0x87654321;
    VS::Core::randomShuffleIndex = 96;
    for (std::size_t index = 0; index < shuffle.size(); ++index) {
      VS::Core::randomShuffleTable[index] = static_cast<int>(index) * 337;
    }
    VS::Battle::Ai::savedMovementRandomState = std::bit_cast<int>(0xFEDCBA98u);
    VS::State::currentRoomStateSlot = 0;
    for (auto& cache : VS::State::recentRoomEnemyStates) cache = {};
    VS::State::recentRoomEnemyStates[0].zone_id = 9;
    VS::State::recentRoomEnemyStates[0].map_id = 0;
    VS::State::recentRoomEnemyStates[0].recency = 4;
    VS::State::recentRoomEnemyStates[0].next_slot = 7;
    VS::Boot::LiveSessionState().gameplay_active = true;
  }

  void SetStorage() {
    Items::InventoryState state;
    state.misc.push_back({255, {"sigil.item-511", 99}});
    state.weapons.push_back(
        {31,
         {.blade = 63, .grip = 63, .gems = {191, std::nullopt, std::nullopt}}});
    state.blades.push_back({63,
                            {.definition = "blade.item-95",
                             .model = 1,
                             .material = "material.none"}});
    state.grips.push_back(
        {63, {.definition = "grip.item-126", .gem_capacity = 1}});
    state.gems.push_back({191, {.definition = "gem.item-307"}});
    storage = MakeInventory(Items::kStoragePolicy, std::move(state));
  }

  void SetEquipment() {
    Items::InventoryState items;
    items.blades.push_back({0,
                            {.definition = "blade.item-14",
                             .model = 1,
                             .category = 3,
                             .durability = {400, 500, 150, 200},
                             .material = "material.none"}});
    items.grips.push_back(
        {0, {.definition = "grip.item-96", .gem_capacity = 3}});
    items.weapons.push_back({0,
                             {.blade = 0,
                              .grip = 0,
                              .gems = {0, std::nullopt, std::nullopt},
                              .equipped = true}});
    items.shields.push_back({0,
                             {.base = {.definition = "shield.item-127",
                                       .model = 2,
                                       .durability = {300, 300, 100, 100},
                                       .gem_capacity = 1,
                                       .material = "material.none"},
                              .gems = {1, std::nullopt, std::nullopt},
                              .equipped = true}});
    items.gems.push_back({0, {.definition = "gem.item-261"}});
    items.gems.push_back({1, {.definition = "gem.item-262"}});
    items.armor.push_back({0,
                           {.definition = "helm.item-143",
                            .durability = {500, 500, 0, 0},
                            .material = "material.none",
                            .worn_limb = 1}});
    items.armor.push_back({1,
                           {.definition = "accessory.item-207",
                            .category = 7,
                            .material = "material.none",
                            .worn_limb = Items::kAccessoryWorn}});
    items.misc.push_back({0, {"consumable.item-308", 2}});
    items.order = {{0}, {0}, {0}, {0}, {0, 1}, {0, 1}, {0}};
    Items::ReplaceLiveInventory(
        MakeInventory(Items::kCarriedPolicy, std::move(items)));
    LoadEquipment();
    auto& runtime_weapon = player_stats.weapon;
    runtime_weapon.current_dp = 101;
    runtime_weapon.current_pp = 67;
    runtime_weapon.name[3] = static_cast<char>(0xE7);
    player_stats.shield.current_dp = 201;
    player_stats.shield.current_pp = 37;
    player_stats.limbs[0].armor.current_dp = 321;
  }

  void LoadEquipment() {
    const auto& owned = Items::LiveInventory();
    const auto& state = owned.State();
    const auto equipped = [](const auto& item) { return item.equipped; };
    REQUIRE(Items::LoadInventoryWeaponStats(
        player_stats.weapon,
        SelectedHandle(owned, Items::InventoryTable::kWeapon, state.weapons,
                       equipped),
        owned));
    REQUIRE(Items::LoadInventoryShieldStats(
        player_stats.shield,
        SelectedHandle(owned, Items::InventoryTable::kShield, state.shields,
                       equipped),
        owned));
    for (std::size_t limb = 0; limb < player_stats.limbs.size(); ++limb) {
      REQUIRE(Items::LoadInventoryArmorStats(
          player_stats.limbs[limb].armor,
          SelectedHandle(
              owned, Items::InventoryTable::kArmor, state.armor,
              [limb](const auto& item) { return item.worn_limb == limb + 1; }),
          owned));
    }
    REQUIRE(Items::LoadInventoryAccessoryStats(
        player_stats.accessory,
        SelectedHandle(owned, Items::InventoryTable::kArmor, state.armor,
                       [](const auto& item) {
                         return item.worn_limb == Items::kAccessoryWorn;
                       }),
        owned));
  }

  void AddEnemy() {
    VS::Actors::actorRecords[2] = &enemy_model;
    enemy.room_spawn_index = 0;
    enemy.stats = &enemy_stats;
    enemy.model = &enemy_model.instance;
    enemy.id = 2;
    const auto identity = VS::Actors::InstallLiveActorInstance(
        2, &enemy, VS::Actors::ActorShape::kEquipped);
    REQUIRE(identity != VS::Actors::SpawnedActor::kNone);
    const auto created = VS::Battle::Ai::LiveActorStateStore().Create(identity);
    if (!created) throw std::runtime_error(created.error());
    auto& enemy_ai = **created;
    REQUIRE(VS::Actors::BindLiveActorAiState(identity, &enemy_ai));
    enemy_stats.current_hp = 43;
    enemy_stats.max_hp = 90;
    enemy_stats.current_mp = 12;
    enemy_stats.max_mp = 44;
    enemy_stats.total_strength = 123;
    enemy_stats.total_intelligence = 234;
    enemy_stats.total_agility = 345;
    enemy_stats.limbs[5].hp = 32;
    enemy_model.instance.facing = 2864;
    VS::Actors::TileTarget placement{};
    placement.tile_x = 2;
    placement.tile_layer = 1;
    placement.tile_z = 3;
    enemy_model.saved_placement = std::bit_cast<int>(placement);
    enemy_ai.temporary_ashley_alliance = 1;
    enemy_ai.behavior_mode = 0;
    enemy_ai.relations[0].classification = 3;
    enemy_ai.relations[0].previous_classification = 2;
    enemy_ai.relations[0].classification_timer = 77;
  }

  Save::Snapshot Capture() const {
    const auto result = Save::Capture(storage);
    INFO((result ? "" : result.error()));
    INFO("momentumDistance=" << player_model.momentum_distance
                             << ", transitionFrames="
                             << player_model.transition_frames);
    REQUIRE(result.has_value());
    return *result;
  }

  Save::Document ClearGame() {
    const auto state = Capture();
    VS::State::ashleySnapshot.stats = state.ashley;
    VS::State::savedEntryDoor = {};
    VS::State::savedEntryDoor.entry_tile_x = 3;
    VS::State::savedEntryDoor.entry_tile_z = 2;
    VS::State::savedEntryDoor.entry_facing = 1;
    VS::State::savedEntryDoor.tile_location.entry_surface = 1;
    VS::State::savedEntryDoor.required_flag_id = 37;
    VS::Input::LiveSettings().current_game_save_count = 7;
    VS::Input::LiveSettings().cumulative_save_count = 19;
    VS::Input::LiveSettings().menu_flags = 0xFFFF;
    VS::Input::LiveSettings().mode_flags = 8;
    const auto clear = VS::Ending::LiveCommitClearProgress();
    if (!clear) throw std::runtime_error("the fixture's clear was refused");
    VS::Boot::LiveSessionState().gameplay_active = false;
    const auto offer = Save::PrepareClearSaveOffer(clear->clear_count);
    if (!offer) throw std::runtime_error(offer.error());
    clear_offer = *offer;
    const auto document = Save::CaptureClearGame(clear_offer);
    INFO((document ? "" : document.error()));
    REQUIRE(document);
    return *document;
  }

  ~RuntimeFixture() {
    Save::CancelResume();
    VS::Actors::ResetLiveActorHandles();
    VS::State::stateFlags = flags;
    Items::LiveInventoryOwner() = std::move(inventory);
    Items::LiveInvokedMiscSlot() = invoked_misc_slot;
    VS::Input::LiveSettings() = settings;
    VS::State::roomVisitProgress = visits;
    VS::State::artsStatus = arts;
    VS::State::scoreData = score;
    VS::State::ashleySnapshot = ashley;
    VS::State::savedEntryDoor = entry;
    VS::Field::snapshotDoorFlagSource = detached_scene;
    VS::State::playTime = time;
    VS::State::sceneTimer = timer;
    VS::Field::zoneContext = zone;
    VS::Field::sphericalCamera = camera;
    VS::Render::FrameScratchpad().camera = rendered_camera;
    for (std::size_t index = 0; index < caches.size(); ++index) {
      VS::State::recentRoomEnemyStates[index] = std::move(caches[index]);
    }
    VS::State::unlockedActionIds = std::move(unlocked_actions);
    std::copy(actors.begin(), actors.end(), VS::Battle::actors.begin());
    std::copy(models.begin(), models.end(), VS::Actors::actorRecords.begin());
    std::copy(shuffle.begin(), shuffle.end(), VS::Core::randomShuffleTable);
    VS::Battle::characterState = character;
    VS::Core::SeedBiosRand(bios);
    VS::Core::interfaceRandomState = interface_random;
    VS::Core::randomShuffleIndex = shuffle_index;
    VS::Battle::Ai::savedMovementRandomState = movement_random;
    auto continuation = VS::Battle::Ai::CaptureLiveFrameContinuation();
    continuation.work.randomState = frame_random;
    CHECK(VS::Battle::Ai::CommitLiveFrameContinuation(continuation));
    VS::State::currentRoomStateSlot = current_cache;
    VS::Boot::LiveSessionState().gameplay_active = gameplay;
    VS::Render::nearClip = near_clip;
    VS::Render::projectionDistance = projection;
    VS::Field::isFirstPersonViewEnabled = first_person;
    VS::Field::controlMode = control_mode;
    VS::Field::isInteractionPaused = interaction_paused;
    VS::Field::cameraTransition = transition;
    VS::Audio::Driver::controlLatches = audio_flags;
    VS::Audio::Driver::commandArguments = audio_arguments;
    VS::Audio::Mixer::commandParams = audio_params;
    VS::Audio::Seq::activeMusicConfig = active_music;
    VS::Audio::Seq::secondaryMusicConfig = secondary_music;
    VS::Audio::Mixer::kCommandHandlers[0x80] = stereo_handler;
    VS::Audio::Mixer::kCommandHandlers[0x81] = mono_handler;
    VS::Audio::Mixer::voiceScheduler.active_voices = active_effect_voices;
  }
};

template <typename T>
void Append(std::vector<std::uint8_t>& bytes, const T& value) {
  static_assert(std::is_trivially_copyable_v<T>);
  const auto* begin = reinterpret_cast<const std::uint8_t*>(&value);
  bytes.insert(bytes.end(), begin, begin + sizeof(value));
}

// Test-only fingerprints, never serialized as native save data.
struct LiveStateFingerprint {
  std::vector<std::uint8_t> scalars;
  std::optional<Items::InventoryState> inventory;
  Items::InventoryState storage;
  std::vector<Items::ItemHandle> handles;
  std::array<VS::State::RoomEnemyStates, VS::State::kRecentRoomCount> rooms;
  VS::Battle::ActorStats player;
  VS::Battle::ActorStats enemy;
  bool operator==(const LiveStateFingerprint&) const = default;
};

void AppendHandles(std::vector<Items::ItemHandle>& handles,
                   const Items::InventoryModel& inventory) {
  for (std::size_t table = 0; table < Items::kInventoryTableCount; ++table) {
    const auto kind = static_cast<Items::InventoryTable>(table);
    for (std::uint16_t slot = 0; slot < inventory.Policy().Capacity(kind);
         ++slot) {
      if (const auto handle = inventory.HandleAt(kind, slot)) {
        handles.push_back(*handle);
      }
    }
  }
}

LiveStateFingerprint LiveFingerprint(const RuntimeFixture& fixture) {
  std::vector<std::uint8_t> bytes;
  Append(bytes, VS::State::stateFlags);
  Append(bytes, Items::LiveInvokedMiscSlot());
  Append(bytes, VS::Input::LiveSettings());
  Append(bytes, VS::State::roomVisitProgress);
  Append(bytes, VS::State::artsStatus);
  Append(bytes, VS::State::scoreData);
  Append(bytes, VS::State::currentRoomStateSlot);
  for (const auto& identity : VS::State::unlockedActionIds) {
    const auto length = static_cast<std::uint32_t>(identity.size());
    Append(bytes, length);
    bytes.insert(bytes.end(), identity.begin(), identity.end());
  }
  Append(bytes, VS::State::ashleySnapshot);
  Append(bytes, VS::State::savedEntryDoor);
  Append(bytes, VS::State::playTime);
  Append(bytes, VS::State::sceneTimer);
  Append(bytes, VS::Field::sphericalCamera);
  Append(bytes, VS::Render::FrameScratchpad().camera);
  Append(bytes, VS::Field::zoneContext);
  const VS::Field::RoomInstance* room = VS::Field::CurrentRoomInstance();
  Append(bytes, room != nullptr);
  if (room != nullptr) {
    Append(bytes, room->owner_room_index);
    Append(bytes, room->displayed);
  }
  Append(bytes, VS::Field::isFirstPersonViewEnabled);
  Append(bytes, VS::Field::controlMode);
  Append(bytes, VS::Field::isInteractionPaused);
  Append(bytes, VS::Field::cameraTransition != nullptr);
  Append(bytes, VS::Render::nearClip);
  Append(bytes, VS::Render::projectionDistance);
  Append(bytes, fixture.player_model);
  Append(bytes, fixture.enemy_model);
  const auto* enemy_ai = VS::Battle::Ai::LiveActorStateStore().Find(
      VS::Actors::LiveActorIdentity(&fixture.enemy));
  Append(bytes, enemy_ai != nullptr);
  if (enemy_ai != nullptr) Append(bytes, *enemy_ai);
  Append(bytes, VS::Core::BiosRand().State());
  Append(bytes, VS::Core::interfaceRandomState);
  Append(bytes, VS::Core::randomShuffleTable);
  Append(bytes, VS::Core::randomShuffleIndex);
  Append(bytes, VS::Battle::Ai::savedMovementRandomState);
  Append(bytes,
         VS::Battle::Ai::CaptureLiveFrameContinuation().work.randomState);
  Append(bytes, VS::Audio::Driver::controlLatches.mix_behavior);
  std::optional<Items::InventoryState> inventory;
  std::vector<Items::ItemHandle> handles;
  if (const auto& owner = Items::LiveInventoryOwner()) {
    inventory = owner->State();
    AppendHandles(handles, *owner);
  }
  AppendHandles(handles, fixture.storage);
  return {std::move(bytes),
          std::move(inventory),
          fixture.storage.State(),
          std::move(handles),
          std::to_array(VS::State::recentRoomEnemyStates),
          fixture.player_stats,
          fixture.enemy_stats};
}
}  // namespace

namespace {
std::vector<std::string> ActionIdentities(
    std::initializer_list<std::size_t> legacy_ids) {
  const auto* store = Content::DataStore::Get();
  const auto* catalog = store != nullptr ? store->Actions() : nullptr;
  if (catalog == nullptr) {
    throw std::runtime_error("runtime fixture action catalog is unavailable");
  }
  std::vector<std::string> identities;
  identities.reserve(legacy_ids.size());
  for (const auto legacy_id : legacy_ids) {
    const auto* rule = catalog->Rule(static_cast<int>(legacy_id));
    if (rule == nullptr) {
      throw std::runtime_error("runtime fixture action has no catalog rule");
    }
    identities.push_back(rule->id);
  }
  std::ranges::sort(identities);
  return identities;
}

void CheckCapturedLocation(const Save::Snapshot& state) {
  CHECK(state.location.zone == 9);
  CHECK(state.location.room == 0);
  CHECK(state.location.scene == 37);
  CHECK(state.location.position == std::array<std::int32_t, 3>{193, -73, 325});
  CHECK(state.location.facing == 2051);
  CHECK(state.location.camera_yaw == 1027);
}

void CheckCapturedStats(const Save::Snapshot& state) {
  CHECK(state.ashley.current_hp == 123);
  CHECK(state.ashley.total_strength == 330);
  CHECK(state.ashley.status_timers[7] == 255);
  CHECK(state.ashley.limbs[5].types[3] == static_cast<std::uint16_t>(-29));
  CHECK(state.ashley.limbs[5].affinities[7] == 32768);
  CHECK(state.script_flags.back() == 0xAB);
  CHECK(state.learned_actions == ActionIdentities({0, 7, 8, 97, 255}));
}

// The instance in a table slot; the test fails if the slot is empty.
template <class Item>
Item& At(std::vector<VS::Items::Slotted<Item>>& entries, std::uint16_t slot) {
  const auto found =
      std::ranges::find(entries, slot, &VS::Items::Slotted<Item>::slot);
  if (found == entries.end()) throw std::runtime_error("empty item slot");
  return found->item;
}

template <class Item>
const Item& At(const std::vector<VS::Items::Slotted<Item>>& entries,
               std::uint16_t slot) {
  const auto found =
      std::ranges::find(entries, slot, &VS::Items::Slotted<Item>::slot);
  if (found == entries.end()) throw std::runtime_error("empty item slot");
  return found->item;
}

void CheckCapturedEquipment(const Save::Snapshot& state) {
  const auto& items = state.inventory;
  CHECK(At(items.blades, 0).durability.dp == 101);
  CHECK(At(items.blades, 0).durability.pp == 67);
  CHECK(At(items.blades, 0).definition == "blade.item-14");
  CHECK(At(items.shields, 0).base.durability.dp == 201);
  CHECK(At(items.shields, 0).base.durability.pp == 37);
  CHECK(At(items.armor, 0).durability.dp == 321);
}

void CheckCapturedRelations(const Save::Snapshot& state) {
  const auto& items = state.inventory;
  CHECK(At(items.armor, 1).worn_limb == VS::Items::kAccessoryWorn);
  CHECK(At(items.weapons, 0).name[3] == static_cast<char>(0xE7));
  CHECK(At(items.weapons, 0).gems[0] == 0);
  CHECK(At(items.shields, 0).gems[0] == 1);
  CHECK(items.order.armor == std::vector<std::uint16_t>{0, 1});
}

void CheckCapturedProgress(const Save::Snapshot& state) {
  CHECK(At(state.storage.misc, 255).definition == "sigil.item-511");
  CHECK(At(state.storage.weapons, 31).gems[0] == 191);
  CHECK(At(state.storage.gems, 191).definition == "gem.item-307");
  CHECK(state.storage.order == VS::Items::InventoryOrder{});
  CHECK(state.visits.room_flags[3] == 0x10203040);
  CHECK(state.arts.kills.total_kills == 1234);
  CHECK(state.score.boss_time_trial_scores[7][2].time == 0xABCDEF);
  CHECK(state.room_cache[0].next_slot == 0);
}

void CheckCapturedCache(const Save::Snapshot& state) {
  const auto& actor = state.room_cache[0].actors[7];
  CHECK(actor.spawn_slot == 1);
  CHECK(actor.current_hp == 43);
  CHECK(actor.strength == 123);
  CHECK(actor.limb_hp[5] == 32);
  CHECK(actor.tile_x == 2);
  CHECK(actor.surface == 1);
  CHECK(actor.tile_z == 3);
  CHECK(actor.facing == 179);
}

void CheckCapturedRandom(const Save::Snapshot& state) {
  const auto& actor = state.room_cache[0].actors[7];
  CHECK(actor.ai_flags == (1 | 6 | 16 | 32 | (77 << 6)));
  CHECK(state.random.bios_state == 0x12345678);
  CHECK(state.random.movement_state == 0xFEDCBA98);
}

std::optional<Items::ItemHandle>& EquipmentHandle(RuntimeFixture& fixture,
                                                  std::size_t part) {
  auto& stats = fixture.player_stats;
  const std::array handles{&stats.weapon.inventory_item,
                           &stats.weapon.blade.inventory_item,
                           &stats.weapon.grip.inventory_item,
                           &stats.weapon.gems[0].inventory_item,
                           &stats.shield.inventory_item,
                           &stats.shield.base.inventory_item,
                           &stats.shield.gems[0].inventory_item,
                           &stats.limbs[0].armor.inventory_item,
                           &stats.limbs[0].armor.armor.inventory_item,
                           &stats.accessory.inventory_item,
                           &stats.accessory.accessory.inventory_item};
  return *handles.at(part);
}

Items::ItemHandle ReuseWeaponSlot() {
  auto& inventory = Items::LiveInventory();
  const auto old = RequireHandle(inventory, Items::InventoryTable::kWeapon, 0);
  const auto weapon = At(inventory.State().weapons, 0);
  Items::WeaponAssembly assembly{
      .blade =
          RequireHandle(inventory, Items::InventoryTable::kBlade, weapon.blade),
      .grip =
          RequireHandle(inventory, Items::InventoryTable::kGrip, weapon.grip),
      .gems = {},
      .name = weapon.name};
  for (const auto& gem : weapon.gems) {
    assembly.gems.push_back(
        gem ? inventory.HandleAt(Items::InventoryTable::kGem, *gem)
            : std::nullopt);
  }
  REQUIRE(inventory.Disassemble(old));
  const auto replacement = inventory.Assemble(assembly);
  if (!replacement) FAIL(replacement.error());
  REQUIRE(inventory.SetEquipped(*replacement, true));
  CHECK(replacement->slot == old.slot);
  return old;
}

Items::ItemHandle ReuseWeaponGemSlot() {
  auto& inventory = Items::LiveInventory();
  const auto weapon =
      RequireHandle(inventory, Items::InventoryTable::kWeapon, 0);
  const auto old = RequireHandle(inventory, Items::InventoryTable::kGem, 0);
  const auto gem = At(inventory.State().gems, 0);
  REQUIRE(inventory.SetGems(weapon, {}));
  REQUIRE(inventory.Remove(old));
  const auto replacement = inventory.Add(gem);
  if (!replacement) FAIL(replacement.error());
  REQUIRE(inventory.SetGems(weapon, {*replacement}));
  CHECK(replacement->slot == old.slot);
  return old;
}

void SetWideEquipment(RuntimeFixture& fixture) {
  auto& stats = fixture.player_stats;
  stats.weapon.blade.strength = 70000;
  stats.weapon.blade.intelligence = -80000;
  stats.weapon.grip.agility = -90000;
  stats.weapon.gems[0].strength = 100000;
  stats.shield.base.agility = 110000;
  stats.shield.gems[0].intelligence = -120000;
  stats.limbs[0].armor.armor.strength = 130000;
  stats.accessory.accessory.agility = -140000;
  REQUIRE(Items::LiveInventory().Add(Items::BladeItem{
      .definition = "blade.item-95",
      .model = 1,
      .attributes = {std::numeric_limits<std::int32_t>::min(),
                     std::numeric_limits<std::int32_t>::max(), -40000},
      .material = "material.none"}));
  const auto stored =
      RequireHandle(fixture.storage, Items::InventoryTable::kBlade, 63);
  auto blade = At(fixture.storage.State().blades, 63);
  blade.attributes = {200000, -300000, 400000};
  REQUIRE(fixture.storage.Update(stored, std::move(blade)));
}

void CheckWideEquipment(const Save::Snapshot& state) {
  const auto& items = state.inventory;
  CHECK(At(items.blades, 0).attributes == Items::Attributes{70000, -80000, 0});
  CHECK(At(items.grips, 0).attributes.agility == -90000);
  CHECK(At(items.gems, 0).attributes.strength == 100000);
  CHECK(At(items.shields, 0).base.attributes.agility == 110000);
  CHECK(At(items.gems, 1).attributes.intelligence == -120000);
  CHECK(At(items.armor, 0).attributes.strength == 130000);
  CHECK(At(items.armor, 1).attributes.agility == -140000);
  CHECK(At(items.blades, 1).attributes ==
        Items::Attributes{std::numeric_limits<std::int32_t>::min(),
                          std::numeric_limits<std::int32_t>::max(), -40000});
  CHECK(At(state.storage.blades, 63).attributes ==
        Items::Attributes{200000, -300000, 400000});
}
}  // namespace

namespace {
void UseNativeEquipment(RuntimeFixture& fixture) {
  constexpr std::array kDefinitions{
      std::pair{"blade.practice-knife", Content::ItemKind::kBlade},
      std::pair{"grip.practice-hilt", Content::ItemKind::kGrip},
      std::pair{"shield.practice-buckler", Content::ItemKind::kShield},
      std::pair{"gem.practice-charm", Content::ItemKind::kGem},
      std::pair{"helm.practice-cap", Content::ItemKind::kHelm},
      std::pair{"accessory.practice-pendant", Content::ItemKind::kAccessory},
  };
  auto rows = VS::test_support::AllItemRows();
  for (const auto& [id, kind] : kDefinitions) {
    Content::ItemDefinition definition{.id = id, .kind = kind};
    if (kind == Content::ItemKind::kBlade) {
      definition.model = "model.weapon.fixture-blade";
    } else if (kind == Content::ItemKind::kShield) {
      definition.model = "model.weapon.fixture-shield";
    }
    rows.push_back({.definition = std::move(definition), .display_name = id});
  }
  VS::test_support::WriteTestFile(fixture.content.root, Content::kItemTablePath,
                                  Content::FormatItems(rows));
  REQUIRE(Content::DataStore::Open(fixture.content.root));
  auto state = Items::LiveInventory().State();
  At(state.blades, 0).definition = kDefinitions[0].first;
  At(state.grips, 0).definition = kDefinitions[1].first;
  At(state.shields, 0).base.definition = kDefinitions[2].first;
  for (auto& gem : state.gems) gem.item.definition = kDefinitions[3].first;
  At(state.armor, 0).definition = kDefinitions[4].first;
  At(state.armor, 1).definition = kDefinitions[5].first;
  Items::ReplaceLiveInventory(
      MakeInventory(Items::kCarriedPolicy, std::move(state)));
  fixture.storage =
      MakeInventory(Items::kStoragePolicy, fixture.storage.State());
  fixture.LoadEquipment();
}
}  // namespace

TEST_CASE("Runtime capture reads canonical gameplay without modifying it",
          "[save][runtime-snapshot]") {
  RuntimeFixture fixture;
  fixture.AddEnemy();
  VS::Field::snapshotDoorFlagSource.required_flag_id = 999;
  const auto before = LiveFingerprint(fixture);
  const auto state = fixture.Capture();
  CHECK(LiveFingerprint(fixture) == before);
  CheckCapturedLocation(state);
  CheckCapturedStats(state);
  CheckCapturedEquipment(state);
  CheckCapturedRelations(state);
  CheckCapturedProgress(state);
  CheckCapturedCache(state);
  CheckCapturedRandom(state);
}

TEST_CASE("Runtime capture refuses foreign loadout and part handles",
          "[save][runtime-snapshot][inventory-live-save]") {
  RuntimeFixture fixture;
  const auto part = GENERATE(0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u);
  const auto foreign = Items::LiveInventory();
  auto& handle = EquipmentHandle(fixture, part);
  if (!handle) FAIL("missing fixture equipment handle");
  handle = RequireHandle(foreign, handle->table, handle->slot);
  const auto before = LiveFingerprint(fixture);

  const auto captured = Save::Capture(fixture.storage);

  REQUIRE_FALSE(captured);
  CHECK_THAT(captured.error(), ContainsSubstring("handles"));
  CHECK(LiveFingerprint(fixture) == before);
}

TEST_CASE("Runtime capture refuses stale handles after same-slot replacement",
          "[save][runtime-snapshot][inventory-live-save]") {
  RuntimeFixture fixture;
  const bool replace_gem = GENERATE(false, true);
  const auto stale = replace_gem ? ReuseWeaponGemSlot() : ReuseWeaponSlot();
  REQUIRE_FALSE(Items::LiveInventory().Check(stale));
  const auto before = LiveFingerprint(fixture);

  const auto captured = Save::Capture(fixture.storage);

  REQUIRE_FALSE(captured);
  CHECK_THAT(captured.error(), ContainsSubstring("handles"));
  CHECK(LiveFingerprint(fixture) == before);
}

TEST_CASE("Refused equipment overlays leave the live inventory untouched",
          "[save][runtime-snapshot][inventory-live-save]") {
  RuntimeFixture fixture;
  const auto part = GENERATE(0, 1, 2);
  if (part == 0) fixture.player_stats.weapon.current_dp = 501;
  if (part == 1) fixture.player_stats.shield.current_pp = 101;
  if (part == 2) fixture.player_stats.limbs[0].armor.current_dp = 501;
  const auto before = LiveFingerprint(fixture);

  const auto captured = Save::Capture(fixture.storage);

  REQUIRE_FALSE(captured);
  CHECK_THAT(captured.error(), ContainsSubstring("above its maximum"));
  CHECK(LiveFingerprint(fixture) == before);
}

TEST_CASE("Runtime capture refuses unowned native equipment without an alias",
          "[save][runtime-snapshot][inventory-live-save][native-equipment-"
          "identity]") {
  RuntimeFixture fixture;
  UseNativeEquipment(fixture);
  auto& inventory = Items::LiveInventory();
  REQUIRE(inventory.SetEquipped(
      RequireHandle(inventory, Items::InventoryTable::kWeapon, 0), false));
  fixture.LoadEquipment();
  auto& orphan = fixture.player_stats.weapon.blade;
  orphan.definition = "blade.practice-knife";
  orphan.kind = Content::ItemKind::kBlade;
  const auto before = LiveFingerprint(fixture);

  const auto captured = Save::Capture(fixture.storage);

  REQUIRE_FALSE(captured);
  CHECK_THAT(captured.error(), ContainsSubstring("identities"));
  CHECK(LiveFingerprint(fixture) == before);
}

TEST_CASE("Runtime capture and native storage retain wide item attributes",
          "[save][runtime-snapshot][inventory-live-save]") {
  RuntimeFixture fixture;
  SetWideEquipment(fixture);
  const auto before = LiveFingerprint(fixture);
  const auto state = fixture.Capture();
  CHECK(LiveFingerprint(fixture) == before);
  CheckWideEquipment(state);
  const auto encoded = Save::Encode({1, 0, state});
  if (!encoded) FAIL(encoded.error());
  const auto decoded = Save::Decode(*encoded);
  if (!decoded) FAIL(decoded.error());
  REQUIRE(Save::ValidateContent(*decoded));
  CHECK(decoded->state.inventory == state.inventory);
  const auto storage = Save::StorageInventory(decoded->state.storage);
  if (!storage) FAIL(storage.error());
  CHECK(storage->State() == state.storage);
}

TEST_CASE("Native inventory resume creates fresh handles and supports reentry",
          "[save][runtime-snapshot][inventory-live-save][native-equipment-"
          "identity]") {
  RuntimeFixture fixture;
  if (GENERATE(false, true)) UseNativeEquipment(fixture);
  SetWideEquipment(fixture);
  const auto state = fixture.Capture();
  for (int repeat = 0; repeat < 2; ++repeat) {
    const auto previous = RequireHandle(Items::LiveInventory(),
                                        Items::InventoryTable::kWeapon, 0);
    REQUIRE(Save::PrepareResume({1, 0, state}));
    CHECK_FALSE(Items::LiveInventory().Check(previous));
    CHECK(Items::LiveInventory().State() == state.inventory);
    fixture.LoadEquipment();
    VS::State::ashleySnapshot.stats.is_pending = 0;
    REQUIRE(Save::FinishResume());
    CHECK_FALSE(Save::ResumePending());
    const auto captured = fixture.Capture();
    CHECK(captured.inventory == state.inventory);
    CheckWideEquipment(captured);
  }
}

TEST_CASE("Failed resume cancellation restores the exact optional owner",
          "[save][runtime-snapshot][inventory-live-save][native-equipment-"
          "identity]") {
  RuntimeFixture fixture;
  if (GENERATE(false, true)) UseNativeEquipment(fixture);
  const auto state = fixture.Capture();
  const auto previous =
      RequireHandle(Items::LiveInventory(), Items::InventoryTable::kBlade, 0);
  const bool absent = GENERATE(false, true);
  if (absent) Items::LiveInventoryOwner().reset();
  Items::LiveInvokedMiscSlot() = 17;
  const auto before = LiveFingerprint(fixture);
  for (int repeat = 0; repeat < 2; ++repeat) {
    REQUIRE(Save::PrepareResume({1, 0, state}));
    CHECK(Items::LiveInvokedMiscSlot() == 0);
    const auto staged = LiveFingerprint(fixture);
    REQUIRE_FALSE(Save::FinishResume());
    CHECK(LiveFingerprint(fixture) == staged);
    Save::CancelResume();
    CHECK(LiveFingerprint(fixture) == before);
    CHECK(Items::LiveInventoryOwner().has_value() == !absent);
    if (!absent) CHECK(Items::LiveInventory().Check(previous));
  }
}

TEST_CASE("Resume refuses loadouts that still belong to the previous owner",
          "[save][runtime-snapshot][inventory-live-save]") {
  RuntimeFixture fixture;
  const auto state = fixture.Capture();
  const auto before = LiveFingerprint(fixture);
  REQUIRE(Save::PrepareResume({1, 0, state}));
  VS::State::ashleySnapshot.stats.is_pending = 0;
  const auto staged = LiveFingerprint(fixture);
  const auto finished = Save::FinishResume();
  REQUIRE_FALSE(finished);
  CHECK_THAT(finished.error(), ContainsSubstring("handles"));
  CHECK(Save::ResumePending());
  CHECK(LiveFingerprint(fixture) == staged);
  Save::CancelResume();
  CHECK(LiveFingerprint(fixture) == before);
}

TEST_CASE("Runtime capture preserves every native enemy body part",
          "[save][runtime-snapshot][dynamic-body-plans]") {
  RuntimeFixture fixture;
  fixture.AddEnemy();
  fixture.enemy_stats.ResizeBodyParts(9);
  fixture.enemy_stats.limbs[8].hp = 123456;
  fixture.enemy_stats.limbs[8].max_hp = 200000;
  const auto before = fixture.enemy_stats;

  const auto state = fixture.Capture();

  const auto& saved = state.room_cache[0].actors[7].limb_hp;
  REQUIRE(saved.size() == 9);
  CHECK(saved[8] == 123456);
  CHECK(fixture.enemy_stats == before);
}

TEST_CASE("Runtime room capture reads its registered actor components",
          "[save][runtime-snapshot][actor55-integration]") {
  RuntimeFixture fixture;
  fixture.AddEnemy();
  auto foreign_stats = fixture.enemy_stats;
  auto foreign_model = fixture.enemy_model;
  foreign_stats.current_hp = 1;
  foreign_stats.total_strength = 999;
  foreign_model.instance.facing = 0;
  fixture.enemy.stats = &foreign_stats;
  fixture.enemy.model = &foreign_model.instance;
  VS::Actors::actorRecords[2] = &foreign_model;

  const auto state = fixture.Capture();
  CheckCapturedCache(state);
  CheckCapturedRandom(state);
}

TEST_CASE("Runtime Ashley capture reads her owned stats and body",
          "[save][runtime-snapshot][actor55-integration]") {
  RuntimeFixture fixture;
  const auto expected = fixture.Capture();
  auto foreign_stats = fixture.player_stats;
  auto foreign_model = fixture.player_model;
  foreign_stats.current_hp = 1;
  foreign_model.instance.facing = 0;
  fixture.player.stats = &foreign_stats;
  fixture.player.model = &foreign_model.instance;
  VS::Actors::actorRecords[0] = &foreign_model;

  const auto state = fixture.Capture();
  CHECK(state.ashley.current_hp == expected.ashley.current_hp);
  CHECK(state.location.facing == expected.location.facing);
}

TEST_CASE("Runtime resume restores only Ashley's retained components",
          "[save][runtime-snapshot][actor55-integration]") {
  RuntimeFixture fixture;
  fixture.player_stats.action_recovery_timer = 90000;
  const auto state = fixture.Capture();
  REQUIRE(state.ashley.action_recovery_timer == 90000);
  REQUIRE(Save::PrepareResume({1, 0, state}).has_value());
  fixture.LoadEquipment();
  VS::State::ashleySnapshot.stats.is_pending = 0;
  fixture.player_stats.current_hp = 2;
  fixture.player_stats.action_recovery_timer = 0;
  fixture.player_model.instance.facing = 3;
  auto foreign_stats = fixture.player_stats;
  auto foreign_model = fixture.player_model;
  fixture.player.stats = &foreign_stats;
  fixture.player.model = &foreign_model.instance;
  VS::Actors::actorRecords[0] = &foreign_model;

  REQUIRE(Save::FinishResume().has_value());
  CHECK(fixture.player_stats.current_hp == state.ashley.current_hp);
  CHECK(fixture.player_stats.action_recovery_timer == 90000);
  CHECK(fixture.player_model.instance.facing == state.location.facing);
  CHECK(foreign_stats.current_hp == 2);
  CHECK(foreign_model.instance.facing == 3);
}

TEST_CASE("Runtime fixtures clear reused momentum union storage",
          "[save][runtime-snapshot]") {
  alignas(RuntimeFixture) std::array<std::byte, sizeof(RuntimeFixture)> storage;
  storage.fill(std::byte{0x65});
  const auto destroy = [](RuntimeFixture* fixture) {
    std::destroy_at(fixture);
  };
  std::unique_ptr<RuntimeFixture, decltype(destroy)> fixture(
      std::construct_at(reinterpret_cast<RuntimeFixture*>(storage.data())),
      destroy);
  CHECK(fixture->player_model.momentum_distance == 0);
  const auto before = LiveFingerprint(*fixture);
  (void)fixture->Capture();
  CHECK(LiveFingerprint(*fixture) == before);
  fixture->player_model.momentum_distance = 0x6500;
  const auto moving = LiveFingerprint(*fixture);
  CHECK_FALSE(Save::Capture(fixture->storage).has_value());
  CHECK(LiveFingerprint(*fixture) == moving);
}

TEST_CASE(
    "Runtime content fixtures clean only their uniquely claimed directory",
    "[save][runtime-snapshot]") {
  std::filesystem::path outer_root;
  std::filesystem::path inner_root;
  {
    ContentFixture outer;
    outer_root = outer.root;
    {
      ContentFixture inner;
      inner_root = inner.root;
      CHECK(inner_root != outer_root);
      CHECK(inner_root.filename().string().starts_with(
          "process-" + std::to_string(_getpid()) + "-fixture-"));
      CHECK(std::filesystem::exists(outer_root /
                                    Content::DataStore::ManifestName));
    }
    CHECK_FALSE(std::filesystem::exists(inner_root));
    CHECK(
        std::filesystem::exists(outer_root / Content::DataStore::ManifestName));
    REQUIRE(Content::DataStore::Get() != nullptr);
    CHECK(Content::DataStore::Get()->Root() == outer_root);
  }
  CHECK_FALSE(std::filesystem::exists(outer_root));
}

TEST_CASE(
    "Scoped content ownership restores null rather than an empty replacement",
    "[save][runtime-snapshot]") {
  Content::DataStore::ScopedOverride isolate;
  REQUIRE(Content::DataStore::Get() == nullptr);
  {
    ContentFixture fixture;
    REQUIRE(Content::DataStore::Get() != nullptr);
  }
  CHECK(Content::DataStore::Get() == nullptr);
}

TEST_CASE(
    "Scoped content ownership retains exact instances despite deleted files",
    "[save][runtime-snapshot]") {
  ContentFixture outer;
  const auto* previous = Content::DataStore::Get();
  REQUIRE(previous != nullptr);
  const auto* borrowed = previous->Find("MAP/MAP009.MPD");
  REQUIRE(borrowed != nullptr);
  std::filesystem::remove_all(outer.root);
  {
    ContentFixture inner;
    CHECK(Content::DataStore::Get() != previous);
  }
  REQUIRE(Content::DataStore::Get() == previous);
  CHECK(previous->Find("MAP/MAP009.MPD") == borrowed);
  CHECK(borrowed->lba == 200);
  CHECK_FALSE(previous->ReadAll(*borrowed).has_value());
}

TEST_CASE(
    "Scoped content restore is idempotent and failed opens retain ownership",
    "[save][runtime-snapshot]") {
  ContentFixture fixture;
  const auto* previous = Content::DataStore::Get();
  {
    Content::DataStore::ScopedOverride scope;
    REQUIRE(Content::DataStore::Get() == nullptr);
    CHECK_FALSE(Content::DataStore::Open(fixture.root / "missing").has_value());
    scope.Restore();
    REQUIRE(Content::DataStore::Get() == previous);
    scope.Restore();
    CHECK(Content::DataStore::Get() == previous);
  }
  CHECK(Content::DataStore::Get() == previous);
}

TEST_CASE("Runtime validation refuses a location without a converted room",
          "[save][runtime-snapshot]") {
  RuntimeFixture fixture;
  auto state = fixture.Capture();
  std::string error;
  SECTION("The zone tables must hold the saved zone") {
    state.location.zone = 13;
    error = "the zone tables hold no zone 13";
  }
  SECTION("The saved zone must have the saved slot") {
    state.location.room = 2;
    error = "zone.untitled-009 has no room slot 2";
  }
  SECTION("The saved slot must hold a room") {
    state.location.room = 1;
    error = "zone.untitled-009 room slot 1 is empty";
  }
  SECTION("The room must read from its conversion") {
    error = VS::test_support::NamedRoomJson(fixture.content.root, kZone9Room);
    REQUIRE(std::filesystem::remove(fixture.content.root / error));
  }
  const auto before = LiveFingerprint(fixture);
  const auto valid = Save::ValidateContent(state);
  REQUIRE_FALSE(valid.has_value());
  CHECK_THAT(valid.error(), ContainsSubstring(error));
  CHECK_FALSE(Save::PrepareResume({1, 0, state}).has_value());
  CHECK_FALSE(Save::ResumePending());
  CHECK(LiveFingerprint(fixture) == before);
}

namespace {
void InvalidateLiveMotion(RuntimeFixture& fixture, int defect) {
  if (defect == 11) fixture.player_model.instance.movement_pending = 1;
  if (defect == 12) fixture.player_model.instance.movement_mode = 3;
  if (defect == 13) fixture.player_model.instance.locomotion_state = 1;
  if (defect == 14) fixture.player_model.instance.is_jumping = 1;
  if (defect == 15) fixture.player_model.instance.turn_frames = 2;
  if (defect == 16) fixture.player_model.instance.move_frames = 1;
  if (defect == 17) fixture.player_model.instance.root_motion.vx = 1;
  if (defect == 18) fixture.player_model.route_phase = 1;
  if (defect == 19) fixture.player_model.momentum_distance = 2;
  if (defect == 20) fixture.player_model.instance.placement_layer = 2;
  if (defect == 21) fixture.player_model.instance.is_attached = 1;
  if (defect == 31) fixture.player_model.transition_frames = 1;
}

void InvalidateLiveFixture(RuntimeFixture& fixture, int defect) {
  InvalidateLiveMotion(fixture, defect);
  if (defect == 0) VS::Field::zoneContext.scene_id = 38;
  if (defect == 1) VS::Boot::LiveSessionState().gameplay_active = false;
  if (defect == 2) {
    auto invalid = RequireHandle(Items::LiveInventory(),
                                 Items::InventoryTable::kWeapon, 0);
    invalid.slot = 8;
    fixture.player_stats.weapon.inventory_item = invalid;
  }
  if (defect == 3) {
    fixture.player_stats.weapon.grip.inventory_item =
        fixture.player_stats.weapon.blade.inventory_item;
  }
  if (defect == 4) VS::State::currentRoomStateSlot = 4;
  if (defect == 5) fixture.instance.Room().gameplay.environment.reset();
  if (defect == 6) fixture.player_model.instance.current_tile_layer = 2;
  if (defect == 7) fixture.player_model.instance.support_layer = 2;
  if (defect == 8) VS::Field::isFirstPersonViewEnabled = 1;
  if (defect == 9) VS::Field::sphericalCamera.values.distance = 2000;
  if (defect == 10) VS::Field::sphericalCamera.values.pitch = -768;
  if (defect == 22) VS::Field::sphericalCamera.motion.zoom_mode = 2;
  if (defect == 23) VS::Field::sphericalCamera.motion.turn = 1;
  if (defect == 24) ++VS::Render::FrameScratchpad().camera.position.vx;
  if (defect == 25) VS::Render::FrameScratchpad().camera.angles.vz = 1;
  if (defect == 26) VS::Render::nearClip = 128;
  if (defect == 27) VS::Field::sphericalCamera.values.pitch = 1024;
  if (defect == 28) VS::Render::projectionDistance = 256;
  if (defect == 29) VS::Field::sphericalCamera.motion.turn_speed = 65;
  if (defect == 30) VS::Field::cameraTransition = &fixture.camera_transition;
}
}  // namespace

TEST_CASE("Runtime capture refuses detached scene identity and unready state",
          "[save][runtime-snapshot]") {
  RuntimeFixture fixture;
  const auto defect =
      GENERATE(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18,
               19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31);
  InvalidateLiveFixture(fixture, defect);
  const auto before = LiveFingerprint(fixture);
  CHECK_FALSE(Save::Capture(fixture.storage).has_value());
  CHECK(LiveFingerprint(fixture) == before);
}

namespace {
void InvalidateCameraSnapshot(Save::Snapshot& state, int defect) {
  if (defect == 19) state.camera.zoom_mode = 2;
  if (defect == 20) state.camera.pitch = 1024;
  if (defect == 21) {
    state.camera.look_at[0] = std::numeric_limits<std::int32_t>::max();
  }
  if (defect == 22) state.camera.rotation_step = 41;
  if (defect == 23) state.camera.zoom_velocity = 65;
  if (defect == 24) state.camera.tracking_speed = 41;
}

void InvalidateSnapshot(Save::Snapshot& state, int defect) {
  InvalidateCameraSnapshot(state, defect);
  auto& items = state.inventory;
  if (defect == 0) At(items.weapons, 0).blade = 16;
  if (defect == 1) At(items.grips, 0).definition = "shield.item-127";
  if (defect == 2) At(items.shields, 0).gems[0] = 0;
  if (defect == 3) At(items.shields, 0).gems[0] = 47;
  if (defect == 4) items.order.gems = {0, 0};
  if (defect == 5) At(items.blades, 0).model = 127;
  if (defect == 6) state.location.zone = 13;
  if (defect == 7) state.location.room = 1;
  if (defect == 8) state.location.scene = 38;
  if (defect == 9) state.location.position[0] = 512;
  if (defect == 10) state.location.position[1] = 32768;
  if (defect == 11) state.random.shuffle_index = 97;
  if (defect == 12) At(state.storage.misc, 255).definition = "sigil.item-512";
  if (defect == 13) At(items.armor, 1).worn_limb = 1;
  if (defect == 14) At(items.blades, 0).material = "material.mythril";
  if (defect == 15) state.room_cache[0].actors[0].spawn_slot = 9;
  if (defect == 16) items.order.gems = {0, 5};
  if (defect == 17) state.room_cache_slot = 1;
  if (defect == 18) state.room_cache[1] = state.room_cache[0];
  if (defect == 25) state.location.floor_layer = 2;
  if (defect == 26) state.location.previous_tile.layer = 2;
}

void CheckStagedInputs() {
  CHECK(Save::ResumePending());
  CHECK(static_cast<unsigned char>(VS::State::LiveScriptFlag(64)) == 177);
  CHECK(VS::State::savedEntryDoor.required_flag_id == 37);
  CHECK(VS::State::savedEntryDoor.destination_zone_id == 9);
  CHECK(VS::State::savedEntryDoor.entry_tile_x == 1);
  CHECK(VS::State::savedEntryDoor.entry_tile_z == 2);
  CHECK(VS::State::ashleySnapshot.stats.is_pending == 1);
  CHECK(VS::State::IsActionUnlocked(ActionIdentities({97}).front()));
  CHECK_FALSE(VS::State::IsActionUnlocked(ActionIdentities({12}).front()));
}
}  // namespace

TEST_CASE("Runtime validation resolves only referenced content and is atomic",
          "[save][runtime-snapshot]") {
  RuntimeFixture fixture;
  auto state = fixture.Capture();
  REQUIRE(Save::ValidateContent(state).has_value());
  const auto defect = GENERATE(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14,
                               15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26);
  InvalidateSnapshot(state, defect);
  const auto before = LiveFingerprint(fixture);
  const auto valid = Save::ValidateContent(state);
  INFO((valid ? "" : valid.error()));
  CHECK_FALSE(valid.has_value());
  CHECK_FALSE(Save::PrepareResume({1, 0, state}).has_value());
  CHECK_FALSE(Save::ResumePending());
  CHECK(LiveFingerprint(fixture) == before);
}

namespace {
void CheckRejectedSnapshot(const Save::Snapshot& state,
                           const std::string& error) {
  const auto valid = Save::ValidateContent(state);
  REQUIRE_FALSE(valid.has_value());
  CHECK_THAT(valid.error(), ContainsSubstring(error));
}
}  // namespace

TEST_CASE(
    "Runtime validation checks the converted room without mutating globals",
    "[save][runtime-snapshot]") {
  RuntimeFixture fixture;
  fixture.AddEnemy();
  const auto state = fixture.Capture();
  auto room = FixtureRoom();
  std::string error;
  SECTION("The room must have a collision grid") {
    room.navigation.collision.reset();
    room.navigation.tiles.clear();
    error = "has no collision grid";
  }
  SECTION("The room must have an environment") {
    room.gameplay.environment.reset();
    error = "has no environment";
  }
  SECTION("The saved scene must be the room's area map scene") {
    room.gameplay.environment.emplace().area_map_scene = 38;
    error = "does not match the room's area map scene";
  }
  SECTION("The saved position must lie inside the room's grid") {
    room.navigation = VS::test_support::CollisionRoom(
                          VS::test_support::FlatCollision(1, 1, 0, 0, 0))
                          .navigation;
    error = "outside the room";
  }
  SECTION("Cached actors must name one of the room's placements") {
    room.gameplay.placements.resize(0);
    error = "invalid actor reference";
  }
  SECTION("Equipped models must be extracted") {
    REQUIRE(std::filesystem::remove(fixture.content.root / "disc" / "OBJ" /
                                    "01.WEP"));
    error = "required equipment model is unavailable";
  }
  std::optional<ContentFixture> variant;
  if (room != FixtureRoom()) variant.emplace(room);
  const auto before = LiveFingerprint(fixture);
  CheckRejectedSnapshot(state, error);
  {
    Content::DataStore::ScopedOverride transfer;
    const auto opened = transfer.OpenSaveTransfer(
        variant ? variant->root : fixture.content.root);
    if (!opened) FAIL(opened.error());
    CheckRejectedSnapshot(state, error);
  }
  CHECK(LiveFingerprint(fixture) == before);
}

TEST_CASE(
    "Imported equipment preflight rejects broken native models despite "
    "readable sources",
    "[save][runtime-snapshot][imported-models]") {
  RuntimeFixture fixture;
  const auto state = fixture.Capture();
  const auto before = LiveFingerprint(fixture);
  const auto directory = fixture.content.root / Content::kWepModelDirectory;
  SECTION("missing shield geometry") {
    REQUIRE(std::filesystem::remove(directory / "fixture-shield.bin"));
  }
  SECTION("corrupt blade definition") {
    VS::test_support::WriteTestFile(directory, "fixture-blade.gltf", "{}");
  }
  CHECK_FALSE(Save::ValidateContent(state));
  CHECK(LiveFingerprint(fixture) == before);
}

TEST_CASE("Named equipment preflight ignores stale import selectors",
          "[save][runtime-snapshot][imported-models]") {
  RuntimeFixture fixture;
  UseNativeEquipment(fixture);
  auto state = fixture.Capture();
  At(state.inventory.blades, 0).model = 127;
  At(state.inventory.shields, 0).base.model = 0;
  const auto before = LiveFingerprint(fixture);
  const auto valid = Save::ValidateContent(state);
  INFO((valid ? "" : valid.error()));
  REQUIRE(valid);
  REQUIRE(std::filesystem::remove(fixture.content.root /
                                  Content::kWepModelDirectory /
                                  "fixture-shield.gltf"));
  CHECK_FALSE(Save::ValidateContent(state));
  CHECK(LiveFingerprint(fixture) == before);
}

TEST_CASE("Runtime content validation works before BATTLE globals initialize",
          "[save][runtime-snapshot]") {
  RuntimeFixture fixture;
  const auto state = fixture.Capture();
  const auto* store = Content::DataStore::Get();
  REQUIRE(store != nullptr);
  if (store == nullptr) return;
  CHECK(store->Find("BATTLE/BATTLE.PRG") == nullptr);
  REQUIRE(Save::ValidateContent(state).has_value());
}

TEST_CASE("Original New Game inventory accepts its lazy display-index state",
          "[save][runtime-snapshot]") {
  RuntimeFixture fixture;
  auto state = fixture.Capture();
  VS::Items::InventoryContents records{};
  static_assert(sizeof(VS::Title::kNewGameInventoryTemplate) ==
                sizeof(records));
  std::memcpy(&records, VS::Title::kNewGameInventoryTemplate, sizeof(records));
  const auto model = VS::Items::InventoryModel::FromRecords(
      VS::test_support::AllItemCatalog(), records, {},
      VS::Items::OrderImport::kStrict);
  INFO((model ? "" : model.error()));
  REQUIRE(model.has_value());
  state.inventory = model->State();
  const auto before = LiveFingerprint(fixture);
  const auto valid = Save::ValidateContent(state);
  INFO((valid ? "" : valid.error()));
  REQUIRE(valid.has_value());
  CHECK(LiveFingerprint(fixture) == before);
  const auto encoded = Save::Encode({1, 0, state});
  REQUIRE(encoded.has_value());
  const auto decoded = Save::Decode(*encoded);
  REQUIRE(decoded.has_value());
  CHECK(decoded->state.inventory.order.weapons.empty());
  CHECK(At(decoded->state.inventory.weapons, 0).blade == 0);
  CHECK(Save::ValidateContent(decoded->state).has_value());
}

TEST_CASE(
    "Partial display caches retain missing entries without hiding bad "
    "references",
    "[save][runtime-snapshot]") {
  RuntimeFixture fixture;
  auto state = fixture.Capture();
  auto& items = state.inventory;
  items.order.gems = {1};
  REQUIRE(Save::ValidateContent(state).has_value());
  const auto invalid = GENERATE(0, 1, 2, 3, 4, 5, 6);
  if (invalid == 0) items.order.gems = {1, 1};
  if (invalid == 1) items.order.gems = {48};
  if (invalid == 2) items.order.gems = {47};
  if (invalid == 3) At(items.gems, 0).definition = "blade.item-14";
  if (invalid == 4) At(items.weapons, 0).blade = 1;
  if (invalid == 5) At(items.weapons, 0).gems[0] = 47;
  if (invalid == 6) At(items.weapons, 0).gems[1] = 0;
  const auto before = LiveFingerprint(fixture);
  const auto result = Save::ValidateContent(state);
  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().find(invalid < 4 ? "gems/slot " : "weapons/slot ") !=
        std::string::npos);
  CHECK(LiveFingerprint(fixture) == before);
}

namespace {
void ConsumeOrderedMiscItems() {
  auto& items = Items::LiveInventory();
  const auto first = items.Add(Items::MiscItem{"grimoire.item-425", 1});
  const auto second = items.Add(Items::MiscItem{"grimoire.item-432", 1});
  const auto third = items.Add(Items::MiscItem{"consumable.item-323", 2});
  if (!first || !second || !third) FAIL("could not create fixture misc items");
  REQUIRE(items.SetOrder(Items::InventoryTable::kMisc,
                         std::array{*second, *third, *first}));
  REQUIRE(VS::Items::ConsumeLiveMiscItem(432) == 1);
  REQUIRE(VS::Items::ConsumeLiveMiscItem(323) == 1);
}

void CheckConsumedMiscResume(const Save::Snapshot& state) {
  const auto encoded = Save::Encode({1, 0, state});
  REQUIRE(encoded.has_value());
  const auto decoded = Save::Decode(*encoded);
  REQUIRE(decoded.has_value());
  REQUIRE(Save::PrepareResume(*decoded).has_value());
  CHECK(Items::LiveInventory().State().order.misc ==
        std::vector<std::uint16_t>{3, 1});
  CHECK_FALSE(Items::LiveInventory().HandleAt(Items::InventoryTable::kMisc, 2));
  CHECK(Items::LiveInventory().State() == state.inventory);
}
}  // namespace

TEST_CASE("Runtime capture preserves native consumption and display order",
          "[save][runtime-snapshot][inventory-live-save]") {
  RuntimeFixture fixture;
  ConsumeOrderedMiscItems();
  const auto before = LiveFingerprint(fixture);
  const auto state = fixture.Capture();
  CHECK(LiveFingerprint(fixture) == before);
  CHECK(std::ranges::find(state.inventory.misc, 2,
                          &VS::Items::Slotted<VS::Items::MiscItem>::slot) ==
        state.inventory.misc.end());
  CHECK(At(state.inventory.misc, 3).count == 1);
  CHECK(state.inventory.order.misc == std::vector<std::uint16_t>{3, 1});
  CheckConsumedMiscResume(state);
}

TEST_CASE("Runtime capture retains partial native display orders",
          "[save][runtime-snapshot][inventory-live-save]") {
  RuntimeFixture fixture;
  auto& inventory = Items::LiveInventory();
  for (std::size_t table = 0; table < Items::kInventoryTableCount; ++table) {
    REQUIRE(inventory.SetOrder(static_cast<Items::InventoryTable>(table), {}));
  }
  REQUIRE(inventory.SetOrder(
      Items::InventoryTable::kGem,
      std::array{RequireHandle(inventory, Items::InventoryTable::kGem, 1)}));
  const auto order = inventory.State().order;
  const auto before = LiveFingerprint(fixture);
  const auto state = fixture.Capture();
  CHECK(LiveFingerprint(fixture) == before);
  CHECK(state.inventory.order == order);
  CHECK(state.inventory.gems.size() == 2);
}

TEST_CASE("Runtime capture requires the live owner and a storage policy",
          "[save][runtime-snapshot][inventory-live-save]") {
  RuntimeFixture fixture;
  SECTION("No carried owner") { Items::LiveInventoryOwner().reset(); }
  SECTION("A carried inventory is not storage") {
    fixture.storage = MakeInventory(Items::kCarriedPolicy);
  }
  const auto before = LiveFingerprint(fixture);
  const auto state = Save::Capture(fixture.storage);
  REQUIRE_FALSE(state.has_value());
  CHECK(LiveFingerprint(fixture) == before);
}

TEST_CASE("Runtime capture accepts horizontal motion frozen by a field menu",
          "[save][runtime-snapshot]") {
  RuntimeFixture fixture;
  VS::Field::controlMode = GENERATE(5, 6);
  VS::Field::isInteractionPaused = 1;
  fixture.player_model.instance.turn_frames = 11;
  fixture.player_model.instance.root_motion.vx = -18;
  fixture.player_model.instance.root_motion.vz = 3;
  fixture.player_model.momentum_distance = 18;
  const auto before = LiveFingerprint(fixture);
  const auto state = fixture.Capture();
  CHECK(LiveFingerprint(fixture) == before);
  CheckCapturedLocation(state);
  const auto encoded = Save::Encode({1, 0, state});
  REQUIRE(encoded.has_value());
  const auto decoded = Save::Decode(*encoded);
  REQUIRE(decoded.has_value());
  CHECK(Save::ValidateContent(decoded->state).has_value());
}

TEST_CASE("Menu-paused capture accepts the vertical step a landing leaves",
          "[save][runtime-snapshot]") {
  RuntimeFixture fixture;
  VS::Field::controlMode = GENERATE(5, 6);
  VS::Field::isInteractionPaused = 1;
  fixture.player_model.instance.root_motion.vy = 27;
  const auto before = LiveFingerprint(fixture);
  const auto state = fixture.Capture();
  CHECK(LiveFingerprint(fixture) == before);
  CheckCapturedLocation(state);
}

TEST_CASE("Menu-paused capture still rejects airborne and supported motion",
          "[save][runtime-snapshot]") {
  RuntimeFixture fixture;
  VS::Field::controlMode = GENERATE(5, 6);
  VS::Field::isInteractionPaused = 1;
  const auto defect = GENERATE(6, 7, 11, 12, 13, 14, 16, 18, 20, 21, 31);
  InvalidateLiveFixture(fixture, defect);
  fixture.player_model.instance.root_motion.vy = 27;
  const auto before = LiveFingerprint(fixture);
  CHECK_FALSE(Save::Capture(fixture.storage).has_value());
  CHECK(LiveFingerprint(fixture) == before);
}

TEST_CASE("Only an actually paused field menu permits residual walking",
          "[save][runtime-snapshot]") {
  RuntimeFixture fixture;
  const auto defect = GENERATE(0, 1, 2, 3);
  VS::Field::controlMode = defect == 0 ? 1 : (defect == 1 ? 3 : 5);
  VS::Field::isInteractionPaused = defect == 3 ? 0 : 1;
  const bool vertical = GENERATE(false, true);
  if (vertical) {
    fixture.player_model.instance.root_motion.vy = 27;
  } else {
    fixture.player_model.instance.root_motion.vx = 18;
  }
  if (defect == 2) fixture.player_model.support_gimmick = 1;
  const auto before = LiveFingerprint(fixture);
  CHECK_FALSE(Save::Capture(fixture.storage).has_value());
  CHECK(LiveFingerprint(fixture) == before);
}

namespace {
void CheckAudioSettings(bool mono) {
  CHECK((VS::Input::LiveSettings().mono_sound == 1) == mono);
  CHECK(((VS::Audio::Driver::controlLatches.mix_behavior & 2) != 0) == mono);
  CHECK((VS::Audio::Driver::controlLatches.mix_behavior & 0x10) != 0);
  CHECK(VS::Input::LiveSettings().slot_state == 0xFEDCBA98u);
  CHECK(VS::Input::LiveSettings().key == 0xF00DCAFEu);
}
}  // namespace

TEST_CASE(
    "Resume synchronizes the actual mono consumer through apply cancel and "
    "finish",
    "[save][runtime-snapshot]") {
  RuntimeFixture fixture;
  auto state = fixture.Capture();
  const bool mono = GENERATE(false, true);
  VS::Input::LiveSettings().mono_sound = static_cast<std::uint8_t>(!mono);
  VS::Audio::LiveSetMonoOutput(mono ? 0 : 1);
  VS::Audio::Driver::controlLatches.mix_behavior |= 0x10;
  const auto before = LiveFingerprint(fixture);
  state.settings.mono_sound = static_cast<std::uint8_t>(mono);
  state.settings.slot_state = 0xFEDCBA98u;
  state.settings.key = 0xF00DCAFEu;
  REQUIRE(Save::PrepareResume({1, 0, state}).has_value());
  CheckAudioSettings(mono);
  Save::CancelResume();
  CHECK(LiveFingerprint(fixture) == before);
  REQUIRE(Save::PrepareResume({1, 0, state}).has_value());
  fixture.LoadEquipment();
  VS::State::ashleySnapshot.stats.is_pending = 0;
  VS::Audio::LiveSetMonoOutput(mono ? 0 : 1);
  VS::Audio::Driver::controlLatches.mix_behavior |= 0x10;
  REQUIRE(Save::FinishResume().has_value());
  CheckAudioSettings(mono);
}

TEST_CASE("Uninitialized audio consumer cannot partially prepare a resume",
          "[save][runtime-snapshot]") {
  RuntimeFixture fixture;
  const auto state = fixture.Capture();
  VS::Audio::Mixer::kCommandHandlers[0x81] = nullptr;
  const auto before = LiveFingerprint(fixture);
  const auto prepared = Save::PrepareResume({1, 0, state});
  REQUIRE_FALSE(prepared.has_value());
  CHECK(prepared.error().find("audio consumer") != std::string::npos);
  CHECK_FALSE(Save::ResumePending());
  CHECK(LiveFingerprint(fixture) == before);
}

TEST_CASE("Failed room-ready audio validation leaves cancellation safe",
          "[save][runtime-snapshot]") {
  RuntimeFixture fixture;
  auto state = fixture.Capture();
  state.settings.mono_sound = 1;
  REQUIRE(Save::PrepareResume({1, 0, state}).has_value());
  VS::State::ashleySnapshot.stats.is_pending = 0;
  VS::Audio::Mixer::kCommandHandlers[0x81] = nullptr;
  const auto before = LiveFingerprint(fixture);
  REQUIRE_FALSE(Save::FinishResume().has_value());
  CHECK(LiveFingerprint(fixture) == before);
  Save::CancelResume();
  CHECK_FALSE(Save::ResumePending());
  CHECK((VS::Audio::Driver::controlLatches.mix_behavior & 2) == 0);
  CHECK(VS::Input::LiveSettings().mono_sound == 0);
}

TEST_CASE("Resume staging can be canceled repeatedly without leaking inputs",
          "[save][runtime-snapshot]") {
  RuntimeFixture fixture;
  auto state = fixture.Capture();
  state.script_flags[64] = 177;
  state.learned_actions = ActionIdentities({97});
  VS::State::ClearActionUnlocks();
  const auto before = LiveFingerprint(fixture);
  for (int iteration = 0; iteration < 3; ++iteration) {
    REQUIRE(Save::PrepareResume({1, 0, state}).has_value());
    CheckStagedInputs();
    const auto staged = LiveFingerprint(fixture);
    CHECK_FALSE(Save::PrepareResume({1, 0, state}).has_value());
    CHECK(LiveFingerprint(fixture) == staged);
    CHECK_FALSE(Save::Capture(fixture.storage).has_value());
    Save::CancelResume();
    CHECK_FALSE(Save::ResumePending());
    CHECK(LiveFingerprint(fixture) == before);
    Save::CancelResume();
    CHECK(LiveFingerprint(fixture) == before);
  }
}

namespace {
void SimulateRoomEntryWork(RuntimeFixture& fixture) {
  // Exercise the finalization contract without running the original boot or
  // pretending these scalar fixture writes are controller acceptance tests.
  fixture.LoadEquipment();
  VS::State::ashleySnapshot.stats.is_pending = 0;
  fixture.player_model.instance.position = {64, 0, 64, 0};
  fixture.player_stats.current_hp = 7;
  fixture.player_stats.statuses = 0;
  VS::State::playTime = {};
  VS::State::sceneTimer = {};
  VS::Field::sphericalCamera.values.yaw = 0;
  VS::Core::SeedBiosRand(1);
  VS::Core::interfaceRandomState = 1;
  std::fill_n(VS::Core::randomShuffleTable, 97, 0);
  VS::Core::randomShuffleIndex = 0;
  VS::Battle::Ai::RestoreLiveMovementRandomState(1);
  VS::State::SetLiveScriptFlag(64, 0);
  VS::State::recentRoomEnemyStates[0].next_slot = 3;
}

void CheckRestoredPlayer(const RuntimeFixture& fixture) {
  CHECK(fixture.player_stats.current_hp == 123);
  CHECK(fixture.player_stats.statuses == 0x21000);
  CHECK(fixture.player_stats.status_timers[7] == 255);
  CHECK(fixture.player_stats.limbs[5].types[3] == -29);
  CHECK(fixture.player_model.instance.position.vx == 193);
  CHECK(fixture.player_model.instance.position.vy == -73);
  CHECK(fixture.player_model.instance.position.vz == 325);
  CHECK(fixture.player_model.instance.facing == 2051);
  CHECK(fixture.player_model.instance.current_tile_x == 1);
  CHECK(fixture.player_model.instance.current_tile_z == 2);
}

void CheckRestoredClockCamera() {
  CHECK(VS::State::playTime.hours == 12);
  CHECK(VS::State::playTime.minutes == 57);
  CHECK(VS::State::playTime.seconds == 58);
  CHECK(VS::State::playTime.frames == 59);
  CHECK(VS::State::sceneTimer.time.frames == 29);
  CHECK(VS::State::sceneTimer.time.seconds == 17);
  CHECK(VS::Field::sphericalCamera.values.yaw == 1027);
  CHECK(VS::Render::FrameScratchpad().camera.angles.vy == 1027);
  CHECK(VS::Field::sphericalCamera.preferred_distance == 1536);
}

void CheckRestoredRandom(const Save::Snapshot& state) {
  CHECK(VS::Core::BiosRand().State() == state.random.bios_state);
  CHECK(VS::Core::interfaceRandomState == state.random.interface_state);
  CHECK(std::equal(state.random.shuffle.begin(), state.random.shuffle.end(),
                   VS::Core::randomShuffleTable));
  CHECK(VS::Core::randomShuffleIndex == 96);
  CHECK(VS::Battle::Ai::CaptureLiveFrameContinuation().work.randomState ==
        0xFEDCBA98);
  CHECK(std::bit_cast<unsigned>(VS::Battle::Ai::savedMovementRandomState) ==
        0xFEDCBA98);
}

void CheckWideEnemyStats(const VS::Actors::RoomActorRecord& actor) {
  CHECK(actor.current_hp == 40000);
  CHECK(actor.max_hp == 50000);
  CHECK(actor.current_mp == 30000);
  CHECK(actor.max_mp == 60000);
  CHECK(actor.strength == 70000);
  CHECK(actor.intelligence == 80000);
  CHECK(actor.agility == 90000);
  CHECK(actor.limb_hp[5] == 100000);
}

void CheckRestoredCacheFlags() {
  CHECK(static_cast<unsigned char>(VS::State::LiveScriptFlag(64)) == 99);
  CHECK(VS::State::recentRoomEnemyStates[0].next_slot == 0);
  CHECK(static_cast<unsigned char>(
            VS::State::recentRoomEnemyStates[3].zone_id) == 12);
  CheckWideEnemyStats(VS::State::recentRoomEnemyStates[0].actor_states[7]);
}

void CheckCompletedResumeStable(const RuntimeFixture& fixture,
                                const std::string& saved) {
  const auto recaptured = fixture.Capture();
  const auto reencoded = Save::Encode({1, 0, recaptured});
  REQUIRE(reencoded.has_value());
  CHECK(*reencoded == saved);
  const auto before = LiveFingerprint(fixture);
  CHECK_FALSE(Save::FinishResume().has_value());
  Save::CancelResume();
  CHECK(LiveFingerprint(fixture) == before);
}

void ConfigureStaticOrbit(RuntimeFixture& fixture, unsigned layer) {
  auto& model = fixture.player_model.instance;
  model.current_tile_layer = static_cast<unsigned char>(layer);
  model.previous_tile_x = 0;
  model.previous_tile_z = 1;
  model.previous_tile_layer = static_cast<unsigned char>(layer);
  model.previous_facing = -144;
  VS::Actors::TileTarget saved{};
  saved.tile_x = 2;
  saved.tile_z = 3;
  saved.tile_layer = layer;
  saved.facing = 77;
  fixture.player_model.saved_placement = std::bit_cast<int>(saved);
  VS::Field::sphericalCamera.values.pitch = -768;
  VS::Field::sphericalCamera.values.distance = 2304;
  VS::Field::sphericalCamera.values.mode = 17;
  VS::Field::sphericalCamera.motion.target_yaw = -512;
  VS::Field::sphericalCamera.motion.turn_speed = 32;
  VS::Field::sphericalCamera.motion.zoom_mode = 3;
  VS::Field::sphericalCamera.preferred_distance = 2304;
  VS::Field::sphericalCamera.zoom_velocity = 48;
  VS::Field::sphericalCamera.tracking_speed = 24;
  VS::Render::FrameScratchpad().camera.look_at = {111111, -333333, 222222, 0};
  VS::Render::FrameScratchpad().camera.angles = {-764, 1027, 0, 0};
  fixture.UpdateOrbitPosition();
}

void CheckStaticLayer(const RuntimeFixture& fixture,
                      const Save::Snapshot& state) {
  const auto& model = fixture.player_model.instance;
  CHECK(model.current_tile_layer == state.location.floor_layer);
  CHECK(model.previous_tile_layer == state.location.previous_tile.layer);
  CHECK(model.previous_tile_x == 0);
  CHECK(model.previous_tile_z == 1);
  CHECK(model.previous_facing == -144);
  const auto saved = std::bit_cast<VS::Actors::TileTarget>(
      fixture.player_model.saved_placement);
  CHECK(saved.tile_x == 2);
  CHECK(saved.tile_z == 3);
  CHECK(saved.tile_layer == state.location.floor_layer);
  CHECK(saved.facing == 77);
}

void CheckOrbitRestored(const VS::Field::SphericalCamera& expected,
                        const VS::Render::Camera& rendered) {
  CHECK(VS::Field::sphericalCamera == expected);
  CHECK(VS::Render::FrameScratchpad().camera.position.vx ==
        rendered.position.vx);
  CHECK(VS::Render::FrameScratchpad().camera.position.vy ==
        rendered.position.vy);
  CHECK(VS::Render::FrameScratchpad().camera.position.vz ==
        rendered.position.vz);
  CHECK(VS::Render::FrameScratchpad().camera.look_at.vx == rendered.look_at.vx);
  CHECK(VS::Render::FrameScratchpad().camera.look_at.vy == rendered.look_at.vy);
  CHECK(VS::Render::FrameScratchpad().camera.look_at.vz == rendered.look_at.vz);
  CHECK(VS::Render::FrameScratchpad().camera.angles.vx == rendered.angles.vx);
  CHECK(VS::Render::FrameScratchpad().camera.angles.vy == rendered.angles.vy);
}

void CheckCanceledStaticResume(const RuntimeFixture& fixture,
                               const Save::Document& document,
                               const LiveStateFingerprint& before) {
  REQUIRE(Save::PrepareResume(document).has_value());
  CHECK(VS::State::savedEntryDoor.tile_location.entry_surface ==
        document.state.location.floor_layer);
  Save::CancelResume();
  CHECK(LiveFingerprint(fixture) == before);
}

void TurnAcrossRoomBoundary(bool right, bool sync_view) {
  auto state = VS::Field::LoadLiveFieldCameraState();
  VS::Field::LiveCameraHost host(state);
  auto& orbit = state.spherical;
  orbit.values.yaw = right ? 0 : 3584;
  auto& buttons = VS::Input::LiveControllerState().buttons;
  const auto saved = std::exchange(buttons, VS::Input::ButtonState{});
  buttons.previous = right ? VS::Field::kPadR1 : VS::Field::kPadL1;
  VS::Field::UpdateCameraOrbitInput(host, state);
  buttons = {};
  for (int frame = 0; frame < 40 && orbit.motion.turn != 0; ++frame) {
    VS::Field::UpdateCameraOrbitInput(host, state);
  }
  buttons = saved;
  REQUIRE(orbit.motion.turn == 0);
  REQUIRE(orbit.motion.target_yaw == (right ? -512 : 4096));
  // Room entry uses the unsnapped target; the next frame syncs only the view.
  orbit.values.yaw = orbit.motion.target_yaw;
  VS::Field::SetCameraPositionFromAngles(state, orbit.values);
  state.camera.angles.y = orbit.values.yaw;
  if (sync_view) VS::Field::SyncCameraAnglesFromPosition(state, nullptr);
  VS::Field::StoreLiveFieldCameraState(state);
}

void CheckRepeatSave(const RuntimeFixture& fixture, const Save::Files& files,
                     const Save::Document& original) {
  const auto bytes =
      VS::test_support::ReadTestFile(files.Root() / "slot06.vssave");
  Save::Document again{1, 0, fixture.Capture()};
  CHECK(Save::SameDocument(original, again) == true);
  ++again.generation;
  REQUIRE(files.Write(6, again));
  const auto repeated = files.Load(6);
  REQUIRE(repeated);
  CHECK(Save::SameDocument(again, repeated->document) == true);
  CHECK(VS::test_support::ReadTestFile(files.Root() / "slot06.vssave.bak") ==
        bytes);
}

void SaveAndResumeAfterTurn(RuntimeFixture& fixture) {
  CAPTURE(fixture.player_model.instance.facing,
          VS::Field::sphericalCamera.values.yaw,
          VS::Field::sphericalCamera.motion.target_yaw);
  const auto before = LiveFingerprint(fixture);
  const Save::Document original{1, 0, fixture.Capture()};
  CHECK(LiveFingerprint(fixture) == before);
  const auto files = Save::Files::Open(fixture.content.root / "saves");
  REQUIRE(files);
  REQUIRE(files->Write(6, original));
  const auto loaded = files->Load(6);
  REQUIRE(loaded);
  REQUIRE(Save::PrepareResume(loaded->document));
  SimulateRoomEntryWork(fixture);
  REQUIRE(Save::FinishResume());
  CheckRepeatSave(fixture, *files, original);
}
}  // namespace

TEST_CASE("A signed Ashley turn survives saving and reloading without moving",
          "[save][runtime-snapshot][save-angles]") {
  RuntimeFixture fixture;
  fixture.player_model.instance.facing = 256;
  VS::Actors::SetLiveActorYawTurn(0, -512, 0);
  REQUIRE(fixture.player_model.instance.facing == -256);
  SaveAndResumeAfterTurn(fixture);
  CHECK(fixture.player_model.instance.facing == 3840);
}

TEST_CASE("A room inherits the target of a shoulder turn across zero",
          "[save][runtime-snapshot][save-angles]") {
  RuntimeFixture fixture;
  const bool right = GENERATE(true, false);
  const bool sync_view = GENERATE(true, false);
  TurnAcrossRoomBoundary(right, sync_view);
  auto expected = VS::Field::sphericalCamera;
  expected.values.yaw = right ? 3584 : 0;
  auto rendered = VS::Render::FrameScratchpad().camera;
  if (!sync_view) rendered.angles.vy = expected.values.yaw;
  SaveAndResumeAfterTurn(fixture);
  CheckRestoredPlayer(fixture);
  CheckOrbitRestored(expected, rendered);
}

TEST_CASE("Capture refuses an unset facing or an unrelated invalid view",
          "[save][runtime-snapshot][save-angles]") {
  RuntimeFixture fixture;
  const bool actor = GENERATE(true, false);
  if (actor) {
    fixture.player_model.instance.facing =
        std::numeric_limits<std::int16_t>::min();
  } else {
    VS::Render::FrameScratchpad().camera.angles.vy = -512;
  }
  const auto captured = Save::Capture(fixture.storage);
  REQUIRE_FALSE(captured);
  CHECK_THAT(captured.error(),
             ContainsSubstring(actor ? "facing" : "view_angles[1]"));
}

TEST_CASE("Noncanonical document angles are diagnosed before resume",
          "[save][runtime-snapshot][save-angles]") {
  RuntimeFixture fixture;
  Save::Document invalid{1, 0, fixture.Capture()};
  const bool actor = GENERATE(true, false);
  if (actor) {
    invalid.state.location.facing = -256;
  } else {
    invalid.state.location.camera_yaw = 4096;
  }
  const auto result = Save::PrepareResume(invalid);
  REQUIRE_FALSE(result);
  CHECK_THAT(result.error(),
             ContainsSubstring(actor ? "facing" : "camera_yaw"));
  CHECK_THAT(result.error(), ContainsSubstring(actor ? "-256" : "4096"));
  CHECK_FALSE(Save::ResumePending());
}

TEST_CASE("Card resume stages its door and clock and cancel restores both",
          "[save][runtime-snapshot][card-transfer]") {
  RuntimeFixture fixture;
  Save::Document document{1, 0, fixture.Capture()};
  auto& entry = document.card_entry.emplace();
  entry.destination_zone_id =
      static_cast<std::uint8_t>(document.state.location.zone);
  entry.destination_room_id =
      static_cast<std::uint8_t>(document.state.location.room);
  entry.entry_tile_x = 3;
  entry.entry_tile_z = 2;
  document.state.play_ticks = 123;
  document.state.camera = {};
  const auto before = LiveFingerprint(fixture);
  REQUIRE(Save::PrepareResume(document));
  CHECK(VS::State::savedEntryDoor.entry_tile_x == 3);
  CHECK(VS::State::playTime.seconds == 2);
  CHECK(VS::State::playTime.frames == 3);
  Save::CancelResume();
  CHECK(LiveFingerprint(fixture) == before);
  entry.entry_tile_x = 31;
  CHECK_FALSE(Save::PrepareResume(document));
  CHECK_FALSE(Save::ResumePending());
}

TEST_CASE("Schema3 resumes both static floors and a settled nondefault orbit",
          "[save][runtime-snapshot]") {
  RuntimeFixture fixture;
  ConfigureStaticOrbit(fixture, GENERATE(0u, 1u));
  const auto before = LiveFingerprint(fixture);
  const auto camera = VS::Field::sphericalCamera;
  const auto rendered = VS::Render::FrameScratchpad().camera;
  const auto state = fixture.Capture();
  CHECK(LiveFingerprint(fixture) == before);
  const auto encoded = Save::Encode({1, 0, state});
  REQUIRE(encoded.has_value());
  const auto decoded = Save::Decode(*encoded);
  REQUIRE(decoded.has_value());
  CheckCanceledStaticResume(fixture, *decoded, before);
  for (int repeat = 0; repeat < 2; ++repeat) {
    REQUIRE(Save::PrepareResume(*decoded).has_value());
    SimulateRoomEntryWork(fixture);
    fixture.player_model.instance.current_tile_layer = 0;
    fixture.player_model.instance.previous_tile_layer = 0;
    fixture.player_model.saved_placement = 0;
    VS::Field::sphericalCamera = {};
    VS::Render::FrameScratchpad().camera.look_at = {};
    REQUIRE(Save::FinishResume().has_value());
    CheckStaticLayer(fixture, state);
    CheckOrbitRestored(camera, rendered);
    CheckCompletedResumeStable(fixture, *encoded);
  }
}

TEST_CASE("Room-ready resume restores exact clocks camera RNG and cached state",
          "[save][runtime-snapshot]") {
  RuntimeFixture fixture;
  fixture.AddEnemy();
  fixture.enemy_stats.current_hp = 40000;
  fixture.enemy_stats.max_hp = 50000;
  fixture.enemy_stats.current_mp = 30000;
  fixture.enemy_stats.max_mp = 60000;
  fixture.enemy_stats.total_strength = 70000;
  fixture.enemy_stats.total_intelligence = 80000;
  fixture.enemy_stats.total_agility = 90000;
  fixture.enemy_stats.limbs[5].hp = 100000;
  auto state = fixture.Capture();
  CheckWideEnemyStats(state.room_cache[0].actors[7]);
  for (unsigned index = 1; index < 4; ++index) {
    state.room_cache[index] = state.room_cache[0];
    state.room_cache[index].zone = static_cast<std::uint8_t>(9 + index);
    state.room_cache[index].recency = static_cast<std::uint8_t>(4 - index);
  }
  const auto saved = Save::Encode({1, 0, state});
  REQUIRE(saved.has_value());
  const auto decoded = Save::Decode(*saved);
  REQUIRE(decoded.has_value());
  for (int iteration = 0; iteration < 2; ++iteration) {
    REQUIRE(Save::PrepareResume(*decoded).has_value());
    SimulateRoomEntryWork(fixture);
    REQUIRE(Save::FinishResume().has_value());
    CHECK_FALSE(Save::ResumePending());
    CheckRestoredPlayer(fixture);
    CheckRestoredClockCamera();
    CheckRestoredRandom(state);
    CheckRestoredCacheFlags();
    CheckCompletedResumeStable(fixture, *saved);
  }
}

TEST_CASE("Wrong room or unfinished spawn cannot partially finish a resume",
          "[save][runtime-snapshot]") {
  RuntimeFixture fixture;
  const auto state = fixture.Capture();
  REQUIRE(Save::PrepareResume({1, 0, state}).has_value());
  const auto defect = GENERATE(0, 1, 2, 3, 4);
  VS::State::ashleySnapshot.stats.is_pending = 0;
  if (defect == 0) VS::State::ashleySnapshot.stats.is_pending = 1;
  if (defect == 1) VS::Field::zoneContext.room_id = 1;
  if (defect == 2) VS::Field::zoneContext.scene_id = 38;
  if (defect == 3) VS::Field::ClearCurrentRoom();
  if (defect == 4) VS::Boot::LiveSessionState().gameplay_active = false;
  const auto before = LiveFingerprint(fixture);
  CHECK_FALSE(Save::FinishResume().has_value());
  CHECK(Save::ResumePending());
  CHECK(LiveFingerprint(fixture) == before);
  Save::CancelResume();
  CHECK_FALSE(Save::ResumePending());
}

namespace {
void CheckClearProgress(const Save::Document& document) {
  CHECK(document.new_game_entry);
  CHECK(document.state.script_flags[0] == 1);
  CHECK(document.state.script_flags[1] == 1);
  CHECK(document.state.script_flags[64] == 0);
  CHECK(document.state.settings.current_game_save_count == 0);
  CHECK(document.state.settings.cumulative_save_count == 19);
  CHECK(document.state.settings.menu_flags == 0xFFDF);
  CHECK(document.state.play_ticks == 0);
}

void CheckClearCarryover(const Save::Document& document) {
  CHECK(document.state.ashley.current_hp == 123);
  CHECK(document.state.ashley.current_mp == 31);
  CHECK(document.state.inventory.misc.empty());
  CHECK(document.state.inventory.order.misc.empty());
  CHECK(At(document.state.inventory.weapons, 0).blade == 0);
  CHECK(document.state.score.completion_time_minutes == 12 * 60 + 57);
  CHECK(document.state.arts.kills.total_kills == 1234);
  CHECK(document.state.learned_actions == ActionIdentities({0, 7, 8, 97, 255}));
}

void CheckResumeStaged() {
  CHECK(VS::State::savedEntryDoor.destination_zone_id == 1);
  CHECK(VS::State::savedEntryDoor.entry_tile_x == 3);
  CHECK(VS::State::savedEntryDoor.entry_tile_z == 2);
  CHECK(VS::State::savedEntryDoor.tile_location.entry_surface == 1);
  CHECK(VS::State::savedEntryDoor.required_flag_id == 37);
  CHECK(VS::State::ashleySnapshot.stats.is_pending == 1);
}
}  // namespace

TEST_CASE("Ending component capture preserves carryover without live actors",
          "[save][runtime-snapshot][save-clear][inventory-live-save]") {
  RuntimeFixture fixture;
  const auto document = fixture.ClearGame();
  CheckClearProgress(document);
  CheckClearCarryover(document);
  VS::Battle::characterState = nullptr;
  VS::Battle::actors[0] = nullptr;
  VS::Actors::actorRecords[0] = nullptr;
  VS::Field::ClearCurrentRoom();
  const auto before = LiveFingerprint(fixture);
  const auto offer =
      Save::PrepareClearSaveOffer(fixture.clear_offer.clear_count);
  if (!offer) FAIL(offer.error());
  const auto captured = Save::CaptureClearGame(*offer);
  REQUIRE(captured);
  CHECK(Save::SameDocument(document, *captured) == true);
  CHECK(LiveFingerprint(fixture) == before);
}

TEST_CASE("Ending component capture refuses an offer for another clear",
          "[save][runtime-snapshot][save-clear]") {
  RuntimeFixture fixture;
  static_cast<void>(fixture.ClearGame());
  const auto before = LiveFingerprint(fixture);
  auto stale = fixture.clear_offer;
  --stale.clear_count;
  const auto refused = Save::CaptureClearGame(stale);
  REQUIRE_FALSE(refused);
  CHECK(refused.error().find("is not the committed clear's") !=
        std::string::npos);
  CHECK(LiveFingerprint(fixture) == before);
}

TEST_CASE("A committed clear offer does not reread later session state",
          "[save][runtime-snapshot][save-clear][clear-offer-snapshot]") {
  RuntimeFixture fixture;
  const auto committed = fixture.ClearGame();
  SECTION("Gameplay starts again") {
    VS::Boot::LiveSessionState().gameplay_active = true;
  }
  SECTION("The entry door changes") {
    VS::State::savedEntryDoor.destination_zone_id = 9;
  }
  SECTION("The live clear count changes") {
    ++VS::State::stateFlags.clear_count;
  }
  SECTION("Persistent progress changes") {
    VS::State::scoreData.completion_time_minutes = 0;
    VS::Input::LiveSettings().cumulative_save_count = 0;
  }
  SECTION("Native inventory changes") {
    Items::ItemName renamed{};
    renamed[0] = 'X';
    REQUIRE(Items::LiveInventory().Rename(
        RequireHandle(Items::LiveInventory(), Items::InventoryTable::kWeapon,
                      0),
        renamed));
  }
  const auto captured = Save::CaptureClearGame(fixture.clear_offer);
  if (!captured) FAIL(captured.error());
  CHECK(Save::SameDocument(committed, *captured) == true);
}

TEST_CASE("Clear captures refuse invalid committed inputs",
          "[save][runtime-snapshot][save-clear][clear-offer-snapshot]") {
  RuntimeFixture fixture;
  static_cast<void>(fixture.ClearGame());
  auto offer = fixture.clear_offer;
  SECTION("Gameplay was active at capture") { offer.gameplay_active = true; }
  SECTION("No committed snapshot") { offer.inputs.reset(); }
  SECTION("Wrong entry door") {
    if (!offer.inputs) FAIL("no captured inputs");
    auto changed = std::make_shared<Save::Document>(*offer.inputs);
    if (!changed->new_game_entry) FAIL("no captured entry");
    changed->new_game_entry->destination_room_id = 1;
    offer.inputs = std::move(changed);
  }
  const auto before = LiveFingerprint(fixture);
  const auto refused = Save::CaptureClearGame(offer);
  REQUIRE_FALSE(refused);
  CHECK(refused.error() == "no original ending clear-save inputs are pending");
  CHECK(LiveFingerprint(fixture) == before);
}

namespace {
// The value of an optional a test has established must be present.
template <class Optional>
auto& Engaged(Optional& optional) {
  if (!optional.has_value()) throw std::runtime_error("expected a value");
  return *optional;
}

void CheckResumeCancels(RuntimeFixture& fixture,
                        const Save::Document& decoded) {
  const auto before = LiveFingerprint(fixture);
  for (int iteration = 0; iteration < 2; ++iteration) {
    REQUIRE(Save::PrepareResume(decoded));
    CheckResumeStaged();
    Save::CancelResume();
    CHECK_FALSE(Save::ResumePending());
    CHECK(LiveFingerprint(fixture) == before);
  }
}

void CheckResumeRestoresAshley(RuntimeFixture& fixture) {
  // Component setup only: the production spawn restoration consumes the
  // actual persistent Ashley data; this is not an ending playthrough.
  fixture.LoadEquipment();
  VS::Actors::RestoreLiveAshleyRuntimeState();
  CHECK(fixture.player_stats.current_hp == 123);
  CHECK(fixture.player_stats.current_mp == 31);
  CHECK(VS::State::ashleySnapshot.stats.is_pending == 0);
  const auto staged = LiveFingerprint(fixture);
  CHECK_FALSE(
      Save::FinishResume());  // Old campaign room is not the start room.
  CHECK(LiveFingerprint(fixture) == staged);
}

void CheckResumeKeptLiveState(const RuntimeFixture& fixture) {
  CHECK(VS::State::playTime.frames == 8);
  CHECK(fixture.player_model.instance.position.vx == 77);
  CHECK(fixture.player_model.instance.position.vy == -88);
  CHECK(VS::Field::sphericalCamera.values.yaw == 333);
  CHECK(VS::Core::BiosRand().State() == 777);
  CHECK(VS::State::recentRoomEnemyStates[0].next_slot == 5);
}
}  // namespace

TEST_CASE("Clear resume uses original spawn and is cancelable and repeatable",
          "[save][runtime-snapshot][save-clear]") {
  RuntimeFixture fixture;
  const auto document = fixture.ClearGame();
  const auto encoded = Save::Encode(document);
  REQUIRE(encoded);
  const auto decoded = Save::Decode(*encoded);
  REQUIRE(decoded);
  CheckResumeCancels(fixture, *decoded);
  REQUIRE(Save::PrepareResume(*decoded));
  CheckResumeRestoresAshley(fixture);
  VS::Boot::LiveSessionState().gameplay_active = true;
  VS::Field::zoneContext.zone_id = 1;
  VS::State::recentRoomEnemyStates[0].next_slot = 5;
  VS::State::playTime.frames = 8;
  fixture.player_model.instance.position = {77, -88, 99, 0};
  VS::Field::sphericalCamera.values.yaw = 333;
  VS::Core::SeedBiosRand(777);
  REQUIRE(Save::FinishResume());
  CHECK_FALSE(Save::ResumePending());
  CheckResumeKeptLiveState(fixture);
  CHECK_FALSE(Save::FinishResume());
}

TEST_CASE("Original ending advances clear difficulty and saturates its count",
          "[save][runtime-snapshot][save-clear]") {
  RuntimeFixture fixture;
  const auto previous_clears = GENERATE(0, 1, 98, 99);
  VS::State::stateFlags.clear_count = static_cast<char>(previous_clears);
  VS::State::stateFlags.difficulty = previous_clears == 0 ? 0 : 1;
  const auto document = fixture.ClearGame();
  CHECK(document.state.script_flags[0] == std::min(previous_clears + 1, 99));
  CHECK(document.state.script_flags[1] == 1);
  CHECK(document.state.script_flags[2] == (previous_clears == 0 ? 0 : 1));
  CHECK(std::cmp_equal(document.state.score.clear_count, previous_clears));
}

TEST_CASE("Clear-game validation rejects unreset state and missing content",
          "[save][runtime-snapshot][save-clear]") {
  RuntimeFixture fixture;
  auto document = fixture.ClearGame();
  const auto defect = GENERATE(0, 1, 2, 3, 4, 5, 6, 7, 8, 9);
  if (defect == 0) document.state.script_flags[0] = 0;
  if (defect == 1) document.state.script_flags[64] = 1;
  if (defect == 2) document.state.settings.current_game_save_count = 1;
  if (defect == 3) document.state.play_ticks = 1;
  if (defect == 4) {
    document.state.inventory.misc.push_back({0, {"consumable.item-308", 1}});
  }
  if (defect == 5) Engaged(document.new_game_entry).destination_zone_id = 9;
  if (defect == 6) document.state.visits.room_flags[0] = 1;
  if (defect == 7) {
    REQUIRE(std::filesystem::remove(
        fixture.content.root / VS::test_support::NamedRoomJson(
                                   fixture.content.root, "MAP/MAP001.MPD")));
  }
  if (defect == 8) Engaged(document.new_game_entry).entry_tile_x = 31;
  if (defect == 9) {
    Engaged(document.new_game_entry).tile_location.entry_surface = 2;
  }
  const auto before = LiveFingerprint(fixture);
  CHECK_FALSE(Save::ValidateContent(document));
  CHECK_FALSE(Save::PrepareResume(document));
  CHECK_FALSE(Save::ResumePending());
  CHECK(LiveFingerprint(fixture) == before);
}
