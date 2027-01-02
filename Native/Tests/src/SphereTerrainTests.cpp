#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <type_traits>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Battle/Action.hpp"
#include "Battle/ActionFlow.hpp"
#include "Battle/ActionPreviewLive.hpp"
#include "Battle/ActionResolution.hpp"
#include "Battle/Ai/PlanningWorkspaceLive.hpp"
#include "Battle/HudRenderingLiveFixture.hpp"
#include "Battle/Sphere.hpp"
#include "Battle/SphereDraw.hpp"
#include "Battle/SphereDrawLive.hpp"
#include "Battle/SphereLifecycleLive.hpp"
#include "Battle/SphereTerrain.hpp"
#include "Battle/SphereTerrainLive.hpp"
#include "Battle/TargetPages.hpp"
#include "Battle/TargetingLive.hpp"
#include "Battle/TargetingState.hpp"
#include "Core/Math/MatrixLive.hpp"
#include "Core/Math/Projection.hpp"
#include "Core/Math/Records.hpp"
#include "Field/Interactions.hpp"
#include "Input/ControllerLive.hpp"
#include "Menu/Framework/Menus.hpp"
#include "Render/Display.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/FieldTextLive.hpp"
#include "Render/Frame.hpp"
#include "Render/Render.hpp"
#include "Render/UiPackets.hpp"
#include "TestSupport/ActionCategoryRoot.hpp"
#include "TestSupport/CompactFontFixture.hpp"
#include "TestSupport/LiveProjection.hpp"
#include "TestSupport/NativeGpu.hpp"

using VS::Core::Math::MATRIX;
using VS::Core::Math::SVECTOR;
using VS::test_support::SetProjectionDistance;
using VS::test_support::SetScreenOffset;

using VS::Battle::ActionRequestRecord;
using VS::Battle::ActionState;

namespace {
namespace r = VS::Render;
constexpr std::uint32_t kGuard = 0xA1B2C3D4;

struct SliceFixture {
  hud_rendering_fixture::InterfaceScene scene;
  VS::Battle::TargetSphereSetupView storage{};
  VS::Battle::TargetSphereSetupView* saved_sphere = VS::Battle::targetSphere;
  VS::Render::FrameScratch saved_frame = VS::Render::FrameScratchpad();
  std::uint32_t saved_control = VS::Field::controlMode;
  std::uint32_t saved_action_mode = VS::Battle::actionFlowMode;
  void* saved_buffer =
      VS::Render::legacyPrimitiveBuffers[VS::Render::frameBuf & 1];
  std::array<std::uint32_t, 2050> ordering{};
  std::vector<std::uint32_t> packets =
      std::vector<std::uint32_t>(65538, kGuard);
  SVECTOR center{64, -64, 64, 0};
  MATRIX shape{{{256, 0, 0}, {0, 256, 0}, {0, 0, 256}}, {0, 0, 0}};

  explicit SliceFixture(r::NativeRenderer* gpu = nullptr) : scene(gpu) {
    VS::Render::legacyPrimitiveBuffers[VS::Render::frameBuf & 1] =
        packets.data() + 1;
    VS::Battle::targetSphere = &storage;
    VS::Battle::InitializeSphereEntry();
    for (int& value : Sphere().terrain_heights) value = Terrain(0, -1024);
    Camera(0);
  }

  ~SliceFixture() {
    VS::Battle::ResetTargetPages();
    VS::Battle::targetSphere = saved_sphere;
    VS::Render::FrameScratchpad() = saved_frame;
    VS::Field::controlMode = saved_control;
    VS::Battle::actionFlowMode = saved_action_mode;
    VS::Render::legacyPrimitiveBuffers[VS::Render::frameBuf & 1] = saved_buffer;
  }

  static int Terrain(int floor, int ceiling) {
    const auto packed = (static_cast<std::uint32_t>(ceiling) << 17) |
                        ((static_cast<std::uint32_t>(floor) & 0x7FFF) << 2) | 1;
    int result = 0;
    std::memcpy(&result, &packed, sizeof result);
    return result;
  }

  VS::Battle::TargetSphereRecord& Sphere() {
    return *reinterpret_cast<VS::Battle::TargetSphereRecord*>(&storage);
  }

  void Camera(int yaw) {
    SVECTOR angles{512, static_cast<std::int16_t>(yaw), 0, 0};
    MATRIX camera{};
    VS::Core::Math::BuildLiveRotationXyz(&angles, &camera);
    camera.t[2] = 2048;
    VS::Render::FrameScratchpad().view_matrix = camera;
    SetScreenOffset(160, 112);
    SetProjectionDistance(256);
    Sphere().camera_yaw = static_cast<std::int16_t>(yaw);
  }

  std::vector<std::uint32_t> Draw(int scale = 4096) {
    ordering.fill(0xFFFFFF);
    ordering.front() = ordering.back() = kGuard;
    std::fill(packets.begin(), packets.end(), kGuard);
    VS::Render::packetScratch.ordering_table = ordering.data() + 1;
    VS::Render::packetScratch.primitive_cursor = packets.data() + 1;
    scene.Open(ordering, 1);
    VS::Battle::DrawLiveSphereTerrainIntersection(center, shape, scale);
    REQUIRE(ordering.front() == kGuard);
    REQUIRE(ordering.back() == kGuard);
    REQUIRE(packets.front() == kGuard);
    REQUIRE(packets.back() == kGuard);
    REQUIRE(r::packetScratch.primitive_cursor == packets.data() + 1);
    std::vector<std::uint32_t> geometry;
    for (const auto& item : render_tests::ListedItems()) {
      CheckScanline(item);
      for (const auto& corner : std::span(item.polygon.corners).first<2>()) {
        geometry.push_back(
            static_cast<std::uint32_t>(r::PackScreenWord(corner.x, corner.y)));
      }
    }
    return geometry;
  }

  static void CheckScanline(const render_tests::ListedItem& item) {
    const auto& draw = item.polygon;
    REQUIRE(r::IsFieldLine(draw));
    REQUIRE(draw.material.semi_transparent);
    REQUIRE(draw.material.solid_blend == r::BlendMode::kAdd);
    const auto& a = draw.corners[0];
    const auto& b = draw.corners[1];
    REQUIRE(a.y >= 0);
    REQUIRE(a.y < 224);
    REQUIRE(a.x < b.x);
    REQUIRE(a ==
            r::DrawCorner{a.x, a.y, 0, static_cast<std::uint8_t>(a.y / 2), 0});
    REQUIRE(b == r::DrawCorner{b.x, a.y, 0, a.green, 0});
    REQUIRE(static_cast<std::size_t>(item.slot - 1) < 2048);
  }
};

struct SphereLabelFixture {
  SliceFixture slice;
  VS::test_support::CompactFontFixture font;
  std::array<std::uint32_t, 2200> ordering{};
  void* saved_buffer =
      VS::Render::legacyPrimitiveBuffers[VS::Render::frameBuf & 1];

  explicit SphereLabelFixture(r::NativeRenderer* gpu = nullptr) : slice(gpu) {
    VS::Render::legacyPrimitiveBuffers[VS::Render::frameBuf & 1] =
        slice.packets.data() + 1;
    font.metrics.glyphs.fill({0, 76, 6, 10, 6, true});
    VS::Render::FrameScratchpad() = {};
    for (int axis = 0; axis < 3; ++axis) {
      VS::Render::FrameScratchpad().view_matrix.m[axis][axis] = 4096;
    }
    VS::Render::FrameScratchpad().view_matrix.t[2] = 2048;
    VS::Render::packetScratch.ordering_table = ordering.data() + 64;
    VS::Render::packetScratch.overlay_ordering_table = ordering.data() + 32;
    VS::Render::packetScratch.primitive_cursor = slice.packets.data() + 1;
    slice.scene.Open(ordering, 64);
  }

  ~SphereLabelFixture() {
    VS::Render::legacyPrimitiveBuffers[VS::Render::frameBuf & 1] = saved_buffer;
  }

  void Labels(int count) {
    static char text[] = "TARGET";
    for (int index = 0; index < count; ++index) {
      auto& label = slice.Sphere().labels[index];
      label.state = 1;
      label.depth = 1;
      label.screen_x = static_cast<int16_t>(index % 2 ? 248 : -4);
      label.offset_y = static_cast<char>(index % 8 * 11);
      label.pulse_phase = 20;
      label.world_position = {1083, -650, 2008, 0};
      label.text = text;
    }
  }
};

struct ExtendedPageFixture : SliceFixture {
  std::array<VS::Battle::TargetPreview, 40> entries{};

  ExtendedPageFixture() {
    for (std::size_t index = 0; index < entries.size(); ++index) {
      entries[index].actor_id = static_cast<char>(2 + index / 5);
      entries[index].limb = static_cast<std::int32_t>(index % 5);
    }
    VS::Battle::SetLiveSphereTargets(entries, 0);
  }
};

int Coverage(const std::vector<std::uint32_t>& lines) {
  int pixels = 0;
  for (std::size_t index = 0; index < lines.size(); index += 2) {
    pixels += static_cast<std::int16_t>(lines[index + 1]) -
              static_cast<std::int16_t>(lines[index]);
  }
  return pixels;
}

struct SliceLine {
  int y = 0;
  int begin = 0;
  int end = 0;
  int depth = 0;
};

// Projects through the frame view and projection, as an oracle for the typed
// slice.
class ReferenceSliceCanvas final : public VS::Battle::SphereTerrainCanvas {
 public:
  explicit ReferenceSliceCanvas(const MATRIX& view) : view_(view) {}

  std::vector<SliceLine> lines;

  VS::Battle::SphereScreenPoint Project(int x, int y, int z) override {
    const auto vertex = VS::test_support::ProjectThrough(
        view_, {static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                static_cast<std::int16_t>(z)});
    return {vertex.screen_x, vertex.screen_y, vertex.QuarterDepth()};
  }
  void DrawLine(int y, int begin, int end, int depth) override {
    lines.push_back({y, begin, end, depth});
  }

 private:
  MATRIX view_;
};

std::vector<SliceLine> ReferenceSlice(SliceFixture& fixture, int scale) {
  auto& sphere = fixture.Sphere();
  std::array<std::uint16_t, VS::Battle::kSphereWireEdges> edges{};
  std::memcpy(edges.data(), sphere.wire_edges, sizeof edges);
  const VS::Battle::SphereTerrainTables tables{
      std::span<const int, VS::Battle::kSphereTerrainCells>(
          sphere.terrain_heights),
      edges,
      std::span<const std::uint8_t, VS::Battle::kSphereTerrainCells>(
          sphere.terrain_row_flags),
      sphere.camera_yaw};
  ReferenceSliceCanvas canvas(VS::Render::FrameScratchpad().view_matrix);
  VS::Battle::DrawSphereTerrainIntersection(
      {fixture.center.vx, fixture.center.vy, fixture.center.vz},
      {fixture.shape.m[0][0], fixture.shape.m[2][0], fixture.shape.m[0][2],
       fixture.shape.m[2][2]},
      scale, tables, canvas);
  return canvas.lines;
}

void CheckSliceLines(const SliceFixture& fixture,
                     const std::vector<SliceLine>& lines) {
  std::array<std::uint32_t, 2050> expected_ordering{};
  expected_ordering.fill(0xFFFFFF);
  expected_ordering.front() = expected_ordering.back() = kGuard;
  const auto draws = render_tests::ListedItems();
  REQUIRE(draws.size() == lines.size());
  for (std::size_t i = 0; i < lines.size(); ++i) {
    const auto& line = lines.at(i);
    const auto& item = draws.at(i);
    CHECK(item.slot == static_cast<std::size_t>(line.depth) + 1);
    CHECK(item.polygon.corners[0].x == line.begin);
    CHECK(item.polygon.corners[1].x == line.end);
    CHECK(item.polygon.corners[0].y == line.y);
  }
  CHECK(r::packetScratch.primitive_cursor == fixture.packets.data() + 1);
  CHECK(fixture.ordering == expected_ordering);
}

// The projection of `point` through the frame view and projection.
VS::Core::Math::PerspectiveVertex ReferenceProject(const SVECTOR& point) {
  return VS::test_support::ProjectThrough(
      VS::Render::FrameScratchpad().view_matrix,
      VS::Core::Math::PositionOf(point));
}

// Distinct cursor poses and blink brightness in the module tables the live
// cursor reads, restored afterwards.
struct CursorTableSeed {
  VS::Battle::PositionCursorSpriteOffsetTable saved_offsets =
      VS::Battle::positionCursorSpriteOffsets;
  VS::Battle::PositionCursorSpriteSizeTable saved_sizes =
      VS::Battle::positionCursorSpriteSizes;
  VS::Battle::PositionCursorSpriteTexCoordTable saved_texcoords =
      VS::Battle::positionCursorSpriteTexCoords;
  std::array<std::uint8_t, VS::Battle::kSphereCursorBlinkFrames>
      saved_brightness{};
  std::uint8_t saved_blink = VS::Battle::positionCursorBlinkFrame;
  VS::Battle::SphereCursorTables tables;

  CursorTableSeed() {
    std::copy_n(VS::Menu::Framework::cursorBrightnessAnimation,
                saved_brightness.size(), saved_brightness.begin());
    for (std::size_t pose = 0; pose < VS::Battle::kSphereCursorPoses; ++pose) {
      const auto step = static_cast<std::int32_t>(pose);
      tables.offsets[pose] = ((-6 - step) * 0x10000) + ((3 * step) - 7);
      tables.sizes[pose] = ((16 + step) * 0x10000) + 8 + (2 * step);
      tables.texcoords[pose] = static_cast<std::uint16_t>(step * 0x1010);
      VS::Battle::positionCursorSpriteOffsets[pose] = tables.offsets[pose];
      VS::Battle::positionCursorSpriteSizes[pose] = tables.sizes[pose];
      VS::Battle::positionCursorSpriteTexCoords[pose] =
          0x37FD0000 | tables.texcoords[pose];
    }
    for (std::size_t frame = 0; frame < tables.brightness.size(); ++frame) {
      tables.brightness[frame] = static_cast<std::uint8_t>(0x90 + (frame * 7));
      VS::Menu::Framework::cursorBrightnessAnimation[frame] =
          tables.brightness[frame];
    }
  }

  ~CursorTableSeed() {
    VS::Battle::positionCursorSpriteOffsets = saved_offsets;
    VS::Battle::positionCursorSpriteSizes = saved_sizes;
    VS::Battle::positionCursorSpriteTexCoords = saved_texcoords;
    std::copy(saved_brightness.begin(), saved_brightness.end(),
              VS::Menu::Framework::cursorBrightnessAnimation);
    VS::Battle::positionCursorBlinkFrame = saved_blink;
  }

  CursorTableSeed(const CursorTableSeed&) = delete;
  CursorTableSeed& operator=(const CursorTableSeed&) = delete;
};

void CheckCursorSprite(const r::DrawPolygon& draw,
                       const VS::Battle::SphereCursorSprite& sprite) {
  const auto& a = draw.corners.front();
  const auto& b = draw.corners.back();
  CHECK(a.x == r::ScreenCoordinate(static_cast<std::int16_t>(sprite.xy)));
  CHECK(a.y == r::ScreenCoordinate(static_cast<std::int16_t>(sprite.xy >> 16)));
  CHECK(a.red == sprite.brightness);
  CHECK((a.u | (a.v << 8)) == sprite.texcoord);
  CHECK(static_cast<std::uint32_t>(r::PackScreenWord(b.x - a.x, b.y - a.y)) ==
        sprite.wh);
}

void CheckCursorDraws(const VS::Battle::SpherePositionCursorFrame& frame,
                      const r::InterfaceArt& art) {
  const auto draws = render_tests::ListedItems();
  REQUIRE(draws.size() == (frame.pitch_quads ? 5 : 3));
  const auto material =
      art.Material(r::InterfaceSheet::kHud, r::InterfacePalette::kPointer);
  for (const auto& draw : draws) {
    CHECK(draw.slot == 63);
    CHECK(draw.polygon.material.native_texture == material);
    CHECK(draw.polygon.material.dither == false);
  }
  std::size_t index = 0;
  if (frame.pitch_quads.has_value()) {
    for (const VS::Battle::SphereCursorQuad& quad : *frame.pitch_quads) {
      CHECK(draws.at(index).polygon.corners == quad);
      ++index;
    }
  }
  for (const VS::Battle::SphereCursorSprite& sprite : frame.sprites) {
    CheckCursorSprite(draws.at(index).polygon, sprite);
    ++index;
  }
}

using SpherePosition = std::array<std::int16_t, 3>;

std::array<SpherePosition, 3> SpherePositions() {
  return {{{64, -64, 64}, {-300, 120, 900}, {1000, -500, -200}}};
}

// Draws the live cursor at `position` from blink frame `blink` and compares it
// with the typed cursor at the reference screen point. Returns the next blink.
std::uint8_t CheckLiveCursor(SphereLabelFixture& fixture,
                             const VS::Battle::SphereCursorTables& tables,
                             SVECTOR position, int lock_pitch,
                             std::uint8_t blink) {
  const auto frame = VS::Battle::DrawSpherePositionCursor(
      static_cast<std::uint32_t>(ReferenceProject(position).PackedScreen()),
      lock_pitch, blink, tables);
  if (!frame.has_value()) {
    FAIL("the typed cursor refused the pitch lock");
    return blink;
  }
  fixture.slice.scene.Open(fixture.ordering, 64);
  std::fill(fixture.slice.packets.begin(), fixture.slice.packets.end(), kGuard);
  std::uint32_t* const start = fixture.slice.packets.data() + 1;
  VS::Render::packetScratch.primitive_cursor = start;
  VS::Battle::positionCursorBlinkFrame = blink;
  const VS::test_support::FrameProjectionProbe independent;
  VS::Battle::LiveDrawSpherePositionCursor(&position, lock_pitch);
  independent.Check();
  CheckCursorDraws(*frame, fixture.slice.scene.field.Art());
  CHECK(*start == kGuard);
  CHECK(r::packetScratch.primitive_cursor == start);
  CHECK(fixture.ordering[63] == 0);
  CHECK(VS::Battle::positionCursorBlinkFrame == frame->blink);
  return frame->blink;
}

// Draws the sphere with its volumes at `first` and `second`, then checks the
// stored center depth and that the draw leaves the frame projection alone.
void CheckLiveCenterDepth(SphereLabelFixture& fixture,
                          const SpherePosition& first,
                          const SpherePosition& second) {
  auto& sphere = fixture.slice.Sphere();
  std::copy(first.begin(), first.end(), sphere.volumes[0].position.begin());
  std::copy(second.begin(), second.end(), sphere.volumes[1].position.begin());
  const SVECTOR last{second[0], second[1], second[2], 0};
  const std::int32_t depth = ReferenceProject(last).QuarterDepth();
  fixture.slice.scene.Open(fixture.ordering, 64);
  VS::Render::packetScratch.primitive_cursor = fixture.slice.packets.data() + 1;
  const VS::test_support::FrameProjectionProbe independent;
  VS::Battle::LiveDrawSphere();
  // The second volume's store is the last.
  CHECK(sphere.depth == static_cast<std::int16_t>(depth));
  CHECK(sphere.camera_yaw == 0);
  independent.Check();
}
}  // namespace

TEST_CASE("Native action buffers cover every supported actor limb",
          "[combat][targeting][capacity]") {
  constexpr int kActorLimbDomain = 16 * 6;
  CHECK(std::tuple_size_v<decltype(ActionState::previews)> >= kActorLimbDomain);
  CHECK(std::tuple_size_v<decltype(ActionRequestRecord::targets)> >=
        kActorLimbDomain);
  CHECK(VS::Battle::ValidateTargetPreviewIndex(254) == 254);
  CHECK(VS::Battle::TargetPreviewIndexIsValid(254) == 1);
  CHECK(VS::Battle::TargetPreviewIndexIsValid(255) == 0);
  CHECK(VS::Battle::TargetPreviewIndexIsValid(-1) == 0);
}

TEST_CASE("Extended target pages retain complete actors and absolute indices",
          "[combat][targeting][pages]") {
  ExtendedPageFixture fixture;
  auto first = VS::Battle::GetTargetPageInfo();
  CHECK(first.total == 40);
  CHECK(first.pages == 2);
  CHECK(first.visible == 20);
  CHECK(VS::Battle::MapTargetPageIndex(19) == 19);
  fixture.Sphere().selected_target = -1;
  REQUIRE(VS::Battle::AdvanceTargetPage(1) == 1);
  const auto second = VS::Battle::GetTargetPageInfo();
  CHECK(second.first == 20);
  CHECK(second.visible == 20);
  CHECK(fixture.Sphere().target_lists[0] == fixture.entries.data() + 20);
}

TEST_CASE("Minotaur preview index thirty-one stays inside native storage",
          "[combat][targeting][capacity]") {
  using PreviewBuffer = decltype(ActionState::previews);
  struct GuardedPreviews {
    PreviewBuffer entries{};
    std::uint32_t guard = kGuard;
  } storage;
  REQUIRE(std::size(storage.entries) > 31);
  const int index = VS::Battle::ValidateTargetPreviewIndex(31);
  storage.entries[index].position = {1531, -308, 1367, 0};
  CHECK(storage.entries[index].position.vx == 1531);
  CHECK(storage.entries[index].position.vy == -308);
  CHECK(storage.entries[index].position.vz == 1367);
  CHECK(storage.guard == kGuard);
}

TEST_CASE("Six-part target groups retain every candidate beyond one page",
          "[combat][targeting][pages]") {
  SliceFixture fixture;
  std::array<VS::Battle::TargetPreview, 36> entries{};
  for (std::size_t index = 0; index < entries.size(); ++index) {
    entries[index].actor_id = static_cast<char>(2 + index / 6);
    entries[index].limb = static_cast<std::int32_t>(index % 6);
  }
  VS::Battle::SetLiveSphereTargets(entries, 0);
  CHECK(VS::Battle::GetTargetPageInfo().total == 36);
  CHECK(VS::Battle::GetTargetPageInfo().visible == 24);
  REQUIRE(VS::Battle::AdvanceTargetPage(1) == 1);
  CHECK(VS::Battle::GetTargetPageInfo().first == 24);
  CHECK(VS::Battle::GetTargetPageInfo().visible == 12);
  CHECK(VS::Battle::MapTargetPageIndex(7) == 31);
  CHECK(VS::Battle::MapTargetPageIndex(11) == 35);
}

TEST_CASE(
    "Extended pages map absolute indices and reverse without losing targets",
    "[combat][targeting][pages]") {
  ExtendedPageFixture fixture;
  REQUIRE(VS::Battle::AdvanceTargetPage(1) == 1);
  CHECK(VS::Battle::MapTargetPageIndex(0) == 20);
  CHECK(VS::Battle::MapTargetPageIndex(19) == 39);
  CHECK(VS::Battle::MapTargetPageIndex(255) == 255);
  fixture.Sphere().selected_target = -1;
  REQUIRE(VS::Battle::AdvanceTargetPage(-1) == 1);
  CHECK(VS::Battle::GetTargetPageInfo().first == 0);
}

TEST_CASE("Native action result clearing covers the entire native capacity",
          "[combat][targeting][capacity]") {
  struct GuardedRequest {
    std::uint32_t before;
    ActionRequestRecord request;
    std::uint32_t after;
  } storage{};
  storage.before = storage.after = kGuard;
  storage.request.action_id = 0xA5;
  storage.request.targets.back().limbs.resize(9);
  storage.request.targets.back().limbs.back().effects.hp_change = 1234;
  VS::Battle::ClearLiveActionRequest(&storage.request);
  CHECK(storage.request == ActionRequestRecord{});
  CHECK(storage.before == kGuard);
  CHECK(storage.after == kGuard);
}

TEST_CASE("AI planning result clearing preserves every adjacent native buffer",
          "[combat][targeting][capacity][ai]") {
  VS::Battle::Ai::PlanningWorkspace workspace;
  workspace.result.action_id = 0xA5;
  workspace.result.targets.back().limbs.resize(9);
  workspace.result.targets.back().limbs.back().effects.hp_change = 1234;
  std::memset(workspace.candidates, 0xA5, sizeof workspace.candidates);
  for (auto& target : workspace.exclusions) target = {0, 165, 256, 70000};
  const auto exclusions = workspace.exclusions;
  std::memset(workspace.fallback, 0xA5, sizeof workspace.fallback);
  VS::Battle::ClearLiveActionRequest(&workspace.result);
  CHECK(workspace.result == ActionRequestRecord{});
  const auto untouched = [](const auto& buffer) {
    const auto* bytes = reinterpret_cast<const unsigned char*>(&buffer);
    return std::all_of(bytes, bytes + sizeof buffer,
                       [](unsigned char value) { return value == 0xA5; });
  };
  CHECK(untouched(workspace.candidates));
  CHECK(workspace.exclusions == exclusions);
  CHECK(untouched(workspace.fallback));
}

TEST_CASE("Small target lists preserve the original single visible page",
          "[combat][targeting][pages]") {
  SliceFixture fixture;
  std::array<VS::Battle::TargetPreview, 24> entries{};
  for (std::size_t index = 0; index < entries.size(); ++index) {
    entries[index].actor_id = static_cast<char>(index / 6);
  }
  VS::Battle::SetLiveSphereTargets(entries, 0);
  CHECK(VS::Battle::GetTargetPageInfo().pages == 1);
  CHECK(VS::Battle::GetTargetPageInfo().visible == 24);
  CHECK(VS::Battle::MapTargetPageIndex(23) == 23);
  CHECK(VS::Battle::AdvanceTargetPage(1) == 0);
  VS::Battle::SetLiveSphereTargets({}, 0);
  CHECK(VS::Battle::GetTargetPageInfo().total == 0);
  CHECK(VS::Battle::GetTargetPageInfo().selected == -1);
}

TEST_CASE("Paged target lists own shoulders only during target selection",
          "[combat][targeting][pages]") {
  SliceFixture fixture;
  std::array<VS::Battle::TargetPreview, 40> entries{};
  for (std::size_t index = 0; index < entries.size(); ++index) {
    entries[index].actor_id = static_cast<char>(index / 5);
  }
  VS::Battle::SetLiveSphereTargets(entries, 0);
  VS::Field::controlMode = 2;
  VS::Battle::actionFlowMode = 1;
  CHECK(VS::Battle::TargetPagesUseShoulders() == 1);
  VS::Battle::actionFlowMode = 2;
  CHECK(VS::Battle::TargetPagesUseShoulders() == 0);
  VS::Battle::actionFlowMode = 3;
  CHECK(VS::Battle::TargetPagesUseShoulders() == 1);
  VS::Field::controlMode = 1;
  CHECK(VS::Battle::TargetPagesUseShoulders() == 0);
}

TEST_CASE("Target page hints change inline at the link layer",
          "[sphere][targeting][pages]") {
  ExtendedPageFixture fixture;
  VS::test_support::CompactFontFixture font;
  font.metrics.glyphs.fill({0, 76, 6, 10, 6, true});
  font.metrics.glyphs.at('2' - ' ').x = 12;
  fixture.scene.Open(fixture.ordering, 64);
  VS::Battle::DrawTargetPageHint();
  const auto first = render_tests::ListedItems();
  REQUIRE_FALSE(first.empty());
  CHECK(first.front().slot == 2);
  CHECK(first.back().polygon.corners[0].x == 112);
  REQUIRE(VS::Battle::AdvanceTargetPage(1) == 1);
  fixture.scene.Open(fixture.ordering, 64);
  VS::Battle::DrawTargetPageHint();
  const auto second = render_tests::ListedItems();
  REQUIRE(second.size() == first.size());
  CHECK_FALSE(std::ranges::equal(first, second, {},
                                 &render_tests::ListedItem::polygon,
                                 &render_tests::ListedItem::polygon));
}

namespace {
struct WireCommands {
  VS::Battle::SphereShapeCommandStartTable starts =
      VS::Battle::sphereShapeCommandStarts;
  VS::Battle::SphereWireframeCommandTable commands =
      VS::Battle::sphereWireframeCommands;
  WireCommands() {
    VS::Battle::sphereShapeCommandStarts[0] = 0;
    VS::Battle::sphereShapeCommandStarts[1] = 1;
    VS::Battle::sphereWireframeCommands[0] = 0x5C00;
  }
  ~WireCommands() {
    VS::Battle::sphereShapeCommandStarts = starts;
    VS::Battle::sphereWireframeCommands = commands;
  }
};

void DrawMovingWires(SphereLabelFixture& fixture, int frame) {
  auto& scene = fixture.slice.scene;
  scene.Open(fixture.ordering, 64);
  scene.field.FrameScene(true);
  scene.field.TrackScene(1, 1, 2, 2);
  auto& volumes = fixture.slice.Sphere().volumes;
  for (auto& volume : volumes) {
    volume.kind = 1;
    volume.scale.extents[0] = volume.scale.extents[1] =
        volume.scale.extents[2] = 16;
  }
  volumes[1].position[0] = 256;
  VS::Battle::LiveDrawSphere();
  REQUIRE(r::GameFrameDrawList().ItemCount() > 0);
  r::ComposeFieldText(frame);
  REQUIRE(r::GameFrameDrawList().Close() == 0);
}
}  // namespace

TEST_CASE("Smooth animates the wires alone but never joins reopened spheres",
          "[sphere][gpu][target-motion]") {
  const WireCommands wires;
  VS::test_support::GpuFixture gpu;
  const r::ScopedNativeRenderer live(gpu.renderer);
  REQUIRE(gpu.renderer.SetResolutionScale(GENERATE(1U, 2U)));
  SphereLabelFixture fixture(&gpu.renderer);
  auto& field = fixture.slice.scene.field;
  REQUIRE(field.SetInterpolation(true));
  DrawMovingWires(fixture, 0);
  const bool reopen = GENERATE(false, true);
  if (reopen) {
    VS::Battle::InitializeSphereEntry();
    fixture.slice.Sphere().wire_phase_b = 128;
  }
  DrawMovingWires(fixture, 1);
  const auto shown = gpu.renderer.Presentation();
  if (!shown) FAIL("missing targeting frame");
  const auto sample = field.Sample(shown->target, 1.0f);
  CHECK((sample == shown->target) == reopen);
  const auto base = gpu.renderer.Readback(shown->target);
  const auto middle = gpu.renderer.Readback(sample);
  if (!base || !middle) FAIL("missing wire pixels");
  CHECK((middle->rgba == base->rgba) == reopen);
}

TEST_CASE("Sphere labels and wireframes preserve the native frame cursor",
          "[render][sphere][labels]") {
  const int labels = GENERATE(0, 1, 8, 24);
  const int kind = GENERATE(0, 1, 3, 5, 7);
  SphereLabelFixture fixture;
  fixture.Labels(labels);
  auto& volume = fixture.slice.Sphere().volumes[0];
  volume.kind = static_cast<std::uint8_t>(kind);
  volume.scale.extents[0] = volume.scale.extents[2] = 16;
  volume.scale.extents[1] = 24;
  volume.scale.extents[3] = 32;
  VS::Battle::LiveDrawSphere();
  auto* cursor =
      static_cast<std::uint32_t*>(VS::Render::packetScratch.primitive_cursor);
  REQUIRE(cursor == fixture.slice.packets.data() + 1);
  const auto items = render_tests::ListedItems();
  const auto boxes = std::ranges::count_if(items, [](const auto& item) {
    return item.slot == 3 && item.polygon.material.gouraud;
  });
  CHECK(boxes == labels);
  const auto glyphs = std::ranges::count_if(items, [](const auto& item) {
    return item.slot == 3 && item.polygon.material.textured;
  });
  CHECK(glyphs == static_cast<std::ptrdiff_t>(labels) * 6);
  CHECK(VS::Render::packetScratch.ordering_table ==
        fixture.ordering.data() + 64);
  CHECK(VS::Render::packetScratch.overlay_ordering_table ==
        fixture.ordering.data() + 32);
  CHECK(fixture.slice.packets.front() == kGuard);
  CHECK(fixture.slice.packets.back() == kGuard);
}

TEST_CASE(
    "Live sphere position cursor places both pitch quads ahead of the scene",
    "[render][sphere][sphere-draw]") {
  SphereLabelFixture fixture;
  const CursorTableSeed seed;
  VS::Battle::positionCursorBlinkFrame = 0;
  SVECTOR position = fixture.slice.center;
  VS::Battle::LiveDrawSpherePositionCursor(&position, 0);
  const auto items = render_tests::ListedItems();
  REQUIRE(items.size() == 5);
  CHECK(items[0].slot == 63);
  CHECK(items[1].slot == 63);
  CHECK(items[0].polygon.corners.front().u > items[0].polygon.corners.back().u);
  CHECK(items[1].polygon.corners.front().v == 64);
  VS::Battle::positionCursorSpriteTexCoords[0] = 0x3C000000;
  VS::Battle::LiveDrawSpherePositionCursor(&position, 0);
  CHECK(r::FieldDrawCount() == 5);
  CHECK(VS::Battle::positionCursorBlinkFrame == 1);
  CHECK(fixture.slice.packets.front() == kGuard);
}

// #495: the registered cursor entry projects through the current frame view
// and projection without the shared registers its caller may hold.
TEST_CASE("Sphere position cursor captures the frame view and projection",
          "[render][sphere][sphere-draw][sphere-draw-explicit]") {
  const int distance = GENERATE(2048, 900, 10000);
  const int offset_y = GENERATE(112, 0, 224);
  const int screen = GENERATE(256, 512);
  const int lock_pitch = GENERATE(0, 1);
  SphereLabelFixture fixture;
  const CursorTableSeed seed;
  std::uint8_t blink = 14;
  for (int yaw : {0, 1024, 2300}) {
    for (const SpherePosition& position : SpherePositions()) {
      CAPTURE(distance, offset_y, screen, lock_pitch, yaw, position);
      fixture.slice.Camera(yaw);
      VS::Render::FrameScratchpad().view_matrix.t[2] = distance;
      SetScreenOffset(160, offset_y);
      SetProjectionDistance(screen);
      blink = CheckLiveCursor(fixture, seed.tables,
                              {position[0], position[1], position[2], 0},
                              lock_pitch, blink);
    }
  }
}

// #495: each volume's center depth projects from the captured frame view
// without loading it into the registers.
TEST_CASE("Sphere center depth captures the frame view and projection",
          "[render][sphere][sphere-draw][sphere-draw-explicit]") {
  const int distance = GENERATE(2048, 900, 10000);
  const int screen = GENERATE(256, 512);
  const int kind = GENERATE(0, 3);
  SphereLabelFixture fixture;
  for (auto& volume : fixture.slice.Sphere().volumes) {
    volume.kind = static_cast<std::uint8_t>(kind);
    volume.scale.extents[0] = volume.scale.extents[2] = 16;
    volume.scale.extents[1] = 24;
    volume.scale.extents[3] = 32;
  }
  const auto positions = SpherePositions();
  for (int yaw : {0, 1024, 2300}) {
    for (std::size_t index = 0; index < positions.size(); ++index) {
      CAPTURE(distance, screen, kind, yaw, index);
      fixture.slice.Camera(yaw);
      VS::Render::FrameScratchpad().view_matrix.t[2] = distance;
      SetProjectionDistance(screen);
      CheckLiveCenterDepth(fixture, positions.at(index),
                           positions.at((index + 1) % positions.size()));
    }
  }
}

// #495: the cursor's volume transform leaves the frame view and projection
// alone.
TEST_CASE("Live sphere cursor update leaves the registers alone",
          "[render][sphere][sphere-draw][sphere-draw-explicit]") {
  SphereLabelFixture fixture;
  const CursorTableSeed seed;
  auto& volume = fixture.slice.Sphere().volumes[0];
  volume.scale.extents[0] = volume.scale.extents[2] = 16;
  volume.scale.extents[1] = 24;
  volume.scale.extents[3] = 32;
  const void* const start = VS::Render::packetScratch.primitive_cursor;
  SVECTOR position = fixture.slice.center;
  const VS::Core::Math::Transform3 view =
      VS::Core::Math::TransformOf(VS::Render::FrameScratchpad().view_matrix);
  const VS::test_support::FrameProjectionProbe independent;
  CHECK(VS::Battle::LiveUpdateSphereTargetPosition(&position) == 0);
  // The cursor quads are drawn after the volume transform.
  CHECK(r::packetScratch.primitive_cursor == start);
  CHECK(r::FieldDrawCount() >= 3);
  CHECK(VS::Core::Math::TransformOf(
            VS::Render::FrameScratchpad().view_matrix) == view);
  independent.Check();
}

TEST_CASE("Spell elevation scanlines stop at native field capacity",
          "[render][sphere][terrain][sphere-terrain-capacity]") {
  const std::size_t remaining = GENERATE(0U, 1U, 5U);
  SliceFixture fixture;
  REQUIRE(Coverage(fixture.Draw()) > 300);
  std::fill(fixture.packets.begin(), fixture.packets.end(), kGuard);
  fixture.ordering.fill(0xFFFFFF);
  fixture.ordering.front() = fixture.ordering.back() = kGuard;
  const auto original_ordering = fixture.ordering;
  fixture.scene.Open(fixture.ordering, 64);
  const auto capacity = r::FrameDrawList::kCapacity;
  const auto quad = r::SolidRectangle({0, 0, 1, 1}, 0);
  REQUIRE(r::SubmitSceneOverlay(
      1, std::vector<r::DrawPolygon>(capacity - remaining, quad)));
  VS::Battle::DrawLiveSphereTerrainIntersection(fixture.center, fixture.shape,
                                                4096);
  CAPTURE(remaining);
  const auto items = render_tests::ListedItems();
  REQUIRE(items.size() == capacity);
  CHECK(std::ranges::count_if(items, [](const auto& item) {
          return r::IsFieldLine(item.polygon);
        }) == static_cast<std::ptrdiff_t>(remaining));
  CHECK(std::ranges::all_of(fixture.packets,
                            [](auto word) { return word == kGuard; }));
  CHECK(fixture.ordering == original_ordering);
}

TEST_CASE("Spell elevation slice captures the frame view and projection",
          "[render][sphere][terrain][sphere-terrain-explicit]") {
  const int distance = GENERATE(2048, 900, 10000);
  const int offset_y = GENERATE(112, 0, 224);
  const int screen = GENERATE(256, 512);
  SliceFixture fixture;
  bool drew_lines = false;
  for (int yaw : {0, 1024, 2300}) {
    for (int scale : {4096, 2048}) {
      CAPTURE(distance, offset_y, screen, yaw, scale);
      fixture.Camera(yaw);
      VS::Render::FrameScratchpad().view_matrix.t[2] = distance;
      SetScreenOffset(160, offset_y);
      SetProjectionDistance(screen);
      const auto expected = ReferenceSlice(fixture, scale);
      drew_lines = drew_lines || !expected.empty();
      const VS::test_support::FrameProjectionProbe independent;
      fixture.Draw(scale);
      independent.Check();
      CheckSliceLines(fixture, expected);
    }
  }
  if (distance == 2048 && offset_y == 112) CHECK(drew_lines);
}

TEST_CASE("Spell elevation slice uses visible additive scanlines",
          "[render][sphere][terrain]") {
  SliceFixture fixture;
  for (int yaw : {0, 1024, 2048, 3072}) {
    CAPTURE(yaw);
    fixture.Camera(yaw);
    const auto full = fixture.Draw();
    REQUIRE(Coverage(full) > 300);
    REQUIRE(fixture.Draw() == full);
    const auto half = fixture.Draw(2048);
    REQUIRE(Coverage(half) > 0);
    REQUIRE(Coverage(half) < Coverage(full) / 2);
    REQUIRE(fixture.Draw(0).empty());
    fixture.center.vy -= 32;
    REQUIRE(fixture.Draw() != full);
    fixture.center.vy += 32;
    REQUIRE(fixture.Draw() == full);
  }
}

TEST_CASE("Spell elevation slice respects terrain and diagonal corners",
          "[render][sphere][terrain]") {
  SliceFixture fixture;
  for (int yaw : {0, 1024, 2048, 3072}) {
    CAPTURE(yaw);
    fixture.Camera(yaw);
    const auto full = fixture.Draw();
    fixture.Sphere().terrain_heights[40] = SliceFixture::Terrain(-128, -1024);
    const auto occluded = fixture.Draw();
    REQUIRE(Coverage(occluded) < Coverage(full));
    fixture.Sphere().terrain_heights[40] = SliceFixture::Terrain(0, -1024);
    REQUIRE(fixture.Draw() == full);
    for (unsigned char direction : {6, 12, 18, 24}) {
      CAPTURE(direction);
      fixture.Sphere().terrain_row_flags[40] = direction;
      REQUIRE(Coverage(fixture.Draw()) < Coverage(full));
    }
    fixture.Sphere().terrain_row_flags[40] = 0;
    REQUIRE(fixture.Draw() == full);
  }
  for (int& value : fixture.Sphere().terrain_heights) {
    value = SliceFixture::Terrain(-128, -1024);
  }
  REQUIRE(fixture.Draw().empty());
}

TEST_CASE("Spell elevation clipping stays within screen and depth bounds",
          "[render][sphere][terrain]") {
  SliceFixture fixture;
  MATRIX camera{{{4096, 0, 0}, {0, 2896, -2896}, {0, 2896, 2896}},
                {0, 0, 2048}};
  VS::Render::FrameScratchpad().view_matrix = camera;
  SetScreenOffset(160, -200);
  REQUIRE(fixture.Draw().empty());
  SetScreenOffset(160, 400);
  REQUIRE(fixture.Draw().empty());
  SetScreenOffset(160, 0);
  REQUIRE(!fixture.Draw().empty());
  SetScreenOffset(160, 224);
  REQUIRE(!fixture.Draw().empty());
  camera.t[2] = 10000;
  VS::Render::FrameScratchpad().view_matrix = camera;
  SetScreenOffset(160, 112);
  REQUIRE(fixture.Draw().empty());
}

TEST_CASE("Spell elevation clipping handles stepped terrain across camera yaw",
          "[render][sphere][terrain]") {
  SliceFixture fixture;
  for (int index = 0; index < 81; ++index) {
    fixture.Sphere().terrain_heights[index] =
        SliceFixture::Terrain(index % 3 == 0 ? -128 : 0, -1024);
    fixture.Sphere().terrain_row_flags[index] =
        index % 7 == 0 ? static_cast<unsigned char>((index % 4 + 1) * 6) : 0;
  }
  for (int yaw = 0; yaw < 4096; yaw += 128) {
    CAPTURE(yaw);
    fixture.Camera(yaw);
    fixture.center.vy = -64;
    fixture.Draw();
    fixture.center.vy = -160;
    fixture.Draw();
  }
}

namespace {
struct AreaActionFixture {
  VS::test_support::ActionCategoryRoot categories;
  ActionState storage{};
  ActionState* saved = VS::Battle::actionState;

  AreaActionFixture() { VS::Battle::actionState = &storage; }
  ~AreaActionFixture() { VS::Battle::actionState = saved; }
};
}  // namespace

TEST_CASE("NPC area filtering does not require a player targeting sphere",
          "[battle][sphere][area-target]") {
  SliceFixture sphere;
  AreaActionFixture action;
  VS::Battle::targetSphere = nullptr;
  action.storage.area_center = {64, -32, 96, 0};
  action.storage.area_shape = 2;
  action.storage.area_kind = 3;
  action.storage.area_x = 4;
  action.storage.area_y = 6;
  action.storage.area_z = 8;
  VS::Battle::LiveFilterAreaActionTargets();
  CHECK(VS::Battle::targetSphere == nullptr);
  CHECK(action.storage.preview_count == 0);
  CHECK(VS::Battle::actionFlowMode == 3);
  const auto& origin = action.storage.area_origin;
  const std::array<int, 3> position{origin.vx, origin.vy, origin.vz};
  CHECK(position == std::array{64, -32, 96});
  const std::array<int, 5> shape{
      action.storage.area_shape, action.storage.area_kind,
      action.storage.area_x, action.storage.area_y, action.storage.area_z};
  const std::array expected_shape{2, 3, 4, 6, 8};
  CHECK(shape == expected_shape);
}

TEST_CASE("Player secondary sphere updates preserve complete volume state",
          "[battle][sphere][area-target]") {
  SliceFixture sphere;
  VS::Battle::TargetSphereSpec volume{2, 3, 4, 5, 128, -64, 256};
  sphere.storage.primary_volume.kind = 7;
  sphere.storage.wire_shape = 15;
  VS::Battle::SetSecondarySphereVolumeEntry(&volume);
  const auto& actual = sphere.storage.secondary_volume;
  CHECK(actual.kind == 2);
  CHECK(actual.reserved1 == 3);
  CHECK(actual.reserved2 == 4);
  CHECK(actual.reserved3 == 5);
  CHECK(actual.reserved4 == 128);
  CHECK(actual.reserved8 == -64);
  CHECK(actual.reserved_c == 256);
  CHECK(sphere.storage.wire_shape == 0);
  CHECK(sphere.storage.primary_volume.kind == 7);
}
