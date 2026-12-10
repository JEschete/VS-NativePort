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

#include "Battle/Sphere.hpp"
#include "Battle/SphereDraw.hpp"
#include "Battle/SphereGeometryLive.hpp"
#include "Battle/TargetingDraw.hpp"
#include "Battle/TargetingDrawLive.hpp"
#include "Core/Gte.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Render/Display.hpp"
#include "Render/Frame.hpp"
#include "Render/Render.hpp"

namespace {
namespace battle = VS::Battle;
namespace math = VS::Core::Math;

constexpr std::int16_t kUnit = 4096;
constexpr std::uint32_t kColor = 0x010401;
constexpr std::uint32_t kWireCommand = 0x44000000;
constexpr std::uint32_t kSegmentStep = 0x02000000;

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
  std::uint32_t command_color = 0;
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
                const battle::TargetWirePoint& end, std::uint32_t command_color,
                int intensity) override {
    calls.emplace_back("line");
    lines.push_back({start, end, command_color, intensity});
  }
};

battle::TargetWireVolume Volume() {
  return {.extents = {4, 4, 4, 0}, .angle = 0, .position = {10, 20, 30}};
}

namespace gte = VS::Core::Gte;

class ReferenceWireCanvas final : public RecordingCanvas {
 public:
  math::Mat3 VolumeTransform(const battle::TargetVolumeExtents& scale,
                             std::int16_t tilt) override {
    return battle::BuildSphereVolumeTransform(scale, tilt);
  }
  void BeginProjection() override {
    const auto& view = VS::Render::FrameScratchpad().view_matrix;
    gte::SetRotMatrix(&view);
    gte::SetTransMatrix(&view);
  }
  battle::TargetWirePoint Project(
      const battle::TargetWorldPoint& world) override {
    const gte::SVECTOR point = {world[0], world[1], world[2], 0};
    gte::LoadV0(&point);
    gte::Rtps();
    gte::Word screen{};
    gte::Word depth{};
    gte::StoreSxy2(&screen);
    gte::StoreSz3Otz(&depth);
    return {.x = math::WrapSigned16(screen),
            .y = math::WrapSigned16(static_cast<std::uint32_t>(screen) >> 16),
            .depth = math::WrapSigned16(depth)};
  }
};

struct LiveWireFrame {
  VS::Render::FrameScratch saved_frame = VS::Render::FrameScratchpad();
  void* saved_buffer = VS::Render::legacyPrimitiveBuffers[0];
  int saved_framebuffer = VS::Render::frameBuf;
  battle::TargetSphereSetupView* saved_sphere = battle::targetSphere;
  gte::MATRIX saved_transform = battle::LiveSphereWorkspace().volume_transform;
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
    gte::Reset();
  }
  LiveWireFrame(const LiveWireFrame&) = delete;
  LiveWireFrame& operator=(const LiveWireFrame&) = delete;
  LiveWireFrame(LiveWireFrame&&) = delete;
  LiveWireFrame& operator=(LiveWireFrame&&) = delete;

  void BeginDraw(int draw, int depth, bool exhausted) {
    std::ranges::fill(storage, 0xDEADBEEF);
    ordering.fill(0xFFFFFF);
    auto& frame = VS::Render::FrameScratchpad();
    frame.primitive_cursor = storage.data() + (exhausted ? 0x8001 : 1);
    frame.view_matrix = {{{4096, 1024, 0}, {0, 4096, 0}, {0, 0, 4096}},
                         {draw == 0 ? 32 : -128, -16, depth}};
    gte::SetGeomOffset(draw == 0 ? 160 : -90, 120);
    gte::SetGeomScreen(draw == 0 ? 256 : 65535);
  }

  void CheckPackets(const std::vector<DrawnLine>& lines, bool exhausted) {
    std::array<std::uint32_t, 2064> expected_ordering{};
    expected_ordering.fill(0xFFFFFF);
    auto* const begin = storage.data() + 1;
    auto* packet = begin;
    for (const auto& source : lines) {
      const auto line = battle::DrawSphereWireLine(
          source.start, source.end, source.command_color, source.intensity);
      if (!line.has_value() || exhausted) continue;
      auto& link = expected_ordering.at(line->slot + 16);
      const std::array<std::uint32_t, 5> expected{
          (link & 0xFFFFFF) | 0x04000000, line->mode, line->color,
          line->start_xy, line->end_xy};
      CHECK(std::equal(expected.begin(), expected.end(), packet));
      link = VS::Legacy::GpuHandle(packet);
      packet += expected.size();
    }
    if (exhausted) {
      CHECK(VS::Render::FrameScratchpad().primitive_cursor == begin + 0x8000);
      CHECK(std::ranges::all_of(
          storage, [](std::uint32_t word) { return word == 0xDEADBEEF; }));
    } else {
      CHECK(VS::Render::FrameScratchpad().primitive_cursor == packet);
    }
    CHECK(ordering == expected_ordering);
    CHECK(storage.front() == 0xDEADBEEF);
    CHECK(storage.back() == 0xDEADBEEF);
  }
};

struct WireRegisterProbe {
  gte::Word screen{};
  math::PerspectiveProjection projection = gte::SharedProjection();

  WireRegisterProbe() {
    const gte::MATRIX transform = {{{4096, 0, 0}, {0, 4096, 0}, {0, 0, 4096}},
                                   {12, 17, 641}};
    const gte::SVECTOR point = {2, 5, 9, 0};
    gte::SetRotMatrix(&transform);
    gte::SetTransMatrix(&transform);
    gte::LoadV0(&point);
    gte::Rtps();
    gte::StoreSxy2(&screen);
  }
  void Check() const {
    gte::Word current_screen{};
    gte::StoreSxy2(&current_screen);
    CHECK(current_screen == screen);
    CHECK(gte::SharedProjection() == projection);
    for (int repeat = 0; repeat < 2; ++repeat) {
      gte::VECTOR current{};
      gte::StoreLvnl(&current);
      CHECK(current.vx == 14);
      CHECK(current.vy == 22);
      CHECK(current.vz == 650);
      gte::Rtv0Tr();
    }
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

TEST_CASE("Live target wires preserve packets and independent projection",
          "[battle][targeting][target-wire-explicit]") {
  const bool exhausted = GENERATE(false, true);
  const int skip = GENERATE(0, 1, 2);
  const int depth = GENERATE(-1024, 0, 2048, 8191, 65535);
  LiveWireFrame frame;
  for (int draw = 0; draw < 2; ++draw) {
    frame.BeginDraw(draw, depth, exhausted);
    const auto expected = PrepareWire(frame, skip, draw);
    const WireRegisterProbe independent;
    battle::DrawLiveSphereVolumeWireframe(&frame.shape,
                                          static_cast<int>(kColor));
    independent.Check();
    frame.CheckPackets(expected, exhausted);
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
  CHECK(first.command_color == (kWireCommand | kColor) - kSegmentStep);
  CHECK(first.intensity == 32 - ((31 + 30 - 16) / 5));
}

TEST_CASE("Typed sphere wireframe lowers the command by each segment step",
          "[battle][targeting][typed]") {
  RecordingCanvas canvas;
  DrawJoinScene(canvas);
  REQUIRE(canvas.lines.size() == 2);
  const auto& second = canvas.lines[1];
  CHECK(second.start.depth == 32);
  CHECK(second.end.y == 21);
  CHECK(second.command_color == (kWireCommand | kColor) - 2 * kSegmentStep);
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
