#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <span>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Battle/HudRenderingLiveFixture.hpp"
#include "Battle/Sphere.hpp"
#include "Battle/SphereDraw.hpp"
#include "Battle/SphereGeometryLive.hpp"
#include "Battle/TargetingDraw.hpp"
#include "Battle/TargetingDrawLive.hpp"
#include "Core/Math/Records.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Render/Display.hpp"
#include "Render/Frame.hpp"
#include "Render/Render.hpp"
#include "TestSupport/LiveProjection.hpp"

namespace {
namespace battle = VS::Battle;
namespace math = VS::Core::Math;

constexpr std::int16_t kUnit = 4096;
constexpr std::uint32_t kColor = 0x010401;

math::Mat3 Identity() {
  math::Mat3 matrix;
  for (int index = 0; index < math::kMatrixOrder; ++index) {
    matrix.m[index][index] = kUnit;
  }
  return matrix;
}

struct DrawnLine {
  battle::TargetWirePoint start;
  battle::TargetWirePoint end;
  battle::TargetWireColor color;
  int intensity = 0;
};

// Projects a world point onto itself so the expected screen coordinates are
// the world coordinates.
class RecordingCanvas : public battle::TargetWireCanvas {
 public:
  math::Mat3 transform = Identity();
  std::vector<std::string> calls;
  std::vector<DrawnLine> lines;
  battle::TargetVolumeExtents extents{};
  std::int16_t angle = 0;

  math::Mat3 VolumeTransform(const battle::TargetVolumeExtents& scale,
                             std::int16_t tilt) override {
    calls.emplace_back("transform");
    extents = scale;
    angle = tilt;
    return transform;
  }
  void BeginProjection() override { calls.emplace_back("view"); }
  battle::TargetWirePoint Project(
      const battle::TargetWorldPoint& world) override {
    calls.emplace_back("project");
    return {.x = world[0], .y = world[1], .depth = world[2]};
  }
  void DrawLine(const battle::TargetWirePoint& start,
                const battle::TargetWirePoint& end,
                battle::TargetWireColor color, int intensity) override {
    calls.emplace_back("line");
    lines.push_back({start, end, color, intensity});
  }
};

battle::TargetWireVolume Volume() {
  return {.extents = {4, 4, 4, 0}, .angle = 0, .position = {10, 20, 30}};
}

class ReferenceWireCanvas final : public RecordingCanvas {
 public:
  math::Mat3 VolumeTransform(const battle::TargetVolumeExtents& scale,
                             std::int16_t tilt) override {
    return battle::BuildSphereVolumeTransform(scale, tilt);
  }
  void BeginProjection() override {
    view_ = VS::Render::FrameScratchpad().view_matrix;
  }
  battle::TargetWirePoint Project(
      const battle::TargetWorldPoint& world) override {
    const auto vertex =
        VS::test_support::ProjectThrough(view_, {world[0], world[1], world[2]});
    return {.x = vertex.screen_x,
            .y = vertex.screen_y,
            .depth = math::WrapSigned16(vertex.QuarterDepth())};
  }

 private:
  math::MATRIX view_{};
};

struct LiveWireFrame {
  hud_rendering_fixture::InterfaceScene scene;
  VS::Render::FrameScratch saved_frame = VS::Render::FrameScratchpad();
  void* saved_buffer = VS::Render::legacyPrimitiveBuffers[0];
  int saved_framebuffer = VS::Render::frameBuf;
  battle::TargetSphereSetupView* saved_sphere = battle::targetSphere;
  math::MATRIX saved_transform = battle::LiveSphereWorkspace().volume_transform;
  battle::TargetSphereRecord sphere{};
  battle::TargetVolume shape{};
  std::vector<std::uint32_t> storage =
      std::vector<std::uint32_t>(0x8002, 0xDEADBEEF);
  std::array<std::uint32_t, 2064> ordering{};

  LiveWireFrame() {
    VS::Render::frameBuf = 0;
    VS::Render::legacyPrimitiveBuffers[0] = storage.data() + 1;
    VS::Render::FrameScratchpad() = {};
    VS::Render::FrameScratchpad().ordering_table = ordering.data() + 16;
    battle::targetSphere =
        reinterpret_cast<battle::TargetSphereSetupView*>(&sphere);
  }
  ~LiveWireFrame() {
    VS::Render::FrameScratchpad() = saved_frame;
    VS::Render::legacyPrimitiveBuffers[0] = saved_buffer;
    VS::Render::frameBuf = saved_framebuffer;
    battle::targetSphere = saved_sphere;
    battle::LiveSphereWorkspace().volume_transform = saved_transform;
  }
  LiveWireFrame(const LiveWireFrame&) = delete;
  LiveWireFrame& operator=(const LiveWireFrame&) = delete;
  LiveWireFrame(LiveWireFrame&&) = delete;
  LiveWireFrame& operator=(LiveWireFrame&&) = delete;

  void BeginDraw(int draw, int depth, bool exhausted) {
    VS::test_support::BeginPacketDraw(storage, ordering, draw, depth,
                                      exhausted);
    scene.Open(ordering);
  }

  void CheckLines(const std::vector<DrawnLine>& lines, bool exhausted) {
    const auto draws = render_tests::ListedItems();
    std::size_t index = 0;
    for (const auto& source : lines) {
      const auto line = battle::DrawSphereWireLine(
          source.start, source.end, source.color, source.intensity);
      if (!line) continue;
      REQUIRE(index < draws.size());
      CHECK(draws.at(index).slot == static_cast<std::size_t>(line->depth) + 16);
      CHECK(draws.at(index).polygon == line->geometry);
      ++index;
    }
    CHECK(index == draws.size());
    CHECK(VS::Render::FrameScratchpad().primitive_cursor ==
          storage.data() + 1 + (exhausted ? 0x8000 : 0));
    CHECK(std::ranges::all_of(storage,
                              [](auto word) { return word == 0xDEADBEEF; }));
    CHECK(std::ranges::all_of(ordering,
                              [](auto word) { return word == 0xFFFFFF; }));
  }
};

constexpr std::array<battle::TargetWireVertex, 4> kLiveVertices{{
    {.position = {-64, 32, -128}, .segment = 0},
    {.position = {64, -32, 128}, .segment = 1},
    {.position = {-32768, 32767, 0}, .segment = 0},
    {.position = {32767, -32768, 32}, .segment = 2},
}};

std::vector<DrawnLine> PrepareWire(LiveWireFrame& frame, int skip, int draw) {
  auto volume = Volume();
  if (skip == 1) volume.extents = {0, 9, 0, 0};
  volume.angle = 192;
  const battle::TargetWireState wire{
      .phase_a = 128,
      .phase_b = -64,
      .phase_c = 32,
      .pulse = static_cast<std::int16_t>(draw == 0 ? 7 : 16),
      .depth = 512,
      .vertices = std::span(kLiveVertices).first(skip == 2 ? 1 : 4)};
  std::copy(volume.extents.begin(), volume.extents.end(),
            std::begin(frame.shape.scale.extents));
  std::copy(volume.position.begin(), volume.position.end(),
            std::begin(frame.shape.position));
  frame.shape.angle = volume.angle;
  frame.sphere.wire_phase_a = wire.phase_a;
  frame.sphere.wire_phase_b = wire.phase_b;
  frame.sphere.wire_phase_c = wire.phase_c;
  frame.sphere.wire_shape = wire.pulse;
  frame.sphere.depth = wire.depth;
  frame.sphere.vertex_count = static_cast<std::int16_t>(wire.vertices.size());
  for (std::size_t index = 0; index < wire.vertices.size(); ++index) {
    const auto& vertex = wire.vertices[index];
    auto& live = frame.sphere.wire_vertices[index];
    std::copy(vertex.position.begin(), vertex.position.end(),
              std::begin(live.xyz));
    live.segment = vertex.segment;
  }
  ReferenceWireCanvas expected;
  battle::DrawSphereVolumeWireframe(wire, volume, kColor, expected);
  return expected.lines;
}
}  // namespace

TEST_CASE("Live target wires preserve line geometry and independent projection",
          "[battle][targeting][target-wire-explicit]") {
  const bool exhausted = GENERATE(false, true);
  const int skip = GENERATE(0, 1, 2);
  const int depth = GENERATE(-1024, 0, 2048, 8191, 65535);
  LiveWireFrame frame;
  for (int draw = 0; draw < 2; ++draw) {
    frame.BeginDraw(draw, depth, exhausted);
    const auto expected = PrepareWire(frame, skip, draw);
    const VS::test_support::FrameProjectionProbe independent;
    battle::DrawLiveSphereVolumeWireframe(&frame.shape,
                                          static_cast<int>(kColor));
    independent.Check();
    frame.CheckLines(expected, exhausted);
  }
}

TEST_CASE("Typed sphere wireframe draws nothing for too few vertices",
          "[battle][targeting][typed]") {
  const std::array<battle::TargetWireVertex, 1> vertices{};
  RecordingCanvas canvas;
  battle::DrawSphereVolumeWireframe({.vertices = vertices}, Volume(), kColor,
                                    canvas);
  CHECK(canvas.calls.empty());
}

TEST_CASE("Typed sphere wireframe draws nothing without horizontal extent",
          "[battle][targeting][typed]") {
  const std::array<battle::TargetWireVertex, 2> vertices{};
  auto volume = Volume();
  volume.extents = {0, 9, 0, 0};
  RecordingCanvas canvas;
  battle::DrawSphereVolumeWireframe({.vertices = vertices}, volume, kColor,
                                    canvas);
  CHECK(canvas.calls.empty());
}

namespace {
battle::TargetWireVolume JoinVolume() {
  auto volume = Volume();
  volume.extents = {2, 7, 5, 0x30};
  volume.angle = 0x123;
  return volume;
}

void DrawJoinScene(RecordingCanvas& canvas) {
  const std::array<battle::TargetWireVertex, 4> vertices{{
      {.position = {0, 0, 0}, .segment = 3},
      {.position = {1, 0, 1}, .segment = 1},
      {.position = {0, 1, 0}, .segment = 0},
      {.position = {0, 0, 2}, .segment = 2},
  }};
  battle::DrawSphereVolumeWireframe({.depth = 8, .vertices = vertices},
                                    JoinVolume(), kColor, canvas);
}
}  // namespace

TEST_CASE("Typed sphere wireframe projects flagged vertices in order",
          "[battle][targeting][typed]") {
  RecordingCanvas canvas;
  DrawJoinScene(canvas);
  CHECK(canvas.extents == JoinVolume().extents);
  CHECK(canvas.angle == JoinVolume().angle);
  CHECK(canvas.calls == std::vector<std::string>{"transform", "view", "project",
                                                 "project", "line", "project",
                                                 "project", "line"});
}

TEST_CASE("Typed sphere wireframe fades and colours the first segment",
          "[battle][targeting][typed]") {
  RecordingCanvas canvas;
  DrawJoinScene(canvas);
  REQUIRE(canvas.lines.size() == 2);
  const auto& first = canvas.lines[0];
  CHECK(first.start.x == 11);
  CHECK(first.start.depth == 31);
  CHECK(first.end.x == 10);
  CHECK(first.end.depth == 30);
  CHECK(first.color.rgb == kColor);
  CHECK(first.color.translucent);
  CHECK(first.intensity == 32 - ((31 + 30 - 16) / 5));
}

TEST_CASE("Typed sphere wireframe uses opaque even segments",
          "[battle][targeting][typed]") {
  RecordingCanvas canvas;
  DrawJoinScene(canvas);
  REQUIRE(canvas.lines.size() == 2);
  const auto& second = canvas.lines[1];
  CHECK(second.start.depth == 32);
  CHECK(second.end.y == 21);
  CHECK(second.color.rgb == kColor);
  CHECK_FALSE(second.color.translucent);
  CHECK(second.intensity == 32 - ((32 + 30 - 16) / 5));
}

TEST_CASE("Typed sphere wireframe pulses, tilts and saturates world points",
          "[battle][targeting][typed]") {
  const std::array<battle::TargetWireVertex, 2> vertices{{
      {.position = {1, 0, 0}},
      {.position = {INT16_MAX, INT16_MIN, 0}, .segment = 1},
  }};
  auto volume = Volume();
  volume.position = {0, 0, 0};
  RecordingCanvas canvas;
  canvas.transform.m[0][0] = 2 * kUnit;
  // A quarter-turn pulse (cos(16 * 64) is zero) collapses the wire onto the
  // volume centre.
  battle::DrawSphereVolumeWireframe({.pulse = 16, .vertices = vertices}, volume,
                                    kColor, canvas);
  REQUIRE(canvas.lines.size() == 1);
  CHECK(canvas.lines[0].end.x == 0);
  CHECK(canvas.lines[0].start.x == 0);

  RecordingCanvas full;
  full.transform.m[0][0] = 2 * kUnit;
  full.transform.m[1][1] = 2 * kUnit;
  battle::DrawSphereVolumeWireframe({.vertices = vertices}, volume, kColor,
                                    full);
  REQUIRE(full.lines.size() == 1);
  CHECK(full.lines[0].end.x == 2);
  CHECK(full.lines[0].start.x == INT16_MAX);
  CHECK(full.lines[0].start.y == INT16_MIN);
}
