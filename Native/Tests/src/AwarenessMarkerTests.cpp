#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Actors/ActorRecord.hpp"
#include "Actors/SkeletonLive.hpp"
#include "Battle/ActorMarkersLive.hpp"
#include "Battle/Feedback.hpp"
#include "Battle/HudRenderingLiveFixture.hpp"
#include "Render/Display.hpp"
#include "Render/Frame.hpp"
#include "Render/Render.hpp"
#include "TestSupport/LiveProjection.hpp"

using VS::Core::Math::SVECTOR;
using VS::test_support::SetProjectionDistance;
using VS::test_support::SetScreenOffset;

namespace {
struct MarkerFixture {
  hud_rendering_fixture::InterfaceScene scene;
  VS::Render::FrameScratch saved_frame = VS::Render::FrameScratchpad();
  VS::Actors::ActorRecord* saved_player = VS::Actors::actorRecords[0];
  VS::Actors::ActorRecord* saved_enemy = VS::Actors::actorRecords[2];
  void* saved_buffer = VS::Render::legacyPrimitiveBuffers[0];
  void* saved_ordering = VS::Render::legacyOrderingTables[0];
  int saved_framebuffer = VS::Render::frameBuf;
  int saved_sides = VS::Battle::actorMarkerSides;
  VS::Actors::ActorRecord player{};
  VS::Actors::ActorRecord enemy{};
  std::vector<std::uint32_t> storage =
      std::vector<std::uint32_t>(4098, 0xDEADBEEF);
  std::array<std::uint32_t, 2048> ordering{};

  MarkerFixture() {
    VS::Actors::actorRecords[0] = &player;
    VS::Actors::actorRecords[2] = &enemy;
    player.instance.position.vx = -256;
    player.instance.position.vz = enemy.instance.position.vz = 512;
    player.target_point_height = enemy.target_point_height = 64;
    VS::Render::frameBuf = 0;
    VS::Render::legacyPrimitiveBuffers[0] = storage.data() + 1;
    VS::Render::legacyOrderingTables[0] = ordering.data();
    VS::Render::FrameScratchpad() = {};
    for (int axis = 0; axis < 3; ++axis) {
      VS::Render::FrameScratchpad().view_matrix.m[axis][axis] = 4096;
    }
    VS::Render::FrameScratchpad().view_matrix.t[2] = 1024;
    VS::Render::FrameScratchpad().primitive_cursor = storage.data() + 1;
    VS::Render::FrameScratchpad().ordering_table = ordering.data();
    scene.Open(ordering);
    SetScreenOffset(160, 120);
    SetProjectionDistance(256);
    VS::Battle::actorMarkerSides = 0;
  }

  ~MarkerFixture() {
    VS::Actors::actorRecords[0] = saved_player;
    VS::Actors::actorRecords[2] = saved_enemy;
    VS::Render::FrameScratchpad() = saved_frame;
    VS::Render::legacyPrimitiveBuffers[0] = saved_buffer;
    VS::Render::legacyOrderingTables[0] = saved_ordering;
    VS::Render::frameBuf = saved_framebuffer;
    VS::Battle::actorMarkerSides = saved_sides;
  }

  void CheckDraws(int icons) const {
    constexpr unsigned kDepth = 384 - 16;
    const auto items = render_tests::ListedItems();
    REQUIRE(items.size() == static_cast<std::size_t>(icons + 1));
    for (const auto& item : items) {
      CHECK(item.slot == kDepth);
      CHECK(item.polygon.corner_count == VS::Render::kDrawQuadCorners);
      CHECK(item.polygon.material.native_texture ==
            scene.field.Art().Material(VS::Render::InterfaceSheet::kMenu,
                                       VS::Render::InterfacePalette::kMarker));
    }
    CHECK(VS::Render::FrameScratchpad().primitive_cursor == storage.data() + 1);
    CHECK(std::ranges::all_of(storage,
                              [](auto word) { return word == 0xDEADBEEF; }));
  }
};
}  // namespace

TEST_CASE("Awareness bubbles retain complete icons at the projected depth",
          "[render][awareness]") {
  const int kind = GENERATE(1, 2, 3, 4, 5, 6);
  MarkerFixture fixture;
  SVECTOR projected{};
  REQUIRE(VS::Actors::ProjectLiveActorTaggedBone(2, 251, &projected, 0) == 0);
  CHECK(projected.vx == 160);
  CHECK(projected.vz == 384);
  VS::Battle::LiveDrawActorMarker(2, kind);
  const int icons = kind <= 3 ? kind : kind <= 5 ? 1 : 0;
  fixture.CheckDraws(icons);
}
