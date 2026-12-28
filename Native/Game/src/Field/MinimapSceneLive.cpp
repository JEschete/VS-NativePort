// Hand-maintained (tools/port/owned.csv).
#include "Field/MinimapSceneLive.hpp"

#include <bit>
#include <cstdint>
#include <cstring>
#include <optional>
#include <stdexcept>
#include <string_view>

#include "Core/Log.hpp"
#include "Field/Doors.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/LoadedRoom.hpp"
#include "Field/Map.hpp"
#include "Field/MinimapScene.hpp"
#include "Field/RoomRendering.hpp"
#include "Render/Display.hpp"
#include "Render/Frame.hpp"
#include "Render/FrameProjection.hpp"
#include "Render/Render.hpp"
#include "Render/SpritesLive.hpp"
#include "Render/UiPacketsLive.hpp"
#include "Render/UiPrimitives.hpp"
#include "State/StateFlags.hpp"

using VS::Legacy::AddPrim;
using VS::Legacy::DR_AREA;
using VS::Legacy::DR_MODE;
using VS::Legacy::DRAWENV;
using VS::Legacy::getTPage;
using VS::Legacy::LINE_F2;
using VS::Legacy::LINE_G2;
using VS::Legacy::LINE_G4;
using VS::Legacy::POLY_F3;
using VS::Legacy::POLY_F4;
using VS::Legacy::RECT;
using VS::Legacy::SetDrawArea;
using VS::Legacy::SetDrawMode;
using VS::Legacy::setlen;
using VS::Legacy::setLineF2;
using VS::Legacy::setLineG2;
using VS::Legacy::setLineG4;
using VS::Legacy::setPolyF3;
using VS::Legacy::setPolyF4;
using VS::Legacy::setRGB0;
using VS::Legacy::setRGB1;
using VS::Legacy::setRGB2;
using VS::Legacy::setRGB3;
using VS::Legacy::setSemiTrans;
using VS::Legacy::setSprt8;
using VS::Legacy::setTile;
using VS::Legacy::setUV0;
using VS::Legacy::setWH;
using VS::Legacy::setXY2;
using VS::Legacy::setXY4;
using VS::Legacy::SPRT_8;
using VS::Legacy::TILE;

namespace VS::Field {
namespace {

constexpr std::size_t kPrimitiveBufferBytes = 0x20000;
constexpr std::size_t kGeometrySlot = 5;
constexpr std::size_t kMarkerSlot = 4;
constexpr auto kDoorStateBase = offsetof(State::StateFlags, door_lock_states);
constexpr int kDoorPulseMask = 0x20;
constexpr int kMarkerClut = 0x37F8;
constexpr int kMarkerU = 216;
constexpr int kMarkerV = 152;
constexpr int kMarkerIntensity = 128;
constexpr int kDoorCrossLength = 3;
constexpr int kMinimapTextureX = 768;
static_assert(kDoorStateBase + UINT8_MAX < sizeof(VS::State::StateFlags));

class Packets {
 public:
  explicit Packets(std::size_t required) {
    const auto base = reinterpret_cast<std::uintptr_t>(
        VS::Render::legacyPrimitiveBuffers[VS::Render::frameBuf]);
    const auto cursor = reinterpret_cast<std::uintptr_t>(
        VS::Render::FrameScratchpad().primitive_cursor);
    if (VS::Render::FrameScratchpad().ordering_table == nullptr || base == 0 ||
        cursor < base || cursor - base > kPrimitiveBufferBytes ||
        required > kPrimitiveBufferBytes - (cursor - base)) {
      VS::Core::LogError("minimap", "Primitive buffer cannot hold {} bytes",
                         required);
      throw std::runtime_error("Minimap primitive capacity exceeded");
    }
    cursor_ = reinterpret_cast<std::byte*>(cursor);
  }

  template <typename T>
  T* Next() {
    auto* packet = reinterpret_cast<T*>(cursor_);
    std::memset(packet, 0, sizeof(T));
    cursor_ += sizeof(T);
    return packet;
  }

  void Finish() { VS::Render::FrameScratchpad().primitive_cursor = cursor_; }

 private:
  std::byte* cursor_ = nullptr;
};

void Link(std::size_t slot, void* packet) {
  AddPrim(static_cast<std::uint32_t*>(
              VS::Render::FrameScratchpad().ordering_table) +
              slot,
          packet);
}

void SetPoint(std::int16_t& x, std::int16_t& y, MinimapScreenPoint point) {
  x = point.x;
  y = point.y;
}

class LiveMinimapRenderer final : public MinimapRenderer {
 public:
  LiveMinimapRenderer(const Core::Math::Transform3& view,
                      const Core::Math::PerspectiveProjection& projection)
      : view_(view), projection_(projection) {}

  void Begin(const MinimapPrimitiveCounts& counts) override {
    packets_.emplace(2 * sizeof(DR_MODE) + counts.triangles * sizeof(POLY_F3) +
                     counts.quads * sizeof(POLY_F4) +
                     counts.lines * sizeof(LINE_F2) +
                     counts.doors * 2 * sizeof(TILE));
  }

  MinimapScreenPoint Project(const MinimapVertex& vertex) override {
    const auto projected = Core::Math::ProjectVertex(
        view_, projection_, {vertex.x, vertex.y, vertex.z});
    return {projected.screen_x, projected.screen_y};
  }

  bool IsDoorGateLocked(std::uint8_t gate) override {
    const auto* flags =
        reinterpret_cast<const unsigned char*>(&VS::State::stateFlags);
    return flags[kDoorStateBase + gate] == 0;
  }

  void DrawTriangle(const MinimapTriangle& corners,
                    MinimapColor color) override {
    auto* poly = Frame().Next<POLY_F3>();
    setPolyF3(poly);
    setSemiTrans(poly, 1);
    setRGB0(poly, color.red, color.green, color.blue);
    SetPoint(poly->x0, poly->y0, corners[0]);
    SetPoint(poly->x1, poly->y1, corners[1]);
    SetPoint(poly->x2, poly->y2, corners[2]);
    Link(kGeometrySlot, poly);
  }

  void DrawQuad(const MinimapQuad& corners, MinimapColor color) override {
    auto* poly = Frame().Next<POLY_F4>();
    setPolyF4(poly);
    setSemiTrans(poly, 1);
    setRGB0(poly, color.red, color.green, color.blue);
    SetPoint(poly->x0, poly->y0, corners[0]);
    SetPoint(poly->x1, poly->y1, corners[1]);
    SetPoint(poly->x2, poly->y2, corners[2]);
    SetPoint(poly->x3, poly->y3, corners[kMinimapQuadCorners - 1]);
    Link(kGeometrySlot, poly);
  }

  void DrawLine(MinimapScreenPoint from, MinimapScreenPoint to,
                MinimapColor color) override {
    auto* line = Frame().Next<LINE_F2>();
    setLineF2(line);
    setSemiTrans(line, 1);
    setRGB0(line, color.red, color.green, color.blue);
    SetPoint(line->x0, line->y0, from);
    SetPoint(line->x1, line->y1, to);
    Link(kGeometrySlot, line);
  }

  void DrawLockedDoor(MinimapScreenPoint position) override {
    auto* sprite = Frame().Next<SPRT_8>();
    setSprt8(sprite);
    setRGB0(sprite, kMarkerIntensity, kMarkerIntensity, kMarkerIntensity);
    SetPoint(sprite->x0, sprite->y0, position);
    setUV0(sprite, kMarkerU, kMarkerV);
    sprite->clut = kMarkerClut;
    Link(kMarkerSlot, sprite);
  }

  void DrawDoorCross(MinimapScreenPoint position, MinimapColor color) override {
    for (int axis = 0; axis < 2; ++axis) {
      auto* tile = Frame().Next<TILE>();
      setTile(tile);
      setRGB0(tile, color.red, color.green, color.blue);
      SetPoint(tile->x0, tile->y0, position);
      if (axis == 0) {
        --tile->y0;
        setWH(tile, 1, kDoorCrossLength);
      } else {
        --tile->x0;
        setWH(tile, kDoorCrossLength, 1);
      }
      Link(kMarkerSlot, tile);
    }
  }

  void Finish() override {
    for (std::size_t slot : {kGeometrySlot, kMarkerSlot}) {
      auto* mode = Frame().Next<DR_MODE>();
      SetDrawMode(mode, 0, 1, getTPage(0, 0, kMinimapTextureX, 0), nullptr);
      Link(slot, mode);
    }
    Frame().Finish();
  }

 private:
  Packets& Frame() {
    if (!packets_.has_value()) {
      throw std::logic_error("Minimap renderer used before Begin");
    }
    return *packets_;
  }

  const Core::Math::Transform3 view_;
  const Core::Math::PerspectiveProjection projection_;
  std::optional<Packets> packets_;
};

// The minimap, its frame and their draw areas link at scene entry 5
// (146C.c:15791 orderingTable + 5).
constexpr int kMinimapDepth = 256;
// The frame's corners and left edge on the near display buffer.
constexpr int kFrameLeft = 215;
constexpr int kFrameTop = 155;
constexpr int kFrameRight = 313;
constexpr int kFrameBottom = 220;
// _insertTPage(5, getTPage(0, 3, 0, 0)) after the frame: dithered drawing,
// additive-quarter blending from page 0 (insertTPage.h:3).
constexpr std::uint32_t kFrameDrawModeWord = 0xE1000200U | 0x60U;
constexpr std::uint8_t kFrameDrawModeLength = 2;
// Both display buffers' drawing environments; the one drawn next is
// (VS::Render::frameBuf + 1) & 1.
constexpr int kDisplayBufferMask = 1;
std::uint64_t droppedPackets = 0;

[[nodiscard]] DRAWENV& DrawnEnvironment() {
  return VS::Render::legacyDrawEnvironments[(VS::Render::frameBuf + 1) &
                                            kDisplayBufferMask];
}

// Writes a packet into the frame's primitive buffer and links it at the
// minimap's entry, as the original's AddPrim(orderingTable + 5) did.
template <typename Packet>
void LinkPacket(const Packet& packet, std::string_view kind) {
  constexpr std::size_t kWords = sizeof(Packet) / sizeof(std::uint32_t);
  static_assert(sizeof(Packet) % sizeof(std::uint32_t) == 0);
  std::uint32_t* const entry = Render::LiveFrameOrderingEntry(
      Render::LiveOrderingBase::kScene, kGeometrySlot);
  std::uint32_t* const slot =
      entry != nullptr ? Render::ReserveLivePrimitiveWords(kWords) : nullptr;
  if (slot == nullptr) {
    if (std::has_single_bit(++droppedPackets)) {
      VS::Core::LogWarn(
          "field",
          "minimap {} has no ordering entry or buffer room; dropped "
          "({} drops)",
          kind, droppedPackets);
    }
    return;
  }
  std::memcpy(slot, &packet, sizeof(Packet));
  AddPrim(entry, slot);
  Render::FrameScratchpad().primitive_cursor = slot + kWords;
}

void LinkDrawArea(RECT area, std::string_view kind) {
  DR_AREA packet{};
  SetDrawArea(&packet, &area);
  LinkPacket(packet, kind);
}

[[nodiscard]] LINE_G4 FrameBorder(const MinimapFrameColors& colors) {
  LINE_G4 border{};
  setLineG4(&border);
  setXY4(&border, kFrameLeft, kFrameTop, kFrameRight, kFrameTop, kFrameRight,
         kFrameBottom, kFrameLeft, kFrameBottom);
  setSemiTrans(&border, 1);
  const auto& corners = colors.border;
  setRGB0(&border, corners[0].red, corners[0].green, corners[0].blue);
  setRGB1(&border, corners[1].red, corners[1].green, corners[1].blue);
  setRGB2(&border, corners[2].red, corners[2].green, corners[2].blue);
  setRGB3(&border, corners.back().red, corners.back().green,
          corners.back().blue);
  return border;
}

[[nodiscard]] LINE_G2 FrameEdge(const MinimapFrameColors& colors) {
  LINE_G2 edge{};
  setLineG2(&edge);
  setSemiTrans(&edge, 1);
  setXY2(&edge, kFrameLeft, kFrameBottom, kFrameLeft, kFrameTop);
  const auto& ends = colors.edge;
  setRGB0(&edge, ends[0].red, ends[0].green, ends[0].blue);
  setRGB1(&edge, ends[1].red, ends[1].green, ends[1].blue);
  return edge;
}

// The three-word texture page packet _insertTPage writes: a two-word length,
// the draw mode word and a zero word.
[[nodiscard]] DR_MODE FrameDrawMode() {
  DR_MODE mode{};
  setlen(&mode, kFrameDrawModeLength);
  mode.code[0] = kFrameDrawModeWord;
  return mode;
}

}  // namespace

int LiveMinimapClipX() { return DrawnEnvironment().clip.x; }

void DrawLiveMinimap(const MinimapLayout& layout) {
  const Core::Math::Transform3 view{
      .rotation = {.m = BuildMinimapRotation(layout.map_yaw)},
      .translation = {.z = kMinimapDepth}};
  auto projection = VS::Render::LiveFrameProjection();
  projection.offset_x = Core::Math::ScreenOffsetFixed(layout.offset_x);
  projection.offset_y = Core::Math::ScreenOffsetFixed(layout.offset_y);
  LinkDrawArea(DrawnEnvironment().clip, "display draw area");
  DrawLiveMinimapScene(view, projection);
  LinkDrawArea(RECT{.x = layout.area.x,
                    .y = layout.area.y,
                    .w = layout.area.width,
                    .h = layout.area.height},
               "map draw area");
}

void DrawLiveMinimapFrame(const MinimapFrameColors& colors) {
  LinkPacket(FrameBorder(colors), "frame border");
  LinkPacket(FrameEdge(colors), "frame edge");
  LinkPacket(FrameDrawMode(), "frame texture page");
}

void DrawLiveMinimapScene(const Core::Math::Transform3& view,
                          const Core::Math::PerspectiveProjection& projection) {
  const RoomInstance* instance = CurrentRoomInstance();
  if (instance == nullptr || instance->room.gameplay.minimap.empty()) {
    VS::Core::LogError("minimap", "No room minimap to draw");
    throw std::runtime_error("Missing minimap scene");
  }
  LiveMinimapRenderer renderer(view, projection);
  DrawMinimapScene(instance->room.gameplay.minimap, instance->minimap_visited,
                   (VS::Field::roomAnimationTicks & kDoorPulseMask) != 0,
                   renderer);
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
