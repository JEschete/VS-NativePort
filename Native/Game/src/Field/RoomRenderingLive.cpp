// Hand-maintained (tools/port/owned.csv).
#include "Field/RoomRenderingLive.hpp"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "Battle/AbilityState.hpp"
#include "Battle/Actor.hpp"
#include "Battle/ActorMarkersLive.hpp"
#include "Battle/HudLayout.hpp"
#include "Content/RoomNavigation.hpp"
#include "Core/Log.hpp"
#include "Field/CameraLiveState.hpp"
#include "Field/EnvironmentLive.hpp"
#include "Field/GimmickAnimationQueueLive.hpp"
#include "Field/GimmickResourcesLive.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/LoadedRoom.hpp"
#include "Field/Minimap.hpp"
#include "Field/MinimapSceneLive.hpp"
#include "Field/Mpd.hpp"
#include "Field/PlatformPlacementLive.hpp"
#include "Field/Room.hpp"
#include "Field/RoomEffectsLive.hpp"
#include "Field/RoomLoadingLive.hpp"
#include "Field/RoomRenderingLiveState.hpp"
#include "Field/RoomStateLive.hpp"
#include "Field/RoomTriggerMarkersLive.hpp"
#include "Input/ControllerLive.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/Palette.hpp"
#include "Render/PaletteAnimationLive.hpp"
#include "Render/Render.hpp"
#include "Render/RoomDrawLive.hpp"
#include "State/Timers.hpp"

// decomp: D_800F190C (D_800F190C@BATTLE/BATTLE.PRG)
int VS::Field::isFieldRenderingEnabled;
// decomp: D_800F1BA4 (D_800F1BA4@BATTLE/BATTLE.PRG)
std::uint16_t VS::Field::areRoomUpdatesPaused;
// decomp: D_800F1BA8 (D_800F1BA8@BATTLE/BATTLE.PRG)
std::uint16_t* VS::Field::roomPalettes;
// decomp: D_800F1BB0 (D_800F1BB0@BATTLE/BATTLE.PRG)
VS::Field::RoomTintRecord VS::Field::roomTint;

namespace {
// The original's layout (146C.c:168).
constexpr std::size_t kRoomTintBytes = 8;
}  // namespace

static_assert(sizeof(VS::Field::RoomTintRecord) == kRoomTintBytes);

namespace VS::Field {
namespace {
constexpr const char* kChannel = "field";
constexpr std::uint32_t kViewFacingMask = 0xFF;

std::uint64_t refusedCalls = 0;

// True on the 1st, 2nd, 4th, 8th... occurrence, to keep repeated
// diagnostics readable.
[[nodiscard]] bool ShouldReport(std::uint64_t& count) {
  return std::has_single_bit(++count);
}

void RefuseCall(std::string_view entry, std::string_view reason) {
  if (ShouldReport(refusedCalls)) {
    VS::Core::LogWarn(kChannel, "{} refused: {} ({} refusals)", entry, reason,
                      refusedCalls);
  }
}

[[nodiscard]] VS::Render::FrameScratch& Scratch() {
  return VS::Render::FrameScratchpad();
}

// The room instance's geometry group states, or none outside a room.
[[nodiscard]] std::span<Render::RoomGroupState> GroupStates() {
  VS::Field::RoomInstance* const instance = VS::Field::CurrentRoomInstance();
  if (instance == nullptr) return {};
  return instance->group_states;
}

// The room instance's view occlusion records, or none outside a room.
[[nodiscard]] std::span<const VS::Content::RoomViewOcclusion> ViewOcclusion() {
  const VS::Field::RoomInstance* const instance =
      VS::Field::CurrentRoomInstance();
  if (instance == nullptr) return {};
  return instance->room.navigation.view_occlusion;
}

// The 1024 colours RoomStateLive.cpp allocates, or none before a session.
[[nodiscard]] std::span<std::uint16_t> RoomPalettes() {
  if (roomPalettes == nullptr) {
    return {};
  }
  return {roomPalettes, kRoomPaletteColors};
}

[[nodiscard]] RoomTintState LoadTint() {
  return RoomTintState{.parameters = {.red = roomTint.red,
                                      .green = roomTint.green,
                                      .blue = roomTint.blue,
                                      .strength = roomTint.strength},
                       .active = roomTint.is_active != 0};
}

void StoreTint(const RoomTintState& tint) {
  roomTint.red = tint.parameters.red;
  roomTint.green = tint.parameters.green;
  roomTint.blue = tint.parameters.blue;
  roomTint.strength = tint.parameters.strength;
  roomTint.is_active = static_cast<std::int16_t>(tint.active ? 1 : 0);
}

class LiveGeometryHost final : public RoomGeometryHost {
 public:
  explicit LiveGeometryHost(const RoomInstance* instance)
      : instance_(instance) {}

  bool GeometryValid() override {
    return instance_ != nullptr && instance_->group_states.size() ==
                                       instance_->room.geometry.groups.size();
  }
  void DrawGroups() override {
    if (instance_ == nullptr) return;
    const auto* textures =
        instance_->definition ? &LiveRoomTextures() : nullptr;
    first_draw_ = Render::FieldDrawCount();
    Render::DrawLiveRoomGeometry(instance_->room.geometry.groups,
                                 instance_->group_states, roomGeometryDrawMode,
                                 textures);
    end_draw_ = Render::FieldDrawCount();
  }
  // decomp: BATTLE.PRG func_8008B1FC (src/BATTLE/BATTLE.PRG/146C.c:15801)
  // bracketed the room's packets with the primitive cursor (D_800F1CC0,
  // D_800F1BB8) and passed that range to the tint post-pass func_80098D6C;
  // the room's typed draws are bracketed by their indices in the frame's draw
  // list instead.
  void TintDrawnPrimitives(const Render::RoomTint& tint) override {
    Render::TintLiveRoomGeometry(first_draw_, end_draw_, tint);
  }

 private:
  const RoomInstance* instance_;
  std::size_t first_draw_ = 0;
  std::size_t end_draw_ = 0;
};

class LiveSceneHost final : public RoomSceneHost {
 public:
  int TickSpeed() override { return VS::State::tickSpeed; }
  bool RoomUpdatesPaused() override { return areRoomUpdatesPaused != 0; }
  void DrawTriggerMarkers() override { DrawLiveRoomTriggerMarkers(); }
  void DrawActorMarkers() override { VS::Battle::LiveDrawActorMarkers(); }
  void UpdateGimmickAnimations() override {
    UpdateGimmickAnimationQueueEntry();
  }
  void UpdateRoomEffects() override { LiveUpdateRoomEffects(); }
  void DrawPlatformShadows() override { DrawLiveMovingPlatformShadows(); }
  void UpdateWeather() override { LiveUpdateRoomWeather(); }
  // 146C.c:15791 compares isLoaded and displayFlag as one halfword to 0x101.
  bool RoomShown() override {
    const RoomDisplay display = LiveRoomDisplay();
    return display.loaded && display.displayed;
  }
  bool HasGeometry() override {
    const RoomInstance* const instance = CurrentRoomInstance();
    return instance != nullptr && !instance->room.geometry.groups.empty();
  }
  int CameraYaw() override {
    return static_cast<int>(Scratch().camera.angles.vy);
  }
  void SetViewFacing(std::uint8_t mask) override {
    std::uint32_t& facing = Scratch().first_person_view_facing;
    facing = (facing & ~kViewFacingMask) | mask;
  }
  void DrawGeometry() override { LiveDrawRoomGeometry(); }
  MinimapSettings Minimap() override {
    const RoomInstance* instance = CurrentRoomInstance();
    return MinimapSettings{
        .shown = (VS::Input::LiveSettings().simple_map & 1) != 0,
        .framed = (VS::Input::LiveSettings().simple_map & 2) != 0,
        .has_scene =
            instance != nullptr && !instance->room.gameplay.minimap.empty()};
  }
  bool MinimapVisible() override { return isMinimapVisible != 0; }
  std::int16_t MinimapSlideFrame() override { return minimapSlideFrame; }
  void SetMinimapSlideFrame(std::int16_t frame) override {
    minimapSlideFrame = frame;
  }
  void DrawMinimap(const MinimapLayout& layout) override {
    const auto first = Render::FieldDrawCount();
    DrawLiveMinimap(layout);
    Battle::LiveHudEditor().Place(Battle::HudItem::kMap, first);
  }
  bool WeaponDrawn() override {
    return VS::Battle::characterState != nullptr &&
           VS::Battle::characterState->weapon_drawn == 1;
  }
  int BorderPulsePhase() override { return minimapBorderPulsePhase; }
  void SetBorderPulsePhase(int phase) override {
    minimapBorderPulsePhase = phase;
  }
  void DrawMinimapFrame(const MinimapFrameColors& colors) override {
    const auto first = Render::FieldDrawCount();
    DrawLiveMinimapFrame(colors);
    Battle::LiveHudEditor().Place(Battle::HudItem::kMap, first);
  }
};

class LivePaletteHost final : public RoomPaletteHost {
 public:
  void UploadClutRow(std::span<const std::uint16_t> colors, int row) override {
    Render::LoadLiveClutColors(colors.data(), static_cast<std::uint32_t>(row),
                               0, static_cast<std::uint32_t>(colors.size()));
  }
  void SetGimmickPalettes(std::span<std::uint16_t> palettes) override {
    static_cast<void>(SetLiveGimmickPaletteTable(std::as_bytes(palettes)));
  }
};
}  // namespace

RoomRenderState LiveRoomRenderState() {
  return RoomRenderState{
      .field_rendering_enabled = isFieldRenderingEnabled != 0,
      .updates_paused = areRoomUpdatesPaused != 0,
      .tint = LoadTint()};
}

void LiveSetFieldRenderingEnabled(int enabled) {
  RoomRenderState state = LiveRoomRenderState();
  SetFieldRenderingEnabled(state, enabled != 0);
  isFieldRenderingEnabled = state.field_rendering_enabled ? 1 : 0;
}

void LiveDrawRoomScene() {
  LiveSceneHost host;
  DrawRoomScene(host);
}

void LiveDrawRoomGeometry() {
  LiveGeometryHost host(CurrentRoomInstance());
  static_cast<void>(DrawRoomGeometry(LoadTint(), host));
}

void LiveAdvanceRoomAnimationClock() {
  VS::Field::roomAnimationTicks = AdvanceRoomAnimationClock(
      areRoomUpdatesPaused != 0, VS::Field::roomAnimationTicks,
      VS::State::tickSpeed);
}

void LiveSetRoomRenderingEnabled(int enabled) {
  RoomDisplay display = LiveRoomDisplay();
  if (SetRoomRenderingEnabled(display, enabled != 0)) {
    LiveStoreRoomDisplayed(display.displayed);
  }
}

void LiveCopyZonePaletteRow(const void* colors, int row, int first, int count) {
  if (count < 0) {
    RefuseCall("Zone palette row copy", "negative colour count");
    return;
  }
  if (count > 0 && colors == nullptr) {
    RefuseCall("Zone palette row copy", "null colours");
    return;
  }
  const std::span<std::uint16_t> palettes = RoomPalettes();
  if (palettes.empty()) {
    RefuseCall("Zone palette row copy", "no room palettes");
    return;
  }
  const std::span<const std::uint16_t> source{
      static_cast<const std::uint16_t*>(colors),
      static_cast<std::size_t>(count)};
  static_cast<void>(CopyZonePaletteRow(palettes, source, row, first));
}

void LiveUploadRoomPalettes() {
  LivePaletteHost host;
  static_cast<void>(UploadRoomPalettes(RoomPalettes(), host));
}

void LiveSetRoomTint(const VS::Render::ColorCode* color, int strength) {
  if (color == nullptr) {
    RefuseCall("Room tint", "null colour");
    return;
  }
  RoomTintState tint = LoadTint();
  SetRoomTint(
      tint,
      TintColor{.red = color->red, .green = color->green, .blue = color->blue},
      strength);
  StoreTint(tint);
}

void LiveClearRoomTint() {
  RoomTintState tint = LoadTint();
  ClearRoomTint(tint);
  StoreTint(tint);
}

void LiveSetRoomAnimationsPaused(int paused) {
  RoomRenderState state = LiveRoomRenderState();
  SetRoomAnimationsPaused(state, paused != 0);
  areRoomUpdatesPaused = static_cast<std::uint16_t>(state.updates_paused);
}

int LiveApplyCameraGeometryOcclusion(int tile_x, int tile_z, int floor_layer,
                                     int distance_mode) {
  const OcclusionQuery query{
      .tile_x = tile_x,
      .tile_z = tile_z,
      .floor_layer = floor_layer,
      .distance_mode = distance_mode,
      .camera_yaw = static_cast<int>(Scratch().camera.angles.vy)};
  return ApplyCameraGeometryOcclusion(GroupStates(), ViewOcclusion(), query)
             ? 1
             : 0;
}

void LiveClearGeometryOcclusion() { ClearGeometryOcclusion(GroupStates()); }
}  // namespace VS::Field
