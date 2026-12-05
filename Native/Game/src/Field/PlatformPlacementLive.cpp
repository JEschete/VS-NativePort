// Hand-maintained (tools/port/owned.csv).
#include "Field/PlatformPlacementLive.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <tuple>
#include <vector>

#include "Core/Log.hpp"
#include "Core/Math/MatrixLive.hpp"
#include "Field/ActorCollisionLive.hpp"
#include "Field/CollisionMapLive.hpp"
#include "Field/Doors.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/InteractionTargetLive.hpp"
#include "Field/LoadedRoom.hpp"
#include "Field/PlatformPlacement.hpp"
#include "Field/Room.hpp"
#include "Field/RoomEffectsLive.hpp"
#include "Field/RoomLoadingLive.hpp"
#include "Field/RoomRenderingLiveState.hpp"
#include "Legacy/Psx.hpp"
#include "Render/Display.hpp"
#include "Render/PaletteAnimationLive.hpp"
#include "Render/RoomDrawLive.hpp"
#include "Render/UiPacketsLive.hpp"
#include "State/Timers.hpp"

using VS::Core::Gte::MATRIX;
using VS::Core::Gte::RotAverage4;
using VS::Core::Gte::SetRotMatrix;
using VS::Core::Gte::SetTransMatrix;
using VS::Core::Gte::SVECTOR;

namespace {
using VS::Field::kMovingPlatformCapacity;
using VS::Field::MovingPlatform;
using VS::Field::MovingPlatformPose;
using Poses = std::array<MovingPlatformPose, kMovingPlatformCapacity>;
using ShadowCorners = decltype(VS::Field::MovingPlatformShadow::vertices);
constexpr std::size_t kShadowCornerCount = std::tuple_size_v<ShadowCorners>;
constexpr std::size_t kFrozenPaletteColors = 16;
using FreezePalette = std::array<std::uint16_t, kFrozenPaletteColors>;
// decomp: D_80068BFC rodata in func_8008E4DC.s; original16halfword CLUT.
constexpr FreezePalette FrozenPaletteValues() {
  constexpr FreezePalette kPalette{
      0x0010, 0x0001, 0x0865, 0x0C66, 0x0869, 0x0CA9, 0x088D, 0x10AD,
      0x0CB1, 0x14D1, 0x0CD5, 0x14F5, 0x0CF9, 0x113A, 0x199B, 0x21FC};
  return kPalette;
}
constexpr auto kFreezePalette = FrozenPaletteValues();

// D_80068BEC holds seven offsets; frame 7 means no bounce.
constexpr std::size_t kBounceOffsetCount = 7;
static_assert(std::tuple_size_v<decltype(VS::Field::kPlatformBounceOffsets)> ==
              kBounceOffsetCount);

// The current room's platforms; none when they are more than `capacity`.
std::span<MovingPlatform> PlatformRecords(
    std::size_t capacity = kMovingPlatformCapacity) {
  const std::span<MovingPlatform> platforms = VS::Field::CurrentRoomPlatforms();
  return platforms.size() <= capacity ? platforms : std::span<MovingPlatform>{};
}

MovingPlatform* PlatformRecord(int index,
                               std::size_t capacity = kMovingPlatformCapacity) {
  const auto records = PlatformRecords(capacity);
  return index >= 0 && static_cast<std::size_t>(index) < records.size()
             ? &records[static_cast<std::size_t>(index)]
             : nullptr;
}

// Whether `platforms`, taken at `generation`, are still the current room's:
// the hosts keep them across calls that may change the room.
bool CurrentPlatforms(std::span<const MovingPlatform> platforms,
                      std::uint64_t generation) {
  const std::span<const MovingPlatform> current =
      VS::Field::CurrentRoomPlatforms();
  return generation == VS::Field::LiveInteractionTargetDomain().generation &&
         current.data() == platforms.data() &&
         current.size() == platforms.size();
}

// The current room's geometry group states; a new room brings new ones.
std::span<const VS::Render::RoomGroupState> CurrentGroupStates() {
  const VS::Field::RoomInstance* const instance =
      VS::Field::CurrentRoomInstance();
  if (instance == nullptr) return {};
  return instance->group_states;
}

class LiveFreezeHost final : public VS::Field::MovingPlatformFreezeHost {
 public:
  bool HasPlatforms() const override { return !PlatformRecords().empty(); }
  void SetFreezeAppearance(bool enabled) override {
    static_cast<void>(
        VS::Field::SetLivePlatformFreezeAppearance(static_cast<int>(enabled)));
  }
};

class LivePlatformAppearanceHost final
    : public VS::Field::MovingPlatformAppearanceHost {
 public:
  explicit LivePlatformAppearanceHost(std::span<const MovingPlatform> records)
      : records_(records),
        generation_(VS::Field::LiveInteractionTargetDomain().generation) {}
  bool LoadPalette(bool frozen) override {
    constexpr std::size_t kOriginalPaletteOffset = 0x230;
    constexpr std::uint32_t kClutRow = 2;
    constexpr std::uint32_t kFirstColor = 0x30;
    if (!Valid()) return false;
    if (frozen) {
      return VS::Render::LoadLiveClutRow(kClutRow, kFirstColor, kFreezePalette);
    }
    if (VS::Field::roomPalettes == nullptr) return false;
    return VS::Render::LoadLiveClutRow(
        kClutRow, kFirstColor,
        std::span<const std::uint16_t>(
            VS::Field::roomPalettes + kOriginalPaletteOffset,
            kFrozenPaletteColors));
  }
  bool SwapGroupColors(std::uint8_t group) override {
    if (!Valid()) return false;
    VS::Field::LiveSwapRoomGeometryRedGreen(group);
    return Valid();
  }
  bool ToggleEffect(std::int32_t effect) override {
    if (!Valid()) return false;
    VS::Field::LiveToggleRoomEffectUpdates(effect);
    return Valid();
  }
  bool RefreshTint(VS::Field::MovingPlatformAppearanceState& state) override {
    if (!Valid()) return false;
    state.tint =
        static_cast<std::uint8_t>(VS::Field::isPlatformFreezeTintActive);
    return true;
  }
  bool StoreTint(std::uint8_t tint) override {
    if (!Valid()) return false;
    VS::Field::isPlatformFreezeTintActive = std::bit_cast<char>(tint);
    return true;
  }

 private:
  bool Valid() const { return CurrentPlatforms(records_, generation_); }
  std::span<const MovingPlatform> records_;
  std::uint64_t generation_;
};

class LivePlatformVisibilityHost final
    : public VS::Field::MovingPlatformVisibilityHost {
 public:
  LivePlatformVisibilityHost(std::span<MovingPlatform> platforms,
                             MovingPlatform& platform)
      : platform_(platform),
        platforms_(platforms),
        groups_(CurrentGroupStates()),
        generation_(VS::Field::LiveInteractionTargetDomain().generation) {}
  bool StoreHidden(bool hidden) override {
    if (!Valid()) return false;
    platform_.path.hidden = hidden;
    return true;
  }
  bool FindGeometryGroup() override {
    if (!Valid()) return false;
    group_ = VS::Field::PlatformGeometryGroup(platform_.record);
    return VS::Field::LiveFindRoomGeometryGroup(group_);
  }
  std::optional<bool> Hidden() const override {
    if (!Valid()) return std::nullopt;
    return platform_.path.hidden;
  }
  bool StoreGeometryHidden(bool hidden) override {
    if (!Valid()) return false;
    const auto stored = hidden ? VS::Field::LiveHideRoomGeometryGroup(group_)
                               : VS::Field::LiveShowRoomGeometryGroup(group_);
    return stored != 0 && Valid();
  }

 private:
  bool Valid() const {
    const auto groups = CurrentGroupStates();
    return CurrentPlatforms(platforms_, generation_) &&
           groups.data() == groups_.data() && groups.size() == groups_.size();
  }
  MovingPlatform& platform_;
  std::span<const MovingPlatform> platforms_;
  std::span<const VS::Render::RoomGroupState> groups_;
  std::uint64_t generation_;
  int group_ = 0;
};

class LivePlatformShadowHost final
    : public VS::Field::MovingPlatformShadowHost {
 public:
  explicit LivePlatformShadowHost(std::span<const MovingPlatform> records)
      : records_(records) {}
  void BeginView() override {
    const auto camera = VS::Render::LiveRoomCamera();
    MATRIX matrix{};
    VS::Core::Math::StoreMatrix(matrix, camera.view.rotation);
    matrix.t[0] = camera.view.translation.x;
    matrix.t[1] = camera.view.translation.y;
    matrix.t[2] = camera.view.translation.z;
    SetRotMatrix(&matrix);
    SetTransMatrix(&matrix);
  }
  VS::Field::MovingPlatformShadowSurface SurfaceFor(
      std::size_t index, const MovingPlatformPose& platform) override {
    constexpr int kFixedTileScale = 4096 * 128;
    constexpr int kFixedPositionScale = 4096;
    if (index >= records_.size() ||
        !VS::Field::LiveFindRoomGeometryGroup(
            VS::Field::PlatformGeometryGroup(records_[index].record))) {
      return {};
    }
    const auto* cell = VS::Field::LiveCollisionCellOrAbsent(
        platform.x / kFixedTileScale, platform.z / kFixedTileScale, 0);
    return {
        .geometry_present = true,
        .pit = cell->pit,
        .surface_kind = static_cast<std::uint8_t>(cell->surface_kind),
        .floor_height = static_cast<std::uint16_t>(
            VS::Field::LiveFloorHeightAt(platform.x / kFixedPositionScale,
                                         platform.z / kFixedPositionScale))};
  }
  std::int32_t Project(const VS::Field::MovingPlatformShadow& shadow) override {
    std::array<SVECTOR, kShadowCornerCount> vertices{};
    for (std::size_t index = 0; index < vertices.size(); ++index) {
      const auto& vertex = shadow.vertices[index];
      vertices[index] = {vertex.x, vertex.y, vertex.z, 0};
    }
    VS::Core::Gte::Word projection = 0;
    VS::Core::Gte::Word flags = 0;
    return static_cast<std::int32_t>(RotAverage4(
        &vertices[0], &vertices[1], &vertices[2], &vertices.back(), &screen_[0],
        &screen_[1], &screen_[2], &screen_.back(), &projection, &flags));
  }
  void Draw(const VS::Field::MovingPlatformShadow& shadow,
            std::int32_t depth) override {
    constexpr std::uint32_t kShadowColorCommand = 0x2A000000;
    constexpr std::uint32_t kShadowPacketLength = 5;
    constexpr int kSubtractiveTexturePage = 0x40;
    constexpr std::size_t kShadowPacketWords = 6;
    auto* entry = VS::Render::LiveFrameOrderingEntry(
        VS::Render::LiveOrderingBase::kScene, depth);
    VS::Render::LivePacketQueue queue(entry);
    if (!queue.CanEmit(kShadowPacketWords + VS::Render::kDrawModePacketWords)) {
      return;
    }
    const auto shade = static_cast<std::uint32_t>(shadow.shade);
    const std::array<std::uint32_t, kShadowPacketWords> packet{
        (queue.ChainLink() & VS::Render::kPacketLinkMask) |
            (kShadowPacketLength << VS::Render::kPacketLengthShift),
        kShadowColorCommand | shade | (shade << 8) | (shade << 16),
        static_cast<std::uint32_t>(screen_[0]),
        static_cast<std::uint32_t>(screen_[1]),
        static_cast<std::uint32_t>(screen_[2]),
        static_cast<std::uint32_t>(screen_.back())};
    if (queue.Emit(packet)) {
      VS::Render::AppendLiveTexturePage(kSubtractiveTexturePage, depth);
    }
  }

 private:
  std::span<const MovingPlatform> records_;
  std::array<VS::Core::Gte::Word, kShadowCornerCount> screen_{};
};

VS::Field::MovingPlatformMotionState MotionStateOf(
    const MovingPlatform& platform, std::size_t index) {
  return {.waypoint = platform.path,
          .bounce_frame = VS::Field::platformBounceFrames[index],
          .needs_rider = platform.record.needs_rider,
          .docked = platform.deck_cell.door};
}

class LivePlatformUpdateHost final
    : public VS::Field::MovingPlatformUpdateHost {
 public:
  explicit LivePlatformUpdateHost(std::span<MovingPlatform> records)
      : records_(records),
        generation_(VS::Field::LiveInteractionTargetDomain().generation) {}

  bool StoreRuntime(
      const VS::Field::MovingPlatformRuntimeState& state) override {
    if (!Valid()) return false;
    VS::Field::areMovingPlatformsPaused = state.paused;
    VS::Field::platformFreezeFrames = state.freeze_frames;
    return true;
  }

  bool RefreshFrame(VS::Field::MovingPlatformUpdateState& state) override {
    if (!Valid()) return false;
    state = {.runtime = {.paused = VS::Field::areMovingPlatformsPaused,
                         .freeze_frames = VS::Field::platformFreezeFrames},
             .tick_speed = VS::State::tickSpeed,
             .room_updates_paused = VS::Field::areRoomUpdatesPaused != 0,
             .platform_section_present = !records_.empty(),
             .frame_buffer_nonzero = VS::Render::frameBuf != 0,
             .freeze_tint_active = VS::Field::isPlatformFreezeTintActive != 0};
    return true;
  }

  bool SetFreezeAppearance(
      bool enabled, VS::Field::MovingPlatformUpdateState& state) override {
    if (!Valid()) return false;
    return VS::Field::SetLivePlatformFreezeAppearance(
               static_cast<int>(enabled)) &&
           RefreshFrame(state);
  }

  bool StorePlatform(
      std::size_t index,
      const VS::Field::MovingPlatformMotionState& state) override {
    if (!Valid() || index >= records_.size()) return false;
    MovingPlatform& platform = records_[index];
    platform.path = state.waypoint;
    platform.deck_cell.door = state.docked;
    VS::Field::platformBounceFrames[index] = state.bounce_frame;
    return true;
  }

  std::optional<bool> IsObstructed(
      const VS::Field::PlatformContact& candidate,
      VS::Field::MovingPlatformMotionState& state) override {
    if (candidate.platform_index < 0) return std::nullopt;
    const auto index = static_cast<std::size_t>(candidate.platform_index);
    if (!StorePlatform(index, state)) return std::nullopt;
    auto queries = VS::Field::CaptureLiveActorCollisionContext();
    SVECTOR point{candidate.x, candidate.height, candidate.z, 0};
    const bool blocked =
        VS::Field::LiveCheckPlatformActorObstruction(
            queries, candidate.platform_index + VS::Field::kFirstPlatformLayer,
            &point) != 0;
    if (!Valid()) return std::nullopt;
    state = MotionStateOf(records_[index], index);
    return blocked;
  }

  bool WriteGeometry(
      const VS::Field::MovingPlatformGeometryPlacement& placement) override {
    if (!Valid() || placement.platform_index >= records_.size()) return false;
    const int group = VS::Field::PlatformGeometryGroup(
        records_[placement.platform_index].record);
    if (placement.hide) {
      VS::Field::LiveHideRoomGeometryGroup(group);
    } else if (VS::Field::LiveSetRoomGeometryGroupPosition(
                   group, {placement.x, placement.y, placement.z})) {
      VS::Field::LiveShowRoomGeometryGroup(group);
    }
    return true;
  }

 private:
  bool Valid() const { return CurrentPlatforms(records_, generation_); }
  std::span<MovingPlatform> records_;
  std::uint64_t generation_;
};

std::span<const MovingPlatformPose> LivePlatforms(
    std::span<MovingPlatformPose> poses) {
  const auto records = PlatformRecords(poses.size());
  for (std::size_t index = 0; index < records.size(); ++index) {
    const VS::Field::MovingPlatformWaypointState& path = records[index].path;
    poses[index] = {.x = path.x,
                    .y = path.y,
                    .z = path.z,
                    .bounce_frame = VS::Field::platformBounceFrames[index],
                    .hidden = path.hidden};
  }
  return std::span<const MovingPlatformPose>(poses).first(records.size());
}

template <typename Lookup>
std::optional<VS::Field::PlatformContact> LiveContact(int support_layer,
                                                      Lookup lookup) {
  Poses poses{};
  const VS::Field::MovingPlatformRoom room{
      .platforms = LivePlatforms(poses),
      .bounce_offsets = std::span<const std::int16_t>(
          VS::Field::kPlatformBounceOffsets.data(), kBounceOffsetCount)};
  return lookup(room, support_layer);
}
}  // namespace

namespace VS::Field {
void DrawLiveMovingPlatformShadows() {
  const auto records =
      PlatformRecords(std::size(VS::Field::platformBounceFrames));
  std::vector<MovingPlatformPose> poses(records.size());
  LivePlatformShadowHost host(records);
  DrawMovingPlatformShadows(LivePlatforms(poses), host);
}

bool SetLivePlatformFreezeAppearance(std::int32_t requested) {
  MovingPlatformAppearanceState state{
      static_cast<std::uint8_t>(VS::Field::isPlatformFreezeTintActive)};
  if (state.tint == requested) return true;
  const std::span<const MovingPlatform> records = CurrentRoomPlatforms();
  std::vector<MovingPlatformAppearanceTarget> targets;
  targets.reserve(records.size());
  for (const MovingPlatform& platform : records) {
    targets.push_back(
        {PlatformGeometryGroup(platform.record), platform.record.freeze_tint});
  }
  std::optional<std::int32_t> effect;
  if (const auto& environment = CurrentRoomEnvironment();
      environment && environment->freeze_effect) {
    effect = static_cast<std::int32_t>(*environment->freeze_effect);
  }
  LivePlatformAppearanceHost host(records);
  return SetPlatformFreezeAppearance(state, requested, targets, effect, host);
}

void InitializeLiveMovingPlatforms() {
  const auto records =
      PlatformRecords(std::size(VS::Field::platformBounceFrames));
  std::vector<MovingPlatformPose> poses(records.size());
  const auto initialization = InitializeMovingPlatforms(
      {.platforms = LivePlatforms(poses), .bounce_offsets = {}},
      std::bit_cast<std::uint16_t>(
          VS::Field::entranceDoorRecord.tile_location));
  VS::Field::areMovingPlatformsPaused = initialization.runtime.paused;
  VS::Field::platformFreezeFrames = initialization.runtime.freeze_frames;
  VS::Field::isPlatformFreezeTintActive =
      static_cast<char>(initialization.freeze_tint_active);
  std::copy(initialization.bounce_frames.begin(),
            initialization.bounce_frames.end(),
            VS::Field::platformBounceFrames.begin());
  for (const auto& placement : initialization.geometry) {
    const int group =
        PlatformGeometryGroup(records[placement.platform_index].record);
    if (placement.hide) LiveHideRoomGeometryGroup(group);
    static_cast<void>(LiveSetRoomGeometryGroupPosition(
        group, {placement.x, placement.y, placement.z}));
  }
  if (initialization.entrance_platform) {
    static_cast<void>(
        ResetLiveMovingPlatformWaypoint(*initialization.entrance_platform, -1));
  }
}

std::vector<PlatformContact> CollectLiveMovingPlatformPositions() {
  const auto records =
      PlatformRecords(std::size(VS::Field::platformBounceFrames));
  std::vector<MovingPlatformPose> poses(records.size());
  return CollectMovingPlatformPositions(
      {.platforms = LivePlatforms(poses),
       .bounce_offsets = std::span<const std::int16_t>(
           VS::Field::kPlatformBounceOffsets.data(), kBounceOffsetCount)});
}

std::expected<MovingPlatformQueryInputs, std::string>
CaptureLiveMovingPlatformQueryInputs() {
  const auto records = PlatformRecords(std::size(platformBounceFrames));
  if (records.size() != CurrentRoomPlatforms().size()) {
    return std::unexpected("the room's platforms exceed their capacity");
  }
  MovingPlatformQueryInputs inputs;
  inputs.platforms.resize(records.size());
  static_cast<void>(LivePlatforms(inputs.platforms));
  inputs.bounce_offsets.assign(kPlatformBounceOffsets.begin(),
                               kPlatformBounceOffsets.end());
  inputs.target_waypoints.reserve(records.size());
  inputs.dwell_ticks.reserve(records.size());
  for (std::size_t index = 0; index < records.size(); ++index) {
    inputs.target_waypoints.push_back(
        LiveMovingPlatformTargetWaypoint(static_cast<int>(index)));
    inputs.dwell_ticks.push_back(
        LiveMovingPlatformDwellTicks(static_cast<int>(index)));
  }
  return inputs;
}

bool UpdateLiveMovingPlatforms() {
  const auto records =
      PlatformRecords(std::size(VS::Field::platformBounceFrames));
  if (records.size() != CurrentRoomPlatforms().size()) return false;
  LivePlatformUpdateHost host(records);
  MovingPlatformUpdateState state;
  if (!host.RefreshFrame(state)) return false;
  std::vector<MovingPlatformMotionRecord> platforms(records.size());
  for (std::size_t index = 0; index < records.size(); ++index) {
    platforms[index] = {.state = MotionStateOf(records[index], index),
                        .waypoints = records[index].waypoints,
                        .velocities = records[index].segments};
  }
  return UpdateMovingPlatforms(
      state, platforms,
      std::span<const std::int16_t>(VS::Field::kPlatformBounceOffsets.data(),
                                    kBounceOffsetCount),
      host);
}

std::optional<MovingPlatformWaypoint> LiveMovingPlatformTargetWaypoint(
    int index) {
  const MovingPlatform* platform =
      PlatformRecord(index, std::size(VS::Field::platformBounceFrames));
  if (platform == nullptr) return std::nullopt;
  const auto selection = MovingPlatformTargetWaypoint(
      platform->path.current_waypoint, platform->waypoints);
  return selection ? std::optional<MovingPlatformWaypoint>(selection->point)
                   : std::nullopt;
}

bool SetLiveMovingPlatformActor(int platform_index, std::int32_t rider) {
  MovingPlatform* platform = PlatformRecord(platform_index);
  if (platform == nullptr) return false;
  const auto index = static_cast<std::size_t>(platform_index);
  MovingPlatformControlState state{
      .rider_actor = platform->path.rider_actor,
      .bounce_frame = VS::Field::platformBounceFrames[index],
      .waiting = platform->path.waiting,
      .motion_ticks = platform->path.motion_ticks};
  SetMovingPlatformActor(state, rider, VS::Field::platformFreezeFrames);
  platform->path.rider_actor = state.rider_actor;
  VS::Field::platformBounceFrames[index] = state.bounce_frame;
  return true;
}

bool ResetLiveMovingPlatformWaypoint(int platform_index,
                                     std::int32_t waypoint) {
  MovingPlatform* platform = PlatformRecord(
      platform_index, std::size(VS::Field::platformBounceFrames));
  if (platform == nullptr) return false;
  MovingPlatformWaypointState state = platform->path;
  // Only the path's own waypoints: a dock past them (dock 3 on a two-waypoint
  // path, which never docks) selects no waypoint.
  const std::size_t path_waypoints = std::min<std::size_t>(
      state.end_waypoint + 1U, platform->waypoints.size());
  if (!ResetMovingPlatformWaypoint(
          state, std::span(platform->waypoints).first(path_waypoints),
          waypoint)) {
    return false;
  }
  platform->path = state;
  constexpr std::int32_t kFixedPositionScale = 4096;
  static_cast<void>(LiveSetRoomGeometryGroupPosition(
      PlatformGeometryGroup(platform->record),
      {state.x / kFixedPositionScale, -(state.y / kFixedPositionScale),
       state.z / kFixedPositionScale}));
  return true;
}

void SetLiveMovingPlatformsPaused(std::int32_t paused) {
  MovingPlatformRuntimeState state{
      .paused = VS::Field::areMovingPlatformsPaused,
      .freeze_frames = VS::Field::platformFreezeFrames};
  SetMovingPlatformsPaused(state, paused);
  VS::Field::areMovingPlatformsPaused = state.paused;
}

bool FreezeLiveMovingPlatforms(std::int32_t freeze_frames) {
  MovingPlatformRuntimeState state{
      .paused = VS::Field::areMovingPlatformsPaused,
      .freeze_frames = VS::Field::platformFreezeFrames};
  LiveFreezeHost host;
  if (!FreezeMovingPlatforms(state, freeze_frames, host)) return false;
  VS::Field::platformFreezeFrames = state.freeze_frames;
  return true;
}

bool FreezeLiveRoomGimmicksTemporarily() {
  MovingPlatformRuntimeState state{
      .paused = VS::Field::areMovingPlatformsPaused,
      .freeze_frames = VS::Field::platformFreezeFrames};
  LiveFreezeHost host;
  if (!FreezeRoomGimmicksTemporarily(state, host)) return false;
  VS::Field::platformFreezeFrames = state.freeze_frames;
  return true;
}

bool SetLiveMovingPlatformVisibility(int platform_index,
                                     std::int32_t visibility) {
  const std::span<MovingPlatform> platforms = CurrentRoomPlatforms();
  if (platform_index < 0 ||
      static_cast<std::size_t>(platform_index) >= platforms.size()) {
    return false;
  }
  LivePlatformVisibilityHost host(
      platforms, platforms[static_cast<std::size_t>(platform_index)]);
  return SetMovingPlatformVisibility(visibility, host);
}

std::optional<std::uint16_t> LiveMovingPlatformDwellTicks(int platform_index) {
  const MovingPlatform* platform = PlatformRecord(platform_index);
  if (platform == nullptr) return std::nullopt;
  return MovingPlatformDwellTicks(
      MovingPlatformControlState{.waiting = platform->path.waiting,
                                 .motion_ticks = platform->path.motion_ticks});
}

std::optional<PlatformContact> LiveMovingPlatformPlacement(int support_layer) {
  return LiveContact(support_layer, MovingPlatformPlacement);
}

// decomp: BATTLE.PRG func_800A4A24 (src/BATTLE/BATTLE.PRG/3A1A0.c:1089).
std::optional<PlatformContact> FindLiveMovingPlatformById(int support_layer) {
  return LiveContact(support_layer, FindMovingPlatformById);
}
}  // namespace VS::Field

void VS::Field::InitializeMovingPlatformsEntry(void) {
  VS::Field::InitializeLiveMovingPlatforms();
}
void VS::Field::DrawMovingPlatformShadowsEntry(void) {
  VS::Field::DrawLiveMovingPlatformShadows();
}
void VS::Field::SetPlatformFreezeAppearanceEntry(int requested) {
  static_cast<void>(VS::Field::SetLivePlatformFreezeAppearance(requested));
}
void* VS::Field::MovingPlatformTargetWaypointEntry(int index) {
  MovingPlatform* platform =
      PlatformRecord(index, std::size(VS::Field::platformBounceFrames));
  if (platform == nullptr) return nullptr;
  const auto selection = VS::Field::MovingPlatformTargetWaypoint(
      platform->path.current_waypoint, platform->waypoints);
  return selection ? &platform->waypoints[selection->index] : nullptr;
}
int VS::Field::UpdateMovingPlatformsEntry(void) {
  static_cast<void>(VS::Field::UpdateLiveMovingPlatforms());
  return 0;
}
// decomp: BATTLE.PRG func_8008D2C0 (src/BATTLE/BATTLE.PRG/146C.c:16637)
// Its callers pass SVECTOR arrays: x, height, z and the platform index.
static_assert(sizeof(VS::Field::PlatformContact) == sizeof(SVECTOR));
int VS::Field::CollectMovingPlatformPositionsEntry(
    PlatformContact output_contacts[]) {
  if (output_contacts == nullptr) return 0;
  const auto contacts = VS::Field::CollectLiveMovingPlatformPositions();
  if (contacts.size() > VS::Field::kMovingPlatformCapacity) return 0;
  std::ranges::copy(contacts, output_contacts);
  return static_cast<int>(contacts.size());
}
int VS::Field::SetMovingPlatformActorEntry(int platform_index, int rider) {
  return VS::Field::SetLiveMovingPlatformActor(platform_index, rider);
}
void VS::Field::ResetMovingPlatformWaypointEntry(int platform_index,
                                                 int waypoint) {
  static_cast<void>(
      VS::Field::ResetLiveMovingPlatformWaypoint(platform_index, waypoint));
}
void VS::Field::SetMovingPlatformsPausedEntry(int paused) {
  VS::Field::SetLiveMovingPlatformsPaused(paused);
}
void VS::Field::FreezeMovingPlatformsEntry(int freeze_frames) {
  static_cast<void>(VS::Field::FreezeLiveMovingPlatforms(freeze_frames));
}
void VS::Field::FreezeRoomGimmicksTemporarilyEntry(void) {
  static_cast<void>(VS::Field::FreezeLiveRoomGimmicksTemporarily());
}
void VS::Field::SetMovingPlatformVisibilityEntry(int platform_index,
                                                 int visibility) {
  static_cast<void>(
      VS::Field::SetLiveMovingPlatformVisibility(platform_index, visibility));
}
unsigned int VS::Field::MovingPlatformDwellTicksEntry(int platform_index) {
  const auto ticks = VS::Field::LiveMovingPlatformDwellTicks(platform_index);
  return ticks ? static_cast<unsigned int>(*ticks)
               : std::numeric_limits<unsigned int>::max();
}
