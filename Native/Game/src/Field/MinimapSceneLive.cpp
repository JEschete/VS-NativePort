// Hand-maintained (tools/port/owned.csv).
#include "Field/MinimapSceneLive.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>

#include "Core/Log.hpp"
#include "Field/Doors.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/LoadedRoom.hpp"
#include "Field/Map.hpp"
#include "Field/MinimapScene.hpp"
#include "Field/RoomRendering.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/FieldText.hpp"
#include "Render/FrameProjection.hpp"
#include "Render/InterfaceArt.hpp"
#include "State/StateFlags.hpp"

namespace VS::Field {
namespace {
constexpr int kGeometryDepth = 5;
constexpr int kMarkerDepth = 4;
constexpr auto kDoorStateBase = offsetof(State::StateFlags, door_lock_states);
constexpr int kDoorPulseMask = 0x20;
constexpr std::uint16_t kLockUv = 0x98D8;
constexpr std::int16_t kLockSize = 8;
constexpr std::int16_t kCrossLength = 3;
constexpr int kMinimapDepth = 256;
static_assert(kDoorStateBase + UINT8_MAX < sizeof(State::StateFlags));

[[noreturn]] void Refuse(const char* reason) {
  Core::LogError("minimap", "{}", reason);
  throw std::runtime_error(reason);
}

class LiveMinimapRenderer final : public MinimapRenderer {
 public:
  LiveMinimapRenderer(const Core::Math::Transform3& view,
                      const Core::Math::PerspectiveProjection& projection,
                      std::optional<Render::ScreenRect> clip)
      : view_(view), projection_(projection), clip_(clip) {}

  void Begin(const MinimapPrimitiveCounts& counts) override {
    const auto geometry = counts.triangles + counts.quads + counts.lines;
    const auto available = Render::RemainingFieldDraws();
    if (geometry > available || counts.doors > (available - geometry) / 2) {
      Refuse("Minimap exceeds field capacity");
    }
    geometry_.reserve(geometry);
    markers_.reserve(counts.doors * 2);
  }

  MinimapScreenPoint Project(const MinimapVertex& vertex) override {
    const auto projected = Core::Math::ProjectVertex(
        view_, projection_, {vertex.x, vertex.y, vertex.z});
    const auto detail = Render::LiveTextureStability()
                            ? Render::ProjectedDetail(projected)
                            : Render::ProjectionDetail{};
    return {projected.screen_x, projected.screen_y, detail.dx, detail.dy};
  }

  bool IsDoorGateLocked(std::uint8_t gate) override {
    const auto* flags =
        reinterpret_cast<const unsigned char*>(&State::stateFlags);
    return flags[kDoorStateBase + gate] == 0;
  }

  void DrawTriangle(const MinimapTriangle& corners,
                    MinimapColor color) override {
    Geometry(corners, color);
  }
  void DrawQuad(const MinimapQuad& corners, MinimapColor color) override {
    Geometry(corners, color);
  }
  void DrawLine(MinimapScreenPoint from, MinimapScreenPoint to,
                MinimapColor color) override {
    Geometry(std::array{from, to}, color);
  }
  void DrawLockedDoor(MinimapScreenPoint position) override {
    const auto* field = Render::LiveFieldText();
    if (!field) Refuse("Missing minimap interface art");
    markers_.push_back(field->Art().Rectangle(
        {.palette = Render::InterfacePalette::kStatus, .uv = kLockUv},
        {position.x, position.y, kLockSize, kLockSize}));
    markers_.back().projection.fill({position.dx, position.dy, 0});
  }
  void DrawDoorCross(MinimapScreenPoint position, MinimapColor color) override {
    constexpr unsigned kGreenShift = 8;
    constexpr unsigned kBlueShift = 16;
    const auto rgb = color.red | (std::uint32_t{color.green} << kGreenShift) |
                     (std::uint32_t{color.blue} << kBlueShift);
    markers_.push_back(Render::SolidRectangle(
        {position.x, static_cast<std::int16_t>(position.y - 1), 1,
         kCrossLength},
        rgb));
    markers_.back().projection.fill({position.dx, position.dy, 0});
    markers_.push_back(
        Render::SolidRectangle({static_cast<std::int16_t>(position.x - 1),
                                position.y, kCrossLength, 1},
                               rgb));
    markers_.back().projection.fill({position.dx, position.dy, 0});
  }
  void Finish() override {
    // Only the room shapes shared the map scissor. Doors draw after the
    // display clip has been restored, in front of the frame.
    if ((!geometry_.empty() &&
         !Render::SubmitSceneOverlay(kGeometryDepth, geometry_)) ||
        (!markers_.empty() &&
         !Render::SubmitSceneOverlay(kMarkerDepth, markers_))) {
      Refuse("Field scene refused minimap");
    }
  }

 private:
  void Geometry(std::span<const MinimapScreenPoint> points,
                MinimapColor color) {
    auto& draw = geometry_.emplace_back();
    draw.material = {.semi_transparent = true,
                     .solid_blend = Render::BlendMode::kAverage,
                     .dither = false};
    draw.corner_count = static_cast<std::uint8_t>(points.size());
    draw.clip = clip_;
    for (std::size_t i = 0; i < points.size(); ++i) {
      const auto& point = points[i];
      draw.corners.at(i) = {point.x, point.y, color.red, color.green,
                            color.blue};
      draw.projection.at(i) = {point.dx, point.dy, 0};
    }
  }

  const Core::Math::Transform3 view_;
  const Core::Math::PerspectiveProjection projection_;
  const std::optional<Render::ScreenRect> clip_;
  std::vector<Render::DrawPolygon> geometry_;
  std::vector<Render::DrawPolygon> markers_;
};

void DrawScene(LiveMinimapRenderer& renderer) {
  const RoomInstance* instance = CurrentRoomInstance();
  if (instance == nullptr || instance->room.gameplay.minimap.empty()) {
    Refuse("Missing minimap scene");
  }
  DrawMinimapScene(instance->room.gameplay.minimap, instance->minimap_visited,
                   (roomAnimationTicks & kDoorPulseMask) != 0, renderer);
}

Render::DrawPolygon BorderLine(MinimapScreenPoint from, FrameColor a,
                               MinimapScreenPoint to, FrameColor b) {
  return {.material = {.gouraud = true,
                       .semi_transparent = true,
                       .solid_blend = Render::BlendMode::kAddQuarter,
                       .dither = true},
          .corner_count = Render::kFieldLineEndpoints,
          .corners = {{{from.x, from.y, a.red, a.green, a.blue},
                       {to.x, to.y, b.red, b.green, b.blue}}}};
}
}  // namespace

void DrawLiveMinimap(const MinimapLayout& layout) {
  const Core::Math::Transform3 view{
      .rotation = {.m = BuildMinimapRotation(layout.map_yaw)},
      .translation = {.z = kMinimapDepth}};
  auto projection = Render::LiveFrameProjection();
  projection.offset_x = Core::Math::ScreenOffsetFixed(layout.offset_x);
  projection.offset_y = Core::Math::ScreenOffsetFixed(layout.offset_y);
  const auto& area = layout.area;
  LiveMinimapRenderer renderer(
      view, projection,
      Render::ScreenRect{area.x, area.y, area.width, area.height});
  DrawScene(renderer);
}

void DrawLiveMinimapFrame(const MinimapFrameColors& colors) {
  constexpr MinimapScreenPoint kTopLeft{215, 155};
  constexpr MinimapScreenPoint kTopRight{313, 155};
  constexpr MinimapScreenPoint kBottomRight{313, 220};
  constexpr MinimapScreenPoint kBottomLeft{215, 220};
  const auto& [a, b, c, d] = colors.border;
  // The left edge precedes the three connected edges, including their
  // shared endpoints. Equal-depth submissions draw newest first.
  const std::array frame{BorderLine(kBottomRight, c, kBottomLeft, d),
                         BorderLine(kTopRight, b, kBottomRight, c),
                         BorderLine(kTopLeft, a, kTopRight, b),
                         BorderLine(kBottomLeft, colors.edge.front(), kTopLeft,
                                    colors.edge.back())};
  if (!Render::SubmitSceneOverlay(kGeometryDepth, frame)) {
    Core::LogWarn("field", "Field scene refused minimap frame");
  }
}

void DrawLiveMinimapScene(const Core::Math::Transform3& view,
                          const Core::Math::PerspectiveProjection& projection) {
  LiveMinimapRenderer renderer(view, projection, std::nullopt);
  DrawScene(renderer);
}

std::optional<SceneRoomAddress> LiveCurrentSceneRoomAddress() {
  const RoomInstance* instance = CurrentRoomInstance();
  if (instance == nullptr) return std::nullopt;
  return CurrentSceneRoomAddress(instance->room.gameplay.minimap);
}

}  // namespace VS::Field

int VS::Field::SceneDoorIdEntry(int door_index) {
  const RoomInstance* instance = CurrentRoomInstance();
  if (instance == nullptr) return -1;
  const auto id =
      VS::Field::SceneDoorId(instance->room.gameplay.minimap, door_index);
  return id ? static_cast<int>(*id) : -1;
}

void VS::Field::MarkEntranceDoorOnSceneMapEntry(int door_index) {
  VS::Field::enteredDoorId =
      std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(door_index));
  RoomInstance* instance = CurrentRoomInstance();
  if (instance == nullptr) return;
  static_cast<void>(VS::Field::MarkEntranceDoorOnSceneMap(
      instance->room.gameplay.minimap, door_index));
}
