#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/RoomGeometry.hpp"
#include "Content/RoomNavigation.hpp"
#include "Field/RoomRendering.hpp"
#include "Field/RoomState.hpp"
#include "Render/RoomDraw.hpp"

namespace {
namespace fx = VS::Field;
using Calls = std::vector<std::string>;
using Groups = std::vector<VS::Render::RoomGroupState>;

std::vector<bool> Disabled(const Groups& groups) {
  std::vector<bool> disabled;
  for (const auto& group : groups) disabled.push_back(group.flags.disabled);
  return disabled;
}

VS::Content::RoomViewOcclusion View(std::int32_t x, std::int32_t z,
                                    std::uint32_t facing, bool far_camera,
                                    std::vector<std::uint32_t> groups) {
  return {.tile = {.x = x, .z = z},
          .layer = 1,
          .facing = facing,
          .far_camera = far_camera,
          .hide_groups = std::move(groups)};
}

class FakePaletteHost final : public fx::RoomPaletteHost {
 public:
  void UploadClutRow(std::span<const std::uint16_t> colors, int row) override {
    rows.push_back(row);
    row_starts.push_back(colors.data());
    row_sizes.push_back(colors.size());
  }
  void SetGimmickPalettes(std::span<std::uint16_t> palettes) override {
    gimmick = palettes;
  }

  std::vector<int> rows;
  std::vector<const std::uint16_t*> row_starts;
  std::vector<std::size_t> row_sizes;
  std::span<std::uint16_t> gimmick;
};

class FakeGeometryHost final : public fx::RoomGeometryHost {
 public:
  bool GeometryValid() override { return valid; }
  void LoadViewTransform() override { calls.emplace_back("View"); }
  void DrawGroups() override { calls.emplace_back("Draw"); }
  void TintDrawnPrimitives(const VS::Render::RoomTint& tint) override {
    calls.push_back(std::format("Tint {} {} {} {}", tint.red, tint.green,
                                tint.blue, tint.strength));
  }

  bool valid = true;
  Calls calls;
};

class FakeSceneHost final : public fx::RoomSceneHost {
 public:
  int TickSpeed() override { return tick_speed; }
  bool RoomUpdatesPaused() override { return paused; }
  void LoadViewTransform() override { calls.emplace_back("View"); }
  void DrawTriggerMarkers() override { calls.emplace_back("Triggers"); }
  void DrawActorMarkers() override { calls.emplace_back("Actors"); }
  void UpdateGimmickAnimations() override { calls.emplace_back("Gimmicks"); }
  void UpdateRoomEffects() override { calls.emplace_back("Effects"); }
  void DrawPlatformShadows() override { calls.emplace_back("Shadows"); }
  void UpdateWeather() override { calls.emplace_back("Weather"); }
  bool RoomShown() override { return shown; }
  bool HasGeometry() override { return geometry; }
  int CameraYaw() override { return yaw; }
  void SetViewFacing(std::uint8_t mask) override {
    calls.push_back(std::format("Facing {}", mask));
  }
  void DrawGeometry() override { calls.emplace_back("Geometry"); }
  fx::MinimapSettings Minimap() override { return minimap; }
  bool MinimapVisible() override { return visible; }
  std::int16_t MinimapSlideFrame() override { return slide; }
  void SetMinimapSlideFrame(std::int16_t frame) override { slide = frame; }
  int DisplayClipX() override { return clip_x; }
  void DrawMinimap(const fx::MinimapLayout& layout) override {
    calls.push_back(
        std::format("Minimap {} {}", layout.area.x, layout.offset_x));
  }
  bool WeaponDrawn() override { return weapon; }
  int BorderPulsePhase() override { return phase; }
  void SetBorderPulsePhase(int value) override { phase = value; }
  void DrawMinimapFrame(const fx::MinimapFrameColors& colors) override {
    calls.push_back(std::format("Frame {}", colors.border[0].green));
  }

  int tick_speed = 4;
  bool paused = false;
  bool shown = true;
  bool geometry = true;
  int yaw = 0;
  fx::MinimapSettings minimap{.shown = true, .framed = true, .has_scene = true};
  bool visible = true;
  std::int16_t slide = 0;
  int clip_x = 0;
  bool weapon = false;
  int phase = 7;
  Calls calls;
};
}  // namespace

TEST_CASE("Room tint switches on any colour and off on black at zero strength",
          "[field-room-rendering]") {
  fx::RoomTintState tint;
  fx::SetRoomTint(tint, {.red = 200, .green = 3, .blue = 0}, 0x12345);
  CHECK(tint.active);
  CHECK(tint.parameters.red == -56);
  CHECK(tint.parameters.strength == 0x2345);
  fx::SetRoomTint(tint, {}, 0);
  CHECK_FALSE(tint.active);
  CHECK(tint.parameters.red == -56);
  fx::SetRoomTint(tint, {}, 1);
  CHECK(tint.active);
  fx::ClearRoomTint(tint);
  CHECK_FALSE(tint.active);
}

TEST_CASE("Room switches, the animation clock and the room display",
          "[field-room-rendering]") {
  fx::RoomRenderState state;
  fx::SetFieldRenderingEnabled(state, true);
  fx::SetRoomAnimationsPaused(state, true);
  CHECK(state.field_rendering_enabled);
  CHECK(state.updates_paused);
  CHECK(fx::AdvanceRoomAnimationClock(true, 40, 4) == 40);
  CHECK(fx::AdvanceRoomAnimationClock(false, 0xFFFF, 2) == 1);

  fx::RoomDisplay display;
  CHECK_FALSE(fx::SetRoomRenderingEnabled(display, true));
  CHECK_FALSE(display.displayed);
  display.loaded = true;
  CHECK(fx::SetRoomRenderingEnabled(display, true));
  CHECK(display.displayed);
}

TEST_CASE("Zone palette rows copy whole pairs inside the palettes",
          "[field-room-rendering]") {
  std::vector<std::uint16_t> palettes(fx::kRoomPaletteColors);
  const std::array<std::uint16_t, 5> colors{1, 2, 3, 4, 5};
  CHECK(fx::CopyZonePaletteRow(palettes, colors, 1, 2));
  CHECK(palettes[258] == 1);
  CHECK(palettes[261] == 4);
  CHECK(palettes[262] == 0);
  CHECK(fx::CopyZonePaletteRow(palettes, colors, 3, 252));
  CHECK(palettes[1023] == 4);
  CHECK_FALSE(fx::CopyZonePaletteRow(palettes, colors, 3, 254));
  CHECK_FALSE(fx::CopyZonePaletteRow(palettes, colors, 0, -2));
  CHECK_FALSE(fx::CopyZonePaletteRow(palettes, colors, 4, 2));
}

TEST_CASE("Room palettes upload three rows and hand the fourth on",
          "[field-room-rendering]") {
  std::vector<std::uint16_t> palettes(fx::kRoomPaletteColors - 1);
  FakePaletteHost refused;
  CHECK_FALSE(fx::UploadRoomPalettes(palettes, refused));
  CHECK(refused.rows.empty());

  palettes.resize(fx::kRoomPaletteColors);
  FakePaletteHost host;
  CHECK(fx::UploadRoomPalettes(palettes, host));
  CHECK(host.rows == std::vector<int>{0, 1, 2});
  CHECK(host.row_starts[2] == palettes.data() + 512);
  CHECK(host.row_sizes[1] == fx::kRoomPaletteRowColors);
  CHECK(host.gimmick.data() == palettes.data() + 768);
  CHECK(host.gimmick.size() == fx::kRoomPaletteRowColors);
}

TEST_CASE("Clearing the occlusion re-enables groups and keeps other flags",
          "[field-room-rendering]") {
  Groups groups(2);
  groups[0].flags.hidden = true;
  groups[0].flags.disabled = true;
  groups[0].flags.subdivision = 2;
  groups[1].flags.disabled = true;
  fx::ClearGeometryOcclusion(groups);
  VS::Content::RoomGroupFlags kept;
  kept.hidden = true;
  kept.subdivision = 2;
  CHECK(groups[0].flags == kept);
  CHECK(groups[1].flags == VS::Content::RoomGroupFlags{});
  fx::ClearGeometryOcclusion({});
}

TEST_CASE("The camera's view direction and facing eighths",
          "[field-room-rendering]") {
  CHECK(fx::CameraViewDirection(0) == 4);
  CHECK(fx::CameraViewDirection(0x800) == 0);
  CHECK(fx::CameraViewDirection(-0x200) == 3);
  CHECK(fx::RoomViewFacingMask(0) == 0x10);
  CHECK(fx::RoomViewFacingMask(0x100) == 0x18);
  CHECK(fx::RoomViewFacingMask(-0x100) == 0x30);
}

TEST_CASE("The first matching view trigger disables its groups",
          "[field-room-rendering]") {
  const fx::OcclusionQuery query{.tile_x = 3,
                                 .tile_z = 5,
                                 .floor_layer = 1,
                                 .distance_mode = 1,
                                 .camera_yaw = 0x800};
  const std::vector views{View(3, 5, 1, true, {2}), View(3, 5, 0, true, {0, 2}),
                          View(3, 5, 0, true, {1})};
  Groups groups(3);
  groups[1].flags.disabled = true;

  CHECK(fx::ApplyCameraGeometryOcclusion(groups, views, query));
  CHECK(Disabled(groups) == std::vector<bool>{true, false, true});

  groups[1].flags.disabled = true;
  CHECK_FALSE(fx::ApplyCameraGeometryOcclusion(groups, {}, query));
  CHECK(Disabled(groups) == std::vector<bool>{true, true, true});
}

TEST_CASE("View occlusion skips groups the room does not have",
          "[field-room-rendering]") {
  const fx::OcclusionQuery query{.tile_x = 3,
                                 .tile_z = 5,
                                 .floor_layer = 1,
                                 .distance_mode = 1,
                                 .camera_yaw = 0x800};
  const std::array views{View(3, 5, 0, true, {1, 5})};
  Groups groups(2);
  CHECK(fx::ApplyCameraGeometryOcclusion(groups, views, query));
  CHECK(Disabled(groups) == std::vector<bool>{false, true});
}

TEST_CASE("View occlusion matches tile, layer, distance and camera eighth",
          "[field-room-rendering]") {
  const fx::OcclusionQuery query{.tile_x = 3,
                                 .tile_z = 5,
                                 .floor_layer = 1,
                                 .distance_mode = 1,
                                 .camera_yaw = 0x800};
  auto view = View(3, 5, 0, true, {0});
  SECTION("another tile") { view.tile.z = 4; }
  SECTION("another layer") { view.layer = 0; }
  SECTION("the near camera") { view.far_camera = false; }
  SECTION("another eighth") { view.facing = 7; }
  Groups groups(1);
  groups[0].flags.disabled = true;
  const std::array views{view};
  CHECK_FALSE(fx::ApplyCameraGeometryOcclusion(groups, views, query));
  CHECK(Disabled(groups) == std::vector<bool>{false});
}

TEST_CASE("Room geometry draws then tints when the tint is on",
          "[field-room-rendering]") {
  fx::RoomTintState tint;
  FakeGeometryHost refused;
  refused.valid = false;
  CHECK_FALSE(fx::DrawRoomGeometry(tint, refused));
  CHECK(refused.calls.empty());

  FakeGeometryHost plain;
  CHECK(fx::DrawRoomGeometry(tint, plain));
  CHECK(plain.calls == Calls{"View", "Draw"});

  fx::SetRoomTint(tint, {.red = 4, .green = 5, .blue = 6}, 0x800);
  FakeGeometryHost tinted;
  CHECK(fx::DrawRoomGeometry(tint, tinted));
  CHECK(tinted.calls == Calls{"View", "Draw", "Tint 4 5 6 2048"});
}

TEST_CASE("The minimap slides in by one and out by two",
          "[field-room-rendering]") {
  CHECK(fx::AdvanceMinimapSlide(7, true) == 8);
  CHECK(fx::AdvanceMinimapSlide(8, true) == 8);
  CHECK(fx::AdvanceMinimapSlide(8, false) == 6);
  CHECK(fx::AdvanceMinimapSlide(1, false) == 0);
  CHECK(fx::AdvanceMinimapSlide(32767, true) == -32768);
  CHECK(fx::AdvanceMinimapSlide(-32768, false) == 32766);
}

TEST_CASE("The minimap layout follows the drawn display and the camera",
          "[field-room-rendering]") {
  const fx::MinimapLayout near = fx::MinimapLayoutFor(8, 0, 0x100);
  CHECK(near.area ==
        fx::MinimapArea{.x = 216, .y = 156, .width = 96, .height = 64});
  CHECK(near.offset_x == 264);
  CHECK(near.offset_y == 196);
  CHECK(near.map_yaw == 0x700);
  CHECK(fx::MinimapLayoutFor(1, 320, 0).area.x == 536);
  CHECK(fx::MinimapLayoutFor(1, 320, 0).offset_x == 376);
}

TEST_CASE("The minimap frame pulses red while a weapon is drawn",
          "[field-room-rendering]") {
  int phase = 9;
  const fx::MinimapFrameColors calm =
      fx::AdvanceMinimapFrameColors(false, phase, 4);
  CHECK(phase == 0);
  CHECK(calm.border[2] == fx::FrameColor{0, 255, 0});

  const fx::MinimapFrameColors start =
      fx::AdvanceMinimapFrameColors(true, phase, 4);
  CHECK(phase == 2);
  CHECK(start.border[0] == fx::FrameColor{.red = 128});
  CHECK(start.border[2] == fx::FrameColor{.red = 191});
  CHECK(start.edge[0] == fx::FrameColor{.red = 160});

  phase = 4;
  const fx::MinimapFrameColors peak =
      fx::AdvanceMinimapFrameColors(true, phase, 3);
  CHECK(phase == 5);
  CHECK(peak.border[0] == fx::FrameColor{.red = 64});
}

TEST_CASE("A room frame draws its passes, geometry and minimap in order",
          "[field-room-rendering]") {
  FakeSceneHost host;
  host.tick_speed = 5;
  fx::DrawRoomScene(host);
  CHECK(host.calls == Calls{"View", "Triggers", "Actors", "Gimmicks", "Effects",
                            "Effects", "Shadows", "Weather", "Facing 16",
                            "Geometry", "Minimap 216 376", "Frame 128"});
  CHECK(host.slide == 1);
  CHECK(host.phase == 0);
}

TEST_CASE("A paused or hidden room frame skips its later passes",
          "[field-room-rendering]") {
  FakeSceneHost paused;
  paused.paused = true;
  paused.shown = false;
  fx::DrawRoomScene(paused);
  CHECK(paused.calls ==
        Calls{"View", "Triggers", "Actors", "Gimmicks", "Shadows", "Weather"});

  FakeSceneHost unframed;
  unframed.tick_speed = 1;
  unframed.geometry = false;
  unframed.visible = false;
  unframed.minimap.framed = false;
  unframed.slide = 3;
  fx::DrawRoomScene(unframed);
  CHECK(unframed.calls.back() == "Minimap 216 376");
  CHECK(unframed.slide == 1);

  FakeSceneHost hidden_map;
  hidden_map.visible = false;
  fx::DrawRoomScene(hidden_map);
  CHECK(hidden_map.calls.back() == "Geometry");
  CHECK(hidden_map.slide == 0);
}
