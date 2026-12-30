#include <array>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Audio/Driver/SoundDriver.hpp"
#include "Audio/Mixer/MixControl.hpp"
#include "Audio/Mixer/VoiceMixer.hpp"
#include "Audio/SfxChannelGroups.hpp"
#include "Audio/SoundEffectBank.hpp"
#include "Audio/SoundPlayback.hpp"
#include "Content/ModuleData.hpp"
#include "Content/NativeImage.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/RoomEffects.hpp"
#include "Content/RoomGeometry.hpp"
#include "Content/RoomGeometryLayout.hpp"
#include "Content/TimFile.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/RoomEffects.hpp"
#include "Field/RoomEffectsCore.hpp"
#include "Field/RoomEffectsLive.hpp"
#include "Field/RoomLoadingLive.hpp"
#include "Legacy/Psx.hpp"
#include "Render/DrawPolygon.hpp"
#include "Render/RoomDraw.hpp"
#include "Render/RoomTextures.hpp"
#include "TestSupport/ChannelWarnings.hpp"
#include "TestSupport/MpdRooms.hpp"
#include "TestSupport/RoomInstances.hpp"

namespace {
namespace content = VS::Content;
namespace fx = VS::Field;
namespace layout = VS::Field::room_effects;
using fx::RoomEffectCommandResult;
using VS::test_support::ChannelWarnings;

constexpr const char* kChannel = "field.effects";

// A room's geometry as the effects change it: the groups' records and their
// runtime state, which starts as each record's.
struct GeometryGroups {
  std::vector<content::RoomGeometryGroup> records;
  std::vector<VS::Render::RoomGroupState> states;

  GeometryGroups() = default;
  explicit GeometryGroups(std::vector<content::RoomGeometryGroup> groups)
      : records(std::move(groups)) {
    for (const content::RoomGeometryGroup& record : records) {
      states.push_back(VS::Render::InitialRoomGroupState(record));
    }
  }

  [[nodiscard]] fx::RoomGeometryState View() {
    return {.records = records, .groups = states};
  }
};

// `count` empty geometry groups.
GeometryGroups Groups(std::size_t count) {
  return GeometryGroups{std::vector<content::RoomGeometryGroup>(count)};
}

// RoomEffectStorageId is an opaque handle; any value names a reservation.
fx::RoomEffectStorageId StorageAt(std::uintptr_t value) {
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
  return static_cast<fx::RoomEffectStorageId>(value);
}

// A script whose one object moves geometry group 0, running from the room's
// start.
content::RoomEffectScript GroupScript(
    std::vector<content::RoomScriptCommand> commands) {
  return {.starts_active = true,
          .objects = {std::uint32_t{0}},
          .commands = std::move(commands)};
}

struct SoundCall {
  char kind = ' ';
  std::int32_t sound = 0;
  std::int32_t first = 0;
  std::int32_t second = 0;

  friend bool operator==(const SoundCall&, const SoundCall&) = default;
};

struct ImageMove {
  fx::RoomImageRect source;
  std::int32_t x = 0;
  std::int32_t y = 0;

  friend bool operator==(const ImageMove&, const ImageMove&) = default;
};

// Records every call the room effects make into the rest of the game.
struct FakeHost final : fx::RoomEffectHost {
  GeometryGroups geometry;
  std::vector<content::RoomZoneTexture> images;
  std::vector<content::RoomTextureEffect> textures;
  std::vector<content::RoomEffectScript> scripts;
  bool sound_bank = true;
  bool fast_forward = false;
  bool refuse_storage = false;
  std::uint16_t floor_code = 0;
  std::vector<SoundCall> sounds;
  std::vector<ImageMove> moves;
  std::vector<std::size_t> reserved;
  std::vector<fx::RoomEffectStorageId> released;
  std::vector<std::pair<int, int>> floor_queries;
  std::uintptr_t next_storage = 1;

  fx::RoomGeometryState Geometry() override { return geometry.View(); }
  std::span<const content::RoomZoneTexture> ZoneImages() const override {
    return images;
  }
  std::span<const content::RoomTextureEffect> TextureEffects() override {
    return textures;
  }
  std::span<const content::RoomEffectScript> EffectScripts() override {
    return scripts;
  }
  bool HasSoundBank() override { return sound_bank; }
  void PlayCenteredSound(std::int32_t sound_index) override {
    sounds.push_back({'c', sound_index, 0, 0});
  }
  void PlaySound(std::int32_t sound_index, std::int32_t pan,
                 std::int32_t volume) override {
    sounds.push_back({'p', sound_index, pan, volume});
  }
  void StopSound(std::int32_t sound_index) override {
    sounds.push_back({'s', sound_index, 0, 0});
  }
  void FadeSound(std::int32_t sound_index, std::int32_t volume,
                 std::int32_t fade_ticks) override {
    sounds.push_back({'f', sound_index, volume, fade_ticks});
  }
  void MoveImage(const fx::RoomImageRect& source, std::int32_t x,
                 std::int32_t y) override {
    moves.push_back({source, x, y});
  }
  std::optional<fx::RoomEffectStorageId> ReserveObjectStorage(
      std::size_t bytes) override {
    reserved.push_back(bytes);
    if (refuse_storage) {
      return std::nullopt;
    }
    return StorageAt(next_storage++);
  }
  void ReleaseObjectStorage(fx::RoomEffectStorageId storage) override {
    released.push_back(storage);
  }
  std::uint16_t FloorHeightCode(int world_x, int world_z) override {
    floor_queries.emplace_back(world_x, world_z);
    return floor_code;
  }
  bool FastForwarding() override { return fast_forward; }
};

// Two geometry groups, the first placed, turned and holding one quad; a frame
// effect on the quad
// and a swing on group 1 that starts inactive; one script that starts with
// two objects and one that waits to be started.
struct StandardRoom {
  FakeHost host;
  fx::RoomEffectState state;

  StandardRoom() {
    std::vector<content::RoomGeometryGroup> groups(2);
    groups.at(0).origin = {5, -6, 7};
    groups.at(0).angles = {0x100, 0x200, 0x300};
    groups.at(0).quads.resize(1);
    host.geometry = GeometryGroups{std::move(groups)};
    content::RoomTextureFrames frames;
    frames.polygon = {
        .group = 0, .kind = content::RoomPolygonKind::kQuad, .index = 0};
    frames.frame_size = {.u = 0, .v = 8};
    frames.frames = 2;
    frames.columns = 1;
    frames.corners.resize(fx::kRoomEffectUvCorners);
    host.textures = {{.starts_active = true, .effect = frames},
                     {.starts_active = false,
                      .effect = content::RoomSwing{
                          .group = 1, .axis = content::RoomSwingAxis::kZ}}};
    host.scripts = {{.starts_active = true,
                     .objects = {std::uint32_t{0}, std::nullopt},
                     .commands = {content::RoomScriptSkip{}}},
                    {.starts_active = false,
                     .objects = {std::uint32_t{1}},
                     .commands = {}}};
  }

  void Initialize() { fx::InitializeRoomEffects(state, host); }

  [[nodiscard]] fx::SwingEffect& Swing() {
    return std::get<fx::SwingEffect>(state.instances.at(1).texture);
  }

  // Group 0's quad, the frame effect's target.
  [[nodiscard]] const content::RoomPolygon& Quad() const {
    return host.geometry.records.at(0).quads.at(0);
  }
};
}  // namespace

TEST_CASE("Room geometry groups are found inside the group count",
          "[field][field-room-effects]") {
  ChannelWarnings warnings{kChannel};
  GeometryGroups geometry = Groups(2);
  CHECK(fx::FindRoomGeometryGroup(geometry.View(), 0) ==
        &geometry.states.at(0));
  CHECK(fx::FindRoomGeometryGroup(geometry.View(), 1) ==
        &geometry.states.at(1));
  CHECK(fx::FindRoomGeometryGroup(geometry.View(), 2) == nullptr);
  CHECK(fx::FindRoomGeometryGroup(geometry.View(), -1) == nullptr);
  CHECK(fx::FindRoomGeometryGroup({}, 0) == nullptr);
  CHECK(warnings.messages.empty());
}

TEST_CASE("Showing hiding and disabling a geometry group edit only its flags",
          "[field][field-room-effects]") {
  using States = std::vector<VS::Render::RoomGroupState>;
  GeometryGroups geometry = Groups(2);
  const VS::Render::RoomGroupState hidden{
      .facing_mask = 0x01,
      .flags = {.hidden = true, .full_precision = true},
      .depth_bias = 0xFF};
  geometry.states.at(1) = hidden;
  VS::Render::RoomGroupState expected = hidden;
  expected.flags.hidden = false;
  CHECK(fx::ShowRoomGeometryGroup(geometry.View(), 1));
  CHECK(geometry.states == States{{}, expected});
  CHECK(fx::HideRoomGeometryGroup(geometry.View(), 1));
  CHECK(geometry.states == States{{}, hidden});
  expected = hidden;
  expected.flags.disabled = true;
  CHECK(fx::DisableRoomGeometryGroup(geometry.View(), 1));
  CHECK(geometry.states == States{{}, expected});
  CHECK_FALSE(fx::HideRoomGeometryGroup(geometry.View(), 2));
  CHECK_FALSE(fx::ShowRoomGeometryGroup(geometry.View(), -1));
}

TEST_CASE("Geometry group flags swap and depth biases wrap in their halfword",
          "[field][field-room-effects]") {
  GeometryGroups geometry = Groups(2);
  VS::Render::RoomGroupState& first = geometry.states.at(0);
  first = {.facing_mask = 0x11, .flags = {}, .position = {1, 2, 3}};
  geometry.states.at(1) = {
      .facing_mask = 0x22, .flags = {.camera_facing = true}, .depth_bias = 2};
  // The swap exchanges facing masks, flags and depth biases, not placements.
  CHECK(fx::SwapRoomGeometryGroupFlags(geometry.View(), 0, 1));
  CHECK(geometry.states == std::vector<VS::Render::RoomGroupState>{
                               {.facing_mask = 0x22,
                                .flags = {.camera_facing = true},
                                .depth_bias = 2,
                                .position = {1, 2, 3}},
                               {.facing_mask = 0x11, .flags = {}}});
  CHECK_FALSE(fx::SwapRoomGeometryGroupFlags(geometry.View(), 0, 2));
  CHECK(fx::AddRoomGeometryDepthBias(geometry.View(), 0, -3));
  CHECK(first.depth_bias == -1);
  first.depth_bias = INT16_MAX;
  CHECK(fx::AddRoomGeometryDepthBias(geometry.View(), 0, 1));
  CHECK(first.depth_bias == INT16_MIN);
  CHECK_FALSE(fx::AddRoomGeometryDepthBias(geometry.View(), 5, 1));
}

namespace {
// One group holding a triangle then a quad, every colour channel distinct.
GeometryGroups ColorBlock() {
  GeometryGroups geometry = Groups(1);
  content::RoomGeometryGroup& group = geometry.records.at(0);
  group.triangles.resize(1);
  group.quads.resize(1);
  std::uint8_t next = 1;
  for (content::RoomPolygon* polygon :
       {&group.triangles.at(0), &group.quads.at(0)}) {
    for (content::RoomColor& color : polygon->colors) {
      color = {.r = next,
               .g = static_cast<std::uint8_t>(next + 1),
               .b = static_cast<std::uint8_t>(next + 2)};
      next = static_cast<std::uint8_t>(next + 3);
    }
  }
  return geometry;
}

void SwapRedGreen(content::RoomPolygon& polygon, std::size_t corners) {
  for (std::size_t corner = 0; corner < corners; ++corner) {
    std::swap(polygon.colors.at(corner).r, polygon.colors.at(corner).g);
  }
}
}  // namespace

TEST_CASE("Red-green swaps exchange each corner's red and green",
          "[field][field-room-effects]") {
  ChannelWarnings warnings{kChannel};
  GeometryGroups block = ColorBlock();
  std::vector<content::RoomGeometryGroup> expected = block.records;
  SwapRedGreen(expected.at(0).triangles.at(0),
               content::kRoomTriangleCornerCount);
  SwapRedGreen(expected.at(0).quads.at(0), content::kRoomQuadCornerCount);
  fx::SwapRoomGeometryRedGreen(block.View(), 0);
  CHECK(block.records == expected);
  fx::SwapRoomGeometryRedGreen(block.View(), 1);
  CHECK(block.records == expected);
  CHECK(warnings.messages.empty());
}

TEST_CASE("Red-green swaps refuse groups without a record",
          "[field][field-room-effects]") {
  ChannelWarnings warnings{kChannel};
  GeometryGroups block = ColorBlock();
  block.states.resize(2);
  const std::vector<content::RoomGeometryGroup> expected = block.records;
  fx::SwapRoomGeometryRedGreen(block.View(), 1);
  CHECK(block.records == expected);
  CHECK(warnings.messages ==
        std::vector<std::string>{
            "Red-green swap of group 1 refused: the room has 1 group records"});
}
namespace {
using Corners = std::array<std::uint8_t, fx::kRoomEffectUvCorners>;
using PolygonRef = content::RoomPolygonRef;
using Kind = content::RoomPolygonKind;

constexpr PolygonRef kQuad{.group = 0, .kind = Kind::kQuad, .index = 0};
constexpr PolygonRef kTriangle{.group = 0, .kind = Kind::kTriangle, .index = 0};

// One group holding a triangle and a quad, the texture effects' targets.
GeometryGroups PolygonGroups() {
  GeometryGroups geometry = Groups(1);
  geometry.records.at(0).triangles.resize(1);
  geometry.records.at(0).quads.resize(1);
  return geometry;
}

const content::RoomPolygon& QuadOf(const GeometryGroups& geometry) {
  return geometry.records.at(0).quads.at(0);
}

const content::RoomPolygon& TriangleOf(const GeometryGroups& geometry) {
  return geometry.records.at(0).triangles.at(0);
}

Corners PolygonU(const content::RoomPolygon& polygon) {
  Corners corners{};
  for (std::size_t corner = 0; corner < corners.size(); ++corner) {
    corners.at(corner) = polygon.uvs.at(corner).u;
  }
  return corners;
}

Corners PolygonV(const content::RoomPolygon& polygon) {
  Corners corners{};
  for (std::size_t corner = 0; corner < corners.size(); ++corner) {
    corners.at(corner) = polygon.uvs.at(corner).v;
  }
  return corners;
}

// A two-column sheet of three 8x4 frames at (16, 32) on group 0's quad.
fx::TextureFrameEffect MakeFrameEffect() {
  fx::TextureFrameEffect effect;
  effect.polygon = kQuad;
  effect.delay = 1;
  effect.base_u = 16;
  effect.base_v = 32;
  effect.frame_count = 3;
  effect.columns = 2;
  effect.frame_width = 8;
  effect.frame_height = 4;
  effect.u = {0, 7, 0, 7};
  effect.v = {0, 0, 3, 3};
  return effect;
}

// An 8x4 window scrolling right inside a 20x8 rectangle at (10, 0).
fx::TextureScrollEffect MakeScrollEffect() {
  fx::TextureScrollEffect effect;
  effect.polygon = kQuad;
  effect.base_u = 10;
  effect.width = 20;
  effect.height = 8;
  effect.current_u = 20;
  effect.window_width = 8;
  effect.window_height = 4;
  effect.step_u = 3;
  effect.u = {0, 8, 0, 8};
  effect.v = {0, 0, 4, 4};
  return effect;
}

fx::TextureImageEffect MakeImageEffect(std::int32_t scroll_step) {
  fx::TextureImageEffect effect;
  effect.frame_count = 2;
  effect.columns = 2;
  effect.scroll_step = scroll_step;
  effect.rect = {448, 0, 16, 32};
  return effect;
}

fx::SwingEffect MakeSwing(std::uint8_t axis) {
  fx::SwingEffect effect;
  effect.group = 0;
  effect.needs_reset = 1;
  effect.axis = axis;
  effect.damping_shift = 3;
  effect.rest_angle = 300;
  effect.initial_velocity = 100;
  return effect;
}
}  // namespace

TEST_CASE("Texture frames wait out their delay before the next sheet cell",
          "[field][field-room-effects]") {
  GeometryGroups geometry = PolygonGroups();
  fx::TextureFrameEffect effect = MakeFrameEffect();
  CHECK(fx::AdvanceRoomTextureFrames(effect, geometry.View()));
  CHECK(PolygonU(QuadOf(geometry)) == Corners{});
  CHECK(fx::AdvanceRoomTextureFrames(effect, geometry.View()));
  CHECK(effect.frame == 1);
  CHECK(PolygonU(QuadOf(geometry)) == Corners{24, 31, 24, 31});
  CHECK(PolygonV(QuadOf(geometry)) == Corners{32, 32, 35, 35});
}

TEST_CASE("Texture frames step down the sheet rows and wrap to the first",
          "[field][field-room-effects]") {
  GeometryGroups geometry = PolygonGroups();
  fx::TextureFrameEffect effect = MakeFrameEffect();
  effect.delay = 0;
  effect.frame = 1;
  CHECK(fx::AdvanceRoomTextureFrames(effect, geometry.View()));
  CHECK(PolygonU(QuadOf(geometry)) == Corners{16, 23, 16, 23});
  CHECK(PolygonV(QuadOf(geometry)) == Corners{36, 36, 39, 39});
  CHECK(fx::AdvanceRoomTextureFrames(effect, geometry.View()));
  CHECK(effect.frame == 0);
  CHECK(PolygonV(QuadOf(geometry)) == Corners{32, 32, 35, 35});
}

TEST_CASE("Texture frames on a triangle leave its fourth corner alone",
          "[field][field-room-effects]") {
  GeometryGroups geometry = PolygonGroups();
  geometry.records.at(0).triangles.at(0).uvs.back() = {.u = 0xAA, .v = 0xBB};
  fx::TextureFrameEffect effect = MakeFrameEffect();
  effect.polygon = kTriangle;
  effect.delay = 0;
  CHECK(fx::AdvanceRoomTextureFrames(effect, geometry.View()));
  CHECK(PolygonU(TriangleOf(geometry)) == Corners{24, 31, 24, 0xAA});
  CHECK(PolygonV(TriangleOf(geometry)) == Corners{32, 32, 35, 0xBB});
  CHECK(PolygonU(QuadOf(geometry)) == Corners{});
}

TEST_CASE("Texture frames with no columns use the divide-by-zero result",
          "[field][field-room-effects]") {
  ChannelWarnings warnings{kChannel};
  GeometryGroups geometry = PolygonGroups();
  fx::TextureFrameEffect effect = MakeFrameEffect();
  effect.delay = 0;
  effect.columns = 0;
  CHECK(fx::AdvanceRoomTextureFrames(effect, geometry.View()));
  CHECK(PolygonU(QuadOf(geometry)) == Corners{24, 31, 24, 31});
  CHECK(PolygonV(QuadOf(geometry)) == Corners{28, 28, 31, 31});
  CHECK(warnings.messages ==
        std::vector<std::string>{
            "Texture frame effect has no columns; frame 1 uses the hardware's "
            "divide-by-zero result"});
}

TEST_CASE("Texture frame and scroll effects stop on polygons the room lacks",
          "[field][field-room-effects]") {
  ChannelWarnings warnings{kChannel};
  GeometryGroups geometry = PolygonGroups();
  const std::vector<content::RoomGeometryGroup> before = geometry.records;
  fx::TextureFrameEffect frames = MakeFrameEffect();
  for (const content::RoomPolygonRef& polygon :
       {content::RoomPolygonRef{.group = 1,
                                .kind = content::RoomPolygonKind::kQuad},
        content::RoomPolygonRef{.kind = content::RoomPolygonKind::kQuad,
                                .index = 1},
        content::RoomPolygonRef{.kind = content::RoomPolygonKind::kTriangle,
                                .index = 2}}) {
    frames.polygon = polygon;
    CHECK_FALSE(fx::AdvanceRoomTextureFrames(frames, geometry.View()));
  }
  fx::TextureScrollEffect scroll = MakeScrollEffect();
  scroll.polygon.group = 4;
  CHECK_FALSE(fx::ScrollRoomTextureCoordinates(scroll, geometry.View()));
  CHECK(frames.tick == 0);
  CHECK(geometry.records == before);
  CHECK(warnings.messages ==
        std::vector<std::string>{
            "Texture frame effect stopped: geometry group 1 is past the 1 "
            "groups",
            "Texture frame effect stopped: geometry group 0 has no quad 1 (it "
            "has 1)",
            "Texture frame effect stopped: geometry group 0 has no triangle 2 "
            "(it has 1)",
            "Texture scroll effect stopped: geometry group 4 is past the 1 "
            "groups"});
}

TEST_CASE("Texture scrolls wrap their window inside the base rectangle",
          "[field][field-room-effects]") {
  GeometryGroups geometry = PolygonGroups();
  fx::TextureScrollEffect effect = MakeScrollEffect();
  CHECK(fx::ScrollRoomTextureCoordinates(effect, geometry.View()));
  CHECK(PolygonU(QuadOf(geometry)) == Corners{10, 18, 10, 18});
  CHECK(fx::ScrollRoomTextureCoordinates(effect, geometry.View()));
  CHECK(effect.current_u == 13);
  effect.step_u = -5;
  effect.step_v = -1;
  CHECK(fx::ScrollRoomTextureCoordinates(effect, geometry.View()));
  CHECK(effect.current_u == 22);
  CHECK(PolygonV(QuadOf(geometry)) == Corners{4, 4, 8, 8});
}

TEST_CASE("Texture images copy the next sheet cell and its half-size copy",
          "[field][field-room-effects]") {
  FakeHost host;
  fx::TextureImageEffect effect = MakeImageEffect(0);
  CHECK(fx::AnimateRoomTextureImages(effect, host));
  CHECK(host.moves == std::vector<ImageMove>{{{144, 256, 16, 32}, 128, 256},
                                             {{72, 256, 8, 16}, 64, 256}});
  CHECK(fx::AnimateRoomTextureImages(effect, host));
  CHECK(fx::AnimateRoomTextureImages(effect, host));
  CHECK(effect.frame == 1);
  REQUIRE(host.moves.size() == 6);
  CHECK(host.moves.at(2) == ImageMove{{128, 288, 16, 32}, 128, 256});
  CHECK(host.moves.at(3) == ImageMove{{64, 272, 8, 16}, 64, 256});
}

TEST_CASE("Texture image bands scroll and wrap their top rows to the foot",
          "[field][field-room-effects]") {
  FakeHost host;
  fx::TextureImageEffect effect = MakeImageEffect(4);
  CHECK(fx::AnimateRoomTextureImages(effect, host));
  CHECK(effect.frame == 4);
  CHECK(host.moves == std::vector<ImageMove>{{{136, 260, 8, 28}, 128, 256},
                                             {{68, 258, 4, 14}, 64, 256},
                                             {{136, 256, 8, 4}, 128, 284},
                                             {{68, 256, 4, 2}, 64, 270}});
  host.moves.clear();
  effect.frame = 28;
  CHECK(fx::AnimateRoomTextureImages(effect, host));
  CHECK(effect.frame == 0);
  CHECK(host.moves == std::vector<ImageMove>{{{136, 256, 8, 32}, 128, 256},
                                             {{68, 256, 4, 16}, 64, 256}});
}

TEST_CASE("Swing effects settle at their rest angle and then reverse",
          "[field][field-room-effects]") {
  GeometryGroups geometry = Groups(1);
  const VS::Render::RoomGroupState& group = geometry.states.at(0);
  fx::SwingEffect effect = MakeSwing(1);
  CHECK(fx::UpdateRoomRotationEffect(effect, geometry.View()));
  CHECK(group.angles == content::RoomVector{0, 100, 0});
  CHECK(fx::UpdateRoomRotationEffect(effect, geometry.View()));
  CHECK_FALSE(fx::UpdateRoomRotationEffect(effect, geometry.View()));
  CHECK(group.angles == content::RoomVector{0, 300, 0});
  CHECK(group.flags == content::RoomGroupFlags{.subdivision = 3});
  fx::SwingEffect reversed = MakeSwing(1);
  reversed.needs_reset = 0;
  reversed.angle = 300;
  reversed.angular_velocity = -100;
  reversed.start_angle = 300;
  reversed.rest_angle = 0;
  reversed.initial_velocity = -100;
  CHECK(effect == reversed);
}

TEST_CASE("Swing effects turn their group about their axis",
          "[field][field-room-effects]") {
  ChannelWarnings warnings{kChannel};
  GeometryGroups geometry = Groups(1);
  fx::SwingEffect about_x = MakeSwing(2);
  CHECK(fx::UpdateRoomRotationEffect(about_x, geometry.View()));
  fx::SwingEffect about_z = MakeSwing(0);
  CHECK(fx::UpdateRoomRotationEffect(about_z, geometry.View()));
  CHECK(geometry.states.at(0).angles == content::RoomVector{100, 0, 100});
  CHECK(geometry.states.at(0).flags == content::RoomGroupFlags{});
  fx::SwingEffect outside = MakeSwing(1);
  outside.group = 1;
  CHECK_FALSE(fx::UpdateRoomRotationEffect(outside, geometry.View()));
  CHECK(warnings.messages ==
        std::vector<std::string>{
            "Swing effect refused: the room has no geometry group 1"});
}
namespace {
using Storage = fx::RoomEffectStorageId;
using Messages = std::vector<std::string>;
}  // namespace

TEST_CASE("Room set-up fills the texture effect slots from their records",
          "[field][field-room-effects]") {
  StandardRoom room;
  room.Initialize();
  const auto& slots = room.state.instances;
  fx::TextureFrameEffect frames;
  frames.polygon = kQuad;
  frames.frame_count = 2;
  frames.columns = 1;
  frames.frame_height = 8;
  fx::SwingEffect swing;
  swing.group = 1;
  swing.needs_reset = 1;
  swing.axis = 3;
  CHECK(room.state.texture_effect_count == 2);
  CHECK(slots.at(0).active == 1);
  CHECK(slots.at(0).texture == fx::RoomTextureEffectState{frames});
  CHECK(slots.at(1).active == 0);
  CHECK(slots.at(1).texture == fx::RoomTextureEffectState{swing});
  CHECK(slots.at(1).update_enabled == 1);
}

TEST_CASE("Room set-up builds the objects of the scripts that start active",
          "[field][field-room-effects]") {
  StandardRoom room;
  room.Initialize();
  fx::RoomEffectObject first;
  first.group = 0;
  first.cursor = 0;
  first.position = {80, -96, 112};
  first.rotation = {0x100, 0x200, 0x300};
  fx::RoomEffectObject inert;
  inert.cursor = 0;
  const auto& slots = room.state.instances;
  CHECK(room.state.script_count == 2);
  CHECK(slots.at(64).objects ==
        std::vector<fx::RoomEffectObject>{first, inert});
  CHECK(slots.at(64).storage == StorageAt(1));
  CHECK(slots.at(65).active == 0);
  CHECK(slots.at(65).script == 1);
  CHECK(slots.at(65).objects.empty());
  CHECK(room.host.reserved == std::vector<std::size_t>{104});
  CHECK(room.state.sound_id == -1);
}

TEST_CASE("Texture effects whose target the geometry lacks stop at once",
          "[field][field-room-effects]") {
  ChannelWarnings warnings{kChannel};
  StandardRoom room;
  std::get<content::RoomTextureFrames>(room.host.textures.at(0).effect)
      .polygon.group = 1;
  std::get<content::RoomSwing>(room.host.textures.at(1).effect).group = 2;
  room.host.textures.at(1).starts_active = true;
  room.host.scripts.clear();
  const std::vector<content::RoomGeometryGroup> records =
      room.host.geometry.records;
  room.Initialize();
  CHECK(room.state.texture_effect_count == 2);
  for (const std::size_t slot : {0U, 1U}) {
    CHECK(room.state.instances.at(slot).active == 1);
    CHECK(std::holds_alternative<std::monostate>(
        room.state.instances.at(slot).texture));
  }
  fx::UpdateRoomEffects(room.state, room.host);
  CHECK(room.state.instances.at(0).active == 0);
  CHECK(room.state.instances.at(1).active == 0);
  CHECK(room.host.geometry.records == records);
  room.host.geometry = GeometryGroups{};
  room.Initialize();
  CHECK(warnings.messages ==
        Messages{"Texture effect 0 refused: geometry group 1 has no quad 0 "
                 "(it has 0)",
                 "Texture effect 1 refused: its group 2 is past the 2 groups",
                 "Texture effect 0 refused: geometry group 1 is past the 0 "
                 "groups",
                 "Texture effect 1 refused: its group 2 is past the 0 groups"});
}

TEST_CASE("Room set-up holds texture effects and scripts to their slots",
          "[field][field-room-effects]") {
  ChannelWarnings warnings{kChannel};
  StandardRoom room;
  const content::RoomTextureEffect frames = room.host.textures.at(0);
  const content::RoomEffectScript waiting = room.host.scripts.at(1);
  room.host.textures.resize(65, frames);
  room.host.scripts.resize(37, waiting);
  room.Initialize();
  CHECK(room.state.texture_effect_count == 64);
  CHECK(room.state.script_count == 36);
  CHECK(room.state.instances.at(99).script == 35);
  CHECK(warnings.messages == Messages{"Texture effects past slot 64 refused",
                                      "Effect scripts past slot 100 refused"});
}

TEST_CASE("Building the objects of a script the room lacks is refused",
          "[field][field-room-effects]") {
  ChannelWarnings warnings{kChannel};
  StandardRoom room;
  room.Initialize();
  fx::RoomEffectInstance& instance = room.state.instances.at(65);
  instance.script = 2;
  fx::CreateRoomEffectObjects(instance, room.host);
  CHECK(instance.objects.empty());
  CHECK(instance.storage == Storage::kNone);
  CHECK(room.host.reserved == std::vector<std::size_t>{104});
  CHECK(warnings.messages ==
        Messages{"Effect script 2 refused: the room has 2 effect scripts"});
}

TEST_CASE("A script whose objects the heap refuses ends on its first update",
          "[field][field-room-effects]") {
  ChannelWarnings warnings{kChannel};
  StandardRoom room;
  room.host.refuse_storage = true;
  room.Initialize();
  CHECK(room.state.script_count == 2);
  CHECK(room.state.instances.at(64).active == 1);
  CHECK(room.state.instances.at(64).objects.empty());
  fx::UpdateRoomEffects(room.state, room.host);
  CHECK(room.state.instances.at(64).active == 0);
  CHECK(room.host.released.empty());
  CHECK(warnings.messages ==
        Messages{"Effect script 0: the heap refused 2 objects"});
}

TEST_CASE("Rebuilding script objects that were never released is reported",
          "[field][field-room-effects]") {
  ChannelWarnings warnings{kChannel};
  StandardRoom room;
  room.Initialize();
  fx::CreateRoomEffectObjects(room.state.instances.at(64), room.host);
  room.Initialize();
  CHECK(room.host.released == std::vector<Storage>{StorageAt(1)});
  CHECK(room.host.reserved == std::vector<std::size_t>{104, 104, 104});
  CHECK(room.state.instances.at(64).storage == StorageAt(3));
  CHECK(warnings.messages ==
        Messages{"Effect script 0 rebuilt its objects without releasing "
                 "them; releasing them now",
                 "Effect script 0 replaces objects that were never "
                 "released; leaving them to the heap"});
}

TEST_CASE("Starting a room effect activates a texture slot or builds a script",
          "[field][field-room-effects]") {
  ChannelWarnings warnings{kChannel};
  StandardRoom room;
  room.Initialize();
  auto& slots = room.state.instances;
  CHECK(fx::StartRoomEffect(room.state, room.host, 1));
  CHECK(slots.at(1).active == 1);
  for (const int index : {2, 63, 66, -1}) {
    CHECK_FALSE(fx::StartRoomEffect(room.state, room.host, index));
  }
  const std::uint32_t generation = slots.at(65).generation;
  CHECK(fx::StartRoomEffect(room.state, room.host, 65));
  CHECK(slots.at(65).generation == generation + 2);
  CHECK(room.host.reserved == std::vector<std::size_t>{104, 52});
  CHECK(warnings.messages ==
        Messages{"Room effect -1 refused: it is negative"});
}

TEST_CASE("Restarting a running script releases its objects first",
          "[field][field-room-effects]") {
  StandardRoom room;
  room.Initialize();
  CHECK(fx::StartRoomEffect(room.state, room.host, 64));
  CHECK(room.host.released == std::vector<Storage>{StorageAt(1)});
  CHECK(room.state.instances.at(64).storage == StorageAt(2));
  CHECK(room.state.instances.at(64).objects.size() == 2);
}

TEST_CASE("Toggling room effect updates flips only slots that exist",
          "[field][field-room-effects]") {
  ChannelWarnings warnings{kChannel};
  StandardRoom room;
  room.Initialize();
  CHECK(fx::ToggleRoomEffectUpdates(room.state, 0));
  CHECK(room.state.instances.at(0).update_enabled == 0);
  CHECK(fx::ToggleRoomEffectUpdates(room.state, 65));
  CHECK(room.state.instances.at(65).update_enabled == 0);
  for (const int index : {2, 66, -2}) {
    CHECK_FALSE(fx::ToggleRoomEffectUpdates(room.state, index));
  }
  CHECK(warnings.messages ==
        Messages{"Toggling room effect -2 refused: it is negative"});
}

TEST_CASE("Room effect activity is read only inside the hundred slots",
          "[field][field-room-effects]") {
  ChannelWarnings warnings{kChannel};
  StandardRoom room;
  room.Initialize();
  CHECK(fx::IsRoomEffectActive(room.state, 0) == 1);
  CHECK(fx::IsRoomEffectActive(room.state, 1) == 0);
  CHECK(fx::IsRoomEffectActive(room.state, 64) == 1);
  CHECK(fx::IsRoomEffectActive(room.state, 100) == 0);
  CHECK(fx::IsRoomEffectActive(room.state, -1) == 0);
  CHECK(warnings.messages ==
        Messages{"Room effect 100 refused: there are 100 slots",
                 "Room effect -1 refused: there are 100 slots"});
}

TEST_CASE("Releasing room effects frees script objects and stops the sound",
          "[field][field-room-effects]") {
  StandardRoom room;
  room.Initialize();
  room.state.sound_id = 7;
  CHECK(fx::ReleaseRoomEffects(room.state, room.host));
  CHECK(room.host.released == std::vector<Storage>{StorageAt(1)});
  CHECK(room.host.sounds == std::vector<SoundCall>{{'s', 7, 0, 0}});
  CHECK(room.state.sound_id == -1);
  CHECK(room.state.script_count == 0);
  CHECK(room.state.instances.at(64).active == 0);
  CHECK(room.state.instances.at(64).objects.empty());
  CHECK_FALSE(fx::ReleaseRoomEffects(room.state, room.host));
}

TEST_CASE("Releasing room effects without a sound bank keeps the sound id",
          "[field][field-room-effects]") {
  StandardRoom room;
  room.Initialize();
  room.host.sound_bank = false;
  room.state.sound_id = 7;
  CHECK(fx::ReleaseRoomEffects(room.state, room.host));
  CHECK(room.host.sounds.empty());
  CHECK(room.state.sound_id == 7);
}

TEST_CASE("Room effect updates run active texture effects and scripts",
          "[field][field-room-effects]") {
  StandardRoom room;
  room.Initialize();
  fx::UpdateRoomEffects(room.state, room.host);
  CHECK(room.Quad().uvs.at(0).v == 8);
  CHECK(std::get<fx::TextureFrameEffect>(room.state.instances.at(0).texture)
            .frame == 1);
  CHECK(room.state.instances.at(64).active == 1);
  CHECK(room.Swing().needs_reset == 1);
  fx::UpdateRoomEffects(room.state, room.host);
  CHECK(room.state.instances.at(64).active == 0);
  CHECK(room.state.instances.at(64).objects.empty());
  CHECK(room.host.released == std::vector<Storage>{StorageAt(1)});
}

TEST_CASE("Room effect updates skip disabled slots and stop broken effects",
          "[field][field-room-effects]") {
  ChannelWarnings warnings{kChannel};
  StandardRoom room;
  room.Initialize();
  CHECK(fx::ToggleRoomEffectUpdates(room.state, 0));
  CHECK(fx::ToggleRoomEffectUpdates(room.state, 64));
  room.state.instances.at(1).active = 1;
  room.Swing().group = 5;
  fx::UpdateRoomEffects(room.state, room.host);
  CHECK(std::get<fx::TextureFrameEffect>(room.state.instances.at(0).texture)
            .frame == 0);
  CHECK(room.state.instances.at(64).objects.at(0).cursor ==
        std::optional<std::size_t>{0});
  CHECK(room.state.instances.at(1).active == 0);
  CHECK(warnings.messages ==
        Messages{"Swing effect refused: the room has no geometry group 5"});
}

TEST_CASE("Texture effect slots without an effect stop on their first update",
          "[field][field-room-effects]") {
  ChannelWarnings warnings{kChannel};
  FakeHost host;
  fx::RoomEffectState state;
  state.texture_effect_count = 70;
  state.instances.at(0).active = 1;
  state.instances.at(0).update_enabled = 1;
  fx::UpdateRoomEffects(state, host);
  CHECK(state.instances.at(0).active == 0);
  CHECK(warnings.messages ==
        Messages{"Texture effect count 70 held to the 64 slots"});
}

namespace {
// One geometry group moved by the script in slot 64.
struct ScriptRoom {
  FakeHost host;
  fx::RoomEffectState state;

  explicit ScriptRoom(content::RoomEffectScript script) {
    host.geometry = Groups(1);
    host.scripts.push_back(std::move(script));
    fx::InitializeRoomEffects(state, host);
  }

  fx::RoomEffectObject& Object(std::size_t index) {
    return state.instances.at(64).objects.at(index);
  }

  bool Run() { return fx::ExecuteRoomEffectCommands(state, host, 64); }
};

// An object on group 0 of a one-group geometry.
fx::RoomEffectObject GroupObject() {
  fx::RoomEffectObject object;
  object.group = 0;
  object.cursor = 0;
  return object;
}

// A group placed by SetTransform, given a velocity, then advanced twice.
ScriptRoom TransformThenVelocityRoom() {
  return ScriptRoom{GroupScript(
      {content::RoomScriptSetTransform{.position = {176, -48, 80},
                                       .rotation = {0x11, 0x22, 0x33}},
       content::RoomScriptVelocity{.velocity = {12, -12, 24}},
       content::RoomScriptAdvanceMotion{
           .duration = 2, .motion = content::RoomScriptMotion::kDamped}})};
}
}  // namespace

TEST_CASE("Effect scripts place a group by its transform",
          "[field][field-room-effects]") {
  ScriptRoom room = TransformThenVelocityRoom();
  CHECK(room.Run());
  CHECK(room.Object(0).cursor == std::optional<std::size_t>{2});
  CHECK(room.Object(0).elapsed == 1);
  CHECK(room.Object(0).velocity == fx::RoomEffectVector{12, -12, 24});
  CHECK(room.host.geometry.states.at(0).position ==
        content::RoomVector{11, -3, 6});
  CHECK(room.host.geometry.states.at(0).angles ==
        content::RoomVector{0x11, 0x22, 0x33});
}

TEST_CASE("Effect scripts carry a placed group on its velocity",
          "[field][field-room-effects]") {
  ScriptRoom room = TransformThenVelocityRoom();
  CHECK(room.Run());
  CHECK(room.Run());
  CHECK_FALSE(room.Object(0).cursor);
  CHECK(room.host.geometry.states.at(0).position ==
        content::RoomVector{12, -4, 8});
  CHECK_FALSE(room.Run());
}

TEST_CASE("Damped motion keeps rotations in a turn and slows by sixteenths",
          "[field][field-room-effects]") {
  GeometryGroups geometry = Groups(1);
  fx::RoomEffectObject object = GroupObject();
  object.velocity = {32, -32, 16};
  object.velocity_damping = 4;
  object.rotation = {0xFF8, 0, 0};
  object.angular_velocity = {0x10, 0, 0};
  object.angular_damping = 8;
  CHECK_FALSE(fx::StepRoomEffectDampedMotion(object, geometry.View()));
  CHECK(object.position == fx::RoomEffectPosition{32, -32, 16});
  CHECK(object.rotation == fx::RoomEffectVector{8, 0, 0});
  CHECK(object.velocity == fx::RoomEffectVector{24, -24, 12});
  CHECK(object.angular_velocity == fx::RoomEffectVector{8, 0, 0});
  CHECK(geometry.states.at(0).position == content::RoomVector{2, -2, 1});
  CHECK(geometry.states.at(0).angles == content::RoomVector{8, 0, 0});
}

TEST_CASE("Gravity accelerates a group down to the floor and bounces it",
          "[field][field-room-effects]") {
  FakeHost host;
  host.geometry = Groups(1);
  host.floor_code = 4;
  fx::RoomEffectObject object = GroupObject();
  object.position.x = 40;
  object.velocity = {0, 32, 0};
  object.velocity_damping = 2;
  CHECK(fx::StepRoomEffectGravity(object, host));
  CHECK(object.position.y == 32);
  CHECK(object.velocity.y == 48);
  CHECK(host.geometry.states.at(0).position == content::RoomVector{2, 2, 0});
  CHECK(fx::StepRoomEffectGravity(object, host));
  CHECK(object.position.y == 64);
  CHECK(object.velocity.y == 4);
  CHECK(object.bounces == 1);
  CHECK(host.floor_queries == std::vector<std::pair<int, int>>{{2, 0}, {2, 0}});
}

TEST_CASE("Gravity stops an undamped group and reads the floor's signed height",
          "[field][field-room-effects]") {
  FakeHost host;
  host.geometry = Groups(1);
  fx::RoomEffectObject undamped = GroupObject();
  undamped.velocity = {0, 32, 0};
  CHECK_FALSE(fx::StepRoomEffectGravity(undamped, host));
  CHECK(undamped.bounces == 0);
  fx::RoomEffectObject high = GroupObject();
  high.position.y = 48;
  high.velocity_damping = 2;
  host.floor_code = 0x8004;
  CHECK(fx::StepRoomEffectGravity(high, host));
  CHECK(high.bounces == 0);
  host.floor_code = 0x7FFE;
  CHECK(fx::StepRoomEffectGravity(high, host));
  CHECK(high.bounces == 1);
  CHECK(high.position.y == -32);
}

TEST_CASE("Radial velocities push away from the centre within their speed",
          "[field][field-room-effects]") {
  fx::RoomEffectObject object;
  object.position = {160, 0, -160};
  CHECK(fx::SetRoomEffectRadialVelocity(
            object,
            content::RoomScriptRadialVelocity{
                .centre = {0, 0, 0}, .speed = 30, .damping = 3}) ==
        RoomEffectCommandResult::kAdvance);
  CHECK(object.velocity == fx::RoomEffectVector{5, 7, -5});
  CHECK(object.velocity_damping == 4);
  CHECK(object.angular_velocity == fx::RoomEffectVector{-11, -25, 0});
  CHECK(object.angular_damping == 0);
  CHECK(fx::SetRoomEffectRadialVelocity(
            object, content::RoomScriptRadialVelocity{.centre = {0, 0, 0},
                                                      .speed = 5}) ==
        RoomEffectCommandResult::kAdvance);
  CHECK(object.velocity == fx::RoomEffectVector{0, 1, 0});
}

TEST_CASE("Velocity commands set both vectors and their damping",
          "[field][field-room-effects]") {
  fx::RoomEffectObject object;
  CHECK(fx::SetRoomEffectVelocity(
            object, content::RoomScriptVelocity{.velocity = {-1, 2, -3},
                                                .damping = 4,
                                                .spin = {5, -6, 7},
                                                .spin_damping = 8}) ==
        RoomEffectCommandResult::kAdvance);
  CHECK(object.velocity == fx::RoomEffectVector{-1, 2, -3});
  CHECK(object.velocity_damping == 4);
  CHECK(object.angular_velocity == fx::RoomEffectVector{5, -6, 7});
  CHECK(object.angular_damping == 8);
}

TEST_CASE("Motion commands wait out their duration or until the group stops",
          "[field][field-room-effects]") {
  FakeHost host;
  host.geometry = Groups(1);
  fx::RoomEffectObject object = GroupObject();
  const content::RoomScriptAdvanceMotion timed{
      .duration = 2, .motion = content::RoomScriptMotion::kNone};
  CHECK(fx::AdvanceRoomEffectMotion(object, timed, host) ==
        RoomEffectCommandResult::kWait);
  CHECK(fx::AdvanceRoomEffectMotion(object, timed, host) ==
        RoomEffectCommandResult::kAdvance);
  CHECK(object.elapsed == 0);
  const content::RoomScriptAdvanceMotion until_still{
      .duration = std::nullopt, .motion = content::RoomScriptMotion::kGravity};
  object.velocity_damping = 2;
  CHECK(fx::AdvanceRoomEffectMotion(object, until_still, host) ==
        RoomEffectCommandResult::kWait);
  object.velocity_damping = 0;
  object.velocity.y = 64;
  CHECK(fx::AdvanceRoomEffectMotion(object, until_still, host) ==
        RoomEffectCommandResult::kAdvance);
  CHECK(object.elapsed == 0);
}

TEST_CASE("Play sound commands start the room sound centred or silent",
          "[field][field-room-effects]") {
  FakeHost host;
  fx::RoomEffectState state;
  const content::RoomScriptPlaySound centred{
      .sound = 9, .mode = content::RoomScriptSoundMode::kCentred};
  const content::RoomScriptPlaySound silent{
      .sound = 9, .mode = content::RoomScriptSoundMode::kSilent};
  CHECK(fx::ExecuteRoomEffectPlaySound(centred, state, host) ==
        RoomEffectCommandResult::kAdvance);
  CHECK(state.sound_id == 9);
  CHECK(fx::ExecuteRoomEffectPlaySound(silent, state, host) ==
        RoomEffectCommandResult::kAdvance);
  state.sound_restored = true;
  CHECK(fx::ExecuteRoomEffectPlaySound(silent, state, host) ==
        RoomEffectCommandResult::kAdvance);
  CHECK(fx::ExecuteRoomEffectStopSound(content::RoomScriptStopSound{.sound = 9},
                                       state, host) ==
        RoomEffectCommandResult::kAdvance);
  CHECK(state.sound_id == -1);
  CHECK(host.sounds ==
        std::vector<SoundCall>{
            {'c', 9, 0, 0}, {'p', 9, 0x80, 0}, {'c', 9, 0, 0}, {'s', 9, 0, 0}});
}

TEST_CASE("Sound commands do nothing in a room without a sound bank",
          "[field][field-room-effects]") {
  FakeHost host;
  host.sound_bank = false;
  fx::RoomEffectState state;
  state.sound_id = 4;
  CHECK(fx::ExecuteRoomEffectPlaySound(content::RoomScriptPlaySound{.sound = 9},
                                       state, host) ==
        RoomEffectCommandResult::kAdvance);
  CHECK(fx::ExecuteRoomEffectStopSound(content::RoomScriptStopSound{.sound = 9},
                                       state, host) ==
        RoomEffectCommandResult::kAdvance);
  fx::DuckRoomEffectSound(state, host, true);
  fx::RestartRoomEffectSound(state, host);
  CHECK(state.sound_id == 4);
  CHECK(host.sounds.empty());
}

TEST_CASE("The room sound ducks restores and restarts while one plays",
          "[field][field-room-effects]") {
  FakeHost host;
  fx::RoomEffectState state;
  state.sound_id = 9;
  fx::DuckRoomEffectSound(state, host, true);
  fx::DuckRoomEffectSound(state, host, false);
  fx::RestoreRoomEffectSoundVolume(state, host);
  fx::RestartRoomEffectSound(state, host);
  CHECK(state.sound_restored);
  CHECK(host.sounds == std::vector<SoundCall>{{'f', 9, 0x20, 8},
                                              {'f', 9, 0x7F, 8},
                                              {'f', 9, 0x7F, 0},
                                              {'c', 9, 0, 0}});
  state.sound_id = -1;
  state.sound_restored = false;
  host.sounds.clear();
  fx::DuckRoomEffectSound(state, host, true);
  fx::RestoreRoomEffectSoundVolume(state, host);
  fx::RestartRoomEffectSound(state, host);
  CHECK(state.sound_restored);
  CHECK(host.sounds.empty());
}

TEST_CASE("Stop script commands release only the script slots that exist",
          "[field][field-room-effects]") {
  ChannelWarnings warnings{kChannel};
  StandardRoom room;
  room.Initialize();
  for (const std::uint32_t script : {36U, 99U}) {
    CHECK(fx::ExecuteRoomEffectStopScript(
              content::RoomScriptStopScript{.script = script}, room.state,
              room.host) == RoomEffectCommandResult::kAdvance);
  }
  CHECK(room.state.instances.at(64).active == 1);
  CHECK(fx::ExecuteRoomEffectStopScript(
            content::RoomScriptStopScript{.script = 0}, room.state,
            room.host) == RoomEffectCommandResult::kAdvance);
  CHECK(room.state.instances.at(64).active == 0);
  CHECK(room.state.instances.at(64).objects.empty());
  CHECK(room.host.released == std::vector<Storage>{StorageAt(1)});
  CHECK(warnings.messages ==
        Messages{"Stopping effect script 36 refused: it is not a script slot",
                 "Stopping effect script 99 refused: it is not a script slot"});
}

TEST_CASE("Script commands start effects and show or hide groups",
          "[field][field-room-effects]") {
  StandardRoom room;
  room.Initialize();
  VS::Render::RoomGroupState& group = room.host.geometry.states.at(1);
  CHECK(fx::ExecuteRoomEffectStartEffect(
            content::RoomScriptStartEffect{
                .effect = {.kind = content::RoomEffectSlotKind::kTextureEffect,
                           .index = 1}},
            room.state, room.host) == RoomEffectCommandResult::kAdvance);
  CHECK(room.state.instances.at(1).active == 1);
  CHECK(fx::ExecuteRoomEffectStartEffect(
            content::RoomScriptStartEffect{
                .effect = {.kind = content::RoomEffectSlotKind::kScript,
                           .index = 1}},
            room.state, room.host) == RoomEffectCommandResult::kAdvance);
  CHECK(room.state.instances.at(65).active == 1);
  CHECK(room.state.instances.at(65).objects.size() == 1);
  group.flags = {.hidden = true, .subdivision = 1};
  CHECK(fx::ExecuteRoomEffectShowGroup(content::RoomScriptShowGroup{.group = 1},
                                       room.host.Geometry()) ==
        RoomEffectCommandResult::kAdvance);
  CHECK(group.flags == content::RoomGroupFlags{.subdivision = 1});
  CHECK(fx::ExecuteRoomEffectHideGroup(content::RoomScriptHideGroup{.group = 1},
                                       room.host.Geometry()) ==
        RoomEffectCommandResult::kAdvance);
  CHECK(group.flags ==
        content::RoomGroupFlags{.hidden = true, .subdivision = 1});
}

TEST_CASE("Start effect commands refuse slots past their kind's table",
          "[field][field-room-effects]") {
  ChannelWarnings warnings{kChannel};
  StandardRoom room;
  room.Initialize();
  CHECK(fx::ExecuteRoomEffectStartEffect(
            content::RoomScriptStartEffect{
                .effect = {.kind = content::RoomEffectSlotKind::kTextureEffect,
                           .index = 64}},
            room.state, room.host) == RoomEffectCommandResult::kAdvance);
  CHECK(fx::ExecuteRoomEffectStartEffect(
            content::RoomScriptStartEffect{
                .effect = {.kind = content::RoomEffectSlotKind::kScript,
                           .index = 36}},
            room.state, room.host) == RoomEffectCommandResult::kAdvance);
  CHECK(room.state.instances.at(65).active == 0);
  CHECK(room.host.reserved == std::vector<std::size_t>{104});
  CHECK(warnings.messages ==
        Messages{"Starting room effect 64 refused: there are 64 texture "
                 "effect slots",
                 "Starting room effect 36 refused: there are 36 effect script "
                 "slots"});
}

TEST_CASE("Hiding a script's object overwrites its group flags",
          "[field][field-room-effects]") {
  ChannelWarnings warnings{kChannel};
  StandardRoom room;
  room.Initialize();
  std::vector<VS::Render::RoomGroupState>& groups = room.host.geometry.states;
  groups.at(0).facing_mask = 0x01;
  groups.at(0).flags.subdivision = 1;
  groups.at(0).depth_bias = 7;
  const auto& objects = room.state.instances.at(64).objects;
  CHECK(fx::HideRoomEffectObject(objects.at(0), room.host.Geometry()) ==
        RoomEffectCommandResult::kAdvance);
  CHECK(groups.at(0) ==
        VS::Render::RoomGroupState{.facing_mask = 0,
                                   .flags = {.hidden = true},
                                   .position = {5, -6, 7},
                                   .angles = {0x100, 0x200, 0x300}});
  const std::vector<VS::Render::RoomGroupState> before = groups;
  CHECK(fx::HideRoomEffectObject(objects.at(1), room.host.Geometry()) ==
        RoomEffectCommandResult::kAdvance);
  fx::RoomEffectObject outside = objects.at(0);
  outside.group = 3;
  CHECK(fx::HideRoomEffectObject(outside, room.host.Geometry()) ==
        RoomEffectCommandResult::kAdvance);
  CHECK(groups == before);
  CHECK(warnings.messages ==
        Messages{"Effect object 3 refused: the room has 2 geometry groups"});
}

TEST_CASE("A script that restarts its own slot ends the pass on new objects",
          "[field][field-room-effects]") {
  ChannelWarnings warnings{kChannel};
  ScriptRoom room{GroupScript({content::RoomScriptStartEffect{
      .effect = {.kind = content::RoomEffectSlotKind::kScript, .index = 0}}})};
  CHECK(room.Run());
  CHECK(room.Object(0).cursor == std::optional<std::size_t>{0});
  CHECK(room.host.reserved == std::vector<std::size_t>{52, 52});
  CHECK(room.host.released == std::vector<Storage>{StorageAt(1)});
  CHECK(room.state.instances.at(64).storage == StorageAt(2));
  CHECK(warnings.messages ==
        Messages{"Effect script slot 64 rebuilt its own objects; ending the "
                 "pass"});
}

TEST_CASE("Fast-forwarded scripts run waits to their end and stop at jumps",
          "[field][field-room-effects]") {
  ScriptRoom room{GroupScript(
      {content::RoomScriptAdvanceMotion{
           .duration = 3, .motion = content::RoomScriptMotion::kNone},
       content::RoomScriptJump{.command = 0}})};
  CHECK(room.Run());
  CHECK(room.Object(0).cursor == std::optional<std::size_t>{0});
  CHECK(room.Object(0).elapsed == 1);
  room.host.fast_forward = true;
  CHECK(room.Run());
  CHECK(room.Object(0).cursor == std::optional<std::size_t>{1});
  CHECK(room.Object(0).elapsed == 0);
  room.host.fast_forward = false;
  CHECK(room.Run());
  CHECK(room.Object(0).cursor == std::optional<std::size_t>{0});
  CHECK(room.Object(0).elapsed == 1);
}

TEST_CASE("A script that loops without waiting is ended at the handler cap",
          "[field][field-room-effects]") {
  ChannelWarnings warnings{kChannel};
  ScriptRoom room{GroupScript(
      {content::RoomScriptSkip{}, content::RoomScriptJump{.command = 0}})};
  CHECK(room.Run());
  CHECK_FALSE(room.Object(0).cursor);
  CHECK_FALSE(room.Run());
  CHECK(warnings.messages ==
        Messages{"Effect script slot 64 object 0 ended: 1048576 handler calls "
                 "without waiting"});
}

TEST_CASE("Jumps to a script's end end it and slots past the table are refused",
          "[field][field-room-effects]") {
  ChannelWarnings warnings{kChannel};
  ScriptRoom room{GroupScript({content::RoomScriptJump{.command = 1}})};
  CHECK(room.Run());
  CHECK_FALSE(room.Object(0).cursor);
  CHECK_FALSE(room.Run());
  CHECK_FALSE(fx::ExecuteRoomEffectCommands(room.state, room.host, 100));
  CHECK(warnings.messages ==
        Messages{"Effect script slot 100 refused: there are 100"});
}

TEST_CASE("Objects past their script's commands or the room's scripts end",
          "[field][field-room-effects]") {
  ChannelWarnings warnings{kChannel};
  ScriptRoom past_end{GroupScript({content::RoomScriptSkip{}})};
  past_end.Object(0).cursor = 5;
  CHECK(past_end.Run());
  CHECK_FALSE(past_end.Object(0).cursor);
  ScriptRoom missing{GroupScript({content::RoomScriptSkip{}})};
  missing.state.instances.at(64).script = 3;
  CHECK(missing.Run());
  CHECK_FALSE(missing.Object(0).cursor);
  CHECK(warnings.messages ==
        Messages{"Effect script slot 64 object 0 ended: command 5 is past its "
                 "script's 1 commands",
                 "Effect script slot 64 object 0 ended: the room has 1 effect "
                 "scripts"});
}

namespace {
// The swing on group 1: rest 0x40, start 0x10, initial speed 50 and
// acceleration 2 on the given axis.
void SetUpSwing(StandardRoom& room, content::RoomSwingAxis axis) {
  auto& swing = std::get<content::RoomSwing>(room.host.textures.at(1).effect);
  swing.axis = axis;
  swing.acceleration = 2;
  swing.rest_angle = 0x40;
  swing.start_angle = 0x10;
  swing.initial_velocity = 50;
}

// The state SetUpSwing describes once a rotation has finished.
fx::SwingEffect ReversedSwing(std::uint8_t axis) {
  fx::SwingEffect swing;
  swing.group = 1;
  swing.needs_reset = 1;
  swing.axis = axis;
  swing.angle = 0x10;
  swing.angular_velocity = -50;
  swing.acceleration = -2;
  swing.rest_angle = 0x10;
  swing.start_angle = 0x40;
  swing.initial_velocity = -50;
  return swing;
}
}  // namespace

TEST_CASE("Finishing a door rotation rests the group and reverses the swing",
          "[field][field-room-effects]") {
  StandardRoom room;
  SetUpSwing(room, content::RoomSwingAxis::kX);
  room.Initialize();
  const std::vector<VS::Render::RoomGroupState> states =
      room.host.geometry.states;
  const fx::SwingEffect swing = room.Swing();
  fx::FinishRoomDoorRotation(room.state, room.host, 1);
  CHECK(room.host.geometry.states == states);
  CHECK(room.Swing() == swing);
  CHECK(fx::StartRoomEffect(room.state, room.host, 1));
  fx::FinishRoomDoorRotation(room.state, room.host, 1);
  CHECK(room.host.geometry.states.at(1).angles ==
        content::RoomVector{0, 0x40, 0});
  CHECK(room.host.geometry.states.at(1).flags ==
        content::RoomGroupFlags{.subdivision = 3});
  CHECK(room.Swing() == ReversedSwing(2));
  CHECK(room.state.instances.at(1).active == 0);
}

TEST_CASE("Door rotations act only on active swings in the texture slots",
          "[field][field-room-effects]") {
  ChannelWarnings warnings{kChannel};
  StandardRoom room;
  SetUpSwing(room, content::RoomSwingAxis::kX);
  room.Initialize();
  room.state.instances.at(5).texture = fx::SwingEffect{};
  room.state.instances.at(5).active = 1;
  const fx::SwingEffect swing = room.Swing();
  for (const int index : {0, 64, -1, 5}) {
    fx::FinishRoomDoorRotation(room.state, room.host, index);
  }
  CHECK(room.Swing() == swing);
  CHECK(room.state.instances.at(5).active == 1);
  CHECK(warnings.messages ==
        Messages{"Door rotation -1 refused: it is negative",
                 "Door rotation 5 refused: the room has 2 texture effects"});
}

TEST_CASE("Finishing a tilt rotation rests the group on the swing's axis",
          "[field][field-room-effects]") {
  ChannelWarnings warnings{kChannel};
  StandardRoom room;
  SetUpSwing(room, content::RoomSwingAxis::kX);
  room.Initialize();
  fx::FinishRoomTiltRotation(room.state, room.host, 1);
  CHECK(room.host.geometry.states.at(1).angles ==
        content::RoomVector{0x40, 0, 0});
  CHECK(room.host.geometry.states.at(1).flags == content::RoomGroupFlags{});
  CHECK(room.Swing() == ReversedSwing(2));
  room.Swing().axis = 3;
  fx::FinishRoomTiltRotation(room.state, room.host, 1);
  CHECK(room.host.geometry.states.at(1).angles.at(2) == 0x10);
  fx::FinishRoomTiltRotation(room.state, room.host, 0);
  fx::FinishRoomTiltRotation(room.state, room.host, 2);
  CHECK(warnings.messages ==
        Messages{"Tilt rotation 0 refused: it is not a swing effect",
                 "Tilt rotation 2 refused: the room has 2 texture effects"});
}

TEST_CASE("Room effect arithmetic wraps and divides as the R3000 does",
          "[field][field-room-effects]") {
  const auto by_zero = layout::DivideUnsigned(5, 0);
  CHECK(by_zero.quotient == 0xFFFFFFFFU);
  CHECK(by_zero.remainder == 5);
  const auto halves = layout::DivideUnsigned(7, 2);
  CHECK(halves.quotient == 3);
  CHECK(halves.remainder == 1);
  CHECK(layout::WrappingAbs(INT_MIN) == INT_MIN);
  CHECK(layout::WrappingAbs(-5) == 5);
  CHECK(layout::WrappingAdd(INT_MAX, 1) == INT_MIN);
  CHECK(layout::WrappingNegate(INT_MIN) == INT_MIN);
  CHECK_FALSE(fx::SkipRoomEffectCommand());
}

namespace {
// The typed records a StandardRoom's host holds, as the current room's, with
// `sound_effects` as its sound bank.
VS::Content::RoomDefinition EffectsRoom(
    const FakeHost& host,
    std::vector<VS::Content::RoomSoundEffect> sound_effects = {}) {
  VS::Content::RoomDefinition room;
  room.geometry.groups = host.geometry.records;
  room.effects.texture_effects = host.textures;
  room.effects.effect_scripts = host.scripts;
  room.gameplay.sound_effects = std::move(sound_effects);
  return room;
}

// Installs a StandardRoom's typed geometry and effects as the current room
// over a scratch game heap, and restores the live effect state afterwards.
struct LiveRoom {
  fx::RoomEffectState saved_state = fx::LiveRoomEffectState();
  alignas(VS::Core::Memory::kHeapUnitBytes)
      std::array<std::byte, VS::Core::Memory::kHeapUnitBytes * 64> arena{};
  VS::Core::Memory::ScopedLiveGameHeap heap{arena};
  StandardRoom room;
  VS::test_support::ScopedRoomInstance instance;

  explicit LiveRoom(
      std::vector<VS::Content::RoomSoundEffect> sound_effects = {})
      : instance{EffectsRoom(room.host, std::move(sound_effects))} {
    fx::LiveRoomEffectState() = fx::RoomEffectState{};
  }
  LiveRoom(const LiveRoom&) = delete;
  LiveRoom& operator=(const LiveRoom&) = delete;
  LiveRoom(LiveRoom&&) = delete;
  LiveRoom& operator=(LiveRoom&&) = delete;
  ~LiveRoom() { fx::LiveRoomEffectState() = std::move(saved_state); }
};

struct LiveBand {
  LiveRoom live;
  VS::Render::RoomTextures saved = std::move(fx::LiveRoomTextures());

  LiveBand() {
    auto& room = live.instance.Room();
    room.geometry.groups.clear();
    room.effects.effect_scripts.clear();
    content::RoomTextureImages band;
    band.sheet = {544, 0, 32, 64};
    band.band_step = 1;
    band.frame = 11;
    room.effects.texture_effects = {{.effect = band}};
    std::array images{
        content::TimBlock{{512, 0, 64, 256},
                          std::vector<std::uint16_t>(std::size_t{64} * 256)},
        content::TimBlock{{464, 64, 16, 64},
                          std::vector<std::uint16_t>(std::size_t{16} * 64)},
        content::TimBlock{{768, 224, 16, 1},
                          std::vector<std::uint16_t>(16, 0x801F)}};
    for (std::size_t row = 0; row < 64; ++row) {
      images[0].words.at(row * 64 + 48) = static_cast<std::uint16_t>(row + 1);
    }
    auto textures = VS::Render::RoomTextures::Create(images);
    if (!textures) FAIL(textures.error());
    fx::LiveRoomTextures() = *std::move(textures);
  }

  ~LiveBand() { fx::LiveRoomTextures() = std::move(saved); }
};

std::vector<std::uint16_t> BandWords() {
  VS::Render::DrawPolygon draw;
  draw.material = {.textured = true, .page = {8}, .palette = {0x3830}};
  for (auto& corner : draw.corners) corner.u = 128;
  const auto bound = fx::LiveRoomTextures().Bind(draw);
  if (!bound || !draw.material.native_texture) FAIL("unbound band texture");
  return content::PackedWords(draw.material.native_texture->texture->Image());
}

void StepImages(FakeHost& host) {
  fx::RoomEffectState state;
  host.moves.clear();
  fx::InitializeRoomEffects(state, host);
  fx::UpdateRoomEffects(state, host);
}
}  // namespace

TEST_CASE(
    "A live room band with no reduced sheet advances without invalid moves",
    "[field-room-effects][room-textures][room-image-planes]") {
  LiveBand band;
  ChannelWarnings warnings{"field"};
  fx::LiveInitializeRoomEffects();
  fx::LiveUpdateRoomEffects();
  CHECK(warnings.messages.empty());
  const auto& first = fx::LiveRoomEffectState().instances.front();
  CHECK(std::get<fx::TextureImageEffect>(first.texture).frame == 12);
  CHECK(fx::LiveIsRoomEffectActive(0) == 1);
  const auto words = BandWords();
  CHECK(words.at(32) == 13);
  CHECK(words.at(51 * 64 + 32) == 64);
  CHECK(words.at(52 * 64 + 32) == 1);
  CHECK(words.at(63 * 64 + 32) == 12);
}

TEST_CASE(
    "Image binding keeps partial or sampled sheets on the checked copy path",
    "[field-room-effects][room-image-planes]") {
  FakeHost host;
  content::RoomTextureImages band;
  band.sheet = {544, 0, 32, 64};
  band.band_step = 1;
  band.frame = 11;
  host.textures = {{.effect = band}};
  host.images = {{0, {512, 0, 64, 256}}, {1, {464, 64, 16, 64}}};
  StepImages(host);
  CHECK(host.moves == std::vector<ImageMove>{{{240, 268, 16, 52}, 224, 256},
                                             {{240, 256, 16, 12}, 224, 308}});
  SECTION("a later zone supplies both resolutions") {
    host.images.back().rect.y = 0;
  }
  SECTION("only the reduced source is present") {
    host.images.back().rect = {472, 0, 8, 32};
  }
  SECTION("the full sheet is incomplete") {
    host.images.front().rect.width = 48;
  }
  SECTION("a polygon can sample the reduced page at distance") {
    host.geometry = Groups(1);
    host.geometry.records.front().quads.emplace_back().texture_page = 8;
  }
  StepImages(host);
  REQUIRE(host.moves.size() == 4);
  CHECK(host.moves.at(1) == ImageMove{{152, 262, 8, 26}, 144, 256});
  CHECK(host.moves.at(3) == ImageMove{{152, 256, 8, 6}, 144, 282});
}

TEST_CASE("A reduced-only room sheet keeps its last row of cells",
          "[field-room-effects][room-image-planes]") {
  FakeHost host;
  content::RoomTextureImages cells;
  cells.sheet = {712, 128, 8, 32};
  cells.cells = content::RoomImageCells{5, 2};
  cells.frame = 4;
  host.textures = {{.effect = cells}};
  host.images = {{0, {640, 0, 64, 256}}};
  StepImages(host);
  CHECK(host.moves == std::vector<ImageMove>{{{328, 352, 4, 16}, 324, 320}});
  host.images.push_back({1, {720, 192, 8, 32}});
  StepImages(host);
  REQUIRE(host.moves.size() == 2);
  CHECK(host.moves.front() == ImageMove{{400, 448, 8, 32}, 392, 384});
}

TEST_CASE("Live room effects set up over the current room's records and heap",
          "[field][field-room-effects]") {
  LiveRoom live;
  fx::LiveInitializeRoomEffects();
  const fx::RoomEffectState& state = fx::LiveRoomEffectState();
  CHECK(state.texture_effect_count == 2);
  CHECK(state.script_count == 2);
  CHECK(VS::Core::Memory::GameHeap().AllocatedBlocks().size() == 1);
  CHECK(fx::LiveFindRoomGeometryGroup(1));
  CHECK_FALSE(fx::LiveFindRoomGeometryGroup(2));
  CHECK(fx::LiveHideRoomGeometryGroup(1) == 1);
  CHECK(live.instance.Instance().group_states.at(1).flags.hidden);
  CHECK(fx::LiveReleaseRoomEffects() == 1);
}

TEST_CASE("Live room effects update the current room and free their objects",
          "[field][field-room-effects]") {
  LiveRoom live;
  fx::LiveInitializeRoomEffects();
  fx::LiveUpdateRoomEffects();
  CHECK(live.instance.Room().geometry.groups.at(0).quads.at(0).uvs.at(0).v ==
        8);
  CHECK(fx::LiveIsRoomEffectActive(0) == 1);
  CHECK(fx::LiveReleaseRoomEffects() == 1);
  CHECK(VS::Core::Memory::GameHeap().AllocatedBlocks().empty());
}

TEST_CASE("Live room effects find no geometry groups the room lacks",
          "[field][field-room-effects]") {
  ChannelWarnings warnings{kChannel};
  {
    const VS::test_support::ScopedRoomInstance empty;
    CHECK_FALSE(fx::LiveFindRoomGeometryGroup(0));
    CHECK(fx::LiveShowRoomGeometryGroup(0) == 0);
  }
  CHECK_FALSE(fx::LiveFindRoomGeometryGroup(0));
  CHECK(fx::LiveHideRoomGeometryGroup(0) == 0);
  CHECK(warnings.messages.empty());
}

namespace {
// The programs of the sound-effect plays (Playback::Command
// kPlaySoundEffectProgram) dispatched in its scope, which then restores the
// sound commands' state.
class CapturedRoomSounds {
 public:
  CapturedRoomSounds() {
    Programs().clear();
    Handler() = [](VS::Audio::CommandParams* params) {
      Programs().push_back(params->param1);
    };
  }
  ~CapturedRoomSounds() {
    Handler() = saved_play_;
    VS::Audio::Mixer::commandParams = saved_params_;
    VS::Audio::Driver::commandArguments = saved_arguments_;
    VS::Audio::nextSfxChannelGroup200 = saved_cursor_;
  }
  CapturedRoomSounds(const CapturedRoomSounds&) = delete;
  CapturedRoomSounds& operator=(const CapturedRoomSounds&) = delete;
  CapturedRoomSounds(CapturedRoomSounds&&) = delete;
  CapturedRoomSounds& operator=(CapturedRoomSounds&&) = delete;

  static std::vector<std::uintptr_t>& Programs() {
    static std::vector<std::uintptr_t> programs;
    return programs;
  }

 private:
  static VS::Audio::CommandHandler& Handler() {
    return VS::Audio::Mixer::kCommandHandlers[static_cast<std::size_t>(
        VS::Audio::Playback::Command::kPlaySoundEffectProgram)];
  }

  VS::Audio::CommandHandler saved_play_ = Handler();
  VS::Audio::CommandParams saved_params_ = VS::Audio::Mixer::commandParams;
  VS::Audio::DriverArguments saved_arguments_ =
      VS::Audio::Driver::commandArguments;
  int saved_cursor_ = VS::Audio::nextSfxChannelGroup200;
};

void CheckSilentRoomAfterPlayback() {
  LiveRoom silent;
  CHECK(silent.instance.Instance().sound_bank == nullptr);
  fx::LiveRoomEffectState().sound_id = 1;
  fx::LiveRestartRoomEffectSound();
  CHECK(CapturedRoomSounds::Programs().size() == 1);
}
}  // namespace

TEST_CASE("Live room effects play the room instance's sound bank",
          "[field][field-room-effects][sound-effect-bank]") {
  const CapturedRoomSounds sounds;
  {
    using VS::test_support::RoomSound;
    LiveRoom live{{RoomSound("sequence.sfx.room.test.sound-1", 200),
                   RoomSound("sequence.sfx.room.test.sound-2", 201)}};
    const VS::Audio::SoundEffectBank* const bank =
        live.instance.Instance().sound_bank.get();
    REQUIRE(bank != nullptr);
    if (bank != nullptr) {
      const auto binding = bank->Sound(2);
      REQUIRE(binding.sound != nullptr);
      CHECK(binding.sound->sample_bank == 201);
      fx::LiveRoomEffectState().sound_id = 2;
      fx::LiveRestartRoomEffectSound();
      REQUIRE(CapturedRoomSounds::Programs().size() == 1);
      const auto token = static_cast<VS::Audio::Playback::DataRef>(
          CapturedRoomSounds::Programs().front());
      const auto played = VS::Audio::BoundSound(token);
      CHECK(played.owner == binding.owner);
      CHECK(played.sound == binding.sound);
    }
  }
  const auto released = static_cast<VS::Audio::Playback::DataRef>(
      CapturedRoomSounds::Programs().front());
  CHECK(VS::Audio::BoundSound(released).sound == nullptr);
  CheckSilentRoomAfterPlayback();
}

TEST_CASE("The room effect module symbols are retired",
          "[field][field-room-effects]") {
  const auto symbols = VS::Content::ModuleSymbols();
  constexpr std::array<std::uint32_t, 48> kRetired{
      0x8009195CU, 0x80091998U, 0x800919D8U, 0x80091A1CU, 0x80091A78U,
      0x80091AC0U, 0x80091B04U, 0x80091C6CU, 0x80091E10U, 0x80091FE8U,
      0x800923F8U, 0x80092540U, 0x80092548U, 0x800927ACU, 0x80092914U,
      0x8009291CU, 0x80092A18U, 0x80092B04U, 0x80092C68U, 0x80092E14U,
      0x80092E7CU, 0x80092EDCU, 0x80092F6CU, 0x80092F74U, 0x80092F98U,
      0x80092FBCU, 0x8009306CU, 0x80093364U, 0x8009352CU, 0x800935B8U,
      0x800935F8U, 0x8009361CU, 0x80093640U, 0x800936F0U, 0x800936F8U,
      0x80093764U, 0x80093788U, 0x80093824U, 0x800938ACU, 0x80093914U,
      0x80093A14U, 0x80093A70U, 0x80098B1CU, 0x800E85CCU, 0x800E85E8U,
      0x800F1D00U, 0x800F1DD8U, 0x800F2258U};
  for (const std::uint32_t address : kRetired) {
    CAPTURE(address);
    CHECK(VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                            address) == nullptr);
  }
}
