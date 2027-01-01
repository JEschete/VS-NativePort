#include <algorithm>
#include <array>
#include <bit>
#include <climits>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/ModuleData.hpp"
#include "Content/RoomGeometry.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Legacy/Psx.hpp"
#include "Render/Display.hpp"
#include "Render/DrawList.hpp"
#include "Render/DrawPolygon.hpp"
#include "Render/Frame.hpp"
#include "Render/FrameDrawListProbe.hpp"
#include "Render/FrameProjection.hpp"
#include "Render/PageSpace.hpp"
#include "Render/Render.hpp"
#include "Render/RoomDraw.hpp"
#include "Render/RoomDrawLive.hpp"
#include "TestSupport/LiveProjection.hpp"

using VS::Core::Math::MATRIX;
using VS::Core::Math::SVECTOR;
using VS::test_support::SetProjectionDistance;
using VS::test_support::SetScreenOffset;

using VS::Legacy::ClearOTagR;

namespace {
namespace Render = VS::Render;
namespace Math = VS::Core::Math;
namespace Content = VS::Content;

constexpr std::size_t kWordBytes = sizeof(std::uint32_t);
inline constexpr std::size_t kRoomTrianglePacketWords = 10;
inline constexpr std::size_t kRoomQuadPacketWords = 13;
inline constexpr std::size_t kSkyDomePacketWords = 7;
[[nodiscard]] constexpr std::size_t RoomPacketEquivalentWords(
    const Render::DrawPolygon& polygon) noexcept {
  const std::size_t corners = polygon.corner_count;
  return 1 + corners * (polygon.material.textured ? 2 : 1) +
         (polygon.material.gouraud ? corners : 1);
}

constexpr auto kTriangleBytes = kRoomTrianglePacketWords * kWordBytes;
constexpr auto kQuadBytes = kRoomQuadPacketWords * kWordBytes;

Render::RoomView IdentityView(std::int32_t depth) {
  Render::RoomView view;
  for (std::size_t axis = 0; axis < Render::kRoomAxes; ++axis) {
    view.rotation.m[axis][axis] = Render::kRoomUnitScale;
  }
  view.translation.z = depth;
  return view;
}

// A camera 30 units back at (10, 20) rolled a quarter turn.
Render::RoomCamera RolledCamera() {
  Render::RoomCamera camera;
  camera.view = IdentityView(30);
  camera.view.translation.x = 10;
  camera.view.translation.y = 20;
  camera.roll = 1024;
  return camera;
}

// The GTE arithmetic with a 256 projection distance centred on (160, 120),
// starting from an identity view 1024 units in front of the camera.
Render::PerspectiveRoomTransformer TestTransformer() {
  Math::PerspectiveProjection projection;
  projection.distance = 256;
  projection.offset_x = Math::ScreenOffsetFixed(160);
  projection.offset_y = Math::ScreenOffsetFixed(120);
  Render::PerspectiveRoomTransformer transformer(projection);
  transformer.LoadView(IdentityView(1024));
  return transformer;
}

// The GP0 packet the original built for `polygon`, tag word zeroed: the word
// layout the packet-era expectations below still describe.
std::vector<std::uint32_t> PacketWords(const Render::DrawPolygon& polygon) {
  const Render::DrawMaterial& material = polygon.material;
  const std::uint32_t command =
      0x20u | (material.gouraud ? 0x10u : 0u) |
      (polygon.corner_count == Render::kDrawQuadCorners ? 0x08u : 0u) |
      (material.textured ? 0x04u : 0u) |
      (material.semi_transparent ? 0x02u : 0u) |
      (material.raw_texture ? 0x01u : 0u);
  std::vector<std::uint32_t> words{0};
  for (std::size_t index = 0; index < polygon.corner_count; ++index) {
    const Render::DrawCorner& corner = polygon.corners.at(index);
    if (index == 0 || material.gouraud) {
      const std::uint32_t color = corner.red |
                                  std::uint32_t{corner.green} << 8 |
                                  std::uint32_t{corner.blue} << 16;
      words.push_back(index == 0 ? color | command << 24 : color);
    }
    words.push_back(static_cast<std::uint16_t>(corner.x) |
                    std::uint32_t{static_cast<std::uint16_t>(corner.y)} << 16);
    if (material.textured) {
      std::uint32_t uv = corner.u | std::uint32_t{corner.v} << 8;
      if (index == 0) uv |= std::uint32_t{material.palette.word} << 16;
      if (index == 1) uv |= std::uint32_t{material.page.word} << 16;
      words.push_back(uv);
    }
  }
  return words;
}

struct RecordedPacket {
  Render::DrawPolygon polygon;
  std::vector<std::uint32_t> words;
  std::uint32_t depth = 0;
};

// Records every accepted polygon with its packet words; refuses one whose
// packet would exceed the capacity, as the frame buffer budget does.
class RecordingQueue final : public Render::RoomDrawQueue {
 public:
  explicit RecordingQueue(std::size_t capacity_bytes = 0x20000)
      : capacity_(capacity_bytes) {}

  bool Submit(const Render::DrawPolygon& polygon, std::uint32_t slot) override {
    auto words = PacketWords(polygon);
    const std::size_t bytes = words.size() * kWordBytes;
    CHECK(bytes == RoomPacketEquivalentWords(polygon) * kWordBytes);
    if (bytes > capacity_ - used_) return false;
    used_ += bytes;
    packets.push_back({polygon, std::move(words), slot});
    return true;
  }

  [[nodiscard]] std::size_t Used() const { return used_; }

  std::vector<RecordedPacket> packets;

 private:
  std::size_t capacity_;
  std::size_t used_ = 0;
};

std::int16_t ScreenX(std::uint32_t screen) {
  return static_cast<std::int16_t>(screen);
}
std::int16_t ScreenY(std::uint32_t screen) {
  return static_cast<std::int16_t>(screen >> 16);
}

// --- Polygon corners -----------------------------------------------------

// Every corner at a base by the halfword edges except corner `slot / 3 + 1`,
// which is `delta` units of 2^`shift` away on axis `slot % 3`.
Content::RoomPolygon OffsetPolygon(int delta, std::size_t slot,
                                   std::uint32_t shift) {
  Content::RoomPolygon polygon;
  polygon.corners.fill({32760, -32760, -123});
  polygon.corners.at(slot / Render::kRoomAxes + 1)
      .at(slot % Render::kRoomAxes) += delta * (std::int32_t{1} << shift);
  return polygon;
}

// The original's read of corner `corner`: corner 0 plus the signed offset in
// units of the authored precision, scaled to the current one, wrapped to a
// halfword per axis.
Render::RoomPosition ReferenceCorner(
    const Content::RoomPolygon& polygon, std::size_t corner,
    const Render::RoomCoordinateShifts& shifts) {
  std::array<std::int16_t, Render::kRoomAxes> axes{};
  for (std::size_t axis = 0; axis < axes.size(); ++axis) {
    const std::int32_t base = polygon.corners[0].at(axis);
    const std::int32_t units = (polygon.corners.at(corner).at(axis) - base) /
                               (std::int32_t{1} << shifts.authored);
    axes.at(axis) = std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(
        base + units * (std::int32_t{1} << shifts.current)));
  }
  return {axes[0], axes[1], axes[2]};
}

void CheckCorners(const Content::RoomPolygon& polygon,
                  const Render::RoomCoordinateShifts& shifts) {
  const auto positions = Render::DecodeRoomPolygonVertices(polygon, shifts);
  for (std::size_t corner = 0; corner < positions.size(); ++corner) {
    CAPTURE(shifts.authored, shifts.current, corner);
    CHECK(positions.at(corner) == ReferenceCorner(polygon, corner, shifts));
  }
}

// --- Subdivision ---------------------------------------------------------

std::array<Render::RoomVertex, 4> SquareVertices() {
  return {{{{-128, -128, 0}, 0x102030, 0x2010},
           {{128, -128, 0}, 0x708090, 0x4030},
           {{-128, 128, 0}, 0xD0E0F0, 0x6050},
           {{128, 128, 0}, 0x305070, 0x8070}}};
}

constexpr Render::RoomPolygonMaterial kMaterial{.clut = 0x1234, .page = 0x15};

Render::RoomPolygonResult Subdivide(bool quad, int levels,
                                    const Render::RoomPolygonMaterial& material,
                                    const Render::RoomClipState& clip,
                                    Render::RoomTransformer& transformer,
                                    Render::RoomDrawQueue& queue) {
  const auto vertices = SquareVertices();
  if (quad) {
    return Render::SubdivideRoomQuad(std::span(vertices), levels, material,
                                     clip, transformer, queue);
  }
  return Render::SubdivideRoomTriangle(
      std::span(vertices).first<Render::kRoomTriangleCorners>(), levels,
      material, clip, transformer, queue);
}

void CheckPacketMaterial(const RecordedPacket& packet) {
  const bool quad = packet.words.size() == kRoomQuadPacketWords;
  REQUIRE((quad || packet.words.size() == kRoomTrianglePacketWords));
  CHECK(packet.words[0] == 0);
  CHECK((packet.words[1] >> 24) == (quad ? 0x3Cu : 0x34u));
  CHECK((packet.words[3] >> 16) == 0x1234);
  CHECK((packet.words[6] >> 16) == 0x15);
}

std::array<int, 2> CountPackets(const RecordingQueue& queue) {
  int triangles = 0;
  int quads = 0;
  for (const auto& packet : queue.packets) {
    CheckPacketMaterial(packet);
    packet.words.size() == kRoomQuadPacketWords ? ++quads : ++triangles;
  }
  return {triangles, quads};
}

void CheckLevel(bool quad, int levels) {
  CAPTURE(quad, levels);
  constexpr std::array<int, 4> kTriangles{1, 7, 31, 127};
  constexpr std::array<int, 4> kQuadLeaves{1, 4, 16, 64};
  constexpr std::array<int, 4> kEdgeTriangles{0, 4, 20, 84};
  const auto level = static_cast<std::size_t>(levels);
  const int triangles = quad ? kEdgeTriangles[level] : kTriangles[level];
  const int quads = quad ? kQuadLeaves[level] : 0;
  auto transformer = TestTransformer();
  RecordingQueue queue;
  const auto result =
      Subdivide(quad, levels, kMaterial, {}, transformer, queue);
  CHECK(result.status == Render::RoomDrawStatus::kDrawn);
  CHECK(result.emitted == static_cast<std::uint32_t>(triangles + quads));
  CHECK(queue.Used() == triangles * kTriangleBytes + quads * kQuadBytes);
  const std::array expected{triangles, quads};
  CHECK(CountPackets(queue) == expected);
}

// The first `corners` corners of the square as a polygon drawn without
// backface culling, with kMaterial's palette and page.
Content::RoomPolygon SquarePolygon(std::size_t corners) {
  const auto vertices = SquareVertices();
  Content::RoomPolygon polygon;
  for (std::size_t corner = 0; corner < corners; ++corner) {
    const Render::RoomVertex& vertex = vertices.at(corner);
    polygon.corners.at(corner) = {vertex.position.x, vertex.position.y,
                                  vertex.position.z};
    polygon.colors.at(corner) = {
        .r = static_cast<std::uint8_t>(vertex.color),
        .g = static_cast<std::uint8_t>(vertex.color >> 8),
        .b = static_cast<std::uint8_t>(vertex.color >> 16)};
    polygon.uvs.at(corner) = {.u = static_cast<std::uint8_t>(vertex.uv),
                              .v = static_cast<std::uint8_t>(vertex.uv >> 8)};
  }
  polygon.double_sided = true;
  polygon.clut = kMaterial.clut;
  polygon.texture_page = kMaterial.page;
  return polygon;
}

// One triangle and one quad of the square, authored in eighths.
Content::RoomGeometryGroup Batch() {
  Content::RoomGeometryGroup group;
  group.triangles.push_back(SquarePolygon(Render::kRoomTriangleCorners));
  group.quads.push_back(SquarePolygon(Render::kRoomQuadCorners));
  return group;
}

// `group`'s polygons in the state it loads with.
Render::RoomPolygonResult DrawBatch(const Content::RoomGeometryGroup& group,
                                    std::int32_t mode,
                                    const Render::RoomClipState& clip,
                                    Render::RoomTransformer& transformer,
                                    Render::RoomDrawQueue& queue) {
  return Render::DrawRoomGeometryPolygons(group,
                                          Render::InitialRoomGroupState(group),
                                          mode, clip, transformer, queue);
}

// `group` authored at full precision, each corner an eighth as far from
// corner 0.
Content::RoomGeometryGroup Narrowed(Content::RoomGeometryGroup group) {
  group.flags.full_precision = true;
  const auto narrow = [](Content::RoomPolygon& polygon, std::size_t corners) {
    const Content::RoomVector base = polygon.corners[0];
    for (std::size_t corner = 1; corner < corners; ++corner) {
      for (std::size_t axis = 0; axis < base.size(); ++axis) {
        std::int32_t& value = polygon.corners.at(corner).at(axis);
        value = base.at(axis) + (value - base.at(axis)) / 8;
      }
    }
  };
  for (auto& triangle : group.triangles) {
    narrow(triangle, Render::kRoomTriangleCorners);
  }
  for (auto& quad : group.quads) narrow(quad, Render::kRoomQuadCorners);
  return group;
}

void CheckSamePackets(const RecordingQueue& actual,
                      const RecordingQueue& expected) {
  REQUIRE(actual.packets.size() == expected.packets.size());
  for (std::size_t index = 0; index < actual.packets.size(); ++index) {
    CAPTURE(index);
    CHECK(actual.packets[index].polygon == expected.packets[index].polygon);
    CHECK(actual.packets[index].depth == expected.packets[index].depth);
  }
}

// A one-group room: the batch and the state it loads with.
struct BatchRoom {
  std::vector<Content::RoomGeometryGroup> groups{Batch()};
  std::vector<Render::RoomGroupState> states{
      Render::InitialRoomGroupState(groups.front())};
};

// An unrotated camera `depth` units in front of the room.
Render::RoomCamera FacingCamera(std::int32_t depth) {
  Render::RoomCamera camera;
  camera.view = IdentityView(depth);
  return camera;
}

void CheckBatchTriangle(const RecordingQueue& queue) {
  REQUIRE_FALSE(queue.packets.empty());
  const auto& triangle = queue.packets.front().words;
  REQUIRE(triangle.size() == kRoomTrianglePacketWords);
  CHECK(triangle[2] == (128u | (88u << 16)));
  CHECK(triangle[5] == (192u | (88u << 16)));
  CHECK(triangle[8] == (128u | (152u << 16)));
  CHECK(triangle[3] == 0x12342010);
  CHECK(triangle[6] == 0x00154030);
}

// --- Screen visibility and midpoints -------------------------------------

struct ScreenPoint {
  std::int16_t x;
  std::int16_t y;
};

bool ReferenceVisibility(const std::array<ScreenPoint, 4>& points,
                         const Render::RoomScreenBounds& clip) {
  const auto all = [&](auto predicate) {
    return std::ranges::all_of(points, predicate);
  };
  return !all([&](ScreenPoint p) { return p.y >= clip.bottom; }) &&
         !all([&](ScreenPoint p) { return p.y < clip.top; }) &&
         !all([&](ScreenPoint p) { return p.x < clip.left; }) &&
         !all([&](ScreenPoint p) { return p.x >= clip.right; });
}

void CheckVisibility(const std::array<ScreenPoint, 4>& points,
                     const Render::RoomScreenBounds& clip) {
  Render::RoomScreenBounds bounds{INT_MAX, INT_MAX, INT_MIN, INT_MIN};
  for (const auto point : points) {
    bounds.left = std::min<std::int32_t>(bounds.left, point.x);
    bounds.right = std::max<std::int32_t>(bounds.right, point.x);
    bounds.top = std::min<std::int32_t>(bounds.top, point.y);
    bounds.bottom = std::max<std::int32_t>(bounds.bottom, point.y);
  }
  CHECK(Render::IsRoomPolygonOnScreen(bounds, clip) ==
        ReferenceVisibility(points, clip));
}

std::uint32_t NextSample(std::uint32_t& state) {
  state = state * 1664525u + 1013904223u;
  return state;
}

std::int16_t Halfword(std::uint32_t bits) {
  return std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(bits));
}

void CheckScreenSample(std::uint32_t& state) {
  std::array<std::int32_t, 4> wide{};
  std::array<std::int32_t, 4> wrapped{};
  for (std::size_t index = 0; index < wide.size(); ++index) {
    const auto bits = NextSample(state);
    wide[index] = std::bit_cast<std::int32_t>(bits);
    wrapped[index] = Halfword(bits);
  }
  Render::RoomClipState clip;
  Render::SetRoomPolygonScreenBounds(clip,
                                     {wide[0], wide[1], wide[2], wide[3]});
  const Render::RoomScreenBounds expected_clip{wrapped[0], wrapped[1],
                                               wrapped[2], wrapped[3]};
  CHECK(clip.screen == expected_clip);
  std::array<ScreenPoint, 4> points{};
  for (auto& point : points) {
    point.x = Halfword(NextSample(state) >> 16);
    point.y = Halfword(NextSample(state) >> 16);
  }
  CheckVisibility(points, clip.screen);
}

Render::RoomVertex ReferenceMidpoint(const Render::RoomVertex& first,
                                     const Render::RoomVertex& second) {
  const auto floor_half = [](int a, int b) {
    return static_cast<std::int16_t>(std::floor((a + b) / 2.0));
  };
  Render::RoomVertex result;
  result.position = {floor_half(first.position.x, second.position.x),
                     floor_half(first.position.y, second.position.y),
                     floor_half(first.position.z, second.position.z)};
  for (unsigned shift = 0; shift < 24; shift += 8) {
    result.color |=
        (((first.color >> shift & 255) + (second.color >> shift & 255)) / 2)
        << shift;
  }
  result.uv = static_cast<std::uint16_t>(
      ((first.uv & 255) + (second.uv & 255)) / 2 +
      (((first.uv >> 8) + (second.uv >> 8)) / 2) * 256);
  return result;
}

void CheckMidpointSample(std::uint32_t bits) {
  Render::RoomVertex first;
  Render::RoomVertex second;
  first.position.x = Halfword(bits);
  first.position.y = Halfword(bits ^ 0x8000u);
  first.position.z = first.position.x;
  second.position.x = INT16_MAX;
  second.position.y = INT16_MIN;
  second.position.z = Halfword(bits * 7 + 13);
  const auto low = bits & 255;
  const auto high = bits >> 8;
  first.color = 0x19000000u | low | ((255 - low) << 8) | (low << 16);
  second.color = 0xE2000000u | high | (high << 8) | ((255 - high) << 16);
  first.uv = static_cast<std::uint16_t>(high | ((255 - high) << 8));
  second.uv = static_cast<std::uint16_t>(low | (low << 8));
  CHECK(Render::InterpolateRoomVertexMidpoint(first, second) ==
        ReferenceMidpoint(first, second));
  CHECK(Render::InterpolateRoomVertexMidpoint(first, first).position ==
        first.position);
}

// --- Tint ----------------------------------------------------------------

std::uint32_t ReferenceTint(std::uint32_t color, std::int16_t strength,
                            std::int16_t red, std::int16_t green,
                            std::int16_t blue) {
  const std::array offsets{red, green, blue};
  const double luminance = (5.0 * (color & 255) + 9.0 * ((color >> 8) & 255) +
                            2.0 * ((color >> 16) & 255)) /
                           16.0;
  const double coefficient = strength / 4096.0;
  std::uint32_t result = color & 0xFF000000u;
  for (std::size_t channel = 0; channel < offsets.size(); ++channel) {
    const auto shift = channel * 8;
    const double input = (color >> shift) & 255;
    const double faded = std::clamp(
        std::floor(input + (luminance - input) * coefficient), 0.0, 255.0);
    result |= static_cast<std::uint32_t>(
                  std::clamp(faded + offsets[channel], 0.0, 255.0))
              << shift;
  }
  return result;
}

std::uint32_t Tint(std::uint32_t color, std::int16_t strength, std::int16_t red,
                   std::int16_t green, std::int16_t blue) {
  return Render::TintRoomPrimitiveColor(color, {strength, red, green, blue});
}

// A Gouraud-textured triangle or quad whose corners carry distinct colours,
// positions and texels; a triangle's unused fourth corner is filled too.
Render::DrawPolygon TintPolygon(bool quad) {
  Render::DrawPolygon polygon{
      .material = {.gouraud = true,
                   .textured = true,
                   .page = {0x15},
                   .palette = {0x1234}},
      .corner_count = static_cast<std::uint8_t>(
          quad ? Render::kDrawQuadCorners : Render::kDrawTriangleCorners)};
  for (int index = 0; index < 4; ++index) {
    const auto step = static_cast<std::uint8_t>(index * 0x40);
    polygon.corners.at(static_cast<std::size_t>(index)) = {
        .x = static_cast<std::int16_t>(index * 10 - 15),
        .y = static_cast<std::int16_t>(index * 7),
        .red = static_cast<std::uint8_t>(0x30 + step),
        .green = 0x20,
        .blue = static_cast<std::uint8_t>(0x10 + step / 2),
        .u = step,
        .v = static_cast<std::uint8_t>(255 - step)};
  }
  return polygon;
}

// `polygon` with each drawn corner's colour tinted by the reference formula.
Render::DrawPolygon ReferenceTinted(Render::DrawPolygon polygon,
                                    std::int16_t strength, std::int16_t red,
                                    std::int16_t green, std::int16_t blue) {
  for (std::size_t index = 0; index < polygon.corner_count; ++index) {
    Render::DrawCorner& corner = polygon.corners.at(index);
    const std::uint32_t color =
        ReferenceTint(corner.red | std::uint32_t{corner.green} << 8 |
                          std::uint32_t{corner.blue} << 16,
                      strength, red, green, blue);
    corner.red = static_cast<std::uint8_t>(color);
    corner.green = static_cast<std::uint8_t>(color >> 8);
    corner.blue = static_cast<std::uint8_t>(color >> 16);
  }
  return polygon;
}

constexpr Render::RoomTint kTint{-1, 1, 2, 0};

// --- Sky -----------------------------------------------------------------

struct SkyVertex {
  SVECTOR position{};
  std::uint32_t color = 0;
};
struct SkyDome {
  std::array<SkyVertex, Render::kSkyDomeVertexCount> vertices{};
  std::array<std::array<std::uint8_t, 4>, Render::kSkyDomeFaceCount> faces{};
};
static_assert(sizeof(SkyDome) == Render::kSkyDomeBytes);

SkyDome OneFaceSky() {
  SkyDome sky;
  for (auto& vertex : sky.vertices) vertex.position.vz = -100;
  sky.vertices[0] = {{-20, -20, 100, 0}, 0x0000FF};
  sky.vertices[1] = {{20, -20, 100, 0}, 0x00FF00};
  sky.vertices[2] = {{0, 20, 100, 0}, 0xFF0000};
  for (auto& face : sky.faces) face = {3, 3, 3, 0};
  sky.faces[0] = {0, 1, 2, 0};
  return sky;
}

// --- Live frame ----------------------------------------------------------

// A frame buffer and scene ordering table the Live binding draws into, with
// the gameplay draw list open over the table.
struct LiveFrame {
  VS::Render::FrameScratch saved_frame = VS::Render::FrameScratchpad();
  int saved_framebuffer = VS::Render::frameBuf;
  void* saved_buffer = VS::Render::legacyPrimitiveBuffers[0];
  Render::RoomClipState saved_clip = Render::LiveRoomClipState();
  std::vector<std::uint32_t> memory = std::vector<std::uint32_t>(
      0x20000 / sizeof(std::uint32_t) + 2, 0xA5A5A5A5);
  std::array<std::uint32_t, 2048> ordering{};
  std::array<std::uint32_t, 2048> cleared{};

  LiveFrame() {
    VS::Render::FrameScratchpad() = {};
    // The frame camera: an unrotated view 1024 units in front of the room.
    MATRIX& camera = VS::Render::FrameScratchpad().view_matrix;
    for (std::size_t axis = 0; axis < Render::kRoomAxes; ++axis) {
      camera.m[axis][axis] = Render::kRoomUnitScale;
    }
    camera.t[2] = 1024;
    VS::Render::frameBuf = 0;
    VS::Render::legacyPrimitiveBuffers[0] = Buffer();
    VS::Render::packetScratch.primitive_cursor = Buffer();
    VS::Render::packetScratch.ordering_table = ordering.data();
    ClearOTagR(ordering.data(), static_cast<int>(ordering.size()));
    cleared = ordering;
    REQUIRE(Reopen());
    Render::LiveRoomClipState() = {};
    SetProjectionDistance(256);
    SetScreenOffset(160, 120);
  }
  ~LiveFrame() {
    static_cast<void>(Render::GameFrameDrawList().Abandon());
    VS::Render::FrameScratchpad() = saved_frame;
    VS::Render::frameBuf = saved_framebuffer;
    VS::Render::legacyPrimitiveBuffers[0] = saved_buffer;
    Render::LiveRoomClipState() = saved_clip;
  }
  LiveFrame(const LiveFrame&) = delete;
  LiveFrame& operator=(const LiveFrame&) = delete;
  LiveFrame(LiveFrame&&) = delete;
  LiveFrame& operator=(LiveFrame&&) = delete;

  // Starts a new frame of the draw list over the table.
  bool Reopen(std::size_t origin = 0) {
    static_cast<void>(Render::GameFrameDrawList().Abandon());
    return Render::GameFrameDrawList().OpenField(origin, ordering.size());
  }

  std::uint32_t* Buffer() { return memory.data() + 1; }
  [[nodiscard]] std::size_t Used() const {
    return static_cast<std::size_t>(
        static_cast<const std::byte*>(
            VS::Render::packetScratch.primitive_cursor) -
        reinterpret_cast<const std::byte*>(memory.data() + 1));
  }
  // No packet was written: the frame buffer and table are as prepared.
  [[nodiscard]] bool Untouched() const {
    return std::ranges::all_of(
               memory, [](std::uint32_t word) { return word == 0xA5A5A5A5; }) &&
           std::ranges::equal(ordering, cleared);
  }
};

using render_tests::ListedItems;
// The frame buffer budget's measure is the size of the GP0 packet the original
// wrote for each room polygon shape.
[[nodiscard]] std::size_t PacketWordsOf(bool textured, std::size_t corners) {
  Render::DrawPolygon polygon{};
  polygon.material.gouraud = true;
  polygon.material.textured = textured;
  polygon.corner_count = static_cast<std::uint8_t>(corners);
  return RoomPacketEquivalentWords(polygon);
}
}  // namespace

TEST_CASE("Room packet-equivalent words are the original's packet sizes",
          "[render][room]") {
  CHECK(PacketWordsOf(true, Render::kDrawTriangleCorners) ==
        kRoomTrianglePacketWords);
  CHECK(PacketWordsOf(true, Render::kDrawQuadCorners) == kRoomQuadPacketWords);
  CHECK(PacketWordsOf(false, Render::kDrawTriangleCorners) ==
        kSkyDomePacketWords);
}

TEST_CASE("Room group views follow the camera and face camera-facing groups",
          "[render][room]") {
  Render::RoomGroupState placed;
  placed.position = {100, 200, 300};
  Render::RoomGroupState facing;
  facing.flags.camera_facing = true;
  const auto camera = RolledCamera();
  Render::RoomView expected_placed = IdentityView(330);
  expected_placed.translation.x = 110;
  expected_placed.translation.y = 220;
  CHECK(Render::RoomGroupView(placed, camera) == expected_placed);
  // A quarter roll about the view axis, keeping the group's own position.
  Render::RoomView expected_facing = camera.view;
  expected_facing.rotation.m = {{{0, -4096, 0}, {4096, 0, 0}, {0, 0, 4096}}};
  CHECK(Render::RoomGroupView(facing, camera) == expected_facing);
}

TEST_CASE("Room group views read positions and angles as signed halfwords",
          "[render][room]") {
  Render::RoomGroupState state;
  state.position = {100, -200, 300};
  state.angles = {0, 1024, -512};
  Render::RoomGroupState wide = state;
  wide.position = {100 + 0x10000, -200 - 0x10000, 300 + 0x20000};
  wide.angles = {0x10000, 1024 - 0x10000, -512 + 0x30000};
  const auto camera = RolledCamera();
  CHECK(Render::RoomGroupView(wide, camera) ==
        Render::RoomGroupView(state, camera));
}

TEST_CASE("Scale-compensated room views divide out the camera scale",
          "[render][room]") {
  Render::RoomCamera camera;
  camera.view = IdentityView(30);
  camera.view.translation.x = 10;
  camera.view.translation.y = 20;
  camera.scale = 8192;
  for (std::size_t axis = 0; axis < 3; ++axis) {
    camera.view.rotation.m[axis][axis] = 8192;
  }
  const auto view =
      Render::BuildScaleCompensatedRoomView(camera, {100, 200, 300}, {});
  CHECK(view.rotation.m[0][0] == 4096);
  CHECK(view.translation.x == 110);
  camera.scale = 0;
  CHECK(Render::BuildScaleCompensatedRoomView(camera, {100, 200, 300}, {}) ==
        Render::RoomView{});
}

TEST_CASE("Room polygon corners wrap every signed offset at either precision",
          "[render][room-decode]") {
  for (const std::uint32_t shift : {0U, 3U}) {
    for (int delta = INT8_MIN; delta <= INT8_MAX; ++delta) {
      for (std::size_t slot = 0; slot < 2 * Render::kRoomAxes; ++slot) {
        CheckCorners(OffsetPolygon(delta, slot, shift),
                     {.authored = shift, .current = shift});
      }
    }
  }
}

TEST_CASE("Room polygon offsets rescale when a group's precision changes",
          "[render][room-decode]") {
  // Field::SwapRoomGeometryGroupFlags can change a loaded group's precision;
  // the original then read the same packed offsets at the other scale.
  for (const Render::RoomCoordinateShifts shifts :
       {Render::RoomCoordinateShifts{.authored = 3, .current = 0},
        Render::RoomCoordinateShifts{.authored = 0, .current = 3}}) {
    for (int delta = INT8_MIN; delta <= INT8_MAX; ++delta) {
      for (std::size_t slot = 0; slot < 2 * Render::kRoomAxes; ++slot) {
        CheckCorners(OffsetPolygon(delta, slot, shifts.authored), shifts);
      }
    }
  }
  const auto eighths = OffsetPolygon(-128, 0, 3);
  CHECK(Render::DecodeRoomPolygonVertices(eighths, {3, 0})[1] ==
        Render::RoomPosition{32632, -32760, -123});
  const auto whole = OffsetPolygon(127, 0, 0);
  CHECK(Render::DecodeRoomPolygonVertices(whole, {0, 3})[1] ==
        Render::RoomPosition{-31760, -32760, -123});
}

TEST_CASE("Room projection decodes positions, screens, depths and winding",
          "[render][room-projection]") {
  auto transformer = TestTransformer();
  auto polygon = SquarePolygon(Render::kRoomTriangleCorners);
  const Render::RoomCoordinateShifts eighths{.authored = 3, .current = 3};
  auto projection =
      Render::ProjectAndDecodeRoomPolygon(polygon, eighths, transformer);
  const auto vertices = SquareVertices();
  constexpr std::array<std::array<int, 2>, 3> kScreen{
      {{128, 88}, {192, 88}, {128, 152}}};
  std::array<std::int32_t, 3> screens{};
  for (std::size_t index = 0; index < 3; ++index) {
    CAPTURE(index);
    CHECK(projection.positions[index] == vertices.at(index).position);
    const auto screen =
        static_cast<std::uint32_t>(projection.points[index].screen);
    CHECK(ScreenX(screen) == kScreen[index][0]);
    CHECK(ScreenY(screen) == kScreen[index][1]);
    CHECK(projection.points[index].depth == 256);
    screens[index] = projection.points[index].screen;
  }
  CHECK(projection.winding == 4096);
  CHECK(Render::RoomPolygonWinding(screens) == 4096);
  std::swap(polygon.corners[1], polygon.corners[2]);
  projection =
      Render::ProjectAndDecodeRoomPolygon(polygon, eighths, transformer);
  CHECK(projection.winding == -4096);
}

// A Gouraud-textured triangle or quad with every field set.
Render::DrawPolygon LinkPolygon(bool quad) {
  Render::DrawPolygon polygon = TintPolygon(quad);
  polygon.material.semi_transparent = true;
  return polygon;
}

// Links one polygon at `depth` with the signed depth `bias`
// and checks the result against the original near, far and slot rules.
void CheckDepthLink(std::int32_t depth, int bias, int far_depth, bool quad) {
  CAPTURE(depth, bias, far_depth, quad);
  Render::RoomClipState clip;
  Render::SetRoomPolygonFarClip(clip, far_depth);
  const auto biased = std::int64_t{depth} + bias;
  const bool expected =
      depth >= 8 && biased >= 8 && biased < far_depth && biased < 2047;
  const auto depth_bias = static_cast<std::int16_t>(bias);
  const Render::DrawPolygon polygon = LinkPolygon(quad);
  RecordingQueue queue;
  const auto status =
      Render::LinkRoomPolygonByDepth(polygon, depth, depth_bias, clip, queue);
  CHECK(Render::ResolveRoomPolygonDepth(depth, depth_bias, clip).has_value() ==
        expected);
  if (!expected) {
    CHECK(status == Render::RoomLinkStatus::kRejected);
    CHECK(queue.packets.empty());
    return;
  }
  CHECK(status == Render::RoomLinkStatus::kLinked);
  REQUIRE(queue.packets.size() == 1);
  CHECK(queue.packets[0].depth == biased);
  CHECK(queue.packets[0].polygon == polygon);
}

TEST_CASE("Room depth links retain near, far and signed-bias boundaries",
          "[render][room-link]") {
  constexpr std::array<std::int32_t, 10> kDepths{
      INT32_MIN, -1, 0, 7, 8, 9, 2046, 2047, 16383, INT32_MAX};
  constexpr std::array<int, 7> kBias{-32768, -8, -1, 0, 1, 8, 32767};
  constexpr std::array<int, 6> kFar{-1, 0, 8, 256, 2047, 32767};
  for (const std::int32_t depth : kDepths) {
    for (const int bias : kBias) {
      for (const int far_depth : kFar) {
        CheckDepthLink(depth, bias, far_depth, false);
        CheckDepthLink(depth, bias, far_depth, true);
      }
    }
  }
}

TEST_CASE("Room links refuse malformed polygons and full queues",
          "[render][room-link]") {
  Render::RoomClipState clip;
  RecordingQueue queue;
  constexpr std::array<std::uint8_t, 5> kCornerCounts{0, 1, 2, 5, 255};
  for (const std::uint8_t corners : kCornerCounts) {
    CAPTURE(corners);
    Render::DrawPolygon polygon = LinkPolygon(true);
    polygon.corner_count = corners;
    CHECK(Render::LinkRoomPolygonByDepth(polygon, 256, 0, clip, queue) ==
          Render::RoomLinkStatus::kInvalidPolygon);
  }
  CHECK(queue.packets.empty());
  const Render::DrawPolygon triangle = LinkPolygon(false);
  RecordingQueue full(kTriangleBytes - 1);
  CHECK(Render::LinkRoomPolygonByDepth(triangle, 256, 0, clip, full) ==
        Render::RoomLinkStatus::kBufferFull);
  CHECK(full.packets.empty());
}

TEST_CASE("Room links reject negative slots under a negative near clip",
          "[render][room-link]") {
  Render::RoomClipState clip;
  RecordingQueue queue;
  const Render::DrawPolygon triangle = LinkPolygon(false);
  Render::SetRoomPolygonNearClip(clip, -32768);
  CHECK(Render::LinkRoomPolygonByDepth(triangle, 0, std::int16_t{-1}, clip,
                                       queue) ==
        Render::RoomLinkStatus::kRejected);
  CHECK(queue.packets.empty());
  CHECK(Render::LinkRoomPolygonByDepth(triangle, 255, 0, clip, queue) ==
        Render::RoomLinkStatus::kLinked);
  CHECK(Render::LinkRoomPolygonByDepth(triangle, 256, 0, clip, queue) ==
        Render::RoomLinkStatus::kLinked);
  REQUIRE(queue.packets.size() == 2);
  CHECK(queue.packets[1].depth == 256);
}

TEST_CASE("Room clip setters keep the original signed-halfword registers",
          "[render][room-link]") {
  Render::RoomClipState clip;
  Render::SetRoomPolygonNearClip(clip, 0x10008);
  Render::SetRoomPolygonFarClip(clip, 0x8000);
  Render::SetRoomTextureLodDepth(clip, 0x1FFFF);
  Render::SetRoomPolygonScreenBounds(clip, {0x10090, 0x10068, 0x100B0, -1});
  CHECK(clip.near_depth == 8);
  CHECK(clip.far_depth == -32768);
  CHECK(clip.lod_depth == UINT32_MAX);
  CHECK(clip.screen == Render::RoomScreenBounds{0x90, 0x68, 0xB0, -1});
}

TEST_CASE("Shared subdivision preserves every source-valid packet count",
          "[render][room-subdivision]") {
  for (const bool quad : {false, true}) {
    for (int levels = 0; levels <= 3; ++levels) CheckLevel(quad, levels);
  }
}

TEST_CASE("Room subdivision refuses levels outside the original recursion",
          "[render][room-subdivision]") {
  for (const bool quad : {false, true}) {
    for (const int levels : {-1, 4, INT32_MAX}) {
      auto transformer = TestTransformer();
      RecordingQueue queue;
      const auto result =
          Subdivide(quad, levels, kMaterial, {}, transformer, queue);
      CHECK(result.status == Render::RoomDrawStatus::kInvalidLevels);
      CHECK(result.emitted == 0);
      CHECK(queue.packets.empty());
    }
  }
}

TEST_CASE("Room subdivision emits no partial packet at a capacity boundary",
          "[render][room-subdivision]") {
  for (const bool quad : {false, true}) {
    const std::size_t full =
        quad ? 4 * kQuadBytes + 4 * kTriangleBytes : 7 * kTriangleBytes;
    auto transformer = TestTransformer();
    RecordingQueue queue(full - 1);
    const auto result = Subdivide(quad, 1, kMaterial, {}, transformer, queue);
    CHECK(result.status == Render::RoomDrawStatus::kBufferFull);
    CHECK(queue.Used() == full - kTriangleBytes);
    RecordingQueue empty(0);
    CHECK(Subdivide(quad, 0, kMaterial, {}, transformer, empty).status ==
          Render::RoomDrawStatus::kBufferFull);
    CHECK(empty.Used() == 0);
  }
}

TEST_CASE("Room subdivision retains source midpoint position color and UV",
          "[render][room-subdivision]") {
  auto transformer = TestTransformer();
  RecordingQueue queue;
  REQUIRE(Subdivide(false, 1, kMaterial, {}, transformer, queue).emitted == 7);
  const auto& first = queue.packets.front().words;
  using Screen = std::pair<std::int16_t, std::int16_t>;
  const std::array<Screen, 3> screens{
      Screen{ScreenX(first[2]), ScreenY(first[2])},
      Screen{ScreenX(first[5]), ScreenY(first[5])},
      Screen{ScreenX(first[8]), ScreenY(first[8])}};
  CHECK(screens == std::array<Screen, 3>{Screen{128, 88}, Screen{160, 88},
                                         Screen{128, 120}});
  CHECK((first[4] & 0xFFFFFF) == 0x405060);
  CHECK((first[1] & 0xFFFFFF) == 0x102030);
  CHECK((first[6] & 0xFFFF) == (32u | (48u << 8)));
  CHECK((first[9] & 0xFFFF) == (48u | (64u << 8)));
}

TEST_CASE("Room subdivision preserves far rejection and signed depth bias",
          "[render][room-subdivision]") {
  for (const bool quad : {false, true}) {
    auto transformer = TestTransformer();
    Render::RoomClipState clip;
    Render::SetRoomPolygonFarClip(clip, 256);
    RecordingQueue rejected;
    CHECK(Subdivide(quad, 1, kMaterial, clip, transformer, rejected).emitted ==
          0);
    CHECK(rejected.packets.empty());
    auto biased = kMaterial;
    biased.depth_bias = -1;
    RecordingQueue accepted;
    CHECK(Subdivide(quad, 1, biased, clip, transformer, accepted).emitted ==
          (quad ? 8u : 7u));
    CHECK(std::ranges::all_of(accepted.packets, [](const auto& packet) {
      return packet.depth == 255;
    }));
  }
}

TEST_CASE("Room subdivision rejects off-screen leaves without emitting",
          "[render][room-subdivision]") {
  auto transformer = TestTransformer();
  Render::SetProjectionScreenOffset(transformer, {1000, 1000});
  RecordingQueue queue;
  CHECK(Subdivide(false, 3, kMaterial, {}, transformer, queue).emitted == 0);
  CHECK(Subdivide(true, 3, kMaterial, {}, transformer, queue).emitted == 0);
  CHECK(queue.packets.empty());
}

TEST_CASE("Room batches emit typed packets with native materials",
          "[render][room-batch]") {
  auto transformer = TestTransformer();
  RecordingQueue queue;
  const auto result = DrawBatch(Batch(), 0, {}, transformer, queue);
  CHECK(result.status == Render::RoomDrawStatus::kDrawn);
  CHECK(result.emitted == 2);
  CHECK(queue.Used() == kTriangleBytes + kQuadBytes);
  const std::array expected{1, 1};
  CHECK(CountPackets(queue) == expected);
  CheckBatchTriangle(queue);
}

TEST_CASE("Room batches preserve capacity and exact final-record boundaries",
          "[render][room-batch]") {
  const auto batch = Batch();
  for (const std::size_t capacity : {0u, 39u, 40u, 91u, 92u}) {
    CAPTURE(capacity);
    auto transformer = TestTransformer();
    RecordingQueue queue(capacity);
    const auto result = DrawBatch(batch, 0, {}, transformer, queue);
    CHECK(result.status == (capacity == 92
                                ? Render::RoomDrawStatus::kDrawn
                                : Render::RoomDrawStatus::kBufferFull));
    CHECK(queue.Used() == (capacity < 40 ? 0u : capacity < 92 ? 40u : 92u));
  }
  auto transformer = TestTransformer();
  RecordingQueue queue(0);
  const auto result =
      DrawBatch(Content::RoomGeometryGroup{}, 0, {}, transformer, queue);
  CHECK(result.status == Render::RoomDrawStatus::kDrawn);
  CHECK(result.emitted == 0);
}

TEST_CASE("Room batches keep each record's blend and cull one-sided backfaces",
          "[render][room-batch]") {
  auto blended = Batch();
  blended.triangles.front().semi_transparent = true;
  auto transformer = TestTransformer();
  RecordingQueue queue;
  static_cast<void>(DrawBatch(blended, 0, {}, transformer, queue));
  REQUIRE(queue.packets.size() == 2);
  CHECK(queue.packets[0].polygon.material.semi_transparent);
  CHECK((queue.packets[0].words[1] >> 24) == 0x36u);
  CHECK_FALSE(queue.packets[1].polygon.material.semi_transparent);
  // Corners 1 and 2 swapped turn the triangle away from the viewer: drawn
  // while it is double-sided, culled once it is not.
  auto reversed = Batch();
  std::swap(reversed.triangles.front().corners[1],
            reversed.triangles.front().corners[2]);
  RecordingQueue both;
  CHECK(DrawBatch(reversed, 0, {}, transformer, both).emitted == 2);
  reversed.triangles.front().double_sided = false;
  RecordingQueue culled;
  CHECK(DrawBatch(reversed, 0, {}, transformer, culled).emitted == 1);
  REQUIRE(culled.packets.size() == 1);
  CHECK(culled.packets[0].polygon.corner_count == Render::kDrawQuadCorners);
}

TEST_CASE("Room groups draw their offsets at the precision their state holds",
          "[render][room-batch]") {
  // Field::SwapRoomGeometryGroupFlags can change a loaded group's precision;
  // its records keep the corners as authored.
  const auto eighths = Batch();
  const auto whole = Narrowed(eighths);
  auto transformer = TestTransformer();
  RecordingQueue authored_whole;
  REQUIRE(DrawBatch(whole, 0, {}, transformer, authored_whole).emitted == 2);
  RecordingQueue authored_eighths;
  REQUIRE(DrawBatch(eighths, 0, {}, transformer, authored_eighths).emitted ==
          2);
  CHECK_FALSE(authored_whole.packets[0].polygon ==
              authored_eighths.packets[0].polygon);

  auto state = Render::InitialRoomGroupState(eighths);
  state.flags.full_precision = true;
  RecordingQueue narrowed;
  CHECK(Render::DrawRoomGeometryPolygons(eighths, state, 0, {}, transformer,
                                         narrowed)
            .emitted == 2);
  CheckSamePackets(narrowed, authored_whole);

  state = Render::InitialRoomGroupState(whole);
  state.flags.full_precision = false;
  RecordingQueue widened;
  CHECK(Render::DrawRoomGeometryPolygons(whole, state, 0, {}, transformer,
                                         widened)
            .emitted == 2);
  CheckSamePackets(widened, authored_eighths);
}

TEST_CASE("Room batches retain subdivision clipping and texture LOD",
          "[render][room-batch]") {
  auto transformer = TestTransformer();
  const auto batch = Batch();
  auto state = Render::InitialRoomGroupState(batch);
  state.flags.subdivision = 3;
  RecordingQueue subdivided;
  CHECK(Render::DrawRoomGeometryPolygons(batch, state, 1, {}, transformer,
                                         subdivided)
            .emitted == 15);
  const std::array expected{11, 4};
  CHECK(CountPackets(subdivided) == expected);
  transformer.LoadView(IdentityView(2048));
  Render::RoomClipState clip;
  Render::SetRoomTextureLodDepth(clip, 512);
  RecordingQueue distant;
  CHECK(DrawBatch(batch, 0, clip, transformer, distant).emitted == 2);
  const auto& triangle = distant.packets.front().words;
  CHECK(triangle[3] == 0x12341008);
  CHECK(triangle[6] == 0x00142018);
  Render::SetRoomPolygonFarClip(clip, 512);
  RecordingQueue clipped;
  CHECK(DrawBatch(batch, 0, clip, transformer, clipped).emitted == 0);
  CHECK(clipped.packets.empty());
}

TEST_CASE("High room detail retains full UVs without changing camera clipping",
          "[render][room-batch][room-detail]") {
  auto transformer = TestTransformer();
  transformer.LoadView(IdentityView(2048));
  const auto batch = Batch();
  Render::RoomClipState clip{.full_detail = true};
  Render::SetRoomTextureLodDepth(clip, 512);
  RecordingQueue high;
  REQUIRE(DrawBatch(batch, 0, clip, transformer, high).emitted == 2);
  const auto& triangle = high.packets.front().words;
  CHECK(triangle[3] == 0x12342010);
  CHECK(triangle[6] == 0x00154030);
  Render::SetRoomTextureLodDepth(clip, 256);
  clip.full_detail = false;
  RecordingQueue original;
  REQUIRE(DrawBatch(batch, 0, clip, transformer, original).emitted == 2);
  CHECK(original.packets.front().words[6] == 0x00142018);
  CHECK(original.packets.front().depth == high.packets.front().depth);
  clip.full_detail = true;
  Render::SetRoomPolygonFarClip(clip, 512);
  RecordingQueue clipped;
  CHECK(DrawBatch(batch, 0, clip, transformer, clipped).emitted == 0);
}

TEST_CASE(
    "Room geometry skips hidden, disabled, third-person and unfaced groups",
    "[render][room]") {
  struct Case {
    std::uint8_t facing_mask;
    Content::RoomGroupFlags flags;
    Render::RoomDrawPass pass;
    std::size_t packets;
  };
  constexpr std::array kCases{
      Case{0, {}, {0, 0}, 2},
      Case{0, {.hidden = true}, {0, 0}, 0},
      Case{0, {.disabled = true}, {0, 0}, 0},
      Case{0, {.third_person_only = true}, {0, 0}, 2},
      Case{0, {.third_person_only = true}, {1, 0}, 0},
      Case{0, {}, {0, 1}, 0},
      Case{1, {}, {0, 1}, 2},
      Case{0, {}, {0, 0x10001}, 2},
  };
  const auto camera = FacingCamera(1024);
  for (const auto& entry : kCases) {
    const int facing_mask = entry.facing_mask;
    CAPTURE(facing_mask, entry.pass.mode, entry.pass.view_facing);
    BatchRoom room;
    room.states.front().facing_mask = entry.facing_mask;
    room.states.front().flags = entry.flags;
    auto transformer = TestTransformer();
    transformer.LoadView(IdentityView(9999));
    RecordingQueue queue;
    CHECK(Render::DrawRoomGeometry(room.groups, room.states, camera, entry.pass,
                                   {}, transformer,
                                   queue) == Render::RoomDrawStatus::kDrawn);
    CHECK(queue.packets.size() == entry.packets);
  }
  const BatchRoom room;
  auto transformer = TestTransformer();
  RecordingQueue queue;
  CHECK(Render::DrawRoomGeometry(room.groups, {}, camera, {}, {}, transformer,
                                 queue) ==
        Render::RoomDrawStatus::kInvalidGeometry);
  CHECK(queue.packets.empty());
  RecordingQueue full(kTriangleBytes);
  CHECK(Render::DrawRoomGeometry(room.groups, room.states, camera, {}, {},
                                 transformer,
                                 full) == Render::RoomDrawStatus::kBufferFull);
  CHECK(full.packets.size() == 1);
}

TEST_CASE("Room geometry draws each group through its own state's view",
          "[render][room]") {
  BatchRoom room;
  room.groups.push_back(Batch());
  room.states.push_back(Render::InitialRoomGroupState(room.groups.back()));
  room.states.back().position = {64, 0, 0};
  auto transformer = TestTransformer();
  RecordingQueue queue;
  REQUIRE(Render::DrawRoomGeometry(room.groups, room.states, FacingCamera(1024),
                                   {}, {}, transformer,
                                   queue) == Render::RoomDrawStatus::kDrawn);
  REQUIRE(queue.packets.size() == 4);
  for (std::size_t index = 0; index < 2; ++index) {
    CAPTURE(index);
    const Render::DrawCorner& first = queue.packets[index].polygon.corners[0];
    const Render::DrawCorner& moved =
        queue.packets[index + 2].polygon.corners[0];
    // 64 units at 1024 deep through a 256 projection distance.
    CHECK(moved.x == first.x + 16);
    CHECK(moved.y == first.y);
  }
}

TEST_CASE("Room visibility matches the original per-vertex rejection",
          "[render][room-screen]") {
  std::uint32_t state = 0x80098014u;
  for (unsigned sample = 0; sample <= UINT16_MAX; ++sample) {
    CheckScreenSample(state);
  }
}

TEST_CASE("Room visibility keeps inclusive origins and exclusive extents",
          "[render][room-screen]") {
  const Render::RoomScreenBounds clip{0, 0, 320, 224};
  constexpr std::array<ScreenPoint, 10> kPoints{{{0, 0},
                                                 {319, 223},
                                                 {320, 223},
                                                 {319, 224},
                                                 {-1, 0},
                                                 {0, -1},
                                                 {INT16_MIN, 0},
                                                 {INT16_MAX, 0},
                                                 {0, INT16_MIN},
                                                 {0, INT16_MAX}}};
  for (const auto point : kPoints) {
    std::array<ScreenPoint, 4> points{};
    points.fill(point);
    CheckVisibility(points, clip);
  }
  CheckVisibility({{{-1, -1}, {320, -1}, {-1, 224}, {320, 224}}}, clip);
  CHECK(Render::IsRoomPolygonOnScreen({0, 0, 319, 223}, clip));
  CHECK_FALSE(Render::IsRoomPolygonOnScreen({320, 0, 320, 223}, clip));
  CHECK_FALSE(Render::IsRoomPolygonOnScreen({10, 10, 5, 20}, clip));
}

TEST_CASE("Room vertex midpoints floor signed positions and every byte pair",
          "[render][room-midpoint]") {
  for (std::uint32_t bits = 0; bits <= UINT16_MAX; ++bits) {
    CheckMidpointSample(bits);
  }
  const Render::RoomVertex first{
      {-1, INT16_MAX, INT16_MIN}, 0xAA0000FFu, 0xFF00u};
  const Render::RoomVertex second{
      {0, INT16_MIN, INT16_MAX}, 0x55FF0000u, 0x00FFu};
  const auto midpoint = Render::InterpolateRoomVertexMidpoint(first, second);
  CHECK(midpoint.position == Render::RoomPosition{-1, -1, -1});
  CHECK(midpoint.color == 0x007F007Fu);
  CHECK(midpoint.uv == 0x7F7Fu);
}

TEST_CASE("Room color tint preserves grayscale weights and clamp order",
          "[render][room-tint]") {
  CHECK(Tint(0xAA10C020, 4096, 0, 0, 0) == 0xAA787878);
  CHECK(Tint(0xAA10C020, 2048, 0, 0, 0) == 0xAA449C4C);
  CHECK(Tint(0xC700FF00, -32768, 40, -40, 0) == 0xC700D728);
  CHECK(Tint(0xC7000000, 0, -512, 508, 0) == 0xC700FF00);
  CHECK(Tint(0xC7FFFFFF, 0, 508, -512, 0) == 0xC7FF00FF);
}

TEST_CASE("Room color tint matches every signed16 strength",
          "[render][room-tint]") {
  for (std::uint32_t word = 0; word <= UINT16_MAX; ++word) {
    const auto strength = Halfword(word);
    for (const auto color : {0xC700FF00u, 0xA310C020u}) {
      CHECK(Tint(color, strength, 40, -40, 8) ==
            ReferenceTint(color, strength, 40, -40, 8));
    }
  }
}

TEST_CASE("Room tint adjusts every drawn corner colour and nothing else",
          "[render][room-tint]") {
  for (const bool quad : {false, true}) {
    CAPTURE(quad);
    Render::DrawPolygon polygon = TintPolygon(quad);
    const auto expected = ReferenceTinted(polygon, 0, -4, 4, 8);
    Render::TintRoomPolygon(polygon, Render::RoomTintAdjustment(kTint));
    CHECK(polygon == expected);
    CHECK(polygon.corners[0].red == 0x2C);
    CHECK(polygon.corners[0].green == 0x24);
    CHECK(polygon.corners[0].blue == 0x18);
    if (!quad) CHECK(polygon.corners[3] == TintPolygon(false).corners[3]);
  }
}

TEST_CASE("Room tint postpass uses signed offsets and its strength",
          "[render][room-tint]") {
  const auto adjustment = Render::RoomTintAdjustment({127, -128, 3, 2048});
  CHECK(adjustment.strength == 2048);
  CHECK(adjustment.red == 508);
  CHECK(adjustment.green == -512);
  CHECK(adjustment.blue == 12);
  Render::DrawPolygon polygon = TintPolygon(true);
  const auto expected = ReferenceTinted(polygon, 2048, 508, -512, 12);
  Render::TintRoomPolygon(polygon, adjustment);
  CHECK(polygon == expected);
  Render::DrawPolygon untinted = TintPolygon(true);
  Render::TintRoomPolygon(untinted, Render::RoomTintAdjustment({}));
  CHECK(untinted == TintPolygon(true));
}

TEST_CASE("Sky dome emits rotated Gouraud faces at the farthest slot",
          "[render][room]") {
  auto transformer = TestTransformer();
  const auto sky = OneFaceSky();
  const auto bytes = std::as_bytes(std::span(&sky, 1));
  RecordingQueue queue;
  CHECK(Render::DrawSkyDome(bytes, IdentityView(0), transformer, queue) ==
        Render::RoomDrawStatus::kDrawn);
  REQUIRE(queue.packets.size() == 1);
  const auto& packet = queue.packets.front();
  CHECK(packet.depth == Render::kRoomFarDepth);
  REQUIRE(packet.words.size() == kSkyDomePacketWords);
  CHECK(packet.polygon.material == Render::DrawMaterial{.gouraud = true});
  CHECK(ScreenX(packet.words[2]) == 140);
  CHECK(ScreenY(packet.words[2]) == 100);
  CHECK((packet.words[1] & 0xFF) == 255);
}

TEST_CASE("Sky dome rotates by the view it is given, not the loaded one",
          "[render][room]") {
  auto transformer = TestTransformer();
  const auto sky = OneFaceSky();
  Render::RoomView view = IdentityView(0);
  view.translation.x = 5;
  view.translation.y = 7;
  RecordingQueue queue;
  CHECK(Render::DrawSkyDome(std::as_bytes(std::span(&sky, 1)), view,
                            transformer,
                            queue) == Render::RoomDrawStatus::kDrawn);
  REQUIRE(queue.packets.size() == 1);
  CHECK(ScreenX(queue.packets.front().words[2]) == 145);
  CHECK(ScreenY(queue.packets.front().words[2]) == 107);
}

namespace {
// A projected room point as {screen x, screen y, depth}.
std::array<std::int32_t, 3> ScreenAndDepth(
    const Render::RoomProjectedPoint& point) {
  const auto screen = static_cast<std::uint32_t>(point.screen);
  return {ScreenX(screen), ScreenY(screen),
          static_cast<std::int32_t>(point.depth)};
}
}  // namespace

TEST_CASE(
    "Room projection retains signed subpixel offsets without changing sorting",
    "[room-batch][texture-stability]") {
  auto transformer = TestTransformer();
  const auto p = transformer.Project({-1, 2, 0});
  CHECK(ScreenAndDepth(p) == std::array<std::int32_t, 3>{159, 120, 256});
  CHECK(p.detail == Render::ProjectionDetail{0.75f, 0.5f, 1024});
  CHECK(transformer.Project({1, 2, -1024}).detail ==
        Render::ProjectionDetail{});
  CHECK(transformer.Project({8192, 2, 0}).detail == Render::ProjectionDetail{});
}

TEST_CASE("Room transformers keep their views and projections to themselves",
          "[render][room]") {
  auto near = TestTransformer();
  Math::PerspectiveProjection wide;
  wide.distance = 512;
  Render::PerspectiveRoomTransformer far(wide);
  far.LoadView(IdentityView(4096));
  const Render::RoomPosition point{64, 0, 0};
  const Render::RoomProjectedPoint alone = near.Project(point);
  CHECK(ScreenAndDepth(alone) == std::array<std::int32_t, 3>{176, 120, 256});
  far.SetScreenOffset({7, 9});
  CHECK(ScreenAndDepth(far.Project(point)) ==
        std::array<std::int32_t, 3>{15, 9, 1024});
  CHECK(near.Transform(point) == Math::Vec3{64, 0, 1024});
  CHECK(near.Project(point).screen == alone.screen);
  CHECK(near.ScreenOffset() == Render::RoomScreenOffset{160, 120});
}

TEST_CASE("Room transformers neither record into nor read the GTE registers",
          "[render][room]") {
  SetScreenOffset(1, 2);
  SetProjectionDistance(77);
  const Math::PerspectiveProjection frame = VS::Render::LiveFrameProjection();
  auto transformer = TestTransformer();
  const Render::RoomPosition point{64, 0, 0};
  const Render::RoomProjectedPoint before = transformer.Project(point);
  transformer.SetScreenOffset({7, 9});
  CHECK(VS::Render::LiveFrameProjection() == frame);
  transformer.SetScreenOffset({160, 120});
  SetScreenOffset(30, 40);
  SetProjectionDistance(1000);
  const Render::RoomProjectedPoint after = transformer.Project(point);
  CHECK(after.screen == before.screen);
  CHECK(after.depth == before.depth);
}

TEST_CASE("Sky dome refuses truncated, out-of-range and unqueued faces",
          "[render][room]") {
  auto transformer = TestTransformer();
  const auto sky = OneFaceSky();
  const auto bytes = std::as_bytes(std::span(&sky, 1));
  const Render::RoomView view = IdentityView(0);
  RecordingQueue refused;
  CHECK(Render::DrawSkyDome(bytes.first(bytes.size() - 1), view, transformer,
                            refused) ==
        Render::RoomDrawStatus::kInvalidGeometry);
  auto invalid = sky;
  invalid.faces[63][1] = Render::kSkyDomeVertexCount;
  CHECK(Render::DrawSkyDome(std::as_bytes(std::span(&invalid, 1)), view,
                            transformer, refused) ==
        Render::RoomDrawStatus::kInvalidGeometry);
  CHECK(refused.packets.empty());
  RecordingQueue full(0);
  CHECK(Render::DrawSkyDome(bytes, view, transformer, full) ==
        Render::RoomDrawStatus::kBufferFull);
}

TEST_CASE("Projection screen offsets round-trip as unsigned halfwords",
          "[render][room]") {
  auto transformer = TestTransformer();
  Render::SetProjectionScreenOffset(transformer, {264, 196});
  CHECK(Render::GetProjectionScreenOffset(transformer) ==
        Render::RoomScreenOffset{264, 196});
  Render::SetProjectionScreenOffset(transformer, {-1, 65536 + 5});
  CHECK(Render::GetProjectionScreenOffset(transformer) ==
        Render::RoomScreenOffset{0xFFFF, 5});
}

namespace {
// The triangle and quad a live draw of a BatchRoom submits, both at `slot`,
// seen through the frame camera.
void CheckLiveRoomItems(std::size_t slot) {
  const auto items = ListedItems();
  REQUIRE(items.size() == 2);
  CHECK(items[0].polygon.corner_count == Render::kDrawTriangleCorners);
  CHECK(items[1].polygon.corner_count == Render::kDrawQuadCorners);
  CHECK(items[0].polygon.corners[0].x == 128);
  CHECK(items[0].polygon.corners[0].y == 88);
  for (const auto& item : items) {
    CHECK(item.slot == slot);
    CHECK(item.polygon.material == Render::DrawMaterial{.gouraud = true,
                                                        .textured = true,
                                                        .page = {0x15},
                                                        .palette = {0x1234}});
  }
}

// A draw once the list is full is refused before it spends any of the frame
// buffer budget.
void CheckLiveRoomListCapacity(LiveFrame& frame, const BatchRoom& room) {
  Render::FrameDrawList& list = Render::GameFrameDrawList();
  const Render::DrawPolygon filler = LinkPolygon(false);
  while (list.ItemCount() < Render::FrameDrawList::kCapacity) {
    REQUIRE(list.SubmitField(filler, 0).has_value());
  }
  VS::Render::packetScratch.primitive_cursor = frame.Buffer();
  CHECK(Render::DrawLiveRoomGeometry(room.groups, room.states, 0) ==
        Render::RoomDrawStatus::kBufferFull);
  CHECK(frame.Used() == 0);
  CHECK(list.RefusedCount() == 1);
}

// Reversed ranges and ranges past the list are refused and change nothing;
// an empty range is accepted, even once the list is closed.
void CheckLiveRoomTintRanges(const Render::DrawPolygon& tinted,
                             const Render::RoomTint& tint) {
  CHECK(Render::TintLiveRoomGeometry(2, 2, tint));
  CHECK_FALSE(Render::TintLiveRoomGeometry(3, 1, tint));
  CHECK_FALSE(Render::TintLiveRoomGeometry(1, 5, tint));
  CHECK(ListedItems()[1].polygon == tinted);
  static_cast<void>(Render::GameFrameDrawList().Abandon());
  CHECK_FALSE(Render::TintLiveRoomGeometry(0, 1, tint));
  CHECK(Render::TintLiveRoomGeometry(0, 0, tint));
}

// Draws a BatchRoom between two `other` items, at slots 3 and 4, so items 1
// and 2 of the list are the room's.
void DrawLiveRoomBetween(const Render::DrawPolygon& other) {
  Render::FrameDrawList& list = Render::GameFrameDrawList();
  REQUIRE(list.SubmitField(other, 3).has_value());
  const BatchRoom room;
  REQUIRE(Render::DrawLiveRoomGeometry(room.groups, room.states, 0) ==
          Render::RoomDrawStatus::kDrawn);
  REQUIRE(list.SubmitField(other, 4).has_value());
}

// Only the room's items 1 and 2 changed from `before`, each by the reference
// tint of RoomTint{-1, 1, 2, 0}.
void CheckOnlyRoomTinted(const std::vector<render_tests::ListedItem>& before,
                         const Render::DrawPolygon& other) {
  const auto after = ListedItems();
  REQUIRE(after.size() == 4);
  CHECK(after[0].polygon == other);
  CHECK(after[1].polygon == ReferenceTinted(before[1].polygon, 0, -4, 4, 8));
  CHECK(after[2].polygon == ReferenceTinted(before[2].polygon, 0, -4, 4, 8));
  CHECK(after[3].polygon == other);
}
}  // namespace

TEST_CASE("Live room draws submit typed items at the frame layer",
          "[render][room][live][typed-draw]") {
  LiveFrame frame;
  auto& clip = Render::LiveRoomClipState();
  CHECK(clip.near_depth == 8);
  const BatchRoom room;
  for (int repeat = 0; repeat < 2; ++repeat) {
    CAPTURE(repeat);
    VS::Render::packetScratch.primitive_cursor = frame.Buffer();
    REQUIRE(Render::DrawLiveRoomGeometry(room.groups, room.states, 0) ==
            Render::RoomDrawStatus::kDrawn);
    CHECK(frame.Used() == 0);
    CHECK(frame.Untouched());
    CHECK(Render::GameFrameDrawList().ItemCount() == 2);
    CheckLiveRoomItems(256);
    REQUIRE(frame.Reopen());
  }
}

TEST_CASE("Live room draws respect the explicit scene origin",
          "[render][room][live][typed-draw]") {
  LiveFrame frame;
  const BatchRoom room;
  REQUIRE(frame.Reopen(100));
  REQUIRE(Render::DrawLiveRoomGeometry(room.groups, room.states, 0) ==
          Render::RoomDrawStatus::kDrawn);
  CheckLiveRoomItems(356);
}

TEST_CASE("Live room draws refuse states that do not match the groups",
          "[render][room][live][typed-draw]") {
  LiveFrame frame;
  const BatchRoom room;
  auto* const before = VS::Render::packetScratch.primitive_cursor;
  CHECK(Render::DrawLiveRoomGeometry(room.groups, {}, 0) ==
        Render::RoomDrawStatus::kInvalidGeometry);
  CHECK(VS::Render::packetScratch.primitive_cursor == before);
  CHECK(Render::GameFrameDrawList().ItemCount() == 0);
  CHECK(Render::DrawLiveRoomGeometry({}, {}, 0) ==
        Render::RoomDrawStatus::kDrawn);
}

TEST_CASE("Live room draws queue nothing before the frame is ready",
          "[render][room][live][typed-draw]") {
  LiveFrame frame;
  const BatchRoom room;
  auto* const before = VS::Render::packetScratch.primitive_cursor;
  const auto check_nothing_queued = [&] {
    CHECK(Render::DrawLiveRoomGeometry(room.groups, room.states, 0) ==
          Render::RoomDrawStatus::kDrawn);
    CHECK(VS::Render::packetScratch.primitive_cursor == before);
    CHECK(Render::GameFrameDrawList().ItemCount() == 0);
  };
  SECTION("invalid scene origin") {
    CHECK_FALSE(frame.Reopen(frame.ordering.size()));
    check_nothing_queued();
  }
  SECTION("no open draw list") {
    static_cast<void>(Render::GameFrameDrawList().Abandon());
    check_nothing_queued();
  }
  SECTION("geometry no longer consumes primitive storage") {
    VS::Render::packetScratch.primitive_cursor = nullptr;
    REQUIRE(Render::DrawLiveRoomGeometry(room.groups, room.states, 0) ==
            Render::RoomDrawStatus::kDrawn);
    CHECK(Render::FieldDrawCount() == 2);
    CHECK(frame.Untouched());
  }
}

TEST_CASE("Live room draws respect partial and exhausted field capacity",
          "[render][room][live][typed-draw]") {
  LiveFrame frame;
  const BatchRoom room;
  render_tests::LeaveDrawCapacity(1);
  CHECK(Render::DrawLiveRoomGeometry(room.groups, room.states, 0) ==
        Render::RoomDrawStatus::kBufferFull);
  CHECK(Render::RemainingFieldDraws() == 0);
  CHECK(render_tests::ListedItems().back().polygon.corner_count == 3);
  CHECK(frame.Used() == 0);
  CHECK(frame.Untouched());
  REQUIRE(frame.Reopen());
  CheckLiveRoomListCapacity(frame, room);
}

TEST_CASE("Live room tint adjusts only the room's draw items",
          "[render][room-tint][live][typed-draw]") {
  LiveFrame frame;
  const Render::DrawPolygon other = TintPolygon(false);
  DrawLiveRoomBetween(other);
  const auto before = ListedItems();
  REQUIRE(before.size() == 4);
  const Render::RoomTint tint{-1, 1, 2, 0};
  CHECK(Render::TintLiveRoomGeometry(1, 3, tint));
  CheckOnlyRoomTinted(before, other);
  const Render::DrawPolygon tinted = ListedItems()[1].polygon;
  CheckLiveRoomTintRanges(tinted, tint);
}

TEST_CASE("Room draw entries no longer resolve through module addresses",
          "[render][room][redirect-binding]") {
  const auto symbols = VS::Content::ModuleSymbols();
  constexpr std::array<std::uint32_t, 21> kRetired{
      0x8009723C, 0x80097388, 0x8009797C, 0x80097A10, 0x80097AEC, 0x80097CF0,
      0x80097F70, 0x80098014, 0x800980F8, 0x80098160, 0x8009817C, 0x80098194,
      0x800981B8, 0x8009820C, 0x800983F8, 0x800985AC, 0x80098648, 0x80098D6C,
      0x80098E50, 0x800994D4, 0x800994F4};
  for (const auto address : kRetired) {
    CAPTURE(address);
    CHECK(VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                            address) == nullptr);
  }
}
