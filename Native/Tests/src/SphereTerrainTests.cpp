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
#include "Battle/Sphere.hpp"
#include "Battle/SphereDraw.hpp"
#include "Battle/SphereDrawLive.hpp"
#include "Battle/SphereLifecycleLive.hpp"
#include "Battle/SphereTerrain.hpp"
#include "Battle/SphereTerrainLive.hpp"
#include "Battle/TargetPages.hpp"
#include "Battle/TargetingLive.hpp"
#include "Battle/TargetingState.hpp"
#include "Core/Gte.hpp"
#include "Core/Math/MatrixLive.hpp"
#include "Core/Math/Projection.hpp"
#include "Field/Interactions.hpp"
#include "Input/ControllerLiveState.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Framework/Menus.hpp"
#include "Render/Display.hpp"
#include "Render/Frame.hpp"
#include "Render/Render.hpp"
#include "Render/Sprites.hpp"
#include "Render/Text/CompactFont.hpp"
#include "Render/UiPrimitives.hpp"
#include "TestSupport/ActionCategoryRoot.hpp"

using VS::Core::Gte::MATRIX;
using VS::Core::Gte::SetGeomOffset;
using VS::Core::Gte::SetGeomScreen;
using VS::Core::Gte::SetRotMatrix;
using VS::Core::Gte::SetTransMatrix;
using VS::Core::Gte::SVECTOR;

using VS::Battle::ActionRequestRecord;
using VS::Battle::ActionState;
using VS::Legacy::ClearOTagR;
using VS::Legacy::GpuPointer;
using VS::Legacy::nextPrim;

namespace {
constexpr std::uint32_t kGuard = 0xA1B2C3D4;

struct SliceFixture {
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

  SliceFixture() {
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
    VS::Core::Gte::Reset();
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
    VS::Core::Gte::Reset();
    VS::Core::Math::BuildLiveRotationXyz(&angles, &camera);
    camera.t[2] = 2048;
    VS::Render::FrameScratchpad().view_matrix = camera;
    SetGeomOffset(160, 112);
    SetGeomScreen(256);
    Sphere().camera_yaw = static_cast<std::int16_t>(yaw);
  }

  std::vector<std::uint32_t> Draw(int scale = 4096) {
    ordering.fill(0xFFFFFF);
    ordering.front() = ordering.back() = kGuard;
    std::fill(packets.begin(), packets.end(), kGuard);
    VS::Render::FrameScratchpad().ordering_table = ordering.data() + 1;
    VS::Render::FrameScratchpad().primitive_cursor = packets.data() + 1;
    VS::Battle::DrawLiveSphereTerrainIntersection(center, shape, scale);
    REQUIRE(ordering.front() == kGuard);
    REQUIRE(ordering.back() == kGuard);
    REQUIRE(packets.front() == kGuard);
    REQUIRE(packets.back() == kGuard);
    auto* cursor = static_cast<std::uint32_t*>(
        VS::Render::FrameScratchpad().primitive_cursor);
    const auto count = cursor - packets.data() - 1;
    REQUIRE(count >= 0);
    REQUIRE(count < 65536);
    REQUIRE(count % 5 == 0);
    CheckLinks(cursor, count);
    std::vector<std::uint32_t> geometry;
    for (std::ptrdiff_t index = 1; index <= count; index += 5) {
      geometry.push_back(packets[index + 3]);
      geometry.push_back(packets[index + 4]);
    }
    return geometry;
  }

  void CheckLinks(const std::uint32_t* cursor, std::ptrdiff_t count) {
    std::size_t linked = 0;
    for (std::size_t depth = 1; depth + 1 < ordering.size(); ++depth) {
      auto* link = &ordering[depth];
      while ((*link & 0xFFFFFF) != 0xFFFFFF) {
        link = static_cast<std::uint32_t*>(nextPrim(link));
        REQUIRE(link >= packets.data() + 1);
        REQUIRE(link + 5 <= cursor);
        CheckScanline(link);
        ++linked;
        REQUIRE(linked <= static_cast<std::size_t>(count / 5));
      }
    }
    REQUIRE(linked == static_cast<std::size_t>(count / 5));
  }

  static void CheckScanline(const std::uint32_t* link) {
    REQUIRE(link[0] >> 24 == 4);
    REQUIRE(link[1] == 0xE1000220);
    const int y = static_cast<std::int16_t>(link[3] >> 16);
    REQUIRE(y >= 0);
    REQUIRE(y < 224);
    REQUIRE(link[2] == (0x42000000U | static_cast<unsigned>(y / 2) << 8));
    REQUIRE(link[3] >> 16 == link[4] >> 16);
    REQUIRE(static_cast<std::int16_t>(link[3]) <
            static_cast<std::int16_t>(link[4]));
  }
};

struct SphereLabelFixture {
  SliceFixture slice;
  std::array<std::uint8_t, 92> saved_widths =
      std::to_array(VS::Render::compactGlyphWidths);
  std::array<std::uint8_t, 60> saved_indices =
      std::to_array(VS::Render::compactGlyphIndices);
  std::array<std::uint8_t, 264> saved_trim =
      std::to_array(VS::Render::compactGlyphLeftTrim);
  std::array<std::uint32_t, 2200> ordering{};
  void* saved_buffer =
      VS::Render::legacyPrimitiveBuffers[VS::Render::frameBuf & 1];

  SphereLabelFixture() {
    // The typed HUD packets reserve their words in the current frame's
    // primitive buffer.
    VS::Render::legacyPrimitiveBuffers[VS::Render::frameBuf & 1] =
        slice.packets.data() + 1;
    std::fill_n(VS::Render::compactGlyphWidths, saved_widths.size(), 0x66);
    std::fill_n(VS::Render::compactGlyphIndices, saved_indices.size(), 0);
    std::fill_n(VS::Render::compactGlyphLeftTrim, saved_trim.size(), 0);
    VS::Render::FrameScratchpad() = {};
    for (int axis = 0; axis < 3; ++axis) {
      VS::Render::FrameScratchpad().view_matrix.m[axis][axis] = 4096;
    }
    VS::Render::FrameScratchpad().view_matrix.t[2] = 2048;
    VS::Render::FrameScratchpad().ordering_table = ordering.data() + 64;
    VS::Render::FrameScratchpad().overlay_ordering_table = ordering.data() + 32;
    VS::Render::FrameScratchpad().primitive_cursor = slice.packets.data() + 1;
    ClearOTagR(ordering.data(), static_cast<int>(ordering.size()));
  }

  ~SphereLabelFixture() {
    VS::Render::legacyPrimitiveBuffers[VS::Render::frameBuf & 1] = saved_buffer;
    std::copy(saved_widths.begin(), saved_widths.end(),
              VS::Render::compactGlyphWidths);
    std::copy(saved_indices.begin(), saved_indices.end(),
              VS::Render::compactGlyphIndices);
    std::copy(saved_trim.begin(), saved_trim.end(),
              VS::Render::compactGlyphLeftTrim);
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
      entries[index].limb = static_cast<char>(index % 5);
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

// Projects through the libgte bridge after loading the frame view, as the
// targeting host's volume transform leaves the registers.
class BridgeSliceCanvas final : public VS::Battle::SphereTerrainCanvas {
 public:
  std::vector<SliceLine> lines;

  VS::Battle::SphereScreenPoint Project(int x, int y, int z) override {
    const SVECTOR vertex{static_cast<std::int16_t>(x),
                         static_cast<std::int16_t>(y),
                         static_cast<std::int16_t>(z), 0};
    VS::Core::Gte::Word xy = 0;
    VS::Core::Gte::Word depth = 0;
    VS::Core::Gte::LoadV0(&vertex);
    VS::Core::Gte::Rtps();
    VS::Core::Gte::StoreSxy2(&xy);
    VS::Core::Gte::StoreSz3Otz(&depth);
    return {static_cast<std::int16_t>(xy), static_cast<std::int16_t>(xy >> 16),
            static_cast<int>(depth)};
  }
  void DrawLine(int y, int begin, int end, int depth) override {
    lines.push_back({y, begin, end, depth});
  }
};

std::vector<SliceLine> BridgeSlice(SliceFixture& fixture, int scale) {
  const MATRIX& view = VS::Render::FrameScratchpad().view_matrix;
  SetRotMatrix(&view);
  SetTransMatrix(&view);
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
  BridgeSliceCanvas canvas;
  VS::Battle::DrawSphereTerrainIntersection(
      {fixture.center.vx, fixture.center.vy, fixture.center.vz},
      {fixture.shape.m[0][0], fixture.shape.m[2][0], fixture.shape.m[0][2],
       fixture.shape.m[2][2]},
      scale, tables, canvas);
  return canvas.lines;
}

// Independent register results that a slice draw must neither read nor
// overwrite.
struct SliceRegisterProbe {
  VS::Core::Gte::Word screen{};
  VS::Core::Math::PerspectiveProjection projection =
      VS::Core::Gte::SharedProjection();

  SliceRegisterProbe() {
    const MATRIX transform{{{4096, 0, 0}, {0, 4096, 0}, {0, 0, 4096}},
                           {12, 17, 641}};
    const SVECTOR point{2, 5, 9, 0};
    SetRotMatrix(&transform);
    SetTransMatrix(&transform);
    VS::Core::Gte::LoadV0(&point);
    VS::Core::Gte::Rtps();
    VS::Core::Gte::StoreSxy2(&screen);
  }

  void Check() const {
    VS::Core::Gte::Word current_screen{};
    VS::Core::Gte::StoreSxy2(&current_screen);
    CHECK(current_screen == screen);
    CHECK(VS::Core::Gte::SharedProjection() == projection);
    for (int repeat = 0; repeat < 2; ++repeat) {
      VS::Core::Gte::VECTOR current{};
      VS::Core::Gte::StoreLvnl(&current);
      CHECK(current.vx == 14);
      CHECK(current.vy == 22);
      CHECK(current.vz == 650);
      VS::Core::Gte::Rtv0Tr();
    }
  }
};

void CheckSlicePackets(const SliceFixture& fixture,
                       const std::vector<SliceLine>& lines) {
  constexpr std::size_t kLineWords = 5;
  std::array<std::uint32_t, 2050> expected_ordering{};
  expected_ordering.fill(0xFFFFFF);
  expected_ordering.front() = expected_ordering.back() = kGuard;
  const std::uint32_t* packet = fixture.packets.data() + 1;
  for (const SliceLine& line : lines) {
    std::uint32_t& link =
        expected_ordering.at(static_cast<std::size_t>(line.depth) + 1);
    const std::array<std::uint32_t, kLineWords> expected{
        (link & 0xFFFFFF) | 0x04000000U, 0xE1000220U,
        0x42000000U | (static_cast<unsigned>(line.y / 2) << 8),
        static_cast<std::uint16_t>(line.begin) |
            (static_cast<std::uint32_t>(line.y) << 16),
        static_cast<std::uint16_t>(line.end) |
            (static_cast<std::uint32_t>(line.y) << 16)};
    CHECK(std::equal(expected.begin(), expected.end(), packet));
    link = VS::Legacy::GpuHandle(packet);
    packet += kLineWords;
  }
  CHECK(VS::Render::FrameScratchpad().primitive_cursor == packet);
  CHECK(fixture.ordering == expected_ordering);
}

struct BridgeProjection {
  VS::Core::Gte::Word screen{};
  VS::Core::Gte::Word depth{};
};

// The libgte bridge's projection of `point` through the loaded frame view.
BridgeProjection BridgeProject(const SVECTOR& point) {
  const MATRIX& view = VS::Render::FrameScratchpad().view_matrix;
  SetRotMatrix(&view);
  SetTransMatrix(&view);
  BridgeProjection result;
  VS::Core::Gte::LoadV0(&point);
  VS::Core::Gte::Rtps();
  VS::Core::Gte::StoreSxy2(&result.screen);
  VS::Core::Gte::StoreSz3Otz(&result.depth);
  return result;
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
      tables.texcoords[pose] = 0x3C000000 + (step * 0x1010);
      VS::Battle::positionCursorSpriteOffsets[pose] = tables.offsets[pose];
      VS::Battle::positionCursorSpriteSizes[pose] = tables.sizes[pose];
      VS::Battle::positionCursorSpriteTexCoords[pose] = tables.texcoords[pose];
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

// The cursor packets from `start` as the live entry links them in front of the
// ordering slot holding `link`: the pitch quads, then the three sprites.
std::vector<std::uint32_t> CursorPackets(
    const VS::Battle::SpherePositionCursorFrame& frame,
    const std::uint32_t* start, std::uint32_t& link) {
  std::vector<std::uint32_t> words;
  if (frame.pitch_quads.has_value()) {
    for (const VS::Battle::SphereCursorQuad& quad : *frame.pitch_quads) {
      const std::size_t at = words.size();
      words.push_back((link & 0xFFFFFF) | 0x09000000U);
      words.insert(words.end(), quad.begin(), quad.end());
      link = VS::Legacy::GpuHandle(start + at);
    }
  }
  for (const VS::Battle::SphereCursorSprite& sprite : frame.sprites) {
    VS::Render::SpritePacket packet = VS::Render::BuildSpritePacket(
        {.draw_mode = VS::Render::kDefaultSpriteDrawMode,
         .brightness_transparency = sprite.brightness,
         .packed_position = static_cast<int>(sprite.xy),
         .packed_size = static_cast<int>(sprite.wh)},
        link);
    packet[VS::Render::kSpriteTextureWord] = sprite.texcoord;
    const std::size_t at = words.size();
    words.insert(words.end(), packet.begin(), packet.end());
    link = VS::Legacy::GpuHandle(start + at);
  }
  return words;
}

using SpherePosition = std::array<std::int16_t, 3>;

std::array<SpherePosition, 3> SpherePositions() {
  return {{{64, -64, 64}, {-300, 120, 900}, {1000, -500, -200}}};
}

// Draws the live cursor at `position` from blink frame `blink` and compares it
// with the typed cursor at the bridge's screen point. Returns the next blink.
std::uint8_t CheckLiveCursor(SphereLabelFixture& fixture,
                             const VS::Battle::SphereCursorTables& tables,
                             SVECTOR position, int lock_pitch,
                             std::uint8_t blink) {
  const auto frame = VS::Battle::DrawSpherePositionCursor(
      static_cast<std::uint32_t>(BridgeProject(position).screen), lock_pitch,
      blink, tables);
  if (!frame.has_value()) {
    FAIL("the typed cursor refused the pitch lock");
    return blink;
  }
  ClearOTagR(fixture.ordering.data(),
             static_cast<int>(fixture.ordering.size()));
  std::fill(fixture.slice.packets.begin(), fixture.slice.packets.end(), kGuard);
  std::uint32_t* const start = fixture.slice.packets.data() + 1;
  VS::Render::FrameScratchpad().primitive_cursor = start;
  std::uint32_t link = fixture.ordering[63];
  const std::vector<std::uint32_t> expected =
      CursorPackets(*frame, start, link);
  VS::Battle::positionCursorBlinkFrame = blink;
  const SliceRegisterProbe independent;
  VS::Battle::LiveDrawSpherePositionCursor(&position, lock_pitch);
  independent.Check();
  CHECK(std::equal(expected.begin(), expected.end(), start));
  CHECK(start[expected.size()] == kGuard);
  CHECK(VS::Render::FrameScratchpad().primitive_cursor ==
        start + expected.size());
  CHECK(fixture.ordering[63] == link);
  CHECK(VS::Battle::positionCursorBlinkFrame == frame->blink);
  return frame->blink;
}

// Draws the sphere with its volumes at `first` and `second`, then checks the
// stored center depth and the registers the draw leaves for the frame.
void CheckLiveCenterDepth(SphereLabelFixture& fixture,
                          const SpherePosition& first,
                          const SpherePosition& second) {
  auto& sphere = fixture.slice.Sphere();
  std::copy(first.begin(), first.end(), sphere.volumes[0].position.begin());
  std::copy(second.begin(), second.end(), sphere.volumes[1].position.begin());
  const SVECTOR last{second[0], second[1], second[2], 0};
  const VS::Core::Gte::Word depth = BridgeProject(last).depth;
  ClearOTagR(fixture.ordering.data(),
             static_cast<int>(fixture.ordering.size()));
  VS::Render::FrameScratchpad().primitive_cursor =
      fixture.slice.packets.data() + 1;
  const SliceRegisterProbe independent;
  VS::Battle::LiveDrawSphere();
  // The second volume's store is the last.
  CHECK(sphere.depth == static_cast<std::int16_t>(depth));
  CHECK(sphere.camera_yaw == 0);
  VS::Core::Gte::Word current_screen{};
  VS::Core::Gte::StoreSxy2(&current_screen);
  CHECK(current_screen == independent.screen);
  CHECK(VS::Core::Gte::SharedProjection() == independent.projection);
  // The frame view stays loaded over the probe's untouched point.
  const VS::Core::Math::Vec3 published =
      VS::Core::Math::RotateTranslateVertex(
          VS::Core::Math::TransformOf(
              VS::Render::FrameScratchpad().view_matrix),
          {2, 5, 9})
          .mac;
  VS::Core::Gte::Rtv0Tr();
  VS::Core::Gte::VECTOR current{};
  VS::Core::Gte::StoreLvnl(&current);
  CHECK(current.vx == published.x);
  CHECK(current.vy == published.y);
  CHECK(current.vz == published.z);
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
    entries[index].limb = static_cast<char>(index % 6);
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
  std::memset(&storage.request, 0xA5, sizeof storage.request);
  VS::Battle::ClearLiveActionRequest(&storage.request);
  std::array<unsigned char, sizeof(ActionRequestRecord)> cleared{};
  CHECK(std::memcmp(&storage.request, cleared.data(), cleared.size()) == 0);
  CHECK(storage.before == kGuard);
  CHECK(storage.after == kGuard);
}

TEST_CASE("AI planning result clearing preserves every adjacent native buffer",
          "[combat][targeting][capacity][ai]") {
  VS::Battle::Ai::PlanningWorkspace workspace;
  std::memset(&workspace.result, 0xA5, sizeof workspace.result);
  std::memset(workspace.candidates, 0xA5, sizeof workspace.candidates);
  std::memset(workspace.exclusions, 0xA5, sizeof workspace.exclusions);
  std::memset(workspace.fallback, 0xA5, sizeof workspace.fallback);
  VS::Battle::ClearLiveActionRequest(&workspace.result);
  std::array<unsigned char, sizeof(ActionRequestRecord)> cleared{};
  CHECK(std::memcmp(&workspace.result, cleared.data(), cleared.size()) == 0);
  const auto untouched = [](const auto& buffer) {
    const auto* bytes = reinterpret_cast<const unsigned char*>(&buffer);
    return std::all_of(bytes, bytes + sizeof buffer,
                       [](unsigned char value) { return value == 0xA5; });
  };
  CHECK(untouched(workspace.candidates));
  CHECK(untouched(workspace.exclusions));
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
  auto* cursor = static_cast<std::uint32_t*>(
      VS::Render::FrameScratchpad().primitive_cursor);
  REQUIRE(cursor >= fixture.slice.packets.data() + 1);
  REQUIRE(cursor < fixture.slice.packets.data() + fixture.slice.packets.size());
  CHECK(VS::Render::FrameScratchpad().ordering_table ==
        fixture.ordering.data() + 64);
  CHECK(VS::Render::FrameScratchpad().overlay_ordering_table ==
        fixture.ordering.data() + 32);
  CHECK(fixture.slice.packets.front() == kGuard);
  CHECK(fixture.slice.packets.back() == kGuard);
}

// #401: the cursor quads link in front of the first ordering-table slot
// through packet handles, so the walk reaches both quads and the table after.
TEST_CASE("Live sphere position cursor links both pitch quads",
          "[render][sphere][sphere-draw]") {
  SphereLabelFixture fixture;
  const std::uint8_t saved_blink = VS::Battle::positionCursorBlinkFrame;
  VS::Battle::positionCursorBlinkFrame = 0;
  SVECTOR position = fixture.slice.center;
  VS::Battle::LiveDrawSpherePositionCursor(&position, 0);
  VS::Battle::positionCursorBlinkFrame = saved_blink;
  const auto* cursor = static_cast<const std::uint32_t*>(
      VS::Render::FrameScratchpad().primitive_cursor);
  const std::uint32_t* const next_slot = &fixture.ordering[62];
  const std::uint32_t* link = &fixture.ordering[63];
  int quads = 0;
  int sprites = 0;
  for (int steps = 0; link != next_slot; ++steps) {
    REQUIRE(steps < 16);
    link = static_cast<const std::uint32_t*>(GpuPointer(*link));
    REQUIRE(link != nullptr);
    if (link == next_slot) break;
    REQUIRE(link >= fixture.slice.packets.data() + 1);
    REQUIRE(link < cursor);
    if (*link >> 24 == 9 && link[1] == 0x2C808080) {
      ++quads;
    } else {
      ++sprites;
    }
  }
  CHECK(quads == 2);
  CHECK(sprites == 3);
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
      SetGeomOffset(160, offset_y);
      SetGeomScreen(screen);
      blink = CheckLiveCursor(fixture, seed.tables,
                              {position[0], position[1], position[2], 0},
                              lock_pitch, blink);
    }
  }
}

// #495: each volume's center depth projects from the captured frame view,
// while the view itself stays loaded for the rest of the frame.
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
      SetGeomScreen(screen);
      CheckLiveCenterDepth(fixture, positions.at(index),
                           positions.at((index + 1) % positions.size()));
    }
  }
}

TEST_CASE("Spell elevation scanlines stop at the frame packet limit",
          "[render][sphere][terrain][sphere-terrain-capacity]") {
  constexpr std::ptrdiff_t kLineWords = 5;
  constexpr std::ptrdiff_t kFrameBufferWords = 0x8000;
  const std::ptrdiff_t remaining = GENERATE(0, 4, 5);
  SliceFixture fixture;
  REQUIRE(Coverage(fixture.Draw()) > 300);
  std::fill(fixture.packets.begin(), fixture.packets.end(), kGuard);
  fixture.ordering.fill(0xFFFFFF);
  fixture.ordering.front() = fixture.ordering.back() = kGuard;
  const auto original_ordering = fixture.ordering;
  auto* const limit = fixture.packets.data() + 1 + kFrameBufferWords;
  auto* const start = limit - remaining;
  VS::Render::FrameScratchpad().primitive_cursor = start;
  VS::Battle::DrawLiveSphereTerrainIntersection(fixture.center, fixture.shape,
                                                4096);
  const auto* cursor = static_cast<const std::uint32_t*>(
      VS::Render::FrameScratchpad().primitive_cursor);
  CAPTURE(remaining);
  CHECK(cursor - start == (remaining / kLineWords) * kLineWords);
  CHECK(std::all_of(limit, fixture.packets.data() + fixture.packets.size(),
                    [](std::uint32_t word) { return word == kGuard; }));
  if (remaining < kLineWords) CHECK(fixture.ordering == original_ordering);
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
      SetGeomOffset(160, offset_y);
      SetGeomScreen(screen);
      const auto expected = BridgeSlice(fixture, scale);
      drew_lines = drew_lines || !expected.empty();
      const SliceRegisterProbe independent;
      fixture.Draw(scale);
      independent.Check();
      CheckSlicePackets(fixture, expected);
    }
  }
  if (distance == 2048 && offset_y == 112) CHECK(drew_lines);
}

TEST_CASE("Spell elevation slice uses visible native-linked scanlines",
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
  SetGeomOffset(160, -200);
  REQUIRE(fixture.Draw().empty());
  SetGeomOffset(160, 400);
  REQUIRE(fixture.Draw().empty());
  SetGeomOffset(160, 0);
  REQUIRE(!fixture.Draw().empty());
  SetGeomOffset(160, 224);
  REQUIRE(!fixture.Draw().empty());
  camera.t[2] = 10000;
  VS::Render::FrameScratchpad().view_matrix = camera;
  SetGeomOffset(160, 112);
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
