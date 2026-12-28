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
#include "Core/Log.hpp"
#include "Field/CameraLiveState.hpp"
#include "Field/CollisionMapLive.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/LoadedRoom.hpp"
#include "Field/RoomLoading.hpp"
#include "Field/RoomLoadingLive.hpp"
#include "Field/RoomTriggerMarkers.hpp"
#include "Field/TriggerMarkers.hpp"
#include "Render/RoomDrawLive.hpp"
#include "Render/RoomTextures.hpp"
#include "State/StateFlags.hpp"
#include "State/Timers.hpp"

namespace {
constexpr std::size_t kMarkerRecordBytes = 116;
constexpr int kTextureLeft = 384;
constexpr int kTextureTop = 128;
constexpr int kReducedLeft = 320;
constexpr int kReducedTop = 64;
constexpr int kResidentMaterialOffset = 11;

void CopyFrame(const VS::Render::ScreenRect& area, int left, int top) {
  if (area.width <= 0 || area.height <= 0) {
    VS::Core::LogWarn("field", "Empty trigger-marker frame");
    return;
  }
  const auto copied = VS::Field::LiveRoomTextures().Copy(
      {static_cast<std::int16_t>(area.x + VS::Field::kZoneTextureColumnShift),
       static_cast<std::int16_t>(area.y - VS::Field::kZoneTextureLineShift),
       static_cast<std::uint16_t>(area.width),
       static_cast<std::uint16_t>(area.height)},
      left, top);
  if (!copied) {
    VS::Core::LogError("field", "Trigger-marker frame refused: {}",
                       copied.error());
  }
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
    CopyFrame(VS::Field::triggerMarkerTextureSource, kTextureLeft, kTextureTop);
    // The historical "palette" strip is the half-resolution image.
    CopyFrame(VS::Field::triggerMarkerPaletteSource, kReducedLeft, kReducedTop);
  }

  // The quad moves so its first corner sits on the placement, keeps its
  // shape, takes the placement's shade at every corner and draws through the
  // camera view itself (the group's origin and angles are not applied).
  void DrawMarker(const VS::Field::TriggerMarkerPlacement& placement) override {
    std::optional<VS::Content::RoomGeometryGroup> group = MarkerGroup();
    if (!group) return;
    VS::Content::RoomPolygon& quad = group->quads.front();
    // Unlike converted room geometry, the resident definition is relocated.
    quad.texture_page =
        static_cast<std::uint16_t>(quad.texture_page - kResidentMaterialOffset);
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
        VS::Render::LiveRoomCamera().view, VS::Field::roomGeometryDrawMode,
        &VS::Field::LiveRoomTextures()));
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
