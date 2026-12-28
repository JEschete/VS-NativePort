#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Battle/HudRenderingLiveFixture.hpp"
#include "Content/AreaMap.hpp"
#include "Core/Math/Distance.hpp"
#include "Core/Math/Matrix.hpp"
#include "Core/Math/MatrixLive.hpp"
#include "Core/Math/Records.hpp"
#include "Field/Gimmicks.hpp"
#include "Menu/AreaScene.hpp"
#include "Menu/Map.hpp"
#include "Menu/MapDrawingLive.hpp"
#include "Menu/MapLoading.hpp"
#include "Menu/MapTerminalLive.hpp"
#include "Render/DepthCueLive.hpp"
#include "Render/Display.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/FieldTextLive.hpp"
#include "Render/Frame.hpp"
#include "Render/Render.hpp"
#include "Render/UiPrimitives.hpp"
#include "TestSupport/AreaScenes.hpp"
#include "TestSupport/LiveProjection.hpp"
#include "TestSupport/NativeGpu.hpp"

using VS::Core::Math::MATRIX;
using VS::Core::Math::SVECTOR;
using VS::test_support::SetProjectionDistance;
using VS::test_support::SetScreenOffset;

using VS::Legacy::ClearOTagR;
using VS::Legacy::isendprim;
using VS::Legacy::nextPrim;

namespace {
struct MapFixture {
  hud_rendering_fixture::InterfaceScene field;
  VS::Render::FrameScratch saved_frame = VS::Render::FrameScratchpad();
  std::array<void*, 2> saved_buffers{VS::Render::legacyPrimitiveBuffers[0],
                                     VS::Render::legacyPrimitiveBuffers[1]};
  std::array<void*, 2> saved_tables{VS::Render::legacyOrderingTables[0],
                                    VS::Render::legacyOrderingTables[1]};
  int saved_framebuffer = VS::Render::frameBuf;
  // The map camera the rooms draw through.
  VS::Core::Math::Transform3 camera =
      VS::Core::Math::TranslationTransform({0, 0, 512});
  std::vector<std::uint32_t> storage = std::vector<std::uint32_t>(
      0x20000 / sizeof(std::uint32_t) + 2, 0xDEADBEEF);
  std::array<std::uint32_t, 2084> ordering{};

  explicit MapFixture(int framebuffer = 0,
                      VS::Render::NativeRenderer* renderer = nullptr)
      : field(renderer) {
    SetProjectionDistance(256);
    SetScreenOffset(160, 112);
    VS::Render::frameBuf = framebuffer;
    VS::Render::legacyPrimitiveBuffers[framebuffer] = storage.data() + 1;
    VS::Render::legacyOrderingTables[framebuffer] = ordering.data();
    VS::Render::FrameScratchpad().primitive_cursor = storage.data() + 1;
    VS::Render::FrameScratchpad().overlay_ordering_table = ordering.data() + 2;
    VS::Render::FrameScratchpad().ordering_table = ordering.data() + 18;
    ClearOTagR(ordering.data(), static_cast<int>(ordering.size()));
    field.Open(ordering);
    VS::Menu::map::ResetMapDrawingLive();
  }

  ~MapFixture() {
    VS::Render::FrameScratchpad() = saved_frame;
    VS::Render::legacyPrimitiveBuffers[0] = saved_buffers[0];
    VS::Render::legacyPrimitiveBuffers[1] = saved_buffers[1];
    VS::Render::legacyOrderingTables[0] = saved_tables[0];
    VS::Render::legacyOrderingTables[1] = saved_tables[1];
    VS::Menu::map::ResetMapDrawingLive();
    VS::Render::frameBuf = saved_framebuffer;
  }

  // Draws `room` as the visited room of a one-room area through `camera`,
  // outside the current room and centred at the frame's (160, 112).
  void DrawRoom(VS::Content::AreaMapRoom room) const {
    room.zone = 1;
    room.slot = 0;
    VS::Menu::map::AreaScene scene = VS::test_support::OpenArea(
        VS::test_support::TestArea(1, {std::move(room)}));
    scene.Rooms()[0].visited = 1;
    VS::Menu::map::SceneMapView view;
    view.current_room = 1;
    view.geometry_offset_x = 16;
    view.geometry_offset_y = -24;
    view.camera_transform = camera;
    VS::Menu::map::LiveDrawVisitedRoomsOwned(scene, view);
  }

  bool CompleteChain() const {
    const void* packet = &ordering.back();
    const void* last = nullptr;
    const auto begin = reinterpret_cast<uintptr_t>(storage.data() + 1);
    const auto end = reinterpret_cast<uintptr_t>(
        VS::Render::FrameScratchpad().primitive_cursor);
    const auto table = reinterpret_cast<uintptr_t>(ordering.data());
    for (size_t count = 0; packet != nullptr && count < 4096; ++count) {
      const auto address = reinterpret_cast<uintptr_t>(packet);
      if (!((address >= begin && address < end) ||
            (address >= table && address < table + sizeof ordering))) {
        return false;
      }
      last = packet;
      packet = isendprim(packet) ? nullptr : nextPrim(packet);
    }
    return packet == nullptr && last == ordering.data();
  }
};

std::array<unsigned char, 9> TriangleRgb(
    const VS::Render::DrawPolygon& triangle) {
  const auto& v = triangle.corners;
  return {v[0].red,  v[0].green, v[0].blue,  v[1].red, v[1].green,
          v[1].blue, v[2].red,   v[2].green, v[2].blue};
}

std::array<std::int16_t, 6> TriangleScreen(
    const VS::Render::DrawPolygon& triangle) {
  const auto& v = triangle.corners;
  return {v[0].x, v[0].y, v[1].x, v[1].y, v[2].x, v[2].y};
}

using MapCorners = std::array<SVECTOR, 3>;

// Stores `view` as the frame view a field draw would read.
void LoadFrameView(const VS::Core::Math::Transform3& view) {
  VS::Core::Math::StoreTransform(VS::Render::FrameScratchpad().view_matrix,
                                 view);
}

// The room triangle drawn through `camera` and the frame projection.
struct ReferenceTriangle {
  std::array<std::int16_t, 6> screen{};
  std::array<unsigned char, 9> rgb{};
  std::int32_t slot = 0;
};

ReferenceTriangle ProjectTriangle(const VS::Core::Math::Transform3& camera,
                                  const MapCorners& corners,
                                  const VS::Core::Math::CVECTOR& fill) {
  MATRIX view{};
  VS::Core::Math::StoreTransform(view, camera);
  ReferenceTriangle result;
  for (std::size_t corner = 0; corner < corners.size(); ++corner) {
    const auto projected = VS::test_support::ProjectThrough(
        view, VS::Core::Math::PositionOf(corners.at(corner)));
    result.slot = std::max(result.slot, projected.QuarterDepth());
    result.screen.at(corner * 2) = projected.screen_x;
    result.screen.at((corner * 2) + 1) = projected.screen_y;
    VS::Core::Math::CVECTOR cued{};
    VS::Render::ApplyLiveDepthCueColor(&fill, projected.ir0, &cued);
    result.rgb.at(corner * 3) = cued.r;
    result.rgb.at((corner * 3) + 1) = cued.g;
    result.rgb.at((corner * 3) + 2) = cued.b;
  }
  return result;
}

// A room holding one triangle over `corners`.
VS::Content::AreaMapRoom TriangleRoom(const MapCorners& corners) {
  VS::Content::AreaMapRoom room;
  for (const SVECTOR& corner : corners) {
    room.vertices.push_back({.x = corner.vx, .y = corner.vy, .z = corner.vz});
  }
  room.triangles = {{0, 1, 2}};
  return room;
}
}  // namespace

TEST_CASE("Map control backdrops keep the shadow behind the shaded rows",
          "[render][map][links]") {
  MapFixture fixture(GENERATE(0, 1));
  const int height = GENERATE(1, 2, 12);
  VS::Menu::map::LiveDrawControlBackdrop(-20, 10, 40, height);
  const auto items = render_tests::ListedItems();
  REQUIRE(items.size() == static_cast<std::size_t>(height));
  CHECK(items.back().slot == 25);
  CHECK_FALSE(items.back().polygon.material.gouraud);
  CHECK(std::ranges::count_if(items, [](const auto& item) {
          return VS::Render::IsFieldLine(item.polygon) &&
                 item.polygon.material.gouraud;
        }) == height - 1);
  CHECK(VS::Render::FrameScratchpad().primitive_cursor ==
        fixture.storage.data() + 1);
  CHECK(fixture.CompleteChain());
  CHECK(fixture.storage.front() == 0xDEADBEEF);
  CHECK(fixture.storage.back() == 0xDEADBEEF);
}

namespace {
namespace r = VS::Render;
void PresentMap(MapFixture& fixture, int index) {
  constexpr std::array<r::ScreenRect, 2> kAreas{
      {{0, 0, 320, 224}, {320, 0, 320, 224}}};
  const auto area = kAreas.at(index);
  r::GamePages().SetDrawOffset(area.x, 0);
  r::GamePages().SetDrawArea(area.x, 0, area.x + 319, 223);
  r::ComposeFieldText(index, area, VS::Legacy::DrawOTag,
                      &fixture.ordering.back());
  CHECK(r::GameFrameDrawList().Close() == 0);
  fixture.field.Open(fixture.ordering);
}

void CheckMapSeam(r::NativeRenderer& renderer, bool jammed) {
  const auto picture = renderer.Presentation();
  if (!picture) FAIL("missing map picture");
  const auto pixels = renderer.Readback(picture->target);
  if (!pixels) FAIL(pixels.error());
  constexpr auto kFirstRow = std::size_t{8} * 320;
  const auto seam = kFirstRow + 192 + (jammed ? 3 : 0);
  CHECK(pixels->rgba.at(seam - 1) == 0xFF007B7BU);
  CHECK(pixels->rgba.at(seam) == 0xFF7B7B00U);
  CHECK(pixels->rgba.at(kFirstRow) == (jammed ? 0xFF00FF00U : 0xFF007B7BU));
}
}  // namespace

TEST_CASE(
    "Map feedback averages the previous picture on both sides of the seam",
    "[render][map][framebuffer]") {
  const int previous = GENERATE(0, 1);
  const bool jammed = GENERATE(false, true);
  VS::test_support::GpuFixture gpu;
  struct RestorePages {
    r::PageSpace saved = std::move(r::GamePages());
    ~RestorePages() { r::GamePages() = std::move(saved); }
  } restore;
  r::GamePages() = {};
  MapFixture fixture(previous, &gpu.renderer);
  REQUIRE(r::SubmitSceneOverlay(
      1, std::array{r::SolidRectangle({0, 0, 192, 224}, 0x0000FF),
                    r::SolidRectangle({192, 0, 128, 224}, 0xFF0000)}));
  PresentMap(fixture, previous);
  REQUIRE(r::SubmitSceneOverlay(
      2047, std::array{r::SolidRectangle({0, 0, 320, 224}, 0x00FF00)}));
  if (jammed) {
    auto& counter = VS::Menu::map::AreaMap().menu_frames_counter;
    const auto saved = counter;
    counter = -1;
    VS::Menu::map::LiveDrawPalingDistortion();
    counter = saved;
  } else {
    VS::Menu::map::LiveDarkenBackground();
  }
  PresentMap(fixture, 1 - previous);
  PresentMap(fixture, previous);
  CheckMapSeam(gpu.renderer, jammed);
}

TEST_CASE("Map projection handles rooms past 256 vertices off scratch",
          "[render][map][bounds]") {
  MapFixture fixture;
  VS::Content::AreaMapRoom room;
  room.vertices.resize(300);
  room.vertices[1].x = 16;
  room.vertices[299].y = 16;
  room.triangles = {{0, 1, 299}};
  fixture.DrawRoom(std::move(room));
  const auto triangle = render_tests::ListedItemAt(0);
  REQUIRE(triangle.polygon.corner_count == 3);
  const auto coordinates = TriangleScreen(triangle.polygon);
  const std::array<int16_t, 6> expected{160, 112, 168, 112, 160, 120};
  CHECK(coordinates == expected);
  CHECK(fixture.CompleteChain());
}

TEST_CASE("Actual Map room triangles keep their color at the fog near plane",
          "[render][map][fog]") {
  MapFixture fixture;
  SetProjectionDistance(320);
  VS::Render::SetLiveFarColor(0, 0, 0);
  fixture.camera = VS::Core::Math::TranslationTransform({0, 0, 768});
  const MapCorners corners{{{0, 0, 0, 0}, {16, 0, 0, 0}, {0, 16, 0, 0}}};
  constexpr std::array<unsigned char, 9> kExpected{0,   64, 128, 0,  64,
                                                   128, 0,  64,  128};
  VS::Render::SetLiveFogNearDistance(0, 320);
  fixture.DrawRoom(TriangleRoom(corners));
  REQUIRE(VS::Render::FieldDrawCount() == 1);
  CHECK(TriangleRgb(render_tests::ListedItemAt(0).polygon) == kExpected);
  VS::Render::SetLiveFogNearDistance(768, 320);
  fixture.DrawRoom(TriangleRoom(corners));
  REQUIRE(VS::Render::FieldDrawCount() == 2);
  CHECK(TriangleRgb(render_tests::ListedItemAt(1).polygon) == kExpected);
  CHECK(fixture.CompleteChain());
}

TEST_CASE("Map rooms project through the map camera, not the loaded view",
          "[render][map][map-camera]") {
  namespace math = VS::Core::Math;
  MapFixture fixture;
  VS::Render::SetLiveFarColor(0, 0, 0);
  VS::Render::SetLiveFogNearDistance(256, 256);
  const math::Transform3 camera{
      .rotation = math::BuildRotationXyz({.x = 320, .y = -704, .z = 96}),
      .translation = {.x = 24, .y = -40, .z = 640}};
  const MapCorners corners{{{0, 0, 0, 0}, {48, -16, 24, 0}, {-8, 40, -32, 0}}};
  const ReferenceTriangle expected =
      ProjectTriangle(camera, corners, {.r = 0, .g = 64, .b = 128, .cd = 0});
  REQUIRE(expected.rgb !=
          (std::array<unsigned char, 9>{0, 64, 128, 0, 64, 128, 0, 64, 128}));
  LoadFrameView(math::TranslationTransform({.x = 300, .y = 200, .z = 2000}));
  fixture.camera = camera;
  fixture.DrawRoom(TriangleRoom(corners));
  const auto item = render_tests::ListedItemAt(0);
  REQUIRE(item.polygon.corner_count == 3);
  CHECK(TriangleScreen(item.polygon) == expected.screen);
  CHECK(TriangleRgb(item.polygon) == expected.rgb);
  CHECK(item.slot == static_cast<std::size_t>(18 + expected.slot));
  CHECK(fixture.CompleteChain());
}
