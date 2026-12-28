// Hand-maintained (tools/port/owned.csv).
#include "Menu/MapMarkersLive.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string_view>

#include "Content/MapText.hpp"
#include "Core/Log.hpp"
#include "Field/RoomSwitchesLive.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Map.hpp"
#include "Menu/MapMarkers.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/FieldText.hpp"
#include "Render/InterfaceArt.hpp"
#include "State/Progress.hpp"
#include "State/StateFlags.hpp"

namespace VS::Menu::map {
namespace {
// The state flags func_80107630 and func_8010839C index by door state.
constexpr std::size_t kDoorStateFlagsOffset = 0x33F;
constexpr int kMarkerDepth = 7;
constexpr int kLabelDepth = 8;
constexpr int kAshleySize = 0x00100010;

static_assert(offsetof(VS::State::StateFlags, door_lock_states) ==
              kDoorStateFlagsOffset);

std::uint64_t refusedCalls = 0;

void Refuse(std::string_view call, std::string_view reason) {
  if (std::has_single_bit(++refusedCalls)) {
    VS::Core::LogWarn("menu", "map markers: {} refused: {} ({} refusals)", call,
                      reason, refusedCalls);
  }
}

[[nodiscard]] std::span<MapLabel> Labels() { return AreaMap().map_labels; }

// The state flag byte for `state_id`, read unsigned as the original's lbu;
// false when it lies outside the state flags.
[[nodiscard]] bool DoorStateFlagOf(std::int32_t state_id, std::uint8_t& flag) {
  const std::span<const std::uint8_t> flags{
      reinterpret_cast<const std::uint8_t*>(&VS::State::stateFlags),
      sizeof(VS::State::StateFlags)};
  const auto offset = static_cast<std::int64_t>(kDoorStateFlagsOffset) +
                      static_cast<std::int64_t>(state_id);
  if (offset < 0 || static_cast<std::uint64_t>(offset) >= flags.size()) {
    return false;
  }
  flag = flags[static_cast<std::size_t>(offset)];
  return true;
}

void DrawLabelOnContext(Framework::Context& context, const LabelText& text) {
  const auto* catalog = context.host.TextCatalog();
  if (!catalog) {
    Refuse("DrawLabelText", "missing map text catalog");
    return;
  }
  auto* row = Framework::SetMenuItemLabel(
      context, {.row = 0, .x = text.x, .y = text.y, .w = text.width}, *catalog,
      text.id);
  if (!row) return;
  row->background_width = text.background_width;
  Framework::DrawMenuItem(context, *row);
  Framework::MenuItem(context, 0).state = Framework::RowState::kInactive;
}

class LiveMapMarkerHost final : public MapMarkerHost {
 public:
  explicit LiveMapMarkerHost(std::string_view call,
                             Framework::Context* context = nullptr)
      : call_(call), context_(context) {}

  void AddMarkerQuad(const MarkerQuad& quad) override {
    DrawLiveMapQuad(quad, kMarkerDepth, false);
  }

  void AddLabelLine(const LabelLine& line) override {
    const auto corner = [](ScreenPoint point) {
      return Render::DrawCorner{point.x, point.y, kLabelLineShade,
                                kLabelLineShade, kLabelLineShade};
    };
    const Render::DrawPolygon draw{
        .material = {.solid_blend = Render::BlendMode::kAverage,
                     .dither = false},
        .corner_count = Render::kFieldLineEndpoints,
        .corners = {corner(line.from), corner(line.to)}};
    if (!Render::SubmitSceneOverlay(kLabelDepth, std::span(&draw, 1))) {
      Refuse(call_, "field refused label line");
    }
  }

  void AddAshleyMarker(const AshleyMarkerSprite& sprite) override {
    const auto* field = Render::LiveFieldText();
    if (!field) {
      Refuse(call_, "missing field");
      return;
    }
    auto draw = field->Art().Sprite(
        {.palette = Render::InterfacePalette::kPointer, .uv = sprite.uv},
        {.packed_position = sprite.packed_position,
         .packed_size = kAshleySize});
    Render::TintRectangle(draw, sprite.tint);
    const auto layer = sprite.list == SpriteList::kMap
                           ? Render::SceneOverlayLayer(kLabelDepth)
                           : std::optional{Render::OverlayLayer::kMapMarker};
    if (!layer || !Render::SubmitFieldOverlay(*layer, std::span(&draw, 1))) {
      Refuse(call_, "field refused player marker");
    }
  }

  void DrawLabelText(const LabelText& text) override {
    if (context_ != nullptr) {
      DrawLabelOnContext(*context_, text);
      return;
    }
    Framework::WithLiveContext(
        [&](Framework::Context& ctx) { DrawLabelOnContext(ctx, text); });
  }

  bool IsSigilDoorUnlocked(std::int32_t zone_id, std::int32_t map_id,
                           std::uint32_t kind) override {
    return VS::Field::IsRoomSigilDoorUnlockedEntry(zone_id, map_id, kind) != 0;
  }

 private:
  std::string_view call_;
  Framework::Context* context_;
};

void DoorLabel(Framework::Context* context, int x, int y, int door_id) {
  constexpr std::string_view kCall = "DrawDoorLabel";
  LiveMapMarkerHost host(kCall, context);
  if (!DrawDoorLabel(host, Content::kMapDoorIds, AreaMap().map_label_y, x, y,
                     door_id)) {
    Refuse(kCall, "door has no map label");
  }
}

void ConnectingAreaLabel(Framework::Context* context, int x, int y,
                         int map_id) {
  constexpr std::string_view kCall = "DrawConnectingAreaLabel";
  std::array<std::uint32_t, std::size(VS::State::roomVisitProgress.area_flags)>
      flags{};
  std::memcpy(flags.data(), VS::State::roomVisitProgress.area_flags,
              sizeof(flags));
  LiveMapMarkerHost host(kCall, context);
  if (!DrawConnectingAreaLabel(host, Content::kMapExitIds, flags,
                               AreaMap().map_label_y, x, y, map_id)) {
    Refuse(kCall, "area outside the visit flags or exit labels");
  }
}
}  // namespace

void DrawLiveMapQuad(const MarkerQuad& quad, int depth, bool translucent) {
  const auto* field = Render::LiveFieldText();
  if (!field) {
    Refuse("DrawMapQuad", "missing field");
    return;
  }
  Render::DrawPolygon draw{
      .material = {.textured = true,
                   .semi_transparent = translucent,
                   .raw_texture = true,
                   .native_texture = field->Art().Material(
                       quad.sheet, quad.palette, quad.blend),
                   .dither = false},
      .corner_count = Render::kDrawQuadCorners};
  for (std::size_t i = 0; i < quad.corners.size(); ++i) {
    const auto& point = quad.corners.at(i);
    const auto& uv = quad.texture.at(i);
    draw.corners.at(i) = {.x = point.x, .y = point.y, .u = uv.u, .v = uv.v};
  }
  if (!Render::SubmitSceneOverlay(depth, std::span(&draw, 1))) {
    Refuse("DrawMapQuad", "field refused map quad");
  }
}

// decomp: MENU5.PRG renderDefaultIcon (src/MENU/MENU5.PRG/4D8.c:116; was
// _renderDefaultIcon).
void LiveDrawAshleyMarker(int id, int xy, int brightness, SpriteList list) {
  LiveMapMarkerHost host("DrawAshleyMarker");
  DrawAshleyMarker(host, id, xy, brightness, list);
}

// decomp: MENU5.PRG renderIcon (src/MENU/MENU5.PRG/4D8.c:2163; was
// _renderIcon).
void LiveDrawFeatureMarker(int id, int x, int y) {
  constexpr std::string_view kCall = "DrawFeatureMarker";
  LiveMapMarkerHost host(kCall);
  if (!DrawFeatureMarker(host, kIconRects, id, x, y)) {
    Refuse(kCall, "icon outside _iconRects");
  }
}

// decomp: MENU5.PRG func_80107630 (src/MENU/MENU5.PRG/4D8.c:2185).
void LiveDrawDoorStateMarker(int x, int y, int id) {
  constexpr std::string_view kCall = "DrawDoorStateMarker";
  std::uint8_t flag = 0;
  if (!DoorStateFlagOf(id, flag)) {
    Refuse(kCall, "door state outside the state flags");
    return;
  }
  LiveMapMarkerHost host(kCall);
  if (!DrawDoorStateMarker(host, kDoorMarkerUpperRects, kDoorMarkerLowerRects,
                           Labels(), AreaMap().map_label_count, x, y, id,
                           flag)) {
    Refuse(kCall, "label queue full");
  }
}

// decomp: MENU5.PRG renderDoorName (src/MENU/MENU5.PRG/4D8.c:2232; was
// _renderDoorName).
void LiveDrawDoorLabel(int x, int y, int door_id) {
  DoorLabel(nullptr, x, y, door_id);
}

void LiveDrawDoorLabelContext(Framework::Context& context, int x, int y,
                              int door_id) {
  DoorLabel(&context, x, y, door_id);
}

// decomp: MENU5.PRG insertLine (src/MENU/MENU5.PRG/4D8.c:2263; was
// _insertLine).
void LiveAppendLabelLine(int x0, int y0, int x1, int y1) {
  LiveMapMarkerHost host("AppendLabelLine");
  AppendLabelLine(host, x0, y0, x1, y1);
}

// decomp: MENU5.PRG renderConnectingMapName (src/MENU/MENU5.PRG/4D8.c:2408; was
// _renderConnectingMapName).
void LiveDrawConnectingAreaLabel(int x, int y, int map_id) {
  ConnectingAreaLabel(nullptr, x, y, map_id);
}

void LiveDrawConnectingAreaLabelContext(Framework::Context& context, int x,
                                        int y, int map_id) {
  ConnectingAreaLabel(&context, x, y, map_id);
}

// decomp: MENU5.PRG addMapLabel (src/MENU/MENU5.PRG/4D8.c:2446; was
// _addMapLabel).
void LiveQueueLabel(int x, int y, int type, int label_id) {
  if (!QueueLabel(Labels(), AreaMap().map_label_count, x, y, type, label_id)) {
    Refuse("QueueLabel", "label queue full");
  }
}

// decomp: MENU5.PRG func_8010839C (src/MENU/MENU5.PRG/4D8.c:2476).
int LiveShouldDrawDoorStateMarker(int door_state_id, int zone_id, int map_id) {
  constexpr std::string_view kCall = "ShouldDrawDoorStateMarker";
  std::uint8_t flag = 0;
  if (!DoorStateFlagOf(door_state_id, flag)) {
    Refuse(kCall, "door state outside the state flags");
    return 0;
  }
  LiveMapMarkerHost host(kCall);
  return ShouldDrawDoorStateMarker(host, door_state_id, zone_id, map_id, flag)
             ? 1
             : 0;
}
}  // namespace VS::Menu::map
