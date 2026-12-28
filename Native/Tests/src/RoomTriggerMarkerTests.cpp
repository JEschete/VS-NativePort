#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Content/ModuleData.hpp"
#include "Content/MpdFields.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/RoomGeometry.hpp"
#include "Content/RoomGeometryLayout.hpp"
#include "Content/RoomNavigation.hpp"
#include "Field/CameraLiveState.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/LoadedRoom.hpp"
#include "Field/RoomLoadingLive.hpp"
#include "Field/RoomTriggerMarkers.hpp"
#include "Field/RoomTriggerMarkersLive.hpp"
#include "Field/TriggerMarkers.hpp"
#include "Legacy/Psx.hpp"
#include "Render/Display.hpp"
#include "Render/DrawList.hpp"
#include "Render/DrawPolygon.hpp"
#include "Render/Frame.hpp"
#include "Render/FrameDrawListProbe.hpp"
#include "Render/PageSpace.hpp"
#include "Render/RoomDraw.hpp"
#include "Render/RoomDrawLive.hpp"
#include "Render/RoomTextures.hpp"
#include "State/StateFlags.hpp"
#include "State/Timers.hpp"
#include "TestSupport/LiveProjection.hpp"
#include "TestSupport/RoomInstances.hpp"

using VS::test_support::SetProjectionDistance;
using VS::test_support::SetScreenOffset;

using VS::Legacy::ClearOTagR;

namespace {
using VS::Content::mpd::PutU16;
using VS::Content::mpd::PutU32;
using VS::Content::mpd::PutU8;

// BATTLE.PRG's marker geometry section (Content/RoomGeometryLayout.hpp): the
// group count, one group record, its polygon block's counts and one quad.
struct MarkerDefinition {
  std::uint32_t group_count = 1;
  std::array<std::byte, VS::Content::kRoomGeometryGroupBytes> group{};
  std::uint32_t triangle_count = 0;
  std::uint32_t quad_count = 1;
  std::array<std::byte, VS::Content::kRoomQuadBytes> quad{};
};
static_assert(sizeof(MarkerDefinition) == 116);
static_assert(offsetof(MarkerDefinition, triangle_count) == 68);

void SetBlockOffset(MarkerDefinition& definition, std::uint32_t offset) {
  PutU32(definition.group, VS::Content::kRoomGeometryBlockOffsetAt, offset);
}

// A whole-unit group whose quad has corners 1 to 3 64 units along -z, -x and
// both from corner 0, GP0 command 0x3F (a semi-transparent, double-sided,
// Gouraud-textured quad), the UVs 10 to 80 in corner order, palette word
// 0x38B4 and the resident marker material 0x31. The record offsets are
// Content/src/ RoomGeometry.cpp's.
MarkerDefinition SampleMarker() {
  constexpr std::size_t kFlagsAt = 1;
  constexpr std::uint8_t kFullPrecision = 0x08;
  constexpr auto kMinus64 = static_cast<std::uint8_t>(-64);
  MarkerDefinition definition;
  PutU8(definition.group, kFlagsAt, kFullPrecision);
  SetBlockOffset(definition, offsetof(MarkerDefinition, triangle_count));
  auto& quad = definition.quad;
  PutU8(quad, 8, kMinus64);   // corner 1 z
  PutU8(quad, 9, kMinus64);   // corner 2 x
  PutU8(quad, 32, kMinus64);  // corner 3 x
  PutU8(quad, 34, kMinus64);  // corner 3 z
  PutU8(quad, 15, 0x3F);
  constexpr std::array<std::pair<std::size_t, std::uint8_t>, 8> kUvs{
      {{24, 10},
       {25, 20},
       {28, 30},
       {29, 40},
       {19, 50},
       {23, 60},
       {35, 70},
       {39, 80}}};
  for (const auto& [at, value] : kUvs) PutU8(quad, at, value);
  PutU16(quad, 26, 0x38B4);
  PutU16(quad, 30, 0x31);
  return definition;
}

// Two kind 3 traps on tile 0, 0.
VS::Content::RoomDefinition MarkerRoom() {
  VS::Content::RoomDefinition room;
  room.navigation.floor_triggers.resize(2);
  for (auto& trigger : room.navigation.floor_triggers) trigger.trap_kind = 3;
  return room;
}

VS::Render::RoomTextures MarkerTextures() {
  std::array<VS::Content::TimBlock, 3> images{
      {{{384, 0, 64, 256}, std::vector<std::uint16_t>(std::size_t{64} * 256)},
       {{320, 0, 32, 128}, std::vector<std::uint16_t>(std::size_t{32} * 128)},
       {{832, 226, 16, 1}, std::vector<std::uint16_t>(16, 0x801F)}}};
  for (std::size_t step = 0; step < 5; ++step) {
    images[0].words.at(128 * 64 + 8 + step * 8) =
        static_cast<std::uint16_t>(0x1200 + 2 * step);
    images[1].words.at(64 * 32 + 4 + step * 4) =
        static_cast<std::uint16_t>(0x1201 + 2 * step);
  }
  auto loaded = VS::Render::RoomTextures::Create(images);
  if (!loaded) FAIL(loaded.error());
  return std::move(*loaded);
}

struct TriggerMarkerFixture {
  VS::Render::RoomTextures saved_textures =
      std::exchange(VS::Field::LiveRoomTextures(), MarkerTextures());
  VS::Render::FrameScratch saved_frame = VS::Render::FrameScratchpad();
  VS::State::StateFlags saved_flags = VS::State::stateFlags;
  VS::Render::ScreenRect saved_texture = VS::Field::triggerMarkerTextureSource;
  VS::Render::ScreenRect saved_palette = VS::Field::triggerMarkerPaletteSource;
  int saved_tick_speed = VS::State::tickSpeed;
  int saved_mode = VS::Field::roomGeometryDrawMode;
  int saved_framebuffer = VS::Render::frameBuf;
  void* saved_buffer = VS::Render::legacyPrimitiveBuffers[0];
  std::uint16_t saved_animation = VS::Field::roomAnimationTicks;
  std::uint16_t saved_marker_ticks = VS::Field::triggerMarkerFrameTicks;
  std::array<unsigned int, 29> saved_definition{};
  std::array<unsigned int, 29> expected_definition{};
  std::vector<std::uint32_t> storage = std::vector<std::uint32_t>(
      0x20000 / sizeof(std::uint32_t) + 2, 0xDEADBEEF);
  std::array<std::uint32_t, 2048> ordering{};
  VS::test_support::ScopedRoomInstance room{MarkerRoom()};
  MarkerDefinition definition = SampleMarker();

  [[nodiscard]] std::vector<VS::Field::FloorTrigger>& Triggers() const {
    return room.FloorTriggers();
  }

  TriggerMarkerFixture() {
    std::memcpy(saved_definition.data(), VS::Content::battleTriggerMarkerBytes,
                sizeof saved_definition);
    StoreDefinition();
    VS::State::stateFlags = {};
    VS::State::tickSpeed = 1;
    VS::Field::roomGeometryDrawMode = 0;
    VS::Field::roomAnimationTicks = 0;
    VS::Field::triggerMarkerFrameTicks = 0;
    // No image transfers unless a test explicitly supplies a source rectangle.
    VS::Field::triggerMarkerTextureSource = {};
    VS::Field::triggerMarkerPaletteSource = {};
    VS::Render::frameBuf = 0;
    VS::Render::legacyPrimitiveBuffers[0] = storage.data() + 1;
    VS::Render::FrameScratchpad() = {};
    VS::Render::FrameScratchpad().view_matrix.m[0][0] = 4096;
    VS::Render::FrameScratchpad().view_matrix.m[1][2] = -4096;
    VS::Render::FrameScratchpad().view_matrix.m[2][1] = 4096;
    VS::Render::FrameScratchpad().view_matrix.t[2] = 1024;
    SetScreenOffset(160, 120);
    SetProjectionDistance(256);
    ResetPackets();
  }

  ~TriggerMarkerFixture() {
    static_cast<void>(VS::Render::GameFrameDrawList().Abandon());
    VS::Field::LiveRoomTextures() = std::move(saved_textures);
    std::memcpy(VS::Content::battleTriggerMarkerBytes, saved_definition.data(),
                sizeof saved_definition);
    VS::State::stateFlags = saved_flags;
    VS::Field::triggerMarkerTextureSource = saved_texture;
    VS::Field::triggerMarkerPaletteSource = saved_palette;
    VS::State::tickSpeed = saved_tick_speed;
    VS::Field::roomGeometryDrawMode = saved_mode;
    VS::Field::roomAnimationTicks = saved_animation;
    VS::Field::triggerMarkerFrameTicks = saved_marker_ticks;
    VS::Render::FrameScratchpad() = saved_frame;
    VS::Render::legacyPrimitiveBuffers[0] = saved_buffer;
    VS::Render::frameBuf = saved_framebuffer;
  }

  void StoreDefinition() {
    std::memcpy(VS::Content::battleTriggerMarkerBytes, &definition,
                sizeof definition);
    std::memcpy(expected_definition.data(), &definition, sizeof definition);
  }

  void ResetPackets() {
    VS::Render::FrameScratchpad().primitive_cursor = storage.data() + 1;
    VS::Render::FrameScratchpad().ordering_table = ordering.data();
    ClearOTagR(ordering.data(), static_cast<int>(ordering.size()));
    static_cast<void>(VS::Render::GameFrameDrawList().Abandon());
    REQUIRE(VS::Render::GameFrameDrawList().Open(
        ordering, VS::Render::DrawTarget{.surface = &VS::Render::GamePages()}));
  }

  // Each marker still reserves its packet's space in the frame buffer, but
  // the buffer itself is never written.
  void CheckPackets(unsigned count) const {
    CHECK(VS::Render::FrameScratchpad().primitive_cursor ==
          storage.data() + 1 + std::size_t{count} * kMarkerPacketWords);
    CHECK(VS::Render::GameFrameDrawList().ItemCount() == count);
    CHECK(std::ranges::all_of(
        storage, [](std::uint32_t word) { return word == 0xDEADBEEF; }));
    std::array<unsigned int, 29> current_definition{};
    std::memcpy(current_definition.data(),
                VS::Content::battleTriggerMarkerBytes,
                sizeof current_definition);
    CHECK(current_definition == expected_definition);
  }

  static void CheckShade(const VS::Render::DrawPolygon& marker,
                         std::uint8_t shade) {
    for (unsigned corner = 0; corner < 4; ++corner) {
      CHECK(marker.corners[corner].red == shade);
      CHECK(marker.corners[corner].green == shade);
      CHECK(marker.corners[corner].blue == shade);
    }
  }

  static void CheckMaterial() {
    const auto marker = render_tests::ListedItemAt(0).polygon;
    // The original's GP0 0x3E: a semi-transparent, Gouraud-textured quad.
    CHECK((marker.material.gouraud && marker.material.textured &&
           marker.material.semi_transparent));
    if (!marker.material.native_texture) FAIL("no native marker material");
    CHECK(marker.material.native_texture->blend == VS::Render::BlendMode::kAdd);
    CHECK(marker.material.native_texture->palette_row == 36);
    CHECK(marker.corner_count == 4);
    CheckShade(marker, 0x49);
    constexpr std::array<std::pair<std::uint8_t, std::uint8_t>, 4> kUv{
        {{10, 20}, {30, 40}, {50, 60}, {70, 80}}};
    for (unsigned corner = 0; corner < 4; ++corner) {
      CHECK(marker.corners[corner].u == kUv[corner].first);
      CHECK(marker.corners[corner].v == kUv[corner].second);
    }
  }

  static constexpr std::size_t kMarkerPacketWords =
      VS::Render::kRoomQuadPacketWords;
};

std::uint16_t MarkerWord(std::uint16_t image, std::size_t row) {
  VS::Render::DrawPolygon draw;
  draw.material = {.textured = true, .page = {image}, .palette = {0x38B4}};
  auto bound = VS::Field::LiveRoomTextures().Bind(draw);
  if (!bound || !draw.material.native_texture) FAIL("unbound marker image");
  const auto& pixels = draw.material.native_texture->texture->Image();
  return VS::Content::PackedWords(pixels).at(row * pixels.width / 4);
}

void CheckAnimation(unsigned pending, int frame) {
  CHECK(VS::Field::triggerMarkerFrameTicks == pending);
  CHECK(VS::Field::triggerMarkerTextureSource.x == 72 + frame * 8);
  CHECK(VS::Field::triggerMarkerPaletteSource.x == 4 + frame * 4);
  CHECK(MarkerWord(6, 128) == 0x1200 + frame * 2);
  CHECK(MarkerWord(5, 64) == 0x1201 + frame * 2);
}
}  // namespace

TEST_CASE("Room trigger markers use the native view and preserve quad material",
          "[field][render][trigger-marker]") {
  TriggerMarkerFixture fixture;
  REQUIRE(VS::Content::DecodeRoomGeometrySection(
              std::as_bytes(std::span(&fixture.definition, 1)))
              .has_value());
  VS::Field::DrawLiveRoomTriggerMarker(0, 0, 0, 73);
  fixture.CheckPackets(1);
  TriggerMarkerFixture::CheckMaterial();
  const auto [marker, slot] = render_tests::ListedItemAt(0);
  CHECK(marker.corners[0].x == 192);
  CHECK(marker.corners[0].y == 88);
  CHECK(marker.corners[1].x == 192);
  CHECK(marker.corners[1].y == 104);
  CHECK(marker.corners[2].x == 176);
  CHECK(marker.corners[3].y == 104);
  CHECK(slot == 256);
}

TEST_CASE("Room trigger marker definitions reject incomplete or unsafe shapes",
          "[field][render][trigger-marker]") {
  TriggerMarkerFixture fixture;
  const unsigned malformed = GENERATE(0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u);
  switch (malformed) {
    case 0:
      fixture.definition.group_count = 0;
      break;
    case 1:
      fixture.definition.group_count = 2;
      break;
    case 2:
    case 3:
    case 4: {
      constexpr std::array<std::uint32_t, 3> kOffsets{0, 72, UINT32_MAX};
      SetBlockOffset(fixture.definition, kOffsets.at(malformed - 2));
      break;
    }
    case 5:
      fixture.definition.triangle_count = 1;
      break;
    case 6:
      fixture.definition.quad_count = 0;
      break;
    case 7:
      fixture.definition.quad_count = UINT32_MAX;
      break;
    default:
      FAIL("Unexpected malformed marker case");
  }
  fixture.StoreDefinition();
  VS::Field::DrawLiveRoomTriggerMarker(0, 0, 0, 128);
  fixture.CheckPackets(0);
}

TEST_CASE(
    "Room trigger marker fades preserve reveal saturation and state gates",
    "[field][trigger-marker]") {
  struct FadeCase {
    unsigned initial;
    int ticks;
    bool active;
    bool gate20;
    bool gate40;
    unsigned expected;
  };
  const auto sample = GENERATE(FadeCase{0, 1, true, false, false, 2},
                               FadeCase{127, 1, true, false, false, 128},
                               FadeCase{128, 4, true, false, false, 128},
                               FadeCase{255, 4, true, false, false, 255},
                               FadeCase{128, 3, false, false, false, 125},
                               FadeCase{4, 2, true, true, false, 2},
                               FadeCase{4, 2, true, false, true, 2},
                               FadeCase{2, 5, false, false, false, 0},
                               FadeCase{0, 4, false, false, false, 0},
                               FadeCase{128, 0, false, false, false, 128},
                               FadeCase{0, -1, true, false, false, 0});
  TriggerMarkerFixture fixture;
  auto& trigger = fixture.Triggers()[0];
  trigger.record.kind = VS::Content::RoomFloorTriggerKind::kSavePoint;
  trigger.activation = static_cast<std::uint8_t>(sample.active);
  trigger.marker_fade = static_cast<std::uint8_t>(sample.initial);
  VS::State::tickSpeed = sample.ticks;
  VS::State::stateFlags.floor_traps_disabled_20 =
      static_cast<char>(sample.gate20);
  VS::State::stateFlags.floor_traps_disabled_40 =
      static_cast<char>(sample.gate40);
  VS::Field::DrawLiveRoomTriggerMarkers();
  CHECK(trigger.marker_fade == sample.expected);
  CHECK(VS::Field::triggerMarkerFrameTicks == 0);
  fixture.CheckPackets(0);
}

TEST_CASE("Room trigger marker iteration skips an absent room",
          "[field][trigger-marker]") {
  TriggerMarkerFixture fixture;
  for (auto& trigger : fixture.Triggers()) {
    trigger.activation = 1;
    trigger.record.kind = VS::Content::RoomFloorTriggerKind::kSavePoint;
  }
  VS::Field::DrawLiveRoomTriggerMarkers();
  CHECK(fixture.Triggers()[0].marker_fade == 2);
  CHECK(fixture.Triggers()[1].marker_fade == 2);
  VS::Field::ClearCurrentRoom();
  VS::Field::DrawLiveRoomTriggerMarkers();
  fixture.CheckPackets(0);
}

TEST_CASE("Visible room trigger markers share the original animation update",
          "[field][render][trigger-marker]") {
  TriggerMarkerFixture fixture;
  VS::Field::triggerMarkerTextureSource = {0, 384, 8, 32};
  VS::Field::triggerMarkerPaletteSource = {0, 320, 4, 16};
  VS::Field::roomAnimationTicks = 24;
  VS::Field::triggerMarkerFrameTicks = 7;
  VS::State::tickSpeed = 3;
  for (auto& trigger : fixture.Triggers()) trigger.activation = 1;
  VS::Field::DrawLiveRoomTriggerMarkers();
  fixture.CheckPackets(2);
  CheckAnimation(2, 3);
  VS::Field::roomAnimationTicks = 32;
  fixture.ResetPackets();
  VS::Field::DrawLiveRoomTriggerMarkers();
  fixture.CheckPackets(2);
  CheckAnimation(5, 3);
}

TEST_CASE("Room trigger marker entry uses fresh placement shade and view",
          "[field][render][trigger-marker]") {
  TriggerMarkerFixture fixture;
  VS::Field::DrawLiveRoomTriggerMarker(0, 0, 0, 128);
  fixture.CheckPackets(1);
  fixture.ResetPackets();
  VS::Render::FrameScratchpad().view_matrix.t[0] = 64;
  VS::Field::DrawLiveRoomTriggerMarker(128, 128, 0, 7);
  fixture.CheckPackets(1);
  const auto moved = render_tests::ListedItemAt(0).polygon;
  CHECK(moved.corners[0].x == 240);
  CHECK(moved.corners[0].y == 56);
  TriggerMarkerFixture::CheckShade(moved, 7);
  fixture.ResetPackets();
  VS::Field::DrawLiveRoomTriggerMarkers();
  fixture.CheckPackets(0);
  VS::Field::triggerMarkerFrameTicks = 0;
  fixture.Triggers()[0].activation = 1;
  VS::Field::DrawLiveRoomTriggerMarkers();
  fixture.CheckPackets(1);
  CHECK(fixture.Triggers()[0].marker_fade == 2);
  CHECK(VS::Field::triggerMarkerFrameTicks == 1);
  TriggerMarkerFixture::CheckShade(render_tests::ListedItemAt(0).polygon, 2);
}

TEST_CASE("Room trigger marker height is applied before camera projection",
          "[field][render][trigger-marker]") {
  const auto height = GENERATE(std::int16_t{-64}, std::int16_t{64});
  TriggerMarkerFixture fixture;
  VS::Field::DrawLiveRoomTriggerMarker(0, 0, height, 128);
  fixture.CheckPackets(1);
  const unsigned depth = static_cast<unsigned>((1024 + height) / 4);
  CHECK(render_tests::ListedItemAt(0).slot == depth);
}

TEST_CASE("Room trigger marker animation retains wrap and single-step timing",
          "[field][render][trigger-marker]") {
  TriggerMarkerFixture fixture;
  VS::Field::triggerMarkerTextureSource = {0, 384, 8, 32};
  VS::Field::triggerMarkerPaletteSource = {0, 320, 4, 16};
  fixture.Triggers()[1].activation = 1;
  VS::Field::roomAnimationTicks = 40;
  VS::State::tickSpeed = 17;
  VS::Field::DrawLiveRoomTriggerMarkers();
  fixture.CheckPackets(1);
  CheckAnimation(9, 0);
  VS::Field::triggerMarkerFrameTicks = UINT16_MAX;
  VS::State::tickSpeed = 1;
  VS::Field::roomAnimationTicks = 32;
  fixture.ResetPackets();
  VS::Field::DrawLiveRoomTriggerMarkers();
  fixture.CheckPackets(1);
  CheckAnimation(0, 0);
}

namespace {
class RecordingMarkerRenderer final
    : public VS::Field::RoomTriggerMarkerRenderer {
 public:
  std::uint16_t floor_code = 0;
  std::vector<VS::Field::TriggerMarkerAnimationFrame> frames;
  std::vector<VS::Field::TriggerMarkerPlacement> markers;
  std::vector<std::pair<int, int>> queries;

  [[nodiscard]] std::uint16_t FloorHeightCode(int world_x,
                                              int world_z) override {
    queries.emplace_back(world_x, world_z);
    return floor_code;
  }
  void ShowAnimationFrame(
      const VS::Field::TriggerMarkerAnimationFrame& frame) override {
    frames.push_back(frame);
  }
  void DrawMarker(const VS::Field::TriggerMarkerPlacement& placement) override {
    markers.push_back(placement);
  }
};
}  // namespace

TEST_CASE("Typed trigger markers place one shaded corner a tile beyond",
          "[field][trigger-marker]") {
  RecordingMarkerRenderer renderer;
  VS::Field::DrawRoomTriggerMarker(256, -128, -40, 0x1A5, renderer);
  REQUIRE(renderer.markers.size() == 1);
  CHECK(renderer.markers[0] ==
        VS::Field::TriggerMarkerPlacement{384, -40, 0, 0xA5});
  CHECK(renderer.frames.empty());
  CHECK(renderer.queries.empty());
}

TEST_CASE("Typed trigger markers decode the signed floor and skip hidden kinds",
          "[field][trigger-marker]") {
  RecordingMarkerRenderer renderer;
  renderer.floor_code = 0xFFC0;  // flag bit set above a 15-bit height of -64
  std::array<VS::Field::FloorTriggerMarker, 3> triggers{{
      {2, 3, 15, true, 0},
      {4, 5, 16, true, 0},
      {6, 7, 0, false, 0},
  }};
  VS::Field::TriggerMarkerAnimation animation{7};
  VS::Field::DrawRoomTriggerMarkers(triggers, {1, false, 16}, animation,
                                    renderer);
  CHECK(triggers[0].fade == 2);
  CHECK(triggers[1].fade == 2);
  CHECK(triggers[2].fade == 0);
  REQUIRE(renderer.markers.size() == 1);
  CHECK(renderer.markers[0] ==
        VS::Field::TriggerMarkerPlacement{384, -64, 512, 2});
  CHECK(renderer.queries == std::vector<std::pair<int, int>>{{256, 384}});
  CHECK(animation.pending_ticks == 0);
  CHECK(renderer.frames ==
        std::vector<VS::Field::TriggerMarkerAnimationFrame>{{88, 12}});
}

TEST_CASE("Typed trigger markers suppress reveals and step animation once",
          "[field][trigger-marker]") {
  RecordingMarkerRenderer renderer;
  std::array<VS::Field::FloorTriggerMarker, 2> triggers{{
      {0, 0, 0, true, 10},
      {1, 1, 0, true, 3},
  }};
  VS::Field::TriggerMarkerAnimation animation{};
  VS::Field::DrawRoomTriggerMarkers(triggers, {4, true, 0}, animation,
                                    renderer);
  CHECK(triggers[0].fade == 6);
  CHECK(triggers[1].fade == 0);
  CHECK(renderer.markers.size() == 1);
  CHECK(animation.pending_ticks == 4);
  CHECK(renderer.frames.empty());
  VS::Field::DrawRoomTriggerMarkers(triggers, {0, false, 0}, animation,
                                    renderer);
  CHECK(triggers[0].fade == 6);
  CHECK(animation.pending_ticks == 4);
}
