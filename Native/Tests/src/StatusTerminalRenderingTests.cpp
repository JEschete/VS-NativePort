#include <cstdint>

#include <catch2/catch_test_macros.hpp>

#include "Menu/StatusTerminalWorld.hpp"

namespace {
namespace st = VS::Menu::Status;
namespace r = VS::Render;
using status_terminal_tests::Event;
using status_terminal_tests::World;

void CheckModelShade(const r::DrawPolygon& shade) {
  CHECK(shade.material.picture == r::PictureSample{r::Picture::kActive});
  CHECK(shade.corners[0] == r::DrawCorner{64, 0, 128, 128, 128, 64, 0});
  CHECK(shade.corners[3] == r::DrawCorner{160, 240, 0, 0, 0, 160, 240});
}
}  // namespace

TEST_CASE("F02677 disabled fade takes no active picture sample",
          "[status-terminal][F02677]") {
  CHECK_FALSE(st::DrawModelSlideFade(false));
}

TEST_CASE("F02677 slide fades the left strip of the active picture",
          "[status-terminal][F02677]") {
  const auto fade = st::DrawModelSlideFade(true);
  if (!fade) FAIL("missing model fade");
  CHECK(fade->material.picture == r::PictureSample{r::Picture::kActive});
  CHECK(fade->material.gouraud);
  CHECK(fade->corners[0] == r::DrawCorner{});
  CHECK(fade->corners[3] == r::DrawCorner{96, 240, 128, 128, 128, 96, 240});
}

TEST_CASE("F02678 blends the retained menu art over the active model strip",
          "[status-terminal][F02678]") {
  const auto art = menu_session_tests::TestBackdrop();
  const auto draws = st::DrawBackground(art);
  if (!draws) FAIL("missing Status strips");
  const auto& [edge, margin, fill, shade] = *draws;
  CheckModelShade(shade);
  CHECK(fill.corners[3] == r::DrawCorner{256, 240, 128, 128, 128, 256, 240});
  CHECK(margin == r::SolidRectangle({256, 0, 64, 240}, 0));
  CHECK(edge.material.native_texture ==
        r::NativeTextureMaterial{art, 0, r::BlendMode::kAdd});
  CHECK(edge.material.semi_transparent);
  CHECK(edge.corners[0] == r::DrawCorner{64, 0, 16, 16, 16, 64, 0});
  CHECK(edge.corners[3] == r::DrawCorner{160, 240, 144, 144, 144, 160, 240});
}

TEST_CASE("F02678 refuses a missing background owner",
          "[status-terminal][F02678]") {
  CHECK_FALSE(st::DrawBackground(nullptr));
}

TEST_CASE("F02679 camera uses unsigned model dimensions and leaves padding",
          "[status-terminal][F02679]") {
  World world;
  world.model = {65535, 32768};
  world.frame.yaw = 0;
  world.frame.pitch = 0;
  world.frame.animation_step = 128;
  world.view.camera.angles_padding = 0x12345678;
  REQUIRE(st::DrawFrame(world).has_value());
  CHECK(world.view.camera.position.x == 1073725440);
  CHECK(world.view.camera.position.y == -67108864);
  CHECK(world.view.camera.look_at.z == 0);
  CHECK(world.view.camera.angles_padding == 0x12345678);
  CHECK(world.Count(Event::kPreview) == 1);
  CHECK(world.events.back()[0] == static_cast<std::uint32_t>(Event::kVitals));
}

TEST_CASE("F02679 delay byte skips preview but still emits frame",
          "[status-terminal][F02679]") {
  World world;
  world.frame.model_delay = 255;
  world.frame.fade = 1;
  REQUIRE(st::DrawFrame(world).has_value());
  CHECK(world.frame.model_delay == 254);
  CHECK(world.Count(Event::kPreview) == 0);
  CHECK(world.background.has_value());
  CHECK(world.slide.has_value());
  CHECK(world.Count(Event::kLimb) == 1);
  world.model_present = false;
  CHECK_FALSE(st::DrawFrame(world).has_value());
}
