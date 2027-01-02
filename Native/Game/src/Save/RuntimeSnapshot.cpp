#include "Save/RuntimeSnapshot.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "Actors/ActorMotion.hpp"
#include "Actors/ActorRecord.hpp"
#include "Actors/ActorSpawningLive.hpp"
#include "Actors/ActorStateLive.hpp"
#include "Actors/ShpModel.hpp"
#include "Audio/Driver/SoundDriver.hpp"
#include "Audio/Mixer/VoiceMixer.hpp"
#include "Audio/Seq/Channel.hpp"
#include "Audio/SoundBanksLive.hpp"
#include "Battle/AbilityState.hpp"
#include "Battle/ActionOutcomesLive.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/ActorCleanupLive.hpp"
#include "Battle/Ai/ActorState.hpp"
#include "Battle/Ai/AiState.hpp"
#include "Battle/Ai/FrameUpdateLive.hpp"
#include "Battle/Ai/Movement.hpp"
#include "Battle/Damage.hpp"
#include "Battle/StatValues.hpp"
#include "Boot/SessionLive.hpp"
#include "Content/ConvertedModels.hpp"
#include "Content/ConvertedRooms.hpp"
#include "Content/ConvertedZones.hpp"
#include "Content/DataStore.hpp"
#include "Content/EnemyCatalogLoading.hpp"
#include "Content/MaterialCatalog.hpp"
#include "Core/Log.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Core/RandomLive.hpp"
#include "Field/CameraLive.hpp"
#include "Field/CameraLiveState.hpp"
#include "Field/GameModeLiveState.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/Interactions.hpp"
#include "Field/LoadedRoom.hpp"
#include "Field/Mpd.hpp"
#include "Field/RoomLoadingLive.hpp"
#include "Field/RoomLoadingLiveState.hpp"
#include "Input/ControllerLive.hpp"
#include "Input/Settings.hpp"
#include "Items/EquipmentStats.hpp"
#include "Items/InventoryLive.hpp"
#include "Items/InventoryModel.hpp"
#include "Items/ItemRecords.hpp"
#include "Render/Camera.hpp"
#include "Render/UiPrimitives.hpp"
#include "State/Location.hpp"
#include "State/PlayTime.hpp"
#include "State/Progress.hpp"
#include "State/RoomMemory.hpp"
#include "State/ScriptFlagsLive.hpp"
#include "State/StateFlags.hpp"
#include "State/Timers.hpp"

using VS::Core::Math::VECTOR;

using VS::Core::Math::kQ12Unit;

namespace VS::Game::Save {
namespace {
using Result = std::expected<void, std::string>;
constexpr int kClockRadix = 60;
constexpr int kMaximumHours = 100;
constexpr std::uint64_t kTicksPerHour = 60ull * 60 * 60;
constexpr std::uint64_t kMaximumTicks = 101 * kTicksPerHour - 1;
constexpr int kLastLocation = 255;
constexpr int kLastScene = 1023;
constexpr int kLastAngle = kQ12Unit - 1;
constexpr int kTileUnits = 128;
constexpr unsigned kNoRoomSpawn = 0x80;
constexpr unsigned kAccessoryLimb = 7;
constexpr int kQuarterTurn = kQ12Unit / 4;
constexpr unsigned kActiveAnimationEnd = 6;
constexpr int kCameraLookAtHeight = 90;
constexpr int kNearCameraDistance = 3 * kQ12Unit / 8;
constexpr int kFarCameraDistance = 9 * kQ12Unit / 16;
constexpr int kFarZoomMode = 3;
constexpr int kMaximumOrbitStep = 40;
constexpr int kMaximumZoomVelocity = 64;
constexpr int kMaximumTrackingSpeed = 40;
constexpr int kWorldExtent = -std::numeric_limits<std::int16_t>::min();
constexpr int kCameraWorldExtent = kWorldExtent + kCameraLookAtHeight;
constexpr int kCameraCoordinateLimit = kCameraWorldExtent * kQ12Unit;
constexpr int kFieldNearClip = kQ12Unit / 64;
constexpr int kFieldProjection = kQ12Unit / 8;
constexpr unsigned kStereoCommand = 0x80;
constexpr unsigned kMonoCommand = 0x81;
constexpr unsigned kMonoOutput = 2;
constexpr unsigned kOutputModeMask = 3;
constexpr unsigned kClearMenuFlag = 0x20;
constexpr unsigned kPuzzleSettingShift = 3;
struct PersistentInputs {
  Snapshot state;
  std::optional<VS::Items::InventoryModel> inventory;
  std::uint16_t invoked_misc_slot = 0;
  VS::State::AshleySnapshot ashley;
  VS::Field::MpdDoorRecord entry;
  std::uint32_t mix_behavior = 0;
  decltype(VS::State::playTime) play_time{};
};

struct PendingResume {
  Snapshot state;
  PersistentInputs previous;
  bool door_spawn = false;
};

std::optional<PendingResume> pending;

bool AudioConsumerReady() {
  return VS::Audio::Seq::activeMusicConfig != nullptr &&
         VS::Audio::Mixer::kCommandHandlers[kStereoCommand] != nullptr &&
         VS::Audio::Mixer::kCommandHandlers[kMonoCommand] != nullptr;
}

Result ValidateAudioConsumer() {
  if (!AudioConsumerReady()) {
    return std::unexpected("mono/stereo audio consumer is not initialized");
  }
  return {};
}

void SyncSoundOutput(VS::Input::SoundOutput output) {
  const auto before = VS::Audio::Driver::controlLatches.mix_behavior;
  const bool mono = output == VS::Input::SoundOutput::kMono;
  if (((before & kMonoOutput) != 0) == mono) return;
  // Original loaded-save apply ends with vs_main_setMonoSound. The production
  // 0x80/0x81 handlers invalidate voice volumes and update the very same latch
  // consumed by native sequencer/XA/stream output. Preserve unrelated live
  // music-stack bits; only the output mode belongs to saved settings.
  VS::Audio::LiveSetSoundOutput(output);
  VS::Audio::Driver::controlLatches.mix_behavior |= before & ~kOutputModeMask;
}

// The sound output a restored settings record selects (Input/Settings.hpp).
VS::Input::SoundOutput SavedSoundOutput(const VS::Input::Settings& settings) {
  return VS::Input::DecodeSoundOutput(settings.mono_sound);
}

// The facts of a converted room a snapshot is checked against (#198).
struct RoomFacts {
  std::uint32_t columns = 0;
  std::uint32_t rows = 0;
  std::int32_t area_map_scene = 0;
  std::size_t placements = 0;
};

// Reads the facts of the converted rooms zone slots hold, each room once.
class RoomFactsReader {
 public:
  explicit RoomFactsReader(const Content::DataStore& store) : store_(&store) {}

  std::expected<RoomFacts, std::string> Read(unsigned zone, unsigned slot) {
    auto id = Content::ZoneSlotRoomId(*store_, zone, slot);
    if (!id) return std::unexpected(id.error());
    if (const auto found = rooms_.find(*id); found != rooms_.end()) {
      return found->second;
    }
    if (store_->IsSaveTransfer()) {
      auto room = Content::LoadSaveRoom(*store_, *id);
      if (!room) return std::unexpected(room.error());
      return Remember(*id, room->navigation, room->environment,
                      room->placement_count);
    }
    if (!records_) {
      auto opened = Content::RoomRecordsReader::Open(*store_);
      if (!opened) return std::unexpected(opened.error());
      records_.emplace(std::move(*opened));
    }
    const auto records = records_->Load(*id);
    if (!records) return std::unexpected(records.error());
    return Remember(*id, records->navigation, records->gameplay.environment,
                    records->gameplay.placements.size());
  }

 private:
  std::expected<RoomFacts, std::string> Remember(
      const std::string& id, const Content::RoomNavigation& navigation,
      const std::optional<Content::RoomEnvironment>& environment,
      std::size_t placements) {
    const auto& collision = navigation.collision;
    if (!collision) {
      return std::unexpected(std::format("{} has no collision grid", id));
    }
    if (!environment) {
      return std::unexpected(std::format("{} has no environment", id));
    }
    const RoomFacts facts{.columns = collision->columns,
                          .rows = collision->rows,
                          .area_map_scene = environment->area_map_scene,
                          .placements = placements};
    rooms_.emplace(id, facts);
    return facts;
  }

  const Content::DataStore* store_;
  std::optional<Content::RoomRecordsReader> records_;
  std::map<std::string, RoomFacts, std::less<>> rooms_;
};

bool InRoom(std::int32_t coordinate, std::uint32_t tiles) {
  return coordinate >= 0 &&
         std::int64_t{coordinate} < std::int64_t{tiles} * kTileUnits;
}

Result ValidateLocation(const Location& location, const RoomFacts& room) {
  if (std::int32_t{location.scene} != room.area_map_scene) {
    return std::unexpected(
        "location.scene does not match the room's area map scene");
  }
  const auto& position = location.position;
  // Dynamic support, lifts and airborne placements need not equal static
  // ground height. Preserve Y exactly; only enforce the native SVECTOR domain.
  if (!std::ranges::all_of(position,
                           [](std::int32_t coordinate) {
                             return std::in_range<std::int16_t>(coordinate);
                           }) ||
      !InRoom(position[0], room.columns) || !InRoom(position[2], room.rows)) {
    return std::unexpected(
        "location.position is outside the room/native domain");
  }
  const auto valid_tile = [&](const TileAddress& tile) {
    return tile.layer <= 1 && tile.x < room.columns && tile.z < room.rows;
  };
  if (location.floor_layer > 1 || !valid_tile(location.previous_tile) ||
      !valid_tile(location.saved_placement.tile)) {
    return std::unexpected(
        "static-layer placement history is outside the room");
  }
  return {};
}

Result ValidateOrbitCamera(const Snapshot& state) {
  const auto& camera = state.camera;
  if (camera.view_angles[1] < 0 || camera.view_angles[1] > kLastAngle) {
    return std::unexpected(
        std::format("invalid camera.view_angles[1]={}", camera.view_angles[1]));
  }
  const int zoom_mode =
      state.ashley.camera_distance == kNearCameraDistance ? 1 : kFarZoomMode;
  if (camera.pitch < -kLastAngle || camera.pitch > kLastAngle ||
      VS::Core::Math::Cosine(camera.pitch) == 0 ||
      camera.distance != state.ashley.camera_distance ||
      camera.zoom_mode != zoom_mode || camera.rotation_step < 0 ||
      camera.rotation_step > kMaximumOrbitStep ||
      camera.zoom_velocity < -kMaximumZoomVelocity ||
      camera.zoom_velocity > kMaximumZoomVelocity ||
      camera.tracking_speed < 0 ||
      camera.tracking_speed > kMaximumTrackingSpeed ||
      camera.view_angles[0] < -kQuarterTurn ||
      camera.view_angles[0] > kQuarterTurn || camera.view_angles[2] != 0) {
    return std::unexpected("unsupported or unfinished orbit camera state");
  }
  for (const auto value : camera.look_at) {
    if (value < -kCameraCoordinateLimit || value > kCameraCoordinateLimit) {
      return std::unexpected("camera look-at exceeds native arithmetic bounds");
    }
  }
  return {};
}

VECTOR OrbitPosition(const Snapshot& state) {
  // _computeSphericalOffset, 146C.c:8092. This helper and its scalar GTE math
  // (Core::Math NormalizeVector, Sine, Cosine) use only their arguments, not
  // registers. ValidateOrbitCamera first excludes a zero cosine and unsafe
  // arithmetic.
  VECTOR look_at{state.camera.look_at[0], state.camera.look_at[1],
                 state.camera.look_at[2], 0};
  const VS::Field::OrbitAngles values{.yaw = state.location.camera_yaw,
                                      .pitch = state.camera.pitch,
                                      .distance = state.camera.distance,
                                      .mode = state.camera.mode};
  VECTOR position{};
  VS::Field::LiveComputeSphericalCameraPosition(&position, &look_at, &values);
  return position;
}

void CaptureCamera(Snapshot& state) {
  const auto& source = VS::Field::sphericalCamera;
  auto& target = state.camera;
  target.pitch = source.values.pitch;
  target.distance = source.values.distance;
  target.mode = source.values.mode;
  // Orbit input (146C.c:2641) retains the step and zoom velocity even after
  // settling; the next user input consumes them. Look-at also retains history
  // through the dead-zone tracker (146C.c:2597), so do not recenter it on load.
  target.rotation_step = source.motion.turn_speed;
  target.zoom_mode = source.motion.zoom_mode;
  target.zoom_velocity = source.zoom_velocity;
  target.tracking_speed = source.tracking_speed;
  const auto& camera = VS::Render::FrameScratchpad().camera;
  target.look_at = {camera.look_at.vx, camera.look_at.vy, camera.look_at.vz};
  // Room entry copies the unwrapped orbit target into the view until its
  // first sync. An independently computed view must keep its own angle.
  const auto view_yaw = camera.angles.vy == source.values.yaw
                            ? state.location.camera_yaw
                            : camera.angles.vy;
  target.view_angles = {camera.angles.vx, view_yaw, camera.angles.vz};
}

void RestoreCamera(const Snapshot& state) {
  auto& target = VS::Field::sphericalCamera;
  const auto& camera = state.camera;
  target.values = {state.location.camera_yaw, camera.pitch, camera.distance,
                   camera.mode};
  target.motion.turn = 0;
  target.motion.target_yaw = state.ashley.camera_pitch;
  target.motion.turn_speed = camera.rotation_step;
  target.motion.zoom_mode = camera.zoom_mode;
  target.preferred_distance = state.ashley.camera_distance;
  target.zoom_velocity = camera.zoom_velocity;
  target.tracking_speed = camera.tracking_speed;
  VS::Render::FrameScratchpad().camera.look_at =
      VECTOR{camera.look_at[0], camera.look_at[1], camera.look_at[2], 0};
  VS::Render::FrameScratchpad().camera.position = OrbitPosition(state);
  VS::Render::FrameScratchpad().camera.angles.vx = camera.view_angles[0];
  VS::Render::FrameScratchpad().camera.angles.vy = camera.view_angles[1];
  VS::Render::FrameScratchpad().camera.angles.vz = camera.view_angles[2];
}

Result ValidateModels(const Snapshot& state, const Content::DataStore& store) {
  const auto* catalog = store.Items();
  if (!catalog) return std::unexpected("equipment item catalog is unavailable");
  Content::EnemyCatalogResourceScope resources(store);
  const auto check = [&](const auto& part) -> Result {
    const auto ref = catalog->Find(part.definition);
    if (!ref) {
      return std::unexpected("unknown equipment item: " + part.definition);
    }
    if (!catalog->Get(*ref)->model.empty()) {
      const auto appearance = catalog->Appearance(*ref, part.material);
      if (!appearance) return std::unexpected(appearance.error());
      return resources.ValidateAppearance(appearance->model,
                                          appearance->palette);
    }
    const auto* manifest = store.Conversions();
    const auto* material = catalog->Material(part.material);
    if (!manifest || !material) {
      return std::unexpected("missing equipment model manifest or material: " +
                             part.definition);
    }
    const auto model = Content::ImportedWeaponModelId(*manifest, part.model);
    if (!model) return std::unexpected(part.definition + ": " + model.error());
    if (auto valid = resources.ValidateAppearance(*model, material->appearance);
        !valid) {
      return std::unexpected("required equipment model is unavailable: " +
                             *model + ": " + valid.error());
    }
    return {};
  };
  for (const auto* items : {&state.inventory, &state.storage}) {
    for (const auto& blade : items->blades) {
      if (auto valid = check(blade.item); !valid) {
        return valid;
      }
    }
    for (const auto& shield : items->shields) {
      if (auto valid = check(shield.item.base); !valid) {
        return valid;
      }
    }
  }
  return {};
}

Result ValidateRuntimeValues(const Snapshot& state) {
  const auto& location = state.location;
  if (location.zone == 0 || location.zone > kLastLocation) {
    return std::unexpected(
        std::format("invalid location.zone={}", location.zone));
  }
  if (location.room > kLastLocation) {
    return std::unexpected(
        std::format("invalid location.room={}", location.room));
  }
  if (location.scene > kLastScene) {
    return std::unexpected(
        std::format("invalid location.scene={}", location.scene));
  }
  if (location.facing < 0 || location.facing > kLastAngle) {
    return std::unexpected(
        std::format("invalid location.facing={}", location.facing));
  }
  if (location.camera_yaw < 0 || location.camera_yaw > kLastAngle) {
    return std::unexpected(
        std::format("invalid location.camera_yaw={}", location.camera_yaw));
  }
  if (state.room_cache_slot >= state.room_cache.size()) {
    return std::unexpected(
        std::format("invalid room_cache_slot={}", state.room_cache_slot));
  }
  if (state.play_ticks > kMaximumTicks) {
    return std::unexpected(
        std::format("invalid play_ticks={}", state.play_ticks));
  }
  if (state.random.shuffle_index >= state.random.shuffle.size() ||
      std::ranges::any_of(state.random.shuffle, [](auto value) {
        return value < 0 || value > std::numeric_limits<std::int16_t>::max();
      })) {
    return std::unexpected("invalid random shuffle state");
  }
  const auto& timer = state.scene_timer;
  if (timer.time.frames < 0 || timer.time.frames >= kClockRadix ||
      timer.time.seconds < 0 || timer.time.seconds >= kClockRadix ||
      timer.time.minutes < 0 || timer.time.minutes >= kClockRadix ||
      timer.time.hours < 0) {
    return std::unexpected("invalid scene timer");
  }
  const auto& stats = state.ashley;
  if (stats.camera_distance != kNearCameraDistance &&
      stats.camera_distance != kFarCameraDistance) {
    return std::unexpected(
        "saved camera distance is not a field camera preset");
  }
  if (stats.max_hp <= 0 || stats.current_hp <= 0 ||
      stats.current_hp > stats.max_hp || stats.max_mp < 0 ||
      stats.current_mp < 0 || stats.current_mp > stats.max_mp) {
    return std::unexpected("invalid Ashley HP/MP");
  }
  for (const auto& limb : stats.limbs) {
    if (limb.hp > limb.max_hp ||
        limb.max_hp >
            static_cast<unsigned>(std::numeric_limits<std::int16_t>::max())) {
      return std::unexpected("invalid Ashley limb HP");
    }
  }
  return {};
}

void CopyCachesToSnapshot(Snapshot& target) {
  target.room_cache_slot =
      static_cast<std::uint32_t>(VS::State::currentRoomStateSlot);
  for (std::size_t index = 0; index < target.room_cache.size(); ++index) {
    const auto& source = VS::State::recentRoomEnemyStates[index];
    auto& cache = target.room_cache[index];
    cache.recency = source.recency;
    cache.zone = source.zone_id;
    cache.map = source.map_id;
    cache.next_slot = source.next_slot;
    cache.actors = source.actor_states;
  }
}

void ApplyCaches(const Snapshot& source) {
  VS::State::currentRoomStateSlot = static_cast<int>(source.room_cache_slot);
  for (std::size_t index = 0; index < source.room_cache.size(); ++index) {
    const auto& cache = source.room_cache[index];
    auto& target = VS::State::recentRoomEnemyStates[index];
    target.recency = cache.recency;
    target.zone_id = cache.zone;
    target.map_id = cache.map;
    target.next_slot = cache.next_slot;
    target.actor_states = cache.actors;
  }
}

void CapturePersistent(Snapshot& state) {
  for (std::size_t index = 0; index < state.script_flags.size(); ++index) {
    state.script_flags[index] = static_cast<unsigned char>(
        VS::State::LiveScriptFlag(static_cast<std::int16_t>(index)));
  }
  state.learned_actions.assign(VS::State::unlockedActionIds.begin(),
                               VS::State::unlockedActionIds.end());
  state.settings = VS::Input::LiveSettings();
  state.visits = VS::State::roomVisitProgress;
  state.score = VS::State::scoreData;
  state.arts = VS::State::artsStatus;
  CopyCachesToSnapshot(state);
}

std::expected<VS::Items::InventoryModel::Catalog, std::string> ItemCatalog() {
  const auto* store = Content::DataStore::Get();
  auto catalog = store == nullptr ? nullptr : store->ItemsShared();
  if (catalog == nullptr) {
    return std::unexpected("the item catalog is unavailable");
  }
  return catalog;
}

void ApplyPersistent(const Snapshot& state) {
  for (std::size_t index = 0; index < state.script_flags.size(); ++index) {
    VS::State::SetLiveScriptFlag(static_cast<std::int16_t>(index),
                                 static_cast<char>(state.script_flags[index]));
  }
  VS::Battle::ApplyLearnedActionUnlocks(
      {state.learned_actions.begin(), state.learned_actions.end()});
  VS::Input::LiveSettings() = state.settings;
  VS::State::roomVisitProgress = state.visits;
  VS::State::scoreData = state.score;
  VS::State::artsStatus = state.arts;
  ApplyCaches(state);
}

template <class Item>
std::optional<VS::Items::ItemHandle> EquippedHandle(
    const VS::Items::InventoryModel& inventory, VS::Items::InventoryTable table,
    const std::vector<VS::Items::Slotted<Item>>& items) {
  const auto found = std::ranges::find_if(
      items, [](const auto& entry) { return entry.item.equipped; });
  return found == items.end() ? std::nullopt
                              : inventory.HandleAt(table, found->slot);
}

std::optional<VS::Items::ItemHandle> WornHandle(
    const VS::Items::InventoryModel& inventory, std::size_t limb) {
  const auto& armor = inventory.State().armor;
  const auto found = std::ranges::find_if(armor, [limb](const auto& entry) {
    return entry.item.worn_limb == limb;
  });
  return found == armor.end()
             ? std::nullopt
             : inventory.HandleAt(VS::Items::InventoryTable::kArmor,
                                  found->slot);
}

bool SamePartIdentity(const VS::Items::EquipmentPart& actual,
                      const VS::Items::EquipmentPart& expected) {
  return actual.inventory_item == expected.inventory_item &&
         actual.definition == expected.definition &&
         actual.kind == expected.kind && actual.id == expected.id;
}

Result ValidateHandEquipment(const VS::Items::InventoryModel& inventory,
                             const VS::Battle::ActorStats& stats) {
  VS::Items::WeaponLoadout weapon;
  auto valid = VS::Items::LoadInventoryWeaponStats(
      weapon,
      EquippedHandle(inventory, VS::Items::InventoryTable::kWeapon,
                     inventory.State().weapons),
      inventory);
  if (!valid) return valid;
  if (stats.weapon.inventory_item != weapon.inventory_item ||
      !SamePartIdentity(stats.weapon.blade, weapon.blade) ||
      !SamePartIdentity(stats.weapon.grip, weapon.grip) ||
      !std::ranges::equal(stats.weapon.gems, weapon.gems, SamePartIdentity)) {
    return std::unexpected(
        "live weapon handles or part identities disagree with inventory");
  }
  VS::Items::ShieldLoadout shield;
  valid = VS::Items::LoadInventoryShieldStats(
      shield,
      EquippedHandle(inventory, VS::Items::InventoryTable::kShield,
                     inventory.State().shields),
      inventory);
  if (!valid) return valid;
  if (stats.shield.inventory_item != shield.inventory_item ||
      !SamePartIdentity(stats.shield.base, shield.base) ||
      !std::ranges::equal(stats.shield.gems, shield.gems, SamePartIdentity)) {
    return std::unexpected(
        "live shield handles or part identities disagree with inventory");
  }
  return {};
}

Result ValidateEquipped(const VS::Items::InventoryModel& inventory,
                        const VS::Battle::ActorStats& stats) {
  auto valid = ValidateHandEquipment(inventory, stats);
  if (!valid) return valid;
  for (std::size_t limb = 0; limb < stats.limbs.size(); ++limb) {
    VS::Items::ArmorLoadout expected;
    valid = VS::Items::LoadInventoryArmorStats(
        expected, WornHandle(inventory, limb + 1), inventory);
    if (!valid) return valid;
    const auto& actual = stats.limbs[limb].armor;
    if (actual.inventory_item != expected.inventory_item ||
        !SamePartIdentity(actual.armor, expected.armor)) {
      return std::unexpected(
          "live armor handles or part identity disagree with inventory");
    }
  }
  VS::Items::AccessorySpawnLoadout expected;
  valid = VS::Items::LoadInventoryAccessoryStats(
      expected, WornHandle(inventory, kAccessoryLimb), inventory);
  if (!valid) return valid;
  if (stats.accessory.inventory_item != expected.inventory_item ||
      !SamePartIdentity(stats.accessory.accessory, expected.accessory)) {
    return std::unexpected(
        "live accessory handles or part identity disagree with inventory");
  }
  return {};
}

void RebindHandle(std::optional<VS::Items::ItemHandle>& handle,
                  const VS::Items::InventoryModel& inventory) {
  if (handle) handle = inventory.HandleAt(handle->table, handle->slot);
}

Result OverlayHandEquipment(VS::Items::InventoryModel& inventory,
                            const VS::Battle::ActorStats& stats) {
  auto weapon = stats.weapon;
  RebindHandle(weapon.inventory_item, inventory);
  if (weapon.inventory_item) {
    RebindHandle(weapon.blade.inventory_item, inventory);
    RebindHandle(weapon.grip.inventory_item, inventory);
    for (auto& gem : weapon.gems) RebindHandle(gem.inventory_item, inventory);
    const auto stored = VS::Items::StoreInventoryWeaponStats(
        *weapon.inventory_item, weapon, inventory);
    if (!stored) return stored;
  }
  auto shield = stats.shield;
  RebindHandle(shield.inventory_item, inventory);
  if (shield.inventory_item) {
    RebindHandle(shield.base.inventory_item, inventory);
    for (auto& gem : shield.gems) RebindHandle(gem.inventory_item, inventory);
    const auto stored = VS::Items::StoreInventoryShieldStats(
        *shield.inventory_item, shield, inventory);
    if (!stored) return stored;
  }
  return {};
}

Result OverlayEquipped(VS::Items::InventoryModel& inventory,
                       const VS::Battle::ActorStats& stats) {
  const auto hands = OverlayHandEquipment(inventory, stats);
  if (!hands) return hands;
  for (const auto& limb : stats.limbs) {
    auto armor = limb.armor;
    RebindHandle(armor.inventory_item, inventory);
    if (!armor.inventory_item) continue;
    RebindHandle(armor.armor.inventory_item, inventory);
    const auto stored = VS::Items::StoreInventoryArmorStats(
        *armor.inventory_item, armor, inventory);
    if (!stored) return stored;
  }
  auto accessory = stats.accessory;
  RebindHandle(accessory.inventory_item, inventory);
  if (accessory.inventory_item) {
    RebindHandle(accessory.accessory.inventory_item, inventory);
    return VS::Items::StoreInventoryAccessoryStats(*accessory.inventory_item,
                                                   accessory, inventory);
  }
  return {};
}

std::expected<VS::Items::InventoryState, std::string> CarriedState(
    const VS::Battle::ActorStats& stats) {
  const auto& owner = VS::Items::LiveInventoryOwner();
  if (!owner || owner->Policy() != VS::Items::kCarriedPolicy) {
    return std::unexpected("the live carried inventory is not initialized");
  }
  // A copy has a new owner. Check every original handle first, otherwise
  // rebinding by slot would turn a stale or foreign reference into a valid one.
  const auto valid = ValidateEquipped(*owner, stats);
  if (!valid) return std::unexpected(valid.error());
  auto inventory = *owner;
  const auto stored = OverlayEquipped(inventory, stats);
  if (!stored) return std::unexpected(stored.error());
  return inventory.State();
}

void CaptureAshley(Snapshot& state, const VS::Battle::Actor& character,
                   const VS::Battle::ActorStats& source) {
  auto& target = state.ashley;
  target.is_pending = 1;
  // Ashley's stats keep the original 999 caps, so the snapshot's original
  // halfwords hold them exactly.
  target.current_hp = VS::Battle::ClampHalfword(source.current_hp);
  target.max_hp = VS::Battle::ClampHalfword(source.max_hp);
  target.current_mp = VS::Battle::ClampHalfword(source.current_mp);
  target.max_mp = VS::Battle::ClampHalfword(source.max_mp);
  target.strength = VS::Battle::ClampHalfword(source.strength);
  target.total_strength = VS::Battle::ClampHalfword(source.total_strength);
  target.intelligence = VS::Battle::ClampHalfword(source.intelligence);
  target.total_intelligence =
      VS::Battle::ClampHalfword(source.total_intelligence);
  target.agility = VS::Battle::ClampHalfword(source.agility);
  target.total_agility = VS::Battle::ClampHalfword(source.total_agility);
  target.risk = std::bit_cast<std::int16_t>(source.risk);
  target.action_recovery_timer = source.action_recovery_timer;
  target.statuses = source.statuses;
  for (std::size_t index = 0; index < std::size(source.status_timers);
       ++index) {
    target.status_timers[index] = source.status_timers[index];
  }
  for (std::size_t index = 0; index < std::size(source.limbs); ++index) {
    const auto& limb = source.limbs[index];
    auto& saved = target.limbs[index];
    saved.hp = static_cast<std::uint16_t>(VS::Battle::ClampHalfword(limb.hp));
    saved.max_hp =
        static_cast<std::uint16_t>(VS::Battle::ClampHalfword(limb.max_hp));
    for (std::size_t type = 0; type < std::size(limb.types); ++type) {
      saved.types[type] = static_cast<std::uint16_t>(limb.types[type]);
    }
    for (std::size_t affinity = 0; affinity < std::size(limb.affinities);
         ++affinity) {
      saved.affinities[affinity] =
          static_cast<std::uint16_t>(limb.affinities[affinity]);
    }
  }
  target.weapon_drawn = character.weapon_drawn;
  target.camera_pitch = VS::Field::sphericalCamera.motion.target_yaw;
  target.camera_distance = VS::Field::sphericalCamera.preferred_distance;
}

void RestoreAshleyValues(const VS::State::AshleyStatsSnapshot& source,
                         VS::Battle::Actor& character,
                         VS::Battle::ActorStats& target) {
  // func_800F9AD8, INITBTL/18.c:310. Spawn has already built equipment and
  // status effects. Reassert saved scalars after room-entry status cleanup.
  target.current_hp = source.current_hp;
  target.max_hp = source.max_hp;
  target.current_mp = source.current_mp;
  target.max_mp = source.max_mp;
  target.strength = source.strength;
  target.total_strength = source.total_strength;
  target.intelligence = source.intelligence;
  target.total_intelligence = source.total_intelligence;
  target.agility = source.agility;
  target.total_agility = source.total_agility;
  target.risk = static_cast<std::uint16_t>(source.risk);
  target.action_recovery_timer = source.action_recovery_timer;
  target.statuses = source.statuses;
  for (std::size_t index = 0; index < std::size(source.status_timers);
       ++index) {
    target.status_timers[index] = source.status_timers[index];
  }
  for (std::size_t index = 0; index < std::size(source.limbs); ++index) {
    auto& limb = target.limbs[index];
    const auto& saved = source.limbs[index];
    limb.hp = static_cast<std::int16_t>(saved.hp);
    limb.max_hp = static_cast<std::int16_t>(saved.max_hp);
    for (std::size_t type = 0; type < std::size(saved.types); ++type) {
      limb.types[type] = std::bit_cast<std::int16_t>(saved.types[type]);
    }
    for (std::size_t affinity = 0; affinity < std::size(saved.affinities);
         ++affinity) {
      limb.affinities[affinity] =
          std::bit_cast<std::int16_t>(saved.affinities[affinity]);
    }
  }
  character.weapon_drawn = source.weapon_drawn;
}

Result CaptureActors(Snapshot& state) {
  if (state.room_cache_slot >= state.room_cache.size()) {
    return std::unexpected("live room-cache slot is invalid");
  }
  auto& cache = state.room_cache[state.room_cache_slot];
  if (cache.next_slot >= cache.actors.size() ||
      cache.zone != state.location.zone || cache.map != state.location.room ||
      cache.recency == 0) {
    return std::unexpected(
        "live room cache does not identify the current room");
  }
  // func_80069FC4, 146C.c:840. Use the original pure placement and AI
  // projections, but acquire records ONLY in the owned staging cache.
  for (int slot = 0; std::cmp_less(slot, VS::Battle::Ai::kFrameActorSlots);
       ++slot) {
    if (VS::Battle::actors[slot] == nullptr) continue;
    const auto identity = VS::Actors::LiveActorIdentityAt(slot);
    const auto* actor = VS::Actors::ResolveLiveActorInstance(identity);
    if (actor == nullptr) {
      return std::unexpected("live room actor has no registered identity");
    }
    if (actor->room_spawn_index == kNoRoomSpawn) continue;
    const auto components = VS::Actors::LiveActorComponents(identity);
    if (!components.has_value() || components->stats == nullptr ||
        components->body == nullptr ||
        actor->room_spawn_index == kLastLocation) {
      return std::unexpected("live room actor is not ready");
    }
    const auto& stats = *components->stats;
    const auto pose = VS::Actors::ReadLiveActorPersistencePose(
        identity, stats.movement_class);
    if (!pose.has_value()) {
      return std::unexpected("live room actor has no owned placement");
    }
    const auto spawn = static_cast<unsigned>(actor->room_spawn_index) + 1;
    auto found = std::ranges::find(cache.actors, spawn,
                                   &VS::Actors::RoomActorRecord::spawn_slot);
    if (found == cache.actors.end()) {
      found = cache.actors.begin() + cache.next_slot;
      cache.next_slot = (cache.next_slot + 1) % cache.actors.size();
    }
    found->spawn_slot = static_cast<unsigned char>(spawn);
    found->hidden = 0;
    found->ai_flags = VS::Battle::Ai::PackLiveActorInstanceAiFlags(identity);
    // The action animation test of StateFlag::kActionAnimating
    // (ActorFlags.cpp), read directly so the snapshot does not compose the
    // weapon and model state.
    const auto animation = components->body->instance.action_animation_state;
    found->current_hp = animation != 0 && animation < kActiveAnimationEnd
                            ? 1
                            : stats.current_hp;
    found->max_hp = stats.max_hp;
    found->current_mp = stats.current_mp;
    found->max_mp = stats.max_mp;
    found->strength = stats.total_strength;
    found->intelligence = stats.total_intelligence;
    found->agility = stats.total_agility;
    found->limb_hp.resize(stats.limbs.size());
    for (std::size_t limb = 0; limb < std::size(stats.limbs); ++limb) {
      found->limb_hp[limb] = stats.limbs[limb].hp;
    }
    found->statuses = stats.statuses;
    found->tile_x = pose->tile.x;
    found->surface = pose->tile.layer;
    found->tile_z = pose->tile.z;
    found->facing = pose->tile.spare;
  }
  return {};
}

void ApplyClock(std::uint64_t ticks) {
  VS::State::playTime.frames = static_cast<std::int8_t>(ticks % kClockRadix);
  ticks /= kClockRadix;
  VS::State::playTime.seconds = static_cast<std::int8_t>(ticks % kClockRadix);
  ticks /= kClockRadix;
  VS::State::playTime.minutes = static_cast<std::int8_t>(ticks % kClockRadix);
  VS::State::playTime.hours = static_cast<std::int8_t>(ticks / kClockRadix);
}

Result ValidateCaptureBoundary(const VS::Actors::ActorRecord& actor) {
  const auto& model = actor.instance;
  if (std::bit_cast<std::uint16_t>(model.facing) == VS::Actors::kKeepFacing) {
    return std::unexpected(std::format("unset live facing={}", model.facing));
  }
  // func_8006C39C (146C.c:1893) freezes ordinary walk/turn intent in menus.
  // Resume rebuilds an idle actor at this position, not that transient intent.
  const bool menu_paused =
      VS::Field::isInteractionPaused != 0 &&
      (VS::Field::controlMode == 5 || VS::Field::controlMode == 6);
  // A landing applies its last vertical step at once and leaves it in
  // root_motion.y. Without a tween, transition, jump or fall (all refused
  // below) it moves nothing, so a paused menu drops it with the walk intent.
  const bool residual_motion =
      model.turn_frames != 0 || model.root_motion.vx != 0 ||
      model.root_motion.vy != 0 || model.root_motion.vz != 0 ||
      actor.momentum_distance != 0;
  // supportLayer/placementLayer are platform bindings, not collision floor1.
  // VS::Actors::PlaceActorInRoom (3A1A0.c:274) uses ids>=2 for moving
  // supports.
  if (model.current_tile_layer > 1 || model.support_layer != 0 ||
      model.placement_layer != 0 || model.is_attached ||
      model.movement_pending || model.movement_mode != 0 ||
      model.locomotion_state != 0 || model.motion_locked || model.is_jumping ||
      model.jump_countdown != 0 || (!menu_paused && residual_motion) ||
      model.move_frames != 0 || actor.support_gimmick != 0 ||
      actor.route_phase != 0 || actor.destination_mode != 0 ||
      actor.jump_frames != 0 || actor.transition_frames != 0) {
    return std::unexpected(std::format(
        "schema3 requires a static floor and quiescent unattached actor: "
        "tileLayer={} supportLayer={} placementLayer={} attached={} "
        "movementPending={} movementMode={} locomotionState={} "
        "motionLocked={} jumping={} jumpCountdown={} turnFrames={} "
        "animation={} rootMotion={},{},{} supportGimmick={} routePhase={} "
        "destinationMode={} jumpFrames={} momentumDistance={} "
        "transitionFrames={}",
        model.current_tile_layer, model.support_layer, model.placement_layer,
        model.is_attached, model.movement_pending, model.movement_mode,
        model.locomotion_state, model.motion_locked, model.is_jumping,
        model.jump_countdown, model.turn_frames, model.move_frames,
        model.root_motion.vx, model.root_motion.vy, model.root_motion.vz,
        actor.support_gimmick, actor.route_phase, actor.destination_mode,
        actor.jump_frames, actor.momentum_distance, actor.transition_frames));
  }
  if (model.current_tile_x != model.position.vx / kTileUnits ||
      model.current_tile_z != model.position.vz / kTileUnits) {
    return std::unexpected(
        "current tile does not match the static world position");
  }
  if (VS::Field::cameraTransition != nullptr ||
      VS::Field::isFirstPersonViewEnabled ||
      VS::Field::sphericalCamera.motion.turn != 0 ||
      VS::Render::nearClip != kFieldNearClip ||
      VS::Render::projectionDistance != kFieldProjection ||
      VS::Render::FrameScratchpad().camera.far_clip != kQ12Unit) {
    return std::unexpected(
        "schema3 requires a settled orbit camera, not a transition/custom "
        "view");
  }
  return {};
}
}  // namespace

namespace {
std::expected<VS::Items::InventoryModel, std::string> CarriedInventory(
    const VS::Items::InventoryState& carried) {
  const auto catalog = ItemCatalog();
  if (!catalog) return std::unexpected(catalog.error());
  return VS::Items::InventoryModel::FromState(
      *catalog, VS::Items::kCarriedPolicy, carried);
}

Result ValidateItems(const Snapshot& state) {
  const auto carried = CarriedInventory(state.inventory);
  if (!carried) return std::unexpected(carried.error());
  const auto storage = StorageInventory(state.storage);
  if (!storage) return std::unexpected(storage.error());
  return {};
}

Result ValidateContentImpl(const Snapshot& state,
                           const VS::Field::MpdDoorRecord* entry = nullptr,
                           bool clear_game = false) {
  auto valid = ValidateRuntimeValues(state);
  if (!valid) return valid;
  if (!entry) {
    valid = ValidateOrbitCamera(state);
    if (!valid) return valid;
  }
  const auto* store = Content::DataStore::Get();
  if (store == nullptr) {
    return std::unexpected("extracted content is not open");
  }
  valid = ValidateItems(state);
  if (!valid) return valid;
  valid = ValidateModels(state, *store);
  if (!valid) return valid;
  RoomFactsReader rooms(*store);
  const auto room = rooms.Read(state.location.zone, state.location.room);
  if (!room) return std::unexpected(room.error());
  if (entry && (entry->entry_tile_x >= room->columns ||
                entry->entry_tile_z >= room->rows ||
                entry->tile_location.entry_surface > 1)) {
    return std::unexpected(
        "save entry requires an in-bounds static starting-room tile");
  }
  if (!clear_game) {
    if (!entry) {
      valid = ValidateLocation(state.location, *room);
      if (!valid) return valid;
    } else if (room->area_map_scene != state.location.scene) {
      return std::unexpected("card entry scene does not match the saved room");
    }
    const auto& current_cache = state.room_cache[state.room_cache_slot];
    if (current_cache.recency == 0 ||
        current_cache.zone != state.location.zone ||
        current_cache.map != state.location.room) {
      return std::unexpected("current cache does not identify the saved room");
    }
  }
  std::set<std::pair<unsigned, unsigned>> cached_rooms;
  for (const auto& cache : state.room_cache) {
    if (cache.next_slot >= cache.actors.size() ||
        cache.recency > state.room_cache.size()) {
      return std::unexpected("invalid room-cache cursor or recency");
    }
    if (cache.recency == 0) {
      if (std::ranges::any_of(cache.actors, [](const auto& actor) {
            return actor.spawn_slot != 0;
          })) {
        return std::unexpected("inactive room cache contains actor references");
      }
      continue;
    }
    if (!cached_rooms.emplace(cache.zone, cache.map).second) {
      return std::unexpected("duplicate active room-cache identity");
    }
    const auto cached_room = rooms.Read(cache.zone, cache.map);
    if (!cached_room) {
      return std::unexpected("room cache: " + cached_room.error());
    }
    std::set<unsigned> spawns;
    for (const auto& actor : cache.actors) {
      if (actor.spawn_slot == 0) continue;
      if (actor.spawn_slot > cached_room->placements ||
          !spawns.insert(actor.spawn_slot).second ||
          actor.tile_x >= cached_room->columns ||
          actor.tile_z >= cached_room->rows) {
        return std::unexpected(
            "room cache contains an invalid actor reference");
      }
    }
  }
  return {};
}
}  // namespace

std::expected<void, std::string> ValidateContent(const Snapshot& state) {
  return ValidateContentImpl(state);
}

std::expected<VS::Items::InventoryState, std::string> StorageState(
    const VS::Items::InventoryModel& storage) {
  if (storage.Policy() != VS::Items::kStoragePolicy) {
    return std::unexpected("the storage inventory has the wrong policy");
  }
  return storage.State();
}

std::expected<VS::Items::InventoryModel, std::string> StorageInventory(
    const VS::Items::InventoryState& storage) {
  const auto catalog = ItemCatalog();
  if (!catalog) return std::unexpected(catalog.error());
  return VS::Items::InventoryModel::FromState(
      *catalog, VS::Items::kStoragePolicy, storage);
}

std::expected<void, std::string> ValidateContent(const Document& document) {
  if (document.card_entry) {
    const auto& entry = *document.card_entry;
    const auto& location = document.state.location;
    if (document.new_game_entry || entry.destination_zone_id != location.zone ||
        entry.destination_room_id != location.room) {
      return std::unexpected("inconsistent card save destination");
    }
    return ValidateContentImpl(document.state, &entry);
  }
  if (!document.new_game_entry) return ValidateContent(document.state);
  const auto& state = document.state;
  const auto& entry = *document.new_game_entry;
  constexpr auto kPuzzleMode = offsetof(VS::State::StateFlags, puzzle_mode);
  constexpr auto kCampaignFlags = 0x10;
  constexpr auto kMaximumClears = 99;
  // ENDING resets 0x10..0x43f. TITLE sets only puzzleMode after that reset.
  if (state.script_flags[0] == 0 || state.script_flags[0] > kMaximumClears ||
      state.script_flags[1] != 1 || state.script_flags[2] > 1 ||
      state.play_ticks != 0 || state.settings.current_game_save_count != 0 ||
      (state.settings.menu_flags & kClearMenuFlag) != 0 ||
      state.script_flags[kPuzzleMode] !=
          ((~(state.settings.mode_flags >> kPuzzleSettingShift)) & 1) ||
      entry.destination_zone_id != 1 || entry.destination_room_id != 0 ||
      state.location.zone != 1 || state.location.room != 0) {
    return std::unexpected("invalid original clear-game restart state");
  }
  for (std::size_t index = kCampaignFlags; index < state.script_flags.size();
       ++index) {
    if (index != kPuzzleMode && state.script_flags[index] != 0) {
      return std::unexpected("clear game retains per-campaign script flags");
    }
  }
  const auto reset_stack = [](const auto& item) {
    return item.slot < kClearContainerResetStacks;
  };
  if (!state.inventory.misc.empty() || !state.inventory.order.misc.empty() ||
      std::ranges::any_of(state.storage.misc, reset_stack) ||
      std::ranges::any_of(state.visits.room_flags,
                          [](auto value) { return value != 0; }) ||
      std::ranges::any_of(state.visits.area_flags,
                          [](auto value) { return value != 0; })) {
    return std::unexpected("clear game retains reset inventory or map visits");
  }
  return ValidateContentImpl(state, &entry, true);
}

namespace {
Result ValidateClearSaveOffer(const VS::Boot::ClearSaveOffer& offer) {
  if (pending || offer.gameplay_active || !offer.inputs ||
      !offer.inputs->new_game_entry) {
    return std::unexpected("no original ending clear-save inputs are pending");
  }
  const auto& document = *offer.inputs;
  const auto& entry = *document.new_game_entry;
  const int clear_count =
      document.state.script_flags[offsetof(VS::State::StateFlags, clear_count)];
  if (entry.destination_zone_id != 1 || entry.destination_room_id != 0 ||
      clear_count <= 0) {
    return std::unexpected("no original ending clear-save inputs are pending");
  }
  if (clear_count != offer.clear_count) {
    return std::unexpected(
        std::format("the clear count {} is not the committed clear's {}",
                    clear_count, offer.clear_count));
  }
  return ValidateContent(document);
}
}  // namespace

std::expected<VS::Boot::ClearSaveOffer, std::string> PrepareClearSaveOffer(
    int committed_clear_count) {
  Document document;
  document.generation = 1;
  document.new_game_entry = VS::State::savedEntryDoor;
  auto& state = document.state;
  CapturePersistent(state);
  // The battle overlay has gone away: TITLE copies the already captured
  // Ashley/learned-action values, not the current actor or action-table views.
  state.ashley = VS::State::ashleySnapshot.stats;
  // F03601 TITLE _packageGameSaveData, 22C.c:632-700; original MIPS
  // 800698dc/800698e8, 80069c34, 80069c94..80069cc0. Container clearing is
  // exactly 0x100 bytes (64 stacks), NOT the entire 256-stack container.
  state.settings.menu_flags &= static_cast<std::uint16_t>(~kClearMenuFlag);
  state.settings.current_game_save_count = 0;
  state.script_flags[offsetof(VS::State::StateFlags, puzzle_mode)] =
      static_cast<std::uint8_t>(
          (~(state.settings.mode_flags >> kPuzzleSettingShift)) & 1);
  const auto& inventory = VS::Items::LiveInventoryOwner();
  if (!inventory || inventory->Policy() != VS::Items::kCarriedPolicy) {
    return std::unexpected("the live carried inventory is not initialized");
  }
  state.inventory = inventory->State();
  state.inventory.misc.clear();
  state.inventory.order.misc.clear();
  state.location.zone = 1;
  VS::Boot::ClearSaveOffer offer{
      .clear_count = committed_clear_count,
      .gameplay_active = VS::Boot::LiveSessionState().gameplay_active,
      .inputs = std::make_shared<const Document>(std::move(document))};
  const auto valid = ValidateClearSaveOffer(offer);
  if (!valid) return std::unexpected(valid.error());
  return offer;
}

std::expected<Document, std::string> CaptureClearGame(
    const VS::Boot::ClearSaveOffer& offer) {
  if (!offer.inputs) {
    return std::unexpected("no original ending clear-save inputs are pending");
  }
  const auto valid = ValidateClearSaveOffer(offer);
  if (!valid) return std::unexpected(valid.error());
  return *offer.inputs;
}

std::expected<Snapshot, std::string> Capture(
    const VS::Items::InventoryModel& storage) {
  const auto identity = VS::Actors::LiveActorIdentityAt(0);
  const auto components = VS::Actors::LiveActorComponents(identity);
  if (pending || !VS::Boot::LiveSessionState().gameplay_active ||
      VS::Battle::characterState == nullptr ||
      VS::Battle::characterState !=
          VS::Actors::ResolveLiveActorInstance(identity) ||
      !components.has_value() || components->stats == nullptr ||
      components->body == nullptr ||
      VS::Field::CurrentRoomInstance() == nullptr ||
      !VS::Field::CurrentRoomEnvironment() ||
      VS::Field::LiveFileReadPending()) {
    return std::unexpected("gameplay is not ready for a semantic capture");
  }
  if (VS::Field::zoneContext.zone_id <= 0 ||
      VS::Field::zoneContext.zone_id > kLastLocation ||
      VS::Field::zoneContext.room_id < 0 ||
      VS::Field::zoneContext.room_id > kLastLocation ||
      VS::Field::zoneContext.scene_id < 0 ||
      VS::Field::zoneContext.scene_id > kLastScene) {
    return std::unexpected("live scene identity is invalid");
  }
  const auto phase = ValidateCaptureBoundary(*components->body);
  if (!phase) return std::unexpected(phase.error());
  Snapshot state;
  CapturePersistent(state);
  auto stored = StorageState(storage);
  if (!stored) return std::unexpected(stored.error());
  state.storage = std::move(*stored);
  CaptureAshley(state, *VS::Battle::characterState, *components->stats);
  auto carried = CarriedState(*components->stats);
  if (!carried) return std::unexpected(carried.error());
  state.inventory = std::move(*carried);
  const auto& model = components->body->instance;
  state.location.zone =
      static_cast<std::uint16_t>(VS::Field::zoneContext.zone_id);
  state.location.room =
      static_cast<std::uint16_t>(VS::Field::zoneContext.room_id);
  // _zoneContext+0x68 (G00254/D800F18E8), not the detached door alias.
  state.location.scene =
      static_cast<std::uint16_t>(VS::Field::zoneContext.scene_id);
  state.location.position = {model.position.vx, model.position.vy,
                             model.position.vz};
  // Immediate actor turns can be signed and room entry can inherit a target
  // past a full turn. Only the checkpoint's current directions are unsigned.
  const auto& orbit = VS::Field::sphericalCamera;
  state.location.facing = model.facing & kLastAngle;
  state.location.camera_yaw = orbit.values.yaw & kLastAngle;
  if (state.location.facing != model.facing ||
      state.location.camera_yaw != orbit.values.yaw) {
    VS::Core::LogDebug("save", "wrapped facing={} camera_yaw={} target_yaw={}",
                       model.facing, orbit.values.yaw, orbit.motion.target_yaw);
  }
  state.location.floor_layer = model.current_tile_layer;
  state.location.previous_tile = {model.previous_tile_x, model.previous_tile_z,
                                  model.previous_tile_layer};
  state.location.previous_facing = model.previous_facing;
  const auto saved =
      std::bit_cast<VS::Actors::TileTarget>(components->body->saved_placement);
  state.location.saved_placement = {
      {static_cast<std::uint8_t>(saved.tile_x),
       static_cast<std::uint8_t>(saved.tile_z),
       static_cast<std::uint8_t>(saved.tile_layer)},
      static_cast<std::uint8_t>(saved.facing)};
  CaptureCamera(state);
  auto valid = ValidateOrbitCamera(state);
  if (!valid) return std::unexpected(valid.error());
  const auto orbit_position = OrbitPosition(state);
  const auto& actual = VS::Render::FrameScratchpad().camera.position;
  if (actual.vx != orbit_position.vx || actual.vy != orbit_position.vy ||
      actual.vz != orbit_position.vz) {
    return std::unexpected("current camera position is not the captured orbit");
  }
  const auto& time = VS::State::playTime;
  if (time.hours < 0 || time.hours > kMaximumHours || time.minutes < 0 ||
      time.minutes >= kClockRadix || time.seconds < 0 ||
      time.seconds >= kClockRadix || time.frames < 0 ||
      time.frames >= kClockRadix) {
    return std::unexpected("live play clock is invalid");
  }
  state.play_ticks =
      ((static_cast<std::uint64_t>(time.hours) * kClockRadix + time.minutes) *
           kClockRadix +
       time.seconds) *
          kClockRadix +
      time.frames;
  state.scene_timer = VS::State::sceneTimer;
  state.random.bios_state = VS::Core::BiosRand().State();
  state.random.interface_state = VS::Core::interfaceRandomState;
  std::copy_n(VS::Core::randomShuffleTable, state.random.shuffle.size(),
              state.random.shuffle.begin());
  state.random.shuffle_index =
      static_cast<std::uint32_t>(VS::Core::randomShuffleIndex);
  state.random.movement_state =
      std::bit_cast<std::uint32_t>(VS::Battle::Ai::savedMovementRandomState);
  valid = CaptureActors(state);
  if (!valid) return std::unexpected(valid.error());
  valid = ValidateContent(state);
  if (!valid) return std::unexpected(valid.error());
  return state;
}

std::expected<void, std::string> PrepareResume(const Document& document) {
  if (pending) return std::unexpected("a resume is already pending");
  const auto valid = ValidateContent(document);
  if (!valid) return valid;
  const auto audio = ValidateAudioConsumer();
  if (!audio) return audio;
  PendingResume staged;
  staged.state = document.state;
  auto inventory = CarriedInventory(document.state.inventory);
  if (!inventory) return std::unexpected(inventory.error());
  const auto& entry =
      document.card_entry ? document.card_entry : document.new_game_entry;
  staged.door_spawn = entry.has_value();
  if (staged.door_spawn) {
    const auto* store = Content::DataStore::Get();
    if (store == nullptr) {
      return std::unexpected("extracted content is not open");
    }
    const auto room = RoomFactsReader(*store).Read(staged.state.location.zone,
                                                   staged.state.location.room);
    if (!room) return std::unexpected(room.error());
    if (room->area_map_scene < 0 || room->area_map_scene > kLastScene) {
      return std::unexpected(
          std::format("the starting room's area map scene {} is outside 0-{}",
                      room->area_map_scene, kLastScene));
    }
    staged.state.location.scene =
        static_cast<std::uint16_t>(room->area_map_scene);
  }
  CapturePersistent(staged.previous.state);
  staged.previous.invoked_misc_slot = VS::Items::LiveInvokedMiscSlot();
  staged.previous.ashley = VS::State::ashleySnapshot;
  staged.previous.entry = VS::State::savedEntryDoor;
  staged.previous.mix_behavior = VS::Audio::Driver::controlLatches.mix_behavior;
  staged.previous.play_time = VS::State::playTime;
  // All fallible work, including owning the staging copy, precedes mutation.
  pending.emplace(std::move(staged));
  pending->previous.inventory =
      std::exchange(VS::Items::LiveInventoryOwner(), std::nullopt);
  VS::Items::ReplaceLiveInventory(std::move(*inventory));
  ApplyPersistent(pending->state);
  VS::State::ashleySnapshot.stats = pending->state.ashley;
  VS::State::ashleySnapshot.stats.is_pending = 1;
  if (entry) {
    VS::State::savedEntryDoor = *entry;
    ApplyClock(pending->state.play_ticks);
    SyncSoundOutput(SavedSoundOutput(pending->state.settings));
    return {};
  }
  VS::State::savedEntryDoor = {};
  VS::State::savedEntryDoor.destination_zone_id =
      static_cast<unsigned char>(pending->state.location.zone);
  VS::State::savedEntryDoor.destination_room_id =
      static_cast<unsigned char>(pending->state.location.room);
  VS::State::savedEntryDoor.required_flag_id = pending->state.location.scene;
  VS::State::savedEntryDoor.tile_location.entry_surface =
      pending->state.location.floor_layer;
  VS::State::savedEntryDoor.entry_tile_x =
      static_cast<unsigned>(pending->state.location.position[0] / kTileUnits);
  VS::State::savedEntryDoor.entry_tile_z =
      static_cast<unsigned>(pending->state.location.position[2] / kTileUnits);
  VS::State::savedEntryDoor.entry_facing =
      static_cast<unsigned>(pending->state.location.facing / kQuarterTurn);
  SyncSoundOutput(SavedSoundOutput(pending->state.settings));
  return {};
}

bool ResumePending() { return pending.has_value(); }

void CancelResume() {
  if (!pending) return;
  auto& previous = pending->previous;
  ApplyPersistent(previous.state);
  VS::Items::LiveInventoryOwner() = std::move(previous.inventory);
  VS::Items::LiveInvokedMiscSlot() = previous.invoked_misc_slot;
  VS::State::ashleySnapshot = previous.ashley;
  VS::State::savedEntryDoor = previous.entry;
  if (AudioConsumerReady()) {
    SyncSoundOutput((previous.mix_behavior & kMonoOutput) != 0
                        ? VS::Input::SoundOutput::kMono
                        : VS::Input::SoundOutput::kStereo);
  } else {
    VS::Core::LogWarn(
        "save",
        "CancelResume: audio consumer unavailable; restoring output latch");
  }
  VS::Audio::Driver::controlLatches.mix_behavior = previous.mix_behavior;
  if (pending->door_spawn) VS::State::playTime = previous.play_time;
  pending.reset();
}

std::expected<void, std::string> FinishResume() {
  if (!pending) return std::unexpected("no resume is pending");
  const auto audio = ValidateAudioConsumer();
  if (!audio) return audio;
  const auto& state = pending->state;
  const auto identity = VS::Actors::LiveActorIdentityAt(0);
  const auto components = VS::Actors::LiveActorComponents(identity);
  const auto& environment = VS::Field::CurrentRoomEnvironment();
  if (!VS::Boot::LiveSessionState().gameplay_active ||
      VS::Battle::characterState == nullptr ||
      VS::Battle::characterState !=
          VS::Actors::ResolveLiveActorInstance(identity) ||
      !components.has_value() || components->stats == nullptr ||
      components->body == nullptr ||
      VS::Field::CurrentRoomInstance() == nullptr || !environment ||
      VS::Field::zoneContext.zone_id != state.location.zone ||
      VS::Field::zoneContext.room_id != state.location.room ||
      VS::Field::zoneContext.scene_id != state.location.scene ||
      environment->area_map_scene != state.location.scene ||
      VS::Field::LiveFileReadPending() ||
      VS::State::ashleySnapshot.stats.is_pending != 0) {
    return std::unexpected("the staged resume room/Ashley spawn is not ready");
  }
  const auto& inventory = VS::Items::LiveInventoryOwner();
  if (!inventory || inventory->Policy() != VS::Items::kCarriedPolicy) {
    return std::unexpected("the resumed carried inventory is not initialized");
  }
  const auto equipped = ValidateEquipped(*inventory, *components->stats);
  if (!equipped) return equipped;
  if (pending->door_spawn) {
    // Card and clear saves let the destination room initialize its camera
    // and RNG. Neither has a native field checkpoint to replay.
    pending.reset();
    return {};
  }
  auto& actor = *components->body;
  auto& model = actor.instance;
  RestoreAshleyValues(state.ashley, *VS::Battle::characterState,
                      *components->stats);
  model.position.vx = static_cast<std::int16_t>(state.location.position[0]);
  model.position.vy = static_cast<std::int16_t>(state.location.position[1]);
  model.position.vz = static_cast<std::int16_t>(state.location.position[2]);
  model.facing = static_cast<std::int16_t>(state.location.facing);
  model.previous_facing = state.location.previous_facing;
  model.current_tile_x =
      static_cast<unsigned char>(state.location.position[0] / kTileUnits);
  model.current_tile_z =
      static_cast<unsigned char>(state.location.position[2] / kTileUnits);
  model.current_tile_layer = state.location.floor_layer;
  model.previous_tile_x = state.location.previous_tile.x;
  model.previous_tile_z = state.location.previous_tile.z;
  model.previous_tile_layer = state.location.previous_tile.layer;
  model.support_layer = 0;
  model.placement_layer = 0;
  VS::Actors::TileTarget saved_placement{};
  const auto& saved = state.location.saved_placement;
  saved_placement.tile_x = saved.tile.x;
  saved_placement.tile_layer = saved.tile.layer;
  saved_placement.tile_z = saved.tile.z;
  saved_placement.facing = saved.facing;
  actor.saved_placement = std::bit_cast<int>(saved_placement);
  RestoreCamera(state);
  // Room load consumes time/random numbers and may clear zone flags. Restore
  // their exact saved values before the first room event/frame can run.
  for (std::size_t index = 0; index < state.script_flags.size(); ++index) {
    VS::State::SetLiveScriptFlag(static_cast<std::int16_t>(index),
                                 static_cast<char>(state.script_flags[index]));
  }
  ApplyClock(state.play_ticks);
  VS::State::sceneTimer = state.scene_timer;
  ApplyCaches(state);
  SyncSoundOutput(SavedSoundOutput(state.settings));
  VS::Core::SeedBiosRand(state.random.bios_state);
  VS::Core::interfaceRandomState = state.random.interface_state;
  std::copy(state.random.shuffle.begin(), state.random.shuffle.end(),
            VS::Core::randomShuffleTable);
  VS::Core::randomShuffleIndex = static_cast<int>(state.random.shuffle_index);
  VS::Battle::Ai::RestoreLiveMovementRandomState(state.random.movement_state);
  pending.reset();
  return {};
}

}  // namespace VS::Game::Save
