// Hand-maintained (tools/port/owned.csv).
#include "Menu/MapDrawingLive.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include "Core/Log.hpp"
#include "Core/Math/Matrix.hpp"
#include "Core/Math/Projection.hpp"
#include "Core/Math/Records.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Field/Doors.hpp"
#include "Field/Gimmicks.hpp"
#include "Menu/AreaScene.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/TextBoxes.hpp"
#include "Menu/Map.hpp"
#include "Menu/MapDrawing.hpp"
#include "Menu/MapLoading.hpp"
#include "Menu/MapMarkersLive.hpp"
#include "Menu/TextBoxStateLive.hpp"
#include "Render/DepthCueLive.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/FieldText.hpp"
#include "Render/FrameProjection.hpp"
#include "Render/GameFontLive.hpp"
#include "Render/InterfaceArt.hpp"
#include "Render/Render.hpp"
#include "Render/RoomDrawLive.hpp"
#include "State/StateFlags.hpp"

using VS::Core::Math::CVECTOR;

namespace VS::Menu::map {
namespace {
// The state flags' map_paling bytes.
constexpr int kMapPalingScenes = 32;
constexpr int kBackdropSlot = 7;
constexpr int kLegendSlot = 6;
// The legend's slide starts and stops here (uiXOffset).
constexpr int kHiddenLegendOffset = -128;

static_assert(std::size(VS::State::StateFlags{}.map_paling) ==
              kMapPalingScenes);

std::uint64_t refusedCalls = 0;
RoomWorkspace roomWorkspace{};

void Refuse(std::string_view call, std::string_view reason) {
  if (std::has_single_bit(++refusedCalls)) {
    VS::Core::LogWarn("menu", "map drawing: {} refused: {} ({} refusals)", call,
                      reason, refusedCalls);
  }
}

void Emit(std::string_view call, int depth, const Render::DrawPolygon& draw) {
  if (!Render::SubmitSceneOverlay(depth, std::span(&draw, 1))) {
    Refuse(call, "field scene refused geometry");
  }
}

Render::DrawCorner Corner(ScreenPoint point, Rgb color) {
  return {point.x, point.y, color.r, color.g, color.b};
}

template <typename Face>
Render::DrawPolygon ShadedFace(const Face& face) {
  Render::DrawPolygon draw{
      .material = {.gouraud = true,
                   .solid_blend = Render::BlendMode::kAverage,
                   .dither = true},
      .corner_count = static_cast<std::uint8_t>(face.corners.size())};
  for (std::size_t i = 0; i < face.corners.size(); ++i) {
    draw.corners.at(i) = Corner(face.corners.at(i), face.colors.at(i));
  }
  return draw;
}

Render::DrawPolygon ShadedEdge(const RoomEdge& edge) {
  return {.material = {.gouraud = true,
                       .semi_transparent = edge.semi_transparent,
                       .solid_blend = Render::BlendMode::kAddQuarter,
                       .dither = true},
          .corner_count = Render::kFieldLineEndpoints,
          .corners = {Corner(edge.from, edge.from_color),
                      Corner(edge.to, edge.to_color)}};
}

[[nodiscard]] std::span<const MapLabel> Labels() {
  return AreaMap().map_labels;
}

void StoreCompassBounds(const CompassCorners& corners) {
  std::ranges::copy(corners, AreaMap().compass_bounds.begin());
}

// Projects through the map's own camera and the shared projection, which the
// rooms' host centres before they are drawn.
class LiveRoomHost final : public RoomDrawHost {
 public:
  explicit LiveRoomHost(const Core::Math::Transform3& camera)
      : camera_(camera), projection_(VS::Render::LiveFrameProjection()) {}

  Projection Project(const RoomVertex& vertex) override {
    const Core::Math::PerspectiveVertex projected = Core::Math::ProjectVertex(
        camera_, projection_, {.x = vertex.x, .y = vertex.y, .z = vertex.z});
    return {.screen = {.x = projected.screen_x, .y = projected.screen_y},
            .depth = projected.QuarterDepth(),
            .interpolation = projected.ir0};
  }

  Rgb DepthCue(const Rgb& color, std::int32_t interpolation) override {
    const CVECTOR input{.r = color.r, .g = color.g, .b = color.b, .cd = 0};
    CVECTOR output{};
    Render::ApplyLiveDepthCueColor(&input, interpolation, &output);
    return {.r = output.r, .g = output.g, .b = output.b};
  }

  void AddTriangle(const RoomTriangle& triangle, std::int32_t depth) override {
    Emit(kCall, depth, ShadedFace(triangle));
  }

  void AddQuad(const RoomQuad& quad, std::int32_t depth) override {
    Emit(kCall, depth, ShadedFace(quad));
  }

  void AddEdge(const RoomEdge& edge, std::int32_t depth) override {
    Emit(kCall, depth, ShadedEdge(edge));
  }

  void AddTile(const RoomTile& tile, std::int32_t depth) override {
    constexpr unsigned kGreen = 8;
    constexpr unsigned kBlue = 16;
    const auto rgb = tile.color.r | (std::uint32_t{tile.color.g} << kGreen) |
                     (std::uint32_t{tile.color.b} << kBlue);
    Emit(kCall, depth,
         Render::SolidRectangle(
             {tile.position.x, tile.position.y, tile.width, tile.height}, rgb));
  }

  bool ShouldDrawDoorState(std::int32_t state_id, std::int32_t zone_id,
                           std::int32_t map_id) override {
    return LiveShouldDrawDoorStateMarker(state_id, zone_id, map_id) != 0;
  }

  void DrawDoorState(std::int32_t x, std::int32_t y,
                     std::int32_t state_id) override {
    LiveDrawDoorStateMarker(x, y, state_id);
  }

  void DrawFeature(std::int32_t icon, std::int32_t x, std::int32_t y) override {
    LiveDrawFeatureMarker(icon, x, y);
  }

  void QueueLabel(std::int32_t x, std::int32_t y, std::int32_t kind,
                  std::int32_t label_id) override {
    LiveQueueLabel(x, y, kind, label_id);
  }

  void DrawAshley(std::int32_t position, std::int32_t brightness) override {
    LiveDrawAshleyMarker(0, position, brightness, SpriteList::kMap);
  }

 private:
  static constexpr std::string_view kCall = "DrawRoom";
  Core::Math::Transform3 camera_;
  Core::Math::PerspectiveProjection projection_;
};

struct RoomDrawingState {
  std::int32_t current_room;
  std::int32_t scene_room;
  std::int32_t frame_counter;
  Core::Math::Transform3 camera;
};

[[nodiscard]] RoomDrawResult DrawScenePlan(const RoomPlan& plan, int room_index,
                                           int zone_id, int map_id,
                                           const RoomDrawingState& state) {
  const RoomContext context{.room_index = room_index,
                            .current_room = state.current_room,
                            .scene_room = state.scene_room,
                            .entered_door = VS::Field::enteredDoorId,
                            .frame_counter = state.frame_counter,
                            .zone_id = zone_id,
                            .map_id = map_id,
                            .brightness = std::span{kAshleyIconBrightness}};
  LiveRoomHost host(state.camera);
  const RoomDrawResult result = DrawRoom(host, plan, context, roomWorkspace);
  if (result == RoomDrawResult::kMalformed) {
    Refuse("DrawRoom", "room index names no vertex");
  }
  return result;
}

void DrawLabelsWith(Framework::Context* context);

class LiveVisitedRoomsHost final : public VisitedRoomsHost {
 public:
  LiveVisitedRoomsHost(const AreaScene& scene, RoomDrawingState state,
                       Framework::Context* context)
      : scene_(scene), state_(state), context_(context) {}

  ScreenOffset GetScreenOffset() override {
    const VS::Render::ScreenOffset offset =
        Render::GetLiveProjectionScreenOffset();
    return {.x = offset.x, .y = offset.y};
  }

  void SetScreenOffset(const ScreenOffset& offset) override {
    Render::SetLiveProjectionScreenOffset({.x = offset.x, .y = offset.y});
  }

  void ClearLabels() override { AreaMap().map_label_count = 0; }

  void DrawRoom(std::size_t index, std::int32_t zone_id,
                std::int32_t map_id) override {
    if (index >= scene_.Rooms().size()) {
      Refuse("DrawVisitedRooms", "room outside the open area");
      return;
    }
    static_cast<void>(DrawScenePlan(scene_.Plan(index), static_cast<int>(index),
                                    zone_id, map_id, state_));
  }

  void DrawLabels() override { DrawLabelsWith(context_); }

 private:
  const AreaScene& scene_;
  RoomDrawingState state_;
  Framework::Context* context_;
};
class LiveLabelHost final : public LabelDrainHost {
 public:
  explicit LiveLabelHost(Framework::Context* context) : context_(context) {}

  void DrawDoorLabel(std::int32_t x, std::int32_t y,
                     std::int32_t door_id) override {
    if (context_ != nullptr) {
      LiveDrawDoorLabelContext(*context_, x, y, door_id);
      return;
    }
    LiveDrawDoorLabel(x, y, door_id);
  }

  void DrawAreaLabel(std::int32_t x, std::int32_t y,
                     std::int32_t area_id) override {
    if (context_ != nullptr) {
      LiveDrawConnectingAreaLabelContext(*context_, x, y, area_id);
      return;
    }
    LiveDrawConnectingAreaLabel(x, y, area_id);
  }

 private:
  Framework::Context* context_;
};

void DrawLabelsWith(Framework::Context* context) {
  LiveLabelHost host(context);
  if (!DrawLabels(host, AreaMap().menu_commands_state,
                  AreaMap().trigger_hide_ui != 0, Labels(),
                  AreaMap().map_label_count)) {
    Refuse("DrawLabels", "label count past _mapLabels");
  }
}

class LiveBackdropHost final : public BackdropHost {
 public:
  void AddBackdropLine(const BackdropLine& line) override {
    Emit(kCall, kBackdropSlot,
         ShadedEdge(
             {line.from, line.to, kBackdropLeftColor, kBackdropRightColor}));
  }

  void AddBackdropShadow(
      const std::array<ScreenPoint, kQuadCorners>& corners) override {
    const auto point = [](ScreenPoint p) {
      return Render::DrawCorner{p.x, p.y};
    };
    const auto& [a, b, c, d] = corners;
    Emit(kCall, kBackdropSlot,
         {.material = {.solid_blend = Render::BlendMode::kAverage,
                       .dither = false},
          .corner_count = Render::kDrawQuadCorners,
          .corners = {point(a), point(b), point(c), point(d)}});
  }

 private:
  static constexpr std::string_view kCall = "DrawControlBackdrop";
};

class LiveCompassHost final : public CompassHost {
 public:
  std::int32_t Sine(std::int32_t angle) override {
    return Core::Math::Sine(angle);
  }

  std::int32_t Cosine(std::int32_t angle) override {
    return Core::Math::Cosine(angle);
  }

  void AddCompassQuad(const CompassQuad& compass) override {
    DrawLiveMapQuad(compass.quad, compass.depth, compass.semi_transparent);
  }
};

class LiveControlsHost final : public ControlsHost {
 public:
  explicit LiveControlsHost(
      std::optional<std::int32_t> current_scene = std::nullopt,
      std::optional<std::int32_t> camera_angle_z = std::nullopt)
      : current_scene_(current_scene), camera_angle_z_(camera_angle_z) {}

  void ShiftTextBox(std::int32_t delta) override {
    TextBoxState* box = LiveTextBox(0);
    if (box == nullptr) return;
    box->y =
        Core::Math::WrapSigned16(static_cast<std::uint32_t>(box->y + delta));
    box->y_indent = Core::Math::WrapSigned16(
        static_cast<std::uint32_t>(box->y_indent + delta));
  }

  std::optional<bool> IsJammed() override {
    const std::int32_t scene = current_scene_.value_or(AreaMap().current_scene);
    if (scene < 0 || scene >= kMapPalingScenes) {
      Refuse(kCall, "scene outside the map paling flags");
      return std::nullopt;
    }
    return VS::State::stateFlags.map_paling[scene] != 0;
  }

  void DrawButton(Framework::ButtonIcon button, std::int32_t x,
                  std::int32_t y) override {
    const auto* field = Render::LiveFieldText();
    if (!field) {
      Refuse(kCall, "missing interface scene");
      return;
    }
    constexpr int kByteBits = 8;
    const auto region = Framework::ButtonIconRegion(button);
    const auto uv =
        static_cast<std::uint16_t>(region.x | (region.y << kByteBits));
    Emit(kCall, kLegendSlot,
         field->Art().Rectangle(
             {.palette = Render::InterfacePalette::kBadge, .uv = uv},
             {Core::Math::WrapSigned16(static_cast<std::uint32_t>(x)),
              Core::Math::WrapSigned16(static_cast<std::uint32_t>(y)),
              region.width, region.height}));
  }

  void DrawCaption(ControlCaption caption, std::int32_t packed_xy,
                   std::uint32_t color) override {
    constexpr std::array<const char*, 6> kTexts{"BACK", "NEXT", "ROTATION",
                                                "ZOOM", "MENU", "JAMMING"};
    const auto layer = Render::SceneOverlayLayer(kLegendSlot);
    if (!layer) {
      Refuse(kCall, "missing legend layer");
      return;
    }
    constexpr unsigned kHalfBits = 16;
    const auto xy = static_cast<std::uint32_t>(packed_xy);
    Render::DrawLiveCompactTextAt(*layer,
                                  kTexts.at(static_cast<std::size_t>(caption)),
                                  {Core::Math::WrapSigned16(xy),
                                   Core::Math::WrapSigned16(xy >> kHalfBits)},
                                  color);
  }

  void DrawBackdrop(std::int32_t x, std::int32_t y, std::int32_t width,
                    std::int32_t height) override {
    LiveDrawControlBackdrop(x, y, width, height);
  }

  void DrawCompass(std::int32_t x, std::int32_t y,
                   std::int32_t angle) override {
    LiveCompassHost host;
    StoreCompassBounds(::VS::Menu::map::DrawCompass(
        host, x, y, angle,
        camera_angle_z_.value_or(AreaMap().camera_angles.vz)));
  }

 private:
  static constexpr std::string_view kCall = "DrawControls";
  std::optional<std::int32_t> current_scene_;
  std::optional<std::int32_t> camera_angle_z_;
};
}  // namespace

// decomp: MENU5.PRG renderMap (src/MENU/MENU5.PRG/4D8.c:1086; was _renderMap).
void LiveDrawVisitedRoomsOwned(const AreaScene& scene, const SceneMapView& view,
                               Framework::Context* context) {
  LiveVisitedRoomsHost host(scene,
                            {.current_room = view.current_room,
                             .scene_room = view.current_scene_room,
                             .frame_counter = view.menu_frames,
                             .camera = view.camera_transform},
                            context);
  DrawVisitedRooms(host, view.geometry_offset_x, view.geometry_offset_y,
                   scene.Rooms());
}
// decomp: MENU5.PRG drawUIControlsBackground (src/MENU/MENU5.PRG/4D8.c:1970;
// was _drawUIControlsBackground).
void LiveDrawControlBackdrop(int x, int y, int w, int h) {
  LiveBackdropHost host;
  if (!DrawControlBackdrop(host, x, y, w, h)) {
    Refuse("DrawControlBackdrop", "more rows than a backdrop draws");
  }
}

// decomp: MENU5.PRG drawUIControls (src/MENU/MENU5.PRG/4D8.c:1996; was
// _drawUIControls).
void LiveDrawControls() {
  AreaMapState& area = AreaMap();
  ControlsState state{.animation_state = area.ui_animation_state,
                      .x_offset = area.legend_offset};
  const ControlsFrame frame{.hide_ui = area.trigger_hide_ui != 0,
                            .commands_state = area.menu_commands_state,
                            .compass_angle = area.camera_angles.vy};
  LiveControlsHost host;
  static_cast<void>(DrawControls(host, state, frame));
  area.ui_animation_state = state.animation_state;
  area.legend_offset = state.x_offset;
}

void LiveDrawControlsOwned(SceneMapView& view) {
  ControlsState state{.animation_state = view.ui_animation_state,
                      .x_offset = view.legend_offset};
  const ControlsFrame frame{.hide_ui = view.trigger_hide_ui != 0,
                            .commands_state = view.menu_commands_state,
                            .compass_angle = view.camera_angles.y};
  LiveControlsHost host(view.current_scene, view.camera_angles.z);
  static_cast<void>(DrawControls(host, state, frame));
  view.ui_animation_state = state.animation_state;
  view.legend_offset = state.x_offset;
}

// decomp: MENU5.PRG renderCompass (src/MENU/MENU5.PRG/4D8.c:2277; was
// _renderCompass).
void LiveDrawCompass(int x, int y, int angle) {
  LiveCompassHost host;
  StoreCompassBounds(
      DrawCompass(host, x, y, angle, AreaMap().camera_angles.vz));
}

// decomp: MENU5.PRG computeRotatedRect (src/MENU/MENU5.PRG/4D8.c:2382; was
// _computeRotatedRect).
void LiveComputeCompassCorners(int center_x, int center_y, int width,
                               int height, int angle) {
  const std::int32_t sine = Core::Math::Sine(angle);
  const std::int32_t cosine = Core::Math::Cosine(angle);
  StoreCompassBounds(
      ComputeCompassCorners(center_x, center_y, width, height, sine, cosine));
}

// decomp: MENU5.PRG renderMapLabels (src/MENU/MENU5.PRG/4D8.c:2455).
void LiveDrawLabels() { DrawLabelsWith(nullptr); }

void ResetMapDrawingLive() {
  AreaMap().legend_offset = kHiddenLegendOffset;
  roomWorkspace = {};
}
}  // namespace VS::Menu::map
