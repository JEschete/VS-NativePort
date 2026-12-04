// Hand-maintained (tools/port/owned.csv).
#include "Field/RoomLoadingLive.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>

#include "Actors/ActorCommandsLiveState.hpp"
#include "Actors/ActorMotionLive.hpp"
#include "Actors/ActorRosterLive.hpp"
#include "Actors/ActorSpawningLive.hpp"
#include "Actors/ActorStateLive.hpp"
#include "Actors/AnimationControlLive.hpp"
#include "Actors/CharacterInit.hpp"
#include "Actors/Location.hpp"
#include "Actors/RoomEnemyMemoryLive.hpp"
#include "Actors/SkeletonLive.hpp"
#include "Actors/Spawning.hpp"
#include "Audio/MusicLive.hpp"
#include "Audio/Seq/Channel.hpp"
#include "Audio/SoundBanksLive.hpp"
#include "Audio/SoundState.hpp"
#include "Battle/AbilityState.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/ActorCleanupLive.hpp"
#include "Battle/Ai/Navigation.hpp"
#include "Battle/Ai/RoomAiMap.hpp"
#include "Battle/Ai/RoomAiMapLive.hpp"
#include "Battle/Damage.hpp"
#include "Battle/Encounter.hpp"
#include "Battle/EncounterHooks.hpp"
#include "Battle/Feedback.hpp"
#include "Battle/FloatingLabelProducersLive.hpp"
#include "Battle/FloatingLabelQueueLive.hpp"
#include "Battle/Hud.hpp"
#include "Battle/HudOrchestrationLive.hpp"
#include "Battle/HudStateLive.hpp"
#include "Battle/StatusEffects.hpp"
#include "Battle/StatusLifecycleLive.hpp"
#include "Boot/GameLoop.hpp"
#include "Boot/SessionLive.hpp"
#include "Content/CdDriveLive.hpp"
#include "Content/ConvertedRooms.hpp"
#include "Content/ConvertedZones.hpp"
#include "Content/DataStore.hpp"
#include "Content/DiscQueue.hpp"
#include "Core/Log.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Core/Runtime.hpp"
#include "Effects/Runtime.hpp"
#include "Effects/WeatherPoolLive.hpp"
#include "Event/CutsceneLifecycleLive.hpp"
#include "Event/RoomTriggerEntryLive.hpp"
#include "Event/RoomTriggers.hpp"
#include "Event/ScriptVmLive.hpp"
#include "Event/Triggers.hpp"
#include "Event/TriggersLive.hpp"
#include "Field/BackgroundLive.hpp"
#include "Field/CameraLive.hpp"
#include "Field/CameraLiveState.hpp"
#include "Field/CollisionMapLive.hpp"
#include "Field/Doors.hpp"
#include "Field/EnvironmentLive.hpp"
#include "Field/GameModeLive.hpp"
#include "Field/GimmickAnimationQueueLive.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/InteractionTargetLive.hpp"
#include "Field/LoadedRoom.hpp"
#include "Field/Locations.hpp"
#include "Field/MapLive.hpp"
#include "Field/MinimapScene.hpp"
#include "Field/MinimapSceneLive.hpp"
#include "Field/Mpd.hpp"
#include "Field/PlatformPlacementLive.hpp"
#include "Field/Room.hpp"
#include "Field/RoomEffectsLive.hpp"
#include "Field/RoomLoading.hpp"
#include "Field/RoomLoadingLiveState.hpp"
#include "Field/RoomRenderingLive.hpp"
#include "Field/RoomStateLive.hpp"
#include "Field/RoomStateLiveState.hpp"
#include "Field/TransitionsLiveState.hpp"
#include "Field/Zone.hpp"
#include "Input/ControllerLive.hpp"
#include "Input/ControllerLiveState.hpp"
#include "Items/LootLive.hpp"
#include "Legacy/Psx.hpp"
#include "Render/Camera.hpp"
#include "Render/CameraViewLive.hpp"
#include "Render/Display.hpp"
#include "Render/DisplayControlLive.hpp"
#include "Render/Frame.hpp"
#include "Render/PaletteAnimationLive.hpp"
#include "Render/Render.hpp"
#include "Render/ScreenOverlayLive.hpp"
#include "Save/NativeResume.hpp"
#include "Save/RuntimeSnapshot.hpp"
#include "State/GameClockLive.hpp"
#include "State/SceneTimerLive.hpp"
#include "State/ScriptFlagsLive.hpp"
#include "State/StateFlags.hpp"
#include "State/Timers.hpp"

using VS::Core::Gte::SVECTOR;
using VS::Core::Gte::VECTOR;

using VS::Core::Math::kQ12Unit;
using VS::Legacy::ClearOTagR;
using VS::Legacy::RECT;

// decomp: zoneContext (_zoneContext@BATTLE/BATTLE.PRG)
VS::Field::ZoneContext VS::Field::zoneContext;

namespace {
// The ordering table entries the unload's frames clear and present.
constexpr std::size_t kOrderingEntryBytes = 4;
}  // namespace

static_assert(sizeof(VS::Field::MpdEnemySpawn) ==
              VS::Field::kRoomPlacementBytes);
static_assert(sizeof(VS::Actors::CharacterInit) ==
              VS::Field::kZoneEnemyTemplateBytes);
static_assert(sizeof(VS::Content::DiscFile) == VS::Field::kRoomFileEntryBytes);
static_assert(sizeof(VS::Field::roomData.header) ==
              VS::Field::kRoomSectionHeaderBytes);
static_assert(sizeof(std::uint32_t) == kOrderingEntryBytes);

namespace VS::Field {
namespace {
constexpr const char* kChannel = "field";
// Each of the two primitive buffers a room takes (146C.c:15296-15297).
constexpr std::size_t kPrimitiveBufferBytes = 0x20000;
// Ashley drops onto the entrance from above as a walking actor
// (146C.c:15150).
constexpr int kEntranceDropHeight = -0x800;
constexpr int kEntranceMovementClass = 2;
// The zone template byte naming the enemy's model (VS::Actors::CharacterInit).
constexpr std::size_t kTemplateModelAt = 2;
// The camera looks 90 units above Ashley's feet (146C.c:15440).
constexpr int kCameraTargetLift = 90;
// The field display (146C.c:15449).
constexpr int kFieldFrameWidth = 0x140;
constexpr int kFieldFrameHeight = 0xF0;
// The near clip and projection distance as fractions of ONE
// (146C.c:15414-15415).
constexpr int kNearClipDivisor = 64;
constexpr int kProjectionDistanceDivisor = 8;
constexpr int kRoomMusicVolume = 0x7F;
// The ticks the previous zone's music fades out over (146C.c:14821).
constexpr int kZoneMusicFadeTicks = 0x78;
// The geometry's texture ids are offset past the shared pages
// (146C.c:15712).
constexpr int kRoomTextureIdOffset = 11;
// The unload's frames draw into the ordering table 0x10 bytes into the
// frame's block and present its last entry (146C.c:15496-15500).
constexpr std::ptrdiff_t kOrderingTableOffsetEntries = 4;
constexpr int kOrderingTableEntries = 0x800;
constexpr std::size_t kColorBytes = 2;
// The scene timer's reset scopes (VS::State::sceneTimer.resetScope).
constexpr int kRoomTimerScope = 0;
constexpr int kZoneTimerScope = 1;
constexpr int kSceneTimerScope = 2;
// The minimap scene's first room's visited word.
constexpr std::size_t kMapSceneBytes = sizeof(MapScene);
constexpr std::size_t kMapRoomBytes = sizeof(MapRoomRecord);
constexpr std::size_t kVisitedAt = offsetof(MapRoomRecord, visited);
constexpr std::size_t kFirstMapRoomVisitedAt = kMapSceneBytes + kVisitedAt;
constexpr std::size_t kFirstMapRoomEnd = kMapSceneBytes + kMapRoomBytes;
constexpr std::int32_t kVisited = 1;
// The zone context's reset block (D_800F18C8) clears these words' low
// halves only (146C.c:15338-15344).
constexpr std::uint32_t kHighHalfMask = 0xFFFF0000U;

std::uint64_t refusals = 0;

// True on the 1st, 2nd, 4th, 8th... occurrence, to keep repeated
// diagnostics readable.
[[nodiscard]] bool ShouldReport(std::uint64_t& count) {
  return std::has_single_bit(++count);
}

void RefuseCall(std::string_view entry, std::string_view reason) {
  if (ShouldReport(refusals)) {
    VS::Core::LogWarn(kChannel, "{} refused: {} ({} refusals)", entry, reason,
                      refusals);
  }
}

[[nodiscard]] std::string_view RefusalName(RoomLoadRefusal refusal) {
  switch (refusal) {
    case RoomLoadRefusal::kZoneId:
      return "zone id outside the zone table";
    case RoomLoadRefusal::kRoomFileId:
      return "room id outside the room file table";
    case RoomLoadRefusal::kZoneReadFailed:
      return "zone file read failed";
    case RoomLoadRefusal::kRoomReadFailed:
      return "room file read failed";
    case RoomLoadRefusal::kMalformedZoneFile:
      return "malformed zone file";
    case RoomLoadRefusal::kMalformedZoneEnemies:
      return "malformed zone enemy section";
    case RoomLoadRefusal::kMalformedZoneTextures:
      return "malformed zone texture section";
    case RoomLoadRefusal::kMalformedRoomFile:
      return "malformed room file";
    case RoomLoadRefusal::kMalformedRoomSections:
      return "malformed room sections";
    case RoomLoadRefusal::kEnemyTemplate:
      return "enemy template outside the zone";
    case RoomLoadRefusal::kActorSlot:
      return "actor slot outside the room's slots";
    case RoomLoadRefusal::kNoEnvironment:
      return "room without an environment section";
    case RoomLoadRefusal::kRoomEventLoad:
      return "room event import failed";
  }
  return "unknown refusal";
}

[[nodiscard]] VS::Render::FrameScratch& Scratch() {
  return VS::Render::FrameScratchpad();
}

[[nodiscard]] RECT ToRect(const Render::ScreenRect& area) {
  return {area.x, area.y, area.width, area.height};
}

[[nodiscard]] VS::Content::DiscFile ToDiscFile(Content::DiscFileExtent extent) {
  return {.lba = extent.sector, .size = extent.bytes};
}

[[nodiscard]] Content::DiscFileExtent ToExtent(
    const VS::Content::DiscFile& file) {
  return {.sector = file.lba, .bytes = file.size};
}

// --- The file reads (the zone context's request and block per file)

// The block each read took and the file's size, which bounds its bytes.
struct ReadRecord {
  const void* data = nullptr;
  std::size_t bytes = 0;
};
std::array<ReadRecord, 2> readRecords{};

[[nodiscard]] ReadRecord& RecordOf(LoadedFile file) {
  return readRecords.at(file == LoadedFile::kZone ? 0 : 1);
}

[[nodiscard]] VS::Content::DiscQueueSlot*& RequestOf(LoadedFile file) {
  return file == LoadedFile::kZone ? zoneContext.zone_disc_request
                                   : zoneContext.room_disc_request;
}

[[nodiscard]] void*& DataOf(LoadedFile file) {
  return file == LoadedFile::kZone ? zoneContext.zone_data
                                   : zoneContext.room_data;
}

// Native (#517, #198): the outcome of a read that loaded from its conversion
// when it began, which has no disc request.
std::array<std::optional<DiscReadState>, 2> convertedReads{};

[[nodiscard]] std::optional<DiscReadState>& ConvertedOf(LoadedFile file) {
  return convertedReads.at(file == LoadedFile::kZone ? 0 : 1);
}

// A read is in flight from BeginRead until ReleaseRead, including one that
// loaded from its conversion and so has no disc request (#560).
[[nodiscard]] bool ReadInFlight(LoadedFile file) {
  return RequestOf(file) != nullptr || ConvertedOf(file).has_value();
}

// Native (#517): an extracted zone loads from its converted tables in place
// of the disc read, into the block the read would have filled.
void BeginConvertedZoneRead(Content::DiscFileExtent extent) {
  const auto bytes = static_cast<std::size_t>(std::max(extent.bytes, 0));
  void* data = Core::Memory::AllocateLiveFromHighEnd(bytes);
  RecordOf(LoadedFile::kZone) = {};
  DataOf(LoadedFile::kZone) = data;
  RequestOf(LoadedFile::kZone) = nullptr;
  if (data == nullptr) {
    return;
  }
  RecordOf(LoadedFile::kZone) = {.data = data, .bytes = bytes};
  const bool loaded =
      Content::ReadLiveConvertedZone(
          extent, std::span(static_cast<std::byte*>(data), bytes))
          .value_or(false);
  ConvertedOf(LoadedFile::kZone) =
      loaded ? DiscReadState::kLoaded : DiscReadState::kFailed;
}

// Native (#198): the records of the room read that loaded from its
// conversion, which become the current room's when its sections store.
Content::SharedRoom readRoom;

// Native (#198): an extracted room loads from its conversion in place of the
// disc read: its records, and the room file the section loader still parses
// (EC-04-T-MPD), in a block of that file's size.
void BeginConvertedRoomRead(std::string_view room_id) {
  RecordOf(LoadedFile::kRoom) = {};
  DataOf(LoadedFile::kRoom) = nullptr;
  RequestOf(LoadedFile::kRoom) = nullptr;
  readRoom.reset();
  ConvertedOf(LoadedFile::kRoom) = DiscReadState::kFailed;
  auto room = Content::LoadConvertedRoom(*Content::DataStore::Get(), room_id);
  if (!room) {
    VS::Core::LogError(kChannel, "room {}: {}", room_id, room.error());
    return;
  }
  auto bytes = Content::RoomFileBytes((*room)->room);
  if (!bytes) {
    VS::Core::LogError(kChannel, "room {}: {}", room_id, bytes.error());
    return;
  }
  void* data = Core::Memory::AllocateLiveFromHighEnd(bytes->size());
  if (data == nullptr) {
    return;
  }
  std::ranges::copy(*bytes, static_cast<std::byte*>(data));
  DataOf(LoadedFile::kRoom) = data;
  RecordOf(LoadedFile::kRoom) = {.data = data, .bytes = bytes->size()};
  readRoom = *std::move(room);
  ConvertedOf(LoadedFile::kRoom) = DiscReadState::kLoaded;
  VS::Core::LogDebug(kChannel, "room {}: {} converted bytes", room_id,
                     bytes->size());
}

// decomp: BATTLE.PRG _loadZnd and loadMpd
// (src/BATTLE/BATTLE.PRG/146C.c:15124-15140; was _loadMpd and 15254-15269). A
// block that cannot be taken leaves no request, which the wait refuses; the
// original read into a null block.
void BeginLiveRead(LoadedFile file, Content::DiscFileExtent extent) {
  ConvertedOf(file).reset();
  if (file == LoadedFile::kZone && Content::IsLiveConvertedZone(extent)) {
    BeginConvertedZoneRead(extent);
    return;
  }
  if (file == LoadedFile::kRoom) {
    readRoom.reset();
    if (const auto room_id = Content::LiveConvertedRoomId(extent)) {
      BeginConvertedRoomRead(*room_id);
      return;
    }
  }
  VS::Content::DiscQueueSlot* request =
      Content::AllocateLiveDiscRequest(extent);
  const auto bytes = static_cast<std::size_t>(std::max(extent.bytes, 0));
  void* data = Core::Memory::AllocateLiveFromHighEnd(bytes);
  RecordOf(file) = {};
  DataOf(file) = data;
  if (data == nullptr) {
    if (request != nullptr) {
      Content::ReleaseLiveDiscRequest(request);
    }
    RequestOf(file) = nullptr;
    return;
  }
  RecordOf(file) = {.data = data, .bytes = bytes};
  if (request != nullptr) {
    Content::EnqueueLivePriorityDiscRequest(request, data);
  } else {
    request = Content::CompleteLiveRefusedDiscRequest(extent, data);
  }
  RequestOf(file) = request;
}

[[nodiscard]] std::span<const std::byte> LiveLoadedData(LoadedFile file) {
  const void* data = DataOf(file);
  if (data == nullptr) {
    return {};
  }
  const ReadRecord& record = RecordOf(file);
  std::size_t bytes = 0;
  if (record.data == data) {
    bytes = record.bytes;
  } else if (const auto capacity = Core::Memory::LivePayloadCapacity(data)) {
    bytes = *capacity;
  }
  return {static_cast<const std::byte*>(data), bytes};
}

// --- The room record's sections (VS::Field::roomData)

template <typename Visit>
void VisitSectionPointer(RoomSectionId section, Visit&& visit) {
  VS::Field::RoomDataRecord& room = VS::Field::roomData;
  switch (section) {
    case RoomSectionId::kGeometry:
      return visit(room.geometry);
    case RoomSectionId::kCollisionMap:
      return visit(room.collision_map);
    case RoomSectionId::kTileCells:
      return visit(room.tile_cells);
    case RoomSectionId::kDoors:
      return visit(room.doors);
    case RoomSectionId::kLighting:
      return visit(room.lighting);
    case RoomSectionId::kAuxiliary:
      return visit(room.ai_navigation);
    case RoomSectionId::kSupplemental:
      return visit(room.section7);
    case RoomSectionId::kSection8:
      return visit(room.section8);
    case RoomSectionId::kFloorTriggers:
      return visit(room.floor_triggers);
    case RoomSectionId::kLockTriggers:
      return visit(room.lock_triggers);
    case RoomSectionId::kEnvironment:
      return visit(room.environment);
    case RoomSectionId::kTextureEffects:
      return visit(room.texture_effects);
    case RoomSectionId::kEffectScripts:
      return visit(room.effect_scripts);
    case RoomSectionId::kSectionE:
      return visit(room.room_code);
    case RoomSectionId::kMinimapScene:
      return visit(room.minimap_scene);
    case RoomSectionId::kTiledBackground:
      return visit(room.tiled_background);
    case RoomSectionId::kViewTriggers:
      return visit(room.view_triggers);
    case RoomSectionId::kMovingPlatforms:
      return visit(room.moving_platforms);
    case RoomSectionId::kContainers:
      return visit(room.containers);
    case RoomSectionId::kSoundData:
      return visit(room.sound_data);
    case RoomSectionId::kSection15:
      return visit(room.section15);
    case RoomSectionId::kSection16:
      return visit(room.section16);
    case RoomSectionId::kSection17:
      return visit(room.section17);
    case RoomSectionId::kZoneBounds:
      return visit(room.zone_bounds);
  }
}

[[nodiscard]] void* SectionData(RoomSectionId section) {
  void* data = nullptr;
  VisitSectionPointer(section, [&data](auto*& field) { data = field; });
  return data;
}

void SetSectionData(RoomSectionId section, std::byte* data) {
  VisitSectionPointer(section, [data](auto*& field) {
    field = reinterpret_cast<std::remove_reference_t<decltype(field)>>(data);
  });
}

[[nodiscard]] std::array<std::uint32_t, kRoomSectionCount> SectionLengths() {
  std::array<std::uint32_t, kRoomSectionCount> lengths{};
  std::memcpy(lengths.data(), &VS::Field::roomData.header, sizeof lengths);
  return lengths;
}

// The section, bounded by its length; empty when absent or its length is
// not positive.
[[nodiscard]] std::span<std::byte> LiveRoomSection(RoomSectionId section) {
  const auto length = static_cast<std::int32_t>(
      SectionLengths().at(static_cast<std::size_t>(section)));
  auto* data = static_cast<std::byte*>(SectionData(section));
  if (data == nullptr || length <= 0) {
    return {};
  }
  return {data, static_cast<std::size_t>(length)};
}

[[nodiscard]] RoomSections LiveRoomSections() {
  RoomSections sections{};
  for (std::size_t index = 0; index < kRoomSectionCount; ++index) {
    sections.at(index) = LiveRoomSection(static_cast<RoomSectionId>(index));
  }
  return sections;
}

// --- The zone's tables (low-end blocks the zone context points at)

// The room file table the zone load stored and its entry count.
struct RoomFileTable {
  const VS::Content::DiscFile* table = nullptr;
  std::size_t count = 0;
};
RoomFileTable roomFiles{};

void FreeLowEnd(auto*& block) {
  if (block != nullptr) {
    Core::Memory::FreeLiveFromLowEnd(block);
  }
  block = nullptr;
}

void ClearPlacements() {
  zoneContext.room_enemies = nullptr;
  zoneContext.room_enemy_count = 0;
}

// --- The host services, as linear mixins over each host interface

template <typename Host>
class LiveReporting : public Host {
 public:
  void Diagnostic(RoomLoadDiagnostic code) override {
    Core::IgnoreDiagnostic(static_cast<int>(code), 0);
  }

  void Refuse(RoomLoadRefusal refusal, int value) override {
    if (ShouldReport(refusals)) {
      VS::Core::LogWarn(kChannel, "room load refused: {} ({}; {} refusals)",
                        RefusalName(refusal), value, refusals);
    }
  }
};

template <typename Host>
class LiveFileReads : public Host {
 public:
  [[nodiscard]] bool ReadPending(LoadedFile file) const override {
    return ReadInFlight(file);
  }

  [[nodiscard]] bool DataHeld(LoadedFile file) const override {
    return DataOf(file) != nullptr;
  }

  void BeginRead(LoadedFile file, Content::DiscFileExtent extent) override {
    BeginLiveRead(file, extent);
  }

  [[nodiscard]] DiscReadState PollRead(LoadedFile file) const override {
    if (const std::optional<DiscReadState> converted = ConvertedOf(file)) {
      return *converted;
    }
    const VS::Content::DiscQueueSlot* request = RequestOf(file);
    if (request == nullptr) {
      return DiscReadState::kFailed;
    }
    switch (request->state) {
      case VS::Content::DiscRequestState::kLoaded:
        return DiscReadState::kLoaded;
      case VS::Content::DiscRequestState::kError:
        return DiscReadState::kFailed;
      default:
        return DiscReadState::kPending;
    }
  }

  void UpdateWhileLoading() override { State::UpdateLivePlayTimeAndLoading(); }

  void ReleaseRead(LoadedFile file) override {
    ConvertedOf(file).reset();
    VS::Content::DiscQueueSlot*& request = RequestOf(file);
    if (request != nullptr) {
      Content::ReleaseLiveDiscRequest(request);
    }
    request = nullptr;
  }

  [[nodiscard]] std::span<const std::byte> LoadedData(
      LoadedFile file) const override {
    return LiveLoadedData(file);
  }

  void FreeLoadedData(LoadedFile file) override {
    void*& data = DataOf(file);
    if (data != nullptr) {
      Core::Memory::FreeLiveFromHighEnd(data);
    }
    data = nullptr;
    RecordOf(file) = {};
    if (file == LoadedFile::kRoom) {
      readRoom.reset();
    }
  }

  [[nodiscard]] SceneTimerScope SceneTimerResetScope() const override {
    switch (VS::State::sceneTimer.reset_scope) {
      case kRoomTimerScope:
        return SceneTimerScope::kRoom;
      case kZoneTimerScope:
        return SceneTimerScope::kZone;
      case kSceneTimerScope:
        return SceneTimerScope::kScene;
      default:
        return SceneTimerScope::kNone;
    }
  }

  void ResetSceneTimer() override { State::ResetLiveSceneTimer(); }
};

template <typename Host>
class LiveSections : public Host {
 public:
  void ClearRoomTint() override { LiveClearRoomTint(); }

  // decomp: BATTLE.PRG loadMpdRoomSection
  // (src/BATTLE/BATTLE.PRG/146C.c:15551-15573; was _loadMpdRoomSection)
  bool StoreRoomSections(int owner_room_index, const RoomSectionLayout& layout,
                         std::span<const std::byte> sections) override {
    auto* block = static_cast<std::byte*>(
        Core::Memory::AllocateLiveFromLowEnd(layout.total_bytes));
    if (block == nullptr) {
      return false;
    }
    InvalidateLiveInteractionTargets();
    std::memcpy(&VS::Field::roomData.header, layout.lengths.data(),
                sizeof layout.lengths);
    std::ranges::copy(
        sections.first(std::min(sections.size(), layout.total_bytes)), block);
    for (std::size_t index = 0; index < kRoomSectionCount; ++index) {
      SetSectionData(static_cast<RoomSectionId>(index),
                     layout.lengths.at(index) > 0
                         ? block + layout.offsets.at(index)
                         : nullptr);
    }
    VS::Field::roomData.is_loaded = 1;
    VS::Field::roomData.is_displayed = 0;
    VS::Field::roomData.room_index =
        static_cast<std::int16_t>(owner_room_index);
    SetCurrentRoomDefinition(std::exchange(readRoom, nullptr));
    return true;
  }

  [[nodiscard]] std::span<std::byte> RoomSection(
      RoomSectionId section) override {
    return LiveRoomSection(section);
  }

  void OffsetRoomTextureIds() override {
    LiveOffsetRoomTextureIds(kRoomTextureIdOffset,
                             VS::Field::roomData.geometry);
  }

  // decomp: BATTLE.PRG loadMpdRoomSection
  // (src/BATTLE/BATTLE.PRG/146C.c:15533-15619; was _loadMpdRoomSection)
  void PrepareMinimapScene() override {
    const auto scene = LiveRoomSection(RoomSectionId::kMinimapScene);
    ResolveLiveSceneRoomData(scene.data(), scene.size());
    RestoreLiveSceneRoomVisits(scene.data(), scene.size());
    if (scene.size() >= kFirstMapRoomEnd) {
      std::memcpy(scene.subspan(kFirstMapRoomVisitedAt).data(), &kVisited,
                  sizeof kVisited);
    }
  }

  [[nodiscard]] int PendingEnteredDoor() const override {
    return static_cast<std::uint8_t>(VS::State::stateFlags.door_entered);
  }

  void ClearPendingEnteredDoor() override {
    VS::State::stateFlags.door_entered = 0;
  }

  [[nodiscard]] int EnteredDoorId() const override {
    return VS::Field::enteredDoorId;
  }

  void MarkEntranceDoor(int door) override {
    MarkEntranceDoorOnSceneMapEntry(door);
  }

  // decomp: BATTLE.PRG loadMpdRoomSection
  // (src/BATTLE/BATTLE.PRG/146C.c:15605-15613; was _loadMpdRoomSection)
  void InitializeRoomSystems() override {
    ResetGimmickAnimationQueueEntry();
    LiveInitializeRoomEffects();
    Items::RestoreLiveRoomChestStates();
    InitializeMovingPlatformsEntry();
    Battle::ResetLiveFloatingLabels();
    Effects::LiveAllocateWeatherParticles();
    LiveInitializeRoomBackgroundColors();
    LiveUploadRoomPalettes();
    // The original also cleared the write-only D_800F1BBC (146C.c:15613).
  }

  void WaitForOverlayReady() override { Boot::WaitForOverlayReadyLive(); }

  [[nodiscard]] RoomDisplay LoadedRoom() const override {
    return {.loaded = VS::Field::roomData.is_loaded == 1,
            .displayed = VS::Field::roomData.is_displayed != 0,
            .owner_room_index = VS::Field::roomData.room_index};
  }

  void ReleaseRoomResources() override {
    static_cast<void>(LiveReleaseTiledBackground());
    LiveReleaseWeatherParticles();
    static_cast<void>(LiveReleaseRoomEffects());
  }

  // decomp: BATTLE.PRG func_8008ABF0 (src/BATTLE/BATTLE.PRG/146C.c:15650-15654)
  // #311: the block starts at the first present section; the original freed
  // the geometry and leaked the block of a room without one. A section the
  // heap did not give (a test's own record) is not freed.
  void FreeRoomSections() override {
    InvalidateLiveInteractionTargets();
    for (std::size_t index = 0; index < kRoomSectionCount; ++index) {
      void* data = SectionData(static_cast<RoomSectionId>(index));
      if (data == nullptr) {
        continue;
      }
      if (Core::Memory::LivePayloadCapacity(data).has_value()) {
        Core::Memory::FreeLiveFromLowEnd(data);
      }
      break;
    }
    VS::Field::roomData = VS::Field::RoomDataRecord{};
    ClearCurrentRoom();
  }
};

template <typename Host>
class LiveSpawning : public Host {
 public:
  [[nodiscard]] std::uint8_t ScriptFlag(int flag) const override {
    return State::LiveScriptFlag(flag);
  }

  [[nodiscard]] int AshleyCurrentHp() const override {
    if (VS::Battle::characterState == nullptr ||
        VS::Battle::characterState->stats == nullptr) {
      return 0;
    }
    return VS::Battle::characterState->stats->current_hp;
  }

  [[nodiscard]] std::span<const std::byte> PlacementRecords() const override {
    if (zoneContext.room_enemies == nullptr) {
      return {};
    }
    return std::as_bytes(std::span<const VS::Field::MpdEnemySpawn>(
        zoneContext.room_enemies, zoneContext.room_enemy_count));
  }

  [[nodiscard]] bool ActorSlotOccupied(int slot) const override {
    return slot >= 0 &&
           static_cast<std::size_t>(slot) < std::size(VS::Battle::actors) &&
           VS::Battle::actors[slot] != nullptr;
  }

  [[nodiscard]] int ZoneEnemyCount() const override {
    return zoneContext.zone_enemies != nullptr ? zoneContext.zone_enemy_count
                                               : 0;
  }

  [[nodiscard]] bool TemplateUsesSecondaryBody(int enemy_id) const override {
    if (enemy_id < 0 || enemy_id >= ZoneEnemyCount()) {
      return false;
    }
    const ZoneEnemyTemplate& record = zoneContext.zone_enemies[enemy_id];
    return VS::Actors::usesSecondaryBodyModel[record.bytes[kTemplateModelAt]] !=
           0;
  }

  // The template is copied: the spawn decodes it and keeps no pointer.
  void SpawnEnemy(int slot, std::size_t placement_index, int enemy_id,
                  int flags) override {
    if (placement_index >= zoneContext.room_enemy_count || enemy_id < 0 ||
        enemy_id >= ZoneEnemyCount()) {
      this->Refuse(RoomLoadRefusal::kEnemyTemplate, enemy_id);
      return;
    }
    VS::Actors::CharacterInit init{};
    std::memcpy(&init, &zoneContext.zone_enemies[enemy_id], sizeof init);
    static_cast<void>(Actors::SpawnLiveRoomEnemy(
        slot, &zoneContext.room_enemies[placement_index], &init, flags));
  }

  void SpawnUntemplatedEnemy(int slot, const Actors::SpawnPlacement& placement,
                             int flags) override {
    static_cast<void>(Actors::CreateLiveActorWithEquipment(
        slot, kUntemplatedEnemyId, 0, 0, 0, 0, &placement, flags));
  }

  void SpawnObject(int slot, int model, const Actors::SpawnPlacement& placement,
                   int material) override {
    static_cast<void>(
        Actors::CreateLiveAuxiliaryActor(slot, model, &placement, material, 0));
  }

  void RememberHidden(int spawn_index, std::uint8_t hidden) override {
    Actors::SetLiveRememberedEnemyHidden(spawn_index, hidden);
  }

  void FreeCachedZud() override {
    if (zoneContext.zud_data != nullptr) {
      Core::Memory::FreeLiveFromHighEnd(zoneContext.zud_data);
    }
    zoneContext.zud_data = nullptr;
    zoneContext.loaded_zud_index_plus_one = 0;
  }
};

template <typename Host>
class LiveEntrance : public Host {
 public:
  [[nodiscard]] RoomEntrance PendingEntrance() const override {
    const VS::Field::MpdDoorRecord& door = VS::Field::pendingDestinationDoor;
    return {
        .tile_x = static_cast<std::uint8_t>(door.entry_tile_x),
        .tile_z = static_cast<std::uint8_t>(door.entry_tile_z),
        .surface = static_cast<std::uint8_t>(door.tile_location.entry_surface),
        .facing = static_cast<std::uint8_t>(door.entry_facing),
        .has_entry_step = door.has_entry_step != 0};
  }

  void PlaceAshley(const Actors::SpawnPlacement& placement) override {
    Actors::PlaceLiveActorInRoom(0, &placement, kEntranceDropHeight,
                                 kEntranceMovementClass);
  }

  void StepAshley(const EntryStep& step) override {
    SVECTOR offset{};
    offset.vx = static_cast<std::int16_t>(step.x);
    offset.vz = static_cast<std::int16_t>(step.z);
    Actors::TranslateLiveActorByAtRate(0, &offset, 0);
  }

  // decomp: BATTLE.PRG func_80089888 (src/BATTLE/BATTLE.PRG/146C.c:15052-15056)
  void SettleAshley() override {
    VS::Actors::ActorLocationQuery location{};
    static_cast<void>(Actors::LiveActorPlacement(0, &location));
    Actors::RestoreLiveActorIdlePose(0);
    Actors::BuildLiveActorPoseAtMatrix(0, &Scratch().view_matrix);
    SetLiveActorCollisionBypass(0, 0);
    Battle::Ai::InitializeLiveRoomNavigation();
  }
};

template <typename Host>
class LivePlacements : public Host {
 public:
  [[nodiscard]] std::span<const std::byte> EncounterPlacements(
      std::span<const std::byte> room) override {
    // The hook replaces the pointer and size; it does not write the records.
    void* data = const_cast<std::byte*>(room.data());
    auto bytes = static_cast<unsigned int>(room.size());
    VS::Boot::EncounterRoomPlacements(&data, &bytes);
    if (data == nullptr) {
      return {};
    }
    return {static_cast<const std::byte*>(data), bytes};
  }

  // decomp: BATTLE.PRG loadMpdEnemySection
  // (src/BATTLE/BATTLE.PRG/146C.c:15108-15118; was _loadMpdEnemySection)
  void StorePlacements(std::span<const std::byte> records) override {
    if (records.empty()) {
      ClearPlacements();
      return;
    }
    auto* block = static_cast<std::byte*>(
        Core::Memory::AllocateLiveFromLowEnd(records.size()));
    if (block == nullptr) {
      ClearPlacements();
      return;
    }
    std::ranges::copy(records, block);
    zoneContext.room_enemies =
        reinterpret_cast<VS::Field::MpdEnemySpawn*>(block);
    zoneContext.room_enemy_count =
        static_cast<std::uint32_t>(records.size() / kRoomPlacementBytes);
  }
};

// --- The hosts

class LiveZoneLoadHost final
    : public LiveFileReads<LiveReporting<ZoneLoadHost>> {
 public:
  // decomp: BATTLE.PRG loadMpdLbas (src/BATTLE/BATTLE.PRG/146C.c:14645; was
  // _loadMpdLbas)
  void StoreRoomFiles(std::span<const Content::DiscFileExtent> files) override {
    zoneContext.room_files = nullptr;
    roomFiles = {};
    if (files.empty()) {
      return;
    }
    auto* table = static_cast<VS::Content::DiscFile*>(
        Core::Memory::AllocateLiveFromLowEnd(files.size_bytes() /
                                             sizeof(Content::DiscFileExtent) *
                                             sizeof(VS::Content::DiscFile)));
    if (table == nullptr) {
      return;
    }
    std::ranges::transform(files, table, ToDiscFile);
    zoneContext.room_files = table;
    roomFiles = {.table = table, .count = files.size()};
  }

  // decomp: BATTLE.PRG loadZndEnemies (src/BATTLE/BATTLE.PRG/146C.c:14654; was
  // _loadZndEnemies)
  void StoreZoneEnemies(std::span<const Content::DiscFileExtent> zud_files,
                        std::span<const std::byte> templates) override {
    zoneContext.zone_enemy_count = static_cast<int>(zud_files.size());
    zoneContext.zud_files = nullptr;
    zoneContext.zone_enemies = nullptr;
    if (zud_files.empty()) {
      return;
    }
    auto* files = static_cast<VS::Content::DiscFile*>(
        Core::Memory::AllocateLiveFromLowEnd(zud_files.size() *
                                             sizeof(VS::Content::DiscFile)));
    auto* records = static_cast<std::byte*>(
        Core::Memory::AllocateLiveFromLowEnd(templates.size()));
    if (files == nullptr || records == nullptr) {
      FreeLowEnd(records);
      FreeLowEnd(files);
      zoneContext.zone_enemy_count = 0;
      return;
    }
    std::ranges::transform(zud_files, files, ToDiscFile);
    std::ranges::copy(templates, records);
    zoneContext.zud_files = files;
    zoneContext.zone_enemies = reinterpret_cast<ZoneEnemyTemplate*>(records);
  }

  void CopyPaletteRow(std::span<const std::byte> colors,
                      const ZonePaletteRow& row) override {
    const auto needed =
        static_cast<std::size_t>(std::max(row.colors, 0)) * kColorBytes;
    if (colors.size() < needed) {
      Refuse(RoomLoadRefusal::kMalformedZoneTextures, row.row);
      return;
    }
    LiveCopyZonePaletteRow(colors.data(), row.row, row.first_color, row.colors);
  }

  void UploadImage(const Render::ScreenRect& area,
                   std::span<const std::byte> pixels) override {
    const std::size_t bytes = area.width < 0 || area.height < 0
                                  ? 0
                                  : static_cast<std::size_t>(area.width) *
                                        static_cast<std::size_t>(area.height) *
                                        kColorBytes;
    if (area.width < 0 || area.height < 0 || pixels.size() < bytes) {
      Refuse(RoomLoadRefusal::kMalformedZoneTextures, area.x);
      return;
    }
    RECT rect = ToRect(area);
    // libgpu's LoadImage only reads the pixels.
    VS::Legacy::LoadImage(&rect, reinterpret_cast<std::uint32_t*>(
                                     const_cast<std::byte*>(pixels.data())));
  }

  [[nodiscard]] Content::DiscFileExtent ZoneFile(int zone_id) const override {
    const ZoneDiscFile& file =
        legacyZoneDiscFiles.at(static_cast<std::size_t>(zone_id));
    return {.sector = file.sector, .bytes = file.bytes};
  }

  [[nodiscard]] int ZoneMusicId(int zone_id) const override {
    return zoneMusicIds.at(static_cast<std::size_t>(zone_id));
  }

  [[nodiscard]] int CurrentMusicId() const override {
    return Audio::LiveCurrentMusicId();
  }

  [[nodiscard]] bool MusicFadeEnabled() const override {
    return zoneContext.music_fade_enabled != 0;
  }

  void FadeOutCurrentMusic() override {
    static_cast<void>(Audio::LiveFadeMusicSlotVolume(
        VS::Audio::soundState.current_music_slot, 0, kZoneMusicFadeTicks));
  }

  [[nodiscard]] bool NativeResumePending() const override {
    return VS::Game::Save::ResumePending();
  }

  [[nodiscard]] int GameEntryMode() const override {
    return VS::Boot::gameEntryMode;
  }

  void ResetZoneScriptFlags(bool new_game) override {
    State::ResetLiveZoneScriptFlags(new_game ? 1 : 0);
  }

  void StopAndFreeCurrentMusic() override {
    Audio::LiveStopAndFreeCurrentMusic();
  }

  void FreeMusicSlot(int slot) override {
    static_cast<void>(Audio::LiveFreeMusicSlot(slot));
  }

  void LoadWaveBank(int music_id) override {
    Audio::LiveLoadWaveBankBlocking(music_id);
  }

  [[nodiscard]] int LoadMusicSlot(int music_id, int target_slot) override {
    return Audio::LiveLoadMusicSlotBlocking(music_id, target_slot);
  }

  void SetMusicSlot(int slot) override { zoneContext.music_slot = slot; }

  // decomp: BATTLE.PRG finishLoadZnd (src/BATTLE/BATTLE.PRG/146C.c:14697-14755;
  // was _finishLoadZnd)
  void FinishZoneMusic(int music_id) override {
    zoneContext.music_id = music_id;
    zoneContext.music_fade_enabled = 1;
    zoneContext.reserved38 = 0;
  }
};

class LiveZoneReleaseHost final : public ZoneReleaseHost {
 public:
  void ReleaseZoneEventResources() override {
    VS::Event::ReleaseZoneEventResources();
  }

  // decomp: BATTLE.PRG func_80089098
  // (src/BATTLE/BATTLE.PRG/146C.c:14757-14768); the original left the freed
  // tables set.
  void FreeZoneTables() override {
    FreeLowEnd(zoneContext.zone_enemies);
    FreeLowEnd(zoneContext.zud_files);
    FreeLowEnd(zoneContext.room_files);
    zoneContext.zone_enemy_count = 0;
    roomFiles = {};
  }
};

using LiveActorSpawnBase = LiveSpawning<LiveReporting<RoomActorSpawnHost>>;
class LiveActorSpawnHost final : public LiveActorSpawnBase {};

class LiveRoomLoadHost final
    : public LivePlacements<LiveEntrance<LiveSpawning<
          LiveSections<LiveFileReads<LiveReporting<RoomLoadHost>>>>>> {
 public:
  void ResetGameplayInspection() override {
    VS::Boot::ResetGameplayInspection();
  }

  [[nodiscard]] Content::DiscFileExtent RoomFile(int room_id) const override {
    return ToExtent(roomFiles.table[room_id]);
  }

  // Only the table the zone load stored is read.
  [[nodiscard]] int RoomFileCount() const override {
    return roomFiles.table != nullptr &&
                   roomFiles.table == zoneContext.room_files
               ? static_cast<int>(roomFiles.count)
               : 0;
  }

  // decomp: BATTLE.PRG func_80089DC0 (src/BATTLE/BATTLE.PRG/146C.c:15296-15299)
  void AllocatePrimitiveBuffers() override {
    for (std::size_t buffer = 0; buffer < Render::kFrameBufferCount; ++buffer) {
      Render::SetLegacyFrameMemory(
          Render::FrameMemory::kPrimitives, buffer,
          Core::Memory::AllocateLiveFromLowEnd(kPrimitiveBufferBytes),
          kPrimitiveBufferBytes);
    }
    Render::InitializeLiveClutAnimation();
  }

  [[nodiscard]] CurrentRoom PendingDestination() const override {
    return {.zone_id = VS::Field::pendingDestinationDoor.destination_zone_id,
            .room_id = VS::Field::pendingDestinationDoor.destination_room_id};
  }

  void SetCurrentRoom(const CurrentRoom& room) override {
    zoneContext.zone_id = room.zone_id;
    zoneContext.room_id = room.room_id;
  }

  [[nodiscard]] int LoadedSceneId() const override {
    return zoneContext.scene_id;
  }

  void SetLoadedSceneId(int scene_id) override {
    zoneContext.scene_id = scene_id;
  }

  [[nodiscard]] std::optional<Content::RoomEnvironment> Environment()
      const override {
    return CurrentRoomEnvironment();
  }

  void ClearRoomEnemyMemory() override { Actors::ClearLiveRoomEnemyMemory(); }

  [[nodiscard]] Actors::RoomEnemyMemory LoadRoomEnemyMemory() const override {
    return Actors::LoadLiveRoomEnemyMemory();
  }

  void StoreRoomEnemyMemory(const Actors::RoomEnemyMemory& memory) override {
    Actors::StoreLiveRoomEnemyMemory(memory);
  }

  void SetPlacementHidden(std::size_t placement_index,
                          std::uint8_t hidden) override {
    if (zoneContext.room_enemies != nullptr &&
        placement_index < zoneContext.room_enemy_count) {
      zoneContext.room_enemies[placement_index].is_hidden = hidden;
    }
  }

  void MarkRoomVisitPending() override { isRoomVisitPending = 1; }

  [[nodiscard]] int CollisionMapDimensions() const override {
    return LiveCollisionMapDimensions(0);
  }

  [[nodiscard]] std::optional<ZoneBounds> RoomCameraBounds() const override {
    const std::optional<CameraBounds> bounds = LiveRoomCameraBounds();
    if (!bounds) {
      return std::nullopt;
    }
    return ZoneBounds{.min_x = bounds->min_x,
                      .min_z = bounds->min_z,
                      .max_x = bounds->max_x,
                      .max_z = bounds->max_z};
  }

  void SetZoneExtent(const ZoneTileExtent& extent,
                     const ZoneBounds& bounds) override {
    zoneContext.tile_columns = extent.columns;
    zoneContext.tile_rows = extent.rows;
    zoneContext.bounds = bounds;
  }

  // decomp: BATTLE.PRG func_80089DC0
  // (src/BATTLE/BATTLE.PRG/146C.c:15338-15344): the halfwords at 0x48, 0x4A,
  // 0x4C, 0x50, 0x52 and 0x54.
  void ClearRoomResetWords() override {
    zoneContext.reserved48 = 0;
    zoneContext.reserved4c = static_cast<int>(
        static_cast<std::uint32_t>(zoneContext.reserved4c) & kHighHalfMask);
    zoneContext.reserved50 = 0;
    zoneContext.reserved54 = static_cast<int>(
        static_cast<std::uint32_t>(zoneContext.reserved54) & kHighHalfMask);
  }

  void CaptureBackgroundColors() override {
    Render::CaptureLiveRoomBackgroundColors();
  }

  void LoadChestLoot(std::span<const std::byte> loot) override {
    Items::LoadLiveRoomChestLoot(loot.data());
  }

  [[nodiscard]] bool EncounterUsesRoomEvents() const override {
    return VS::Boot::EncounterUsesRoomEvents() != 0;
  }

  [[nodiscard]] Event::RoomEventLoad LoadEncounterRoomEvents() override {
    return Game::LoadEncounterRoomEvents();
  }

  [[nodiscard]] Event::RoomEventLoad LoadRoomEvents(
      const RoomEventSections& sections) override {
    const auto data = [](std::span<const std::byte> section) {
      return Event::ScriptCommand{
          reinterpret_cast<const std::uint8_t*>(section.data()),
          section.size()};
    };
    return Event::LoadLiveRoomEventSections(
        {.triggers = data(sections.cleared),
         .entry_script = data(sections.script),
         .doors = data(sections.doors),
         .first_entry = sections.first_entry});
  }

  [[nodiscard]] int GameEntryMode() const override {
    return VS::Boot::gameEntryMode;
  }

  void SetGameEntryMode(int mode) override { VS::Boot::gameEntryMode = mode; }

  void SnapActorsToSupport() override { SnapLiveRoomActorsToSupport(); }

  void ClearAshleyStatuses(int statuses) override {
    if (VS::Battle::characterState == nullptr ||
        VS::Battle::characterState->stats == nullptr) {
      RefuseCall("ClearAshleyStatuses", "Ashley has no stats");
      return;
    }
    VS::Battle::ActorStats* stats = VS::Battle::characterState->stats;
    static_cast<void>(VS::Battle::LiveQueueActorStatusLabels(
        0, 0, stats->statuses & statuses, 1));
    VS::Battle::RemoveLiveActorStatuses(statuses, stats);
  }

  // decomp: BATTLE.PRG func_80089DC0 (src/BATTLE/BATTLE.PRG/146C.c:15142-15348)
  void ResetRoomEntryState() override {
    roomGeometryDrawMode = 0;
    isFirstPersonViewEnabled = 0;
    VS::Actors::ashleyMoveInput[0] = 1;
    VS::Effects::effectBusyFlags = 0;
    static_cast<void>(Actors::SetOtherLiveActorLogicEnabled(1));
    // The original also zeroes vs_main_unused0-2 here; nothing reads them.
    VS::Input::buttonRepeat = 0;
    VS::Input::releasedButtons = 0;
    VS::Input::buttonsPressed = 0;
    VS::Input::previousButtons = 0;
    VS::Input::buttonsState = 0;
    Scratch().camera.far_clip = kQ12Unit;
  }

  [[nodiscard]] int ScreenTransitionEffect() const override {
    return screenTransitionEffect;
  }

  void SetScreenTransition(int step, bool clear_alpha) override {
    screenTransitionStep = static_cast<unsigned int>(step);
    if (clear_alpha) {
      screenTransitionAlpha = 0;
    }
  }

  [[nodiscard]] int InitialCameraDistance() const override {
    return sphericalCamera.preferred_distance;
  }

  // decomp: BATTLE.PRG func_80089DC0 (src/BATTLE/BATTLE.PRG/146C.c:15142-15348)
  void ResetCamera(const RoomEntryCamera& camera) override {
    Render::SetLiveCameraNearClip(kQ12Unit / kNearClipDivisor);
    Render::SetLiveCameraProjectionDistance(kQ12Unit /
                                            kProjectionDistanceDivisor);
    SphericalCamera& orbit = sphericalCamera;
    orbit.motion.turn = 0;
    orbit.motion.turn_speed = 0;
    orbit.values.yaw = orbit.motion.target_yaw;
    orbit.values.distance = orbit.preferred_distance;
    orbit.motion.zoom_mode = camera.mode;
    orbit.values.pitch = camera.pitch;
    orbit.zoom_velocity = 0;
    // The original also cleared the write-only D_800F1908 (146C.c:15305).
  }

  // decomp: BATTLE.PRG func_80089DC0 (src/BATTLE/BATTLE.PRG/146C.c:15142-15348)
  void FrameCameraOnAshley() override {
    VS::Actors::ActorLocationQuery ashley{};
    static_cast<void>(Actors::LiveActorPlacement(0, &ashley));
    const SVECTOR& feet = ashley.location.position;
    const VECTOR target{
        .vx = feet.vx * kQ12Unit,
        .vy = (feet.vy * kQ12Unit) - (kCameraTargetLift * kQ12Unit),
        .vz = feet.vz * kQ12Unit,
        .pad = 0};
    VECTOR look_at{};
    LiveClampCameraLookAtToZone(&target, &look_at);
    VS::Render::FrameScratch& scratch = Scratch();
    scratch.camera.look_at = look_at;
    scratch.camera.angles.vy = sphericalCamera.values.yaw;
    LiveSetCameraPositionFromAngles(&sphericalCamera.values);
    static_cast<void>(Actors::LiveActorPlacement(0, &ashley));
    LiveUpdateCameraTileConstraint(0, &ashley.location.packed_tile.target);
    Render::ResetLiveFramebufferEffect();
    Render::CommitLiveClutRows();
    Render::ConfigureLiveFieldDisplay(kFieldFrameWidth, kFieldFrameHeight,
                                      VS::Render::projectionDistance, 0, 0, 0);
  }

  [[nodiscard]] bool NativeResumePending() const override {
    return VS::Game::Save::ResumePending();
  }

  [[nodiscard]] bool FinishNativeResume() override {
    return VS::Game::Save::FinishStagedResume();
  }

  void JumpToTitle() override { Boot::JumpToLiveTitle(); }

  [[nodiscard]] bool RoomEventTriggered() override {
    return VS::Event::EvaluateRoomEventTriggersEntry(1, 0, nullptr, 0) == 1;
  }

  void RequestEventStart() override {
    static_cast<void>(VS::Event::RequestEventStart(VS::Event::LiveScriptVm()));
  }

  void InitializeWeather(bool event_running) override {
    static_cast<void>(
        Effects::LiveInitializeRoomWeather(event_running ? 1 : 0));
  }

  void PrepareCutsceneActors() override { Event::PrepareLiveCutsceneActors(); }

  // decomp: BATTLE.PRG func_80089DC0 (src/BATTLE/BATTLE.PRG/146C.c:15142-15348)
  void EnterExploration() override {
    LiveShowPrimaryRoomGeometry();
    Actors::EnableAllLiveActorModels();
    static_cast<void>(Effects::LiveInitializeRoomWeather(0));
    LiveRestoreRoomEffectSoundVolume();
    LiveEnterFieldExplorationMode();
    VS::Battle::SetLiveHudHidden(0);
  }

  [[nodiscard]] int RoomMusicSlot() const override {
    return zoneContext.music_slot;
  }

  void PlayRoomMusic(int slot) override {
    static_cast<void>(Audio::LivePlayMusicSlot(slot, kRoomMusicVolume, 0));
  }

  void ShowDisplay() override { Render::ShowLiveDisplay(); }

  void InvalidateControllerConnections() override {
    Input::InvalidateLiveControllerConnections();
  }
};

class LiveRoomUnloadHost final
    : public LiveSections<LiveReporting<RoomUnloadHost>> {
 public:
  void ResetGameplayInspection() override {
    VS::Boot::ResetGameplayInspection();
  }

  // decomp: BATTLE.PRG func_8008A3A0 (src/BATTLE/BATTLE.PRG/146C.c:15359-15389)
  void DrawTransitionFrame() override {
    const int buffer = VS::Render::frameBuf;
    if (buffer < 0 ||
        static_cast<std::size_t>(buffer) >=
            std::size(VS::Render::legacyOrderingTables) ||
        VS::Render::legacyOrderingTables[buffer] == nullptr) {
      RefuseCall("DrawTransitionFrame", "no ordering table for the frame");
      return;
    }
    std::uint32_t* ordering_table =
        static_cast<std::uint32_t*>(VS::Render::legacyOrderingTables[buffer]) +
        kOrderingTableOffsetEntries;
    Scratch().ordering_table = ordering_table;
    ClearOTagR(ordering_table, kOrderingTableEntries);
    Render::DrawLiveScreenTransition(ordering_table);
    Render::PresentLiveFieldFrame(ordering_table + (kOrderingTableEntries - 1));
  }

  void UpdateWhileLoading() override { State::UpdateLivePlayTimeAndLoading(); }

  void FreeRoomEventSections() override { Event::FreeLiveRoomScripts(); }

  void MarkCurrentRoomVisited() override { LiveMarkCurrentRoomVisited(); }

  void FreePlacements() override {
    FreeLowEnd(zoneContext.room_enemies);
    zoneContext.room_enemy_count = 0;
  }

  void FreeScriptedActorAi() override {
    if (VS::Battle::actors[1] != nullptr) {
      Battle::Ai::FreeLiveActorInstanceAi(Actors::LiveActorIdentityAt(1));
    }
  }

  void RemoveActor(int slot) override {
    static_cast<void>(
        Actors::RemoveLiveActorAtSlot(static_cast<unsigned int>(slot), 0));
  }

  void ResetRoomActorState() override {
    Battle::Ai::FreeRoomAiState(Battle::Ai::BattleRoomAiRuntime());
    VS::Battle::SetLiveActorMarker(0, 0);
    Actors::ResetAllLiveActorMovement();
    Items::ClearLiveRoomLootList();
  }

  // The original freed both and left them set; natively both are cleared and
  // every link into them ends.
  void FreePrimitiveBuffers() override {
    FreeLowEnd(VS::Render::legacyPrimitiveBuffers[1]);
    FreeLowEnd(VS::Render::legacyPrimitiveBuffers[0]);
    Render::SetLegacyFrameMemory(Render::FrameMemory::kPrimitives, 1, nullptr,
                                 0);
    Render::SetLegacyFrameMemory(Render::FrameMemory::kPrimitives, 0, nullptr,
                                 0);
  }
};
}  // namespace

void LiveQueueZoneLoad(int zone_id) {
  LiveZoneLoadHost host;
  static_cast<void>(QueueZoneLoad(host, zone_id));
}

void LiveFinishZoneLoad(int zone_id) {
  LiveZoneLoadHost host;
  FinishZoneLoad(host, zone_id);
}

void LiveReleaseZoneData() {
  InvalidateLiveInteractionTargets();
  LiveZoneReleaseHost host;
  ReleaseZoneData(host);
}

int LiveZoneSoundFileId() { return ZoneSoundFileId(zoneContext.music_id); }

void LiveSpawnRoomActors() {
  LiveActorSpawnHost host;
  SpawnRoomActors(host);
}

void LiveQueueRoomLoad(int room_id) {
  LiveRoomLoadHost host;
  static_cast<void>(QueueRoomLoad(host, room_id));
}

bool LiveFinishRoomLoad(int room_id) {
  LiveRoomLoadHost host;
  return FinishRoomLoad(host, room_id);
}

void LiveUnloadCurrentRoom() {
  InvalidateLiveInteractionTargets();
  LiveRoomUnloadHost host;
  UnloadCurrentRoom(host);
}

bool LiveFileReadPending() {
  return ReadInFlight(LoadedFile::kZone) || ReadInFlight(LoadedFile::kRoom);
}

void LiveForgetFileReads() {
  for (const LoadedFile file : {LoadedFile::kZone, LoadedFile::kRoom}) {
    RequestOf(file) = nullptr;
    DataOf(file) = nullptr;
    RecordOf(file) = {};
    ConvertedOf(file).reset();
  }
  readRoom.reset();
}

const std::optional<Content::RoomEnvironment>& CurrentRoomEnvironment() {
  static const std::optional<Content::RoomEnvironment> no_environment;
  const RoomInstance* const instance = CurrentRoomInstance();
  return instance != nullptr ? instance->room.gameplay.environment
                             : no_environment;
}

int LiveIsCurrentRoomWorkshop() {
  return IsCurrentRoomWorkshop(CurrentRoomEnvironment());
}

int LiveCurrentSceneId() { return CurrentSceneId(CurrentRoomEnvironment()); }

std::optional<Content::RoomSlotRef> LiveRoomFallDestination() {
  return RoomFallDestination(CurrentRoomEnvironment());
}

int LiveIsRoomAudioSequenceAbsent() {
  return IsRoomAudioSequenceAbsent(LiveRoomSections()) ? 1 : 0;
}

std::optional<std::int16_t> LiveRoomEnvironmentParameter() {
  const std::optional<Content::RoomEnvironment>& environment =
      CurrentRoomEnvironment();
  if (!environment) return std::nullopt;
  return static_cast<std::int16_t>(RoomEnvironmentParameter(environment));
}

int LiveRoomTrapLevel() { return RoomTrapLevel(CurrentRoomEnvironment()); }
}  // namespace VS::Field
