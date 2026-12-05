// Hand-maintained (tools/port/owned.csv).
#include "Field/RoomTriggerMarkersLive.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "Content/ModuleData.hpp"
#include "Content/RoomGeometry.hpp"
#include "Field/CameraLiveState.hpp"
#include "Field/CollisionMapLive.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/LoadedRoom.hpp"
#include "Field/RoomTriggerMarkers.hpp"
#include "Field/TriggerMarkers.hpp"
#include "Render/RoomDrawLive.hpp"
#include "Render/UiPrimitives.hpp"
#include "State/StateFlags.hpp"
#include "State/Timers.hpp"

using VS::Legacy::MoveImage;
using VS::Legacy::RECT;
using VS::Legacy::setRECT;

namespace {
constexpr std::size_t kMarkerRecordBytes = 116;
constexpr int kMarkerTextureTargetX = 64;
constexpr int kMarkerTextureTargetY = 384;
constexpr int kMarkerPaletteTargetY = 320;

RECT ToRect(const VS::Render::ScreenRect& area) {
  RECT rect{};
  setRECT(&rect, area.x, area.y, area.width, area.height);
  return rect;
}
}  // namespace

// VS::Content::battleTriggerMarkerBytes is the complete D_800E8548 definition
// from BATTLE.PRG:0x7FD48, loaded by Content: a room geometry section with one
// group holding one quad.
static_assert(sizeof(VS::Content::battleTriggerMarkerBytes) ==
              kMarkerRecordBytes);

namespace {
// The marker's group, decoded from the resident definition on every draw so a
// rewritten definition takes effect at once; nothing unless it holds exactly
// one group with one quad and no triangles.
std::optional<VS::Content::RoomGeometryGroup> MarkerGroup() {
  auto decoded = VS::Content::DecodeRoomGeometrySection(
      std::as_bytes(std::span(VS::Content::battleTriggerMarkerBytes)));
  if (!decoded || decoded->records.groups.size() != 1) return std::nullopt;
  VS::Content::RoomGeometryGroup& group = decoded->records.groups.front();
  if (!group.triangles.empty() || group.quads.size() != 1) return std::nullopt;
  return std::move(group);
}

class LiveTriggerMarkerRenderer final
    : public VS::Field::RoomTriggerMarkerRenderer {
 public:
  [[nodiscard]] std::uint16_t FloorHeightCode(int world_x,
                                              int world_z) override {
    return static_cast<std::uint16_t>(
        VS::Field::LiveFloorHeightAt(world_x, world_z));
  }

  void ShowAnimationFrame(
      const VS::Field::TriggerMarkerAnimationFrame& frame) override {
    VS::Field::triggerMarkerTextureSource.x = frame.texture_x;
    VS::Field::triggerMarkerPaletteSource.x = frame.palette_x;
    RECT texture = ToRect(VS::Field::triggerMarkerTextureSource);
    RECT palette = ToRect(VS::Field::triggerMarkerPaletteSource);
    MoveImage(&texture, kMarkerTextureTargetX, kMarkerTextureTargetY);
    MoveImage(&palette, 0, kMarkerPaletteTargetY);
  }

  // The quad moves so its first corner sits on the placement, keeps its
  // shape, takes the placement's shade at every corner and draws through the
  // camera view itself (the group's origin and angles are not applied).
  void DrawMarker(const VS::Field::TriggerMarkerPlacement& placement) override {
    std::optional<VS::Content::RoomGeometryGroup> group = MarkerGroup();
    if (!group) return;
    VS::Content::RoomPolygon& quad = group->quads.front();
    const VS::Content::RoomVector base = quad.corners.front();
    const VS::Content::RoomVector target{placement.corner_x, placement.corner_y,
                                         placement.corner_z};
    for (VS::Content::RoomVector& corner : quad.corners) {
      for (std::size_t axis = 0; axis < corner.size(); ++axis) {
        corner.at(axis) += target.at(axis) - base.at(axis);
      }
    }
    quad.colors.fill(VS::Content::RoomColor{
        .r = placement.shade, .g = placement.shade, .b = placement.shade});
    static_cast<void>(VS::Render::DrawLiveRoomGroup(
        *group, VS::Render::InitialRoomGroupState(*group),
        VS::Render::LiveRoomCamera().view, VS::Field::roomGeometryDrawMode));
  }
};
}  // namespace

namespace VS::Field {
void DrawLiveRoomTriggerMarkers() {
  RoomInstance* const room = CurrentRoomInstance();
  if (room == nullptr) return;
  std::vector<FloorTrigger>& records = room->floor_triggers;
  std::vector<FloorTriggerMarker> triggers;
  triggers.reserve(records.size());
  // A converted room's tiles fit 16 bits, as its validation
  // (Content::ValidateRoom) checks before the room loads.
  for (const FloorTrigger& record : records) {
    triggers.push_back(
        FloorTriggerMarker{static_cast<std::int16_t>(record.record.tile.x),
                           static_cast<std::int16_t>(record.record.tile.z),
                           TriggerKind(record.record), record.activation != 0,
                           record.marker_fade});
  }
  const TriggerMarkerFrame frame{
      VS::State::tickSpeed,
      VS::State::stateFlags.floor_traps_disabled_20 != 0 ||
          VS::State::stateFlags.floor_traps_disabled_40 != 0,
      VS::Field::roomAnimationTicks};
  TriggerMarkerAnimation animation{VS::Field::triggerMarkerFrameTicks};
  LiveTriggerMarkerRenderer renderer;
  DrawRoomTriggerMarkers(triggers, frame, animation, renderer);
  VS::Field::triggerMarkerFrameTicks = animation.pending_ticks;
  for (std::size_t index = 0; index < records.size(); ++index) {
    records[index].marker_fade = triggers[index].fade;
  }
}

void DrawLiveRoomTriggerMarker(int world_x, int world_z, std::int16_t height,
                               std::uint32_t brightness) {
  LiveTriggerMarkerRenderer renderer;
  DrawRoomTriggerMarker(world_x, world_z, height, brightness, renderer);
}
}  // namespace VS::Field
