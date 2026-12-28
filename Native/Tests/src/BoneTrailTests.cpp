#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Actors/ActorRecord.hpp"
#include "Actors/ModelDrawing.hpp"
#include "Actors/ShpModel.hpp"
#include "Actors/SkeletonLiveState.hpp"
#include "Content/ModuleData.hpp"
#include "Core/Math/Distance.hpp"
#include "Core/Math/Records.hpp"
#include "Effects/BehaviorId.hpp"
#include "Effects/Behaviors.hpp"
#include "Effects/BoneTrail.hpp"
#include "Effects/BoneTrailLive.hpp"
#include "Effects/BoneTrailLiveState.hpp"
#include "Effects/EffectInstances.hpp"
#include "Effects/EffectResourcesLive.hpp"
#include "Effects/Runtime.hpp"
#include "Effects/Templates/RingCore.hpp"
#include "Legacy/Psx.hpp"
#include "Render/Display.hpp"
#include "Render/Frame.hpp"
#include "Render/FrameDrawListProbe.hpp"
#include "Render/ModelGeometryLive.hpp"
#include "Render/PageSpace.hpp"
#include "Render/Render.hpp"
#include "TestSupport/EffectBehaviors.hpp"
#include "TestSupport/LiveProjection.hpp"

namespace {
namespace fx = VS::Effects;
using VS::Actors::BoneEndpoint;
using VS::Effects::RendererCommand;
using VS::Effects::Templates::RingColor;
using VS::Effects::Templates::RingQuad;
using VS::Effects::Templates::RingUv;

[[nodiscard]] constexpr std::uint32_t Point(std::int16_t x, std::int16_t y) {
  return static_cast<std::uint16_t>(x) |
         (static_cast<std::uint32_t>(static_cast<std::uint16_t>(y)) << 16);
}

[[nodiscard]] fx::TrailPalettes TestPalettes() {
  fx::TrailPalettes palettes{};
  for (std::size_t index = 0; index < palettes.additive.size(); ++index) {
    const auto base = static_cast<std::uint8_t>(10 * (index + 1));
    palettes.additive.at(index) = {.r = base,
                                   .g = static_cast<std::uint8_t>(base + 1),
                                   .b = static_cast<std::uint8_t>(base + 2)};
  }
  for (std::size_t index = 0; index < palettes.distortion.size(); ++index) {
    const auto base = static_cast<std::uint8_t>(100 + index);
    palettes.distortion.at(index) = {.r = base,
                                     .g = static_cast<std::uint8_t>(base + 20),
                                     .b = static_cast<std::uint8_t>(base + 40)};
  }
  return palettes;
}

struct SubmittedQuad {
  RingQuad quad;
  std::optional<std::int16_t> displayed_origin_x;
  std::int32_t depth{};
};

class TestSegmentHost final : public fx::TrailSegmentHost {
 public:
  fx::TrailProjection projection{};
  fx::TrailPalettes palettes = TestPalettes();
  std::vector<std::array<fx::TrailPoint, fx::kTrailCorners>> projected;
  std::vector<SubmittedQuad> submitted;

  fx::TrailProjection Project(
      const std::array<fx::TrailPoint, fx::kTrailCorners>& corners) override {
    projected.push_back(corners);
    return projection;
  }
  const fx::TrailPalettes& Palettes() override { return palettes; }
  void Submit(const RingQuad& quad, std::optional<std::int16_t> origin,
              std::int32_t depth) override {
    submitted.push_back(
        {.quad = quad, .displayed_origin_x = origin, .depth = depth});
  }
};

[[nodiscard]] fx::BoneTrail TrailOf(std::uint8_t color, std::uint8_t texture) {
  fx::BoneTrail trail{};
  trail.config = {.actor = 1,
                  .bone = 2,
                  .color = color,
                  .texture = texture,
                  .life = fx::kEndlessTrailLife};
  trail.previous = {.base = {.x = 1, .y = 2, .z = 3},
                    .tip = {.x = 4, .y = 5, .z = 6}};
  trail.current = {.base = {.x = 7, .y = 8, .z = 9},
                   .tip = {.x = 10, .y = 11, .z = 12}};
  return trail;
}

struct DrawnSegment {
  fx::TrailEdge previous;
  fx::TrailEdge current;
  fx::TrailSegmentWeights weights;
};

struct BoneSample {
  std::uint8_t actor{};
  std::uint8_t bone{};
  BoneEndpoint endpoint{};
};

// A renderer slot's host whose bones move 64 units along x per sample.
class TestTrailHost final : public fx::BoneTrailHost {
 public:
  std::optional<fx::BoneTrail> trail;
  bool room = true;
  std::int16_t samples = 0;
  std::vector<BoneSample> sampled;
  std::vector<DrawnSegment> drawn;
  std::vector<std::pair<RendererCommand, fx::BoneTrailRefusal>> refusals;
  int views = 0;
  int releases = 0;

  fx::BoneTrail* Trail() override { return trail ? &*trail : nullptr; }
  fx::BoneTrail* Allocate() override {
    if (!room) {
      return nullptr;
    }
    trail.emplace();
    return &*trail;
  }
  void Release() override {
    ++releases;
    trail.reset();
  }
  void SampleBone(std::uint8_t actor, std::uint8_t bone, BoneEndpoint endpoint,
                  fx::TrailPoint& point) override {
    sampled.push_back({.actor = actor, .bone = bone, .endpoint = endpoint});
    if (endpoint == BoneEndpoint::kBase) {
      ++samples;
    }
    point = {.x = static_cast<std::int16_t>(samples * 64),
             .y = static_cast<std::int16_t>(endpoint == BoneEndpoint::kTip ? 100
                                                                           : 0),
             .z = 7};
  }
  void LoadView() override { ++views; }
  void DrawSegment(const fx::BoneTrail& drawn_trail,
                   fx::TrailSegmentWeights weights) override {
    drawn.push_back({.previous = drawn_trail.previous,
                     .current = drawn_trail.current,
                     .weights = weights});
  }
  void Refuse(RendererCommand command, fx::BoneTrailRefusal refusal) override {
    refusals.emplace_back(command, refusal);
  }
};

[[nodiscard]] const fx::BoneTrail& ReadTrail(const TestTrailHost& host) {
  if (!host.trail.has_value()) {
    throw std::bad_optional_access();
  }
  return host.trail.value();
}

[[nodiscard]] bool Send(RendererCommand command, std::uint32_t parameter,
                        TestTrailHost& host) {
  return fx::UpdateBoneTrail(command, parameter, host);
}

// Ticks a started trail `count` times; the last tick's result.
bool Tick(TestTrailHost& host, int count) {
  bool alive = true;
  for (int tick = 0; tick < count; ++tick) {
    alive = Send(RendererCommand::kUpdate, 0, host);
  }
  return alive;
}

int otherRendererCalls = 0;

bool RunOther(fx::LiveRendererSlot& /*slot*/, RendererCommand /*command*/,
              std::int32_t /*parameter*/) {
  ++otherRendererCalls;
  return true;
}

constexpr fx::EffectBehavior kOtherBehavior{
    "TEST.Other",
    fx::NativeBinding{&RunOther},
};
constexpr fx::BehaviorId kOther = fx::BehaviorId::Of(kOtherBehavior);
constexpr auto kBoneTrail = fx::BehaviorId::Of(fx::kBoneTrailBehavior);

// Secondary instances and slots in chain order: instance 0 runs slots 0 and
// 1, instance 1 runs slot 2.
struct TestChain {
  std::array<fx::LiveEffectInstance, 2> instances{};
  std::array<fx::LiveRendererSlot, 3> slots{};
  std::array<fx::BoneTrail, 3> trails{};

  TestChain() {
    instances[0].next = &instances[1];
    instances[0].context.renderer = &slots[0];
    instances[1].context.renderer = &slots[2];
    slots[0].next = &slots[1];
    for (std::size_t index = 0; index < slots.size(); ++index) {
      trails.at(index).config.life = fx::kEndlessTrailLife;
      slots.at(index).behavior = kBoneTrail;
      slots.at(index).state.Adopt(&trails.at(index));
    }
  }
};

class TestChains final : public fx::BoneTrailChains {
 public:
  TestChain chain;
  std::vector<fx::LiveRendererSlot*> faded;

  fx::LiveEffectInstance* FirstInstance() override {
    return &chain.instances[0];
  }
  fx::LiveEffectInstance* NextInstance(
      fx::LiveEffectInstance& instance) override {
    return instance.next;
  }
  fx::LiveRendererSlot* FirstRenderer(
      fx::LiveEffectInstance& instance) override {
    return instance.context.renderer;
  }
  fx::LiveRendererSlot* NextRenderer(fx::LiveRendererSlot& slot) override {
    return slot.next;
  }
  bool RunsBoneTrail(fx::LiveRendererSlot& slot) override {
    return slot.behavior == kBoneTrail;
  }
  void Fade(fx::LiveRendererSlot& slot) override {
    faded.push_back(&slot);
    // The fade may unlink the rest of the chain; the walk reads it after.
    slot.next = nullptr;
  }
  std::optional<std::uint32_t> TrailParameter(
      fx::LiveEffectInstance& instance) override {
    if (instance.context.effect_id != fx::kBoneTrailEffectId) {
      return std::nullopt;
    }
    return static_cast<std::uint32_t>(instance.context.parameter);
  }
  void SetTrailParameter(fx::LiveEffectInstance& instance,
                         std::uint32_t packed) override {
    instance.context.parameter = static_cast<std::int32_t>(packed);
  }
};

namespace math = VS::Core::Math;

struct LiveTrailFrame {
  fx::EffectResourceState saved_resources = fx::LoadLiveEffectResourceState();
  VS::Render::FrameScratch saved_frame = VS::Render::FrameScratchpad();
  void* saved_buffer = VS::Render::legacyPrimitiveBuffers[0];
  void* saved_ordering = VS::Render::legacyOrderingTables[0];
  int saved_framebuffer = VS::Render::frameBuf;
  decltype(fx::trailAdditiveColors) saved_additive = fx::trailAdditiveColors;
  decltype(fx::trailColors) saved_distortion = fx::trailColors;
  std::vector<std::uint32_t> storage =
      std::vector<std::uint32_t>(0x8002, 0xDEADBEEF);
  std::array<std::uint32_t, 2064> ordering{};

  LiveTrailFrame() {
    VS::Render::frameBuf = 0;
    VS::Render::legacyPrimitiveBuffers[0] = storage.data() + 1;
    VS::Render::legacyOrderingTables[0] = ordering.data();
    VS::Render::FrameScratchpad() = {};
    VS::Render::FrameScratchpad().ordering_table = ordering.data() + 16;
    const auto palettes = TestPalettes();
    fx::trailAdditiveColors = palettes.additive;
    fx::trailColors = palettes.distortion;
    VS::Content::NativeImage sheet;
    sheet.depth = VS::Content::ImageDepth::kIndexed4;
    sheet.width = sheet.height = 256;
    sheet.indices.resize(std::size_t{256} * 256, 1);
    sheet.palettes.emplace_back(16);
    const std::array<std::uint16_t, 256> colors{0, 0x801F};
    fx::EffectResourceState resources;
    REQUIRE(resources.images.SetSheet(0, std::move(sheet)));
    REQUIRE(resources.images.SetColors(0, colors));
    fx::StoreLiveEffectResourceState(resources);
  }
  ~LiveTrailFrame() {
    static_cast<void>(VS::Render::GameFrameDrawList().Abandon());
    fx::StoreLiveEffectResourceState(saved_resources);
    VS::Render::FrameScratchpad() = saved_frame;
    VS::Render::legacyPrimitiveBuffers[0] = saved_buffer;
    VS::Render::legacyOrderingTables[0] = saved_ordering;
    VS::Render::frameBuf = saved_framebuffer;
    fx::trailAdditiveColors = saved_additive;
    fx::trailColors = saved_distortion;
  }
  LiveTrailFrame(const LiveTrailFrame&) = delete;
  LiveTrailFrame& operator=(const LiveTrailFrame&) = delete;
  LiveTrailFrame(LiveTrailFrame&&) = delete;
  LiveTrailFrame& operator=(LiveTrailFrame&&) = delete;

  void BeginDraw(int draw, int depth, bool exhausted) {
    VS::test_support::BeginPacketDraw(storage, ordering, draw, depth,
                                      exhausted);
    auto& queue = VS::Render::GameFrameDrawList();
    static_cast<void>(queue.Abandon());
    REQUIRE(queue.Open(ordering, {.surface = &VS::Render::GamePages()}));
  }

  static void CheckSegment(const render_tests::ListedItem& actual,
                           const SubmittedQuad& expected) {
    const auto& draw = actual.polygon;
    CHECK(actual.slot == 16 + static_cast<std::size_t>(expected.depth));
    CHECK(draw.material.picture ==
          expected.displayed_origin_x.transform([](auto x) {
            return VS::Render::PictureSample{VS::Render::Picture::kDisplayed,
                                             x};
          }));
    CHECK(draw.material.semi_transparent == !expected.displayed_origin_x);
    CHECK(draw.material.gouraud);
    if (!expected.displayed_origin_x) {
      if (!draw.material.native_texture) FAIL("missing trail material");
      CHECK(draw.material.native_texture->blend ==
            expected.quad.material.blend);
    }
    REQUIRE(draw.corner_count == 4);
    for (std::size_t i = 0; i < draw.corner_count; ++i) {
      const auto xy = expected.quad.screens.at(i);
      const auto color = expected.quad.colors.at(i);
      const auto uv = expected.quad.uvs.at(i);
      CHECK(draw.corners.at(i) ==
            VS::Render::DrawCorner{math::WrapSigned16(xy),
                                   math::WrapSigned16(xy >> 16), color.r,
                                   color.g, color.b, uv.u, uv.v});
    }
  }

  void CheckPackets(const std::vector<SubmittedQuad>& quads, bool exhausted) {
    auto* const begin = storage.data() + 1;
    const auto* cursor = static_cast<const std::uint32_t*>(
        VS::Render::FrameScratchpad().primitive_cursor);
    std::array<std::uint32_t, 2064> expected_ordering{};
    expected_ordering.fill(0xFFFFFF);
    const auto draws = render_tests::ListedItems();
    if (exhausted) {
      CHECK(cursor == begin + 0x8000);
      CHECK(draws.empty());
    } else {
      constexpr std::size_t kWordsPerSegment = 15;
      REQUIRE(cursor - begin ==
              static_cast<std::ptrdiff_t>(quads.size() * kWordsPerSegment));
      REQUIRE(draws.size() == quads.size());
      for (std::size_t i = 0; i < draws.size(); ++i) {
        CheckSegment(draws.at(i), quads.at(i));
      }
    }
    CHECK(ordering == expected_ordering);
    CHECK(std::ranges::all_of(
        storage, [](std::uint32_t word) { return word == 0xDEADBEEF; }));
  }
};

std::vector<SubmittedQuad> ReferenceTrailSegment(
    const fx::BoneTrail& trail, fx::TrailSegmentWeights weights) {
  const std::array<fx::TrailPoint, 4> corners{
      trail.previous.base, trail.current.base, trail.previous.tip,
      trail.current.tip};
  std::array<math::Position3, 4> points{};
  std::ranges::transform(corners, points.begin(), [](fx::TrailPoint point) {
    return math::Position3{point.x, point.y, point.z};
  });
  const auto projected = VS::test_support::ProjectQuadThrough(
      VS::Render::FrameScratchpad().view_matrix, points);
  TestSegmentHost host;
  host.projection.depth = projected.average_depth;
  std::ranges::transform(
      projected.screens, host.projection.screens.begin(),
      [](std::int32_t value) { return static_cast<std::uint32_t>(value); });
  static_cast<void>(fx::DrawTrailSegment(trail, weights, host));
  return host.submitted;
}

struct LiveTrailActor {
  struct Model {
    VS::Actors::ShpModel header{};
    VS::Actors::ShpBone bone{};
  } model;
  static_assert(offsetof(Model, bone) == sizeof(VS::Actors::ShpModel));
  VS::Actors::ActorRecord actor{};
  VS::Actors::ActorRecord* saved_actor = VS::Actors::actorRecords[1];
  math::MATRIX saved_camera = VS::Actors::boneMatrixScratch;

  LiveTrailActor() {
    model.bone.length = 100;
    actor.instance.slot = 1;
    actor.instance.model = &model.header;
    actor.instance.bone_count = 1;
    actor.model_data_size = sizeof model;
    actor.scale = 4096;
    VS::Render::RecordLiveModelExtent(&model, sizeof model);
    VS::Actors::actorRecords[1] = &actor;
    VS::Actors::boneMatrixScratch = {{{4096, 0, 0}, {0, 4096, 0}, {0, 0, 4096}},
                                     {0, 0, 0}};
  }
  ~LiveTrailActor() {
    VS::Actors::actorRecords[1] = saved_actor;
    VS::Actors::boneMatrixScratch = saved_camera;
    VS::Render::ForgetLiveModelExtent(&model);
  }
  LiveTrailActor(const LiveTrailActor&) = delete;
  LiveTrailActor& operator=(const LiveTrailActor&) = delete;
  LiveTrailActor(LiveTrailActor&&) = delete;
  LiveTrailActor& operator=(LiveTrailActor&&) = delete;

  void Pose(int tick) {
    actor.bone_matrices[0] = {{{0, 4096, 0}, {-4096, 0, 0}, {0, 0, 4096}},
                              {tick * 64, 0, 7}};
  }
};
}  // namespace

TEST_CASE("Live bone trail segments capture frame projection and full depth",
          "[bone-trail][bone-trail-explicit]") {
  const auto color =
      GENERATE(std::uint8_t{0}, std::uint8_t{7}, std::uint8_t{15});
  const auto texture = GENERATE(std::uint8_t{2}, std::uint8_t{6});
  const int depth = GENERATE(-16, 15, 16, 1024, 2046, 2047, 65535);
  const bool exhausted = GENERATE(false, true);
  const bool crossing = GENERATE(false, true);
  LiveTrailFrame frame;
  auto trail = TrailOf(color, texture);
  trail.previous.base.z = crossing ? -100 : 0;
  trail.previous.tip.z = 1;
  trail.current.base.z = 2;
  trail.current.tip.z = crossing ? 100 : 4;
  if (crossing) {
    trail.previous.base.x = -32768;
    trail.current.tip.x = 32767;
  }
  for (int draw = 0; draw < 2; ++draw) {
    frame.BeginDraw(draw, depth, exhausted);
    const auto expected = ReferenceTrailSegment(trail, {5, 3});
    const VS::test_support::FrameProjectionProbe independent;
    fx::LiveDrawTrailSegment(&trail, 5, 3);
    independent.Check();
    frame.CheckPackets(expected, exhausted);
  }
}

TEST_CASE("Live bone trail ticks retain frame views and independent results",
          "[bone-trail][bone-trail-explicit]") {
  const bool exhausted = GENERATE(false, true);
  LiveTrailFrame frame;
  LiveTrailActor actor;
  TestTrailHost reference;
  auto trail = TrailOf(0, 2);
  trail.config.bone = 0;
  reference.trail = trail;
  fx::LiveRendererSlot slot{};
  slot.behavior = kBoneTrail;
  slot.state.Adopt(&trail);
  for (int tick = 1; tick <= 7; ++tick) {
    actor.Pose(tick);
    frame.BeginDraw(tick % 2, 1024, exhausted);
    reference.drawn.clear();
    REQUIRE(Tick(reference, 1));
    std::vector<SubmittedQuad> expected;
    for (const auto& segment : reference.drawn) {
      auto projected = ReadTrail(reference);
      projected.previous = segment.previous;
      projected.current = segment.current;
      const auto quads = ReferenceTrailSegment(projected, segment.weights);
      expected.insert(expected.end(), quads.begin(), quads.end());
    }
    const VS::test_support::FrameProjectionProbe independent;
    REQUIRE(fx::RunBoneTrailBehavior(slot, RendererCommand::kUpdate, 0));
    independent.Check();
    CHECK(trail == ReadTrail(reference));
    frame.CheckPackets(expected, exhausted);
  }
  slot.state.Forget();
}

TEST_CASE("A trail configuration packs actor, bone, colour, texture and life",
          "[bone-trail][F01418]") {
  constexpr std::uint32_t kPacked = 0xFFA7'2C34;
  constexpr fx::BoneTrailConfig kConfig = fx::BoneTrailConfig::Unpack(kPacked);
  STATIC_CHECK(kConfig == fx::BoneTrailConfig{.actor = 0x34,
                                              .bone = 0x2C,
                                              .color = 7,
                                              .texture = 0xA,
                                              .life = 0xFF});
  STATIC_CHECK(kConfig.Pack() == kPacked);
}

TEST_CASE("Additive colours past the table read the distortion colours",
          "[bone-trail][F01417]") {
  const fx::TrailPalettes palettes = TestPalettes();
  using fx::TrailPalette;
  CHECK(fx::TrailPaletteColor(palettes, TrailPalette::kAdditive, 7) ==
        palettes.additive[7]);
  CHECK(fx::TrailPaletteColor(palettes, TrailPalette::kAdditive, 8) ==
        palettes.distortion[0]);
  CHECK(fx::TrailPaletteColor(palettes, TrailPalette::kAdditive, 14) ==
        palettes.distortion[6]);
  CHECK_FALSE(fx::TrailPaletteColor(palettes, TrailPalette::kAdditive, 15));
  CHECK(fx::TrailPaletteColor(palettes, TrailPalette::kDistortion, 6) ==
        palettes.distortion[6]);
  CHECK_FALSE(fx::TrailPaletteColor(palettes, TrailPalette::kDistortion, 7));
}

TEST_CASE("A segment is drawn only at average depths 17 to 2047",
          "[bone-trail][F01417]") {
  const fx::BoneTrail trail = TrailOf(1, 0);
  for (const auto& [depth, drawn] :
       std::to_array<std::pair<std::int32_t, bool>>(
           {{16, false}, {17, true}, {0x7FF, true}, {0x800, false}})) {
    TestSegmentHost host;
    host.projection.depth = depth;
    CHECK(fx::DrawTrailSegment(trail, {.base = 2, .tip = 1}, host) ==
          (drawn ? fx::TrailSegmentDraw::kDrawn
                 : fx::TrailSegmentDraw::kOutsideDepth));
    CHECK(host.submitted.size() == (drawn ? 1U : 0U));
  }
}

TEST_CASE("A segment projects the older and newer edges' base then tip",
          "[bone-trail][F01417]") {
  const fx::BoneTrail trail = TrailOf(1, 0);
  TestSegmentHost host;
  host.projection.depth = 100;
  static_cast<void>(fx::DrawTrailSegment(trail, {.base = 2, .tip = 1}, host));
  REQUIRE(host.projected.size() == 1);
  CHECK(host.projected[0] == std::array{trail.previous.base, trail.current.base,
                                        trail.previous.tip, trail.current.tip});
}

TEST_CASE("A textured segment shades its texture by the weights over 8",
          "[bone-trail][F01417]") {
  TestSegmentHost host;
  host.projection = {
      .screens = {Point(10, 20), Point(30, 40), Point(50, 60), Point(70, 80)},
      .depth = 300};
  const fx::BoneTrail trail = TrailOf(2, 0);
  REQUIRE(fx::DrawTrailSegment(trail, {.base = 5, .tip = 3}, host) ==
          fx::TrailSegmentDraw::kDrawn);
  REQUIRE(host.submitted.size() == 1);
  const SubmittedQuad& drawn = host.submitted[0];
  CHECK_FALSE(drawn.displayed_origin_x);
  CHECK(drawn.depth == 300);
  CHECK(drawn.quad.screens == host.projection.screens);
  CHECK(drawn.quad.material.surface == fx::EffectSurface{});
  CHECK(drawn.quad.material.blend == VS::Render::BlendMode::kAdd);
  // Colour 2 is (30, 31, 32): the base corners take 5/8, the tips 3/8.
  const RingColor base{.r = 18, .g = 19, .b = 20};
  const RingColor tip{.r = 11, .g = 11, .b = 12};
  CHECK(drawn.quad.colors == std::array{base, base, tip, tip});
  CHECK(drawn.quad.uvs == std::array<RingUv, 4>{{{.u = 0x68, .v = 0x48},
                                                 {.u = 0x68, .v = 0x4F},
                                                 {.u = 0x87, .v = 0x48},
                                                 {.u = 0x87, .v = 0x4F}}});
}

TEST_CASE("Texture cells carry their u into v and colour 7 subtracts",
          "[bone-trail][F01417]") {
  TestSegmentHost host;
  host.projection.depth = 300;
  // Texture 14: row 2, column 4, at 0x4868 + 0x1400 + 160 = 0x5D08.
  REQUIRE(fx::DrawTrailSegment(TrailOf(7, 14), {.base = 1, .tip = 0}, host) ==
          fx::TrailSegmentDraw::kDrawn);
  REQUIRE(host.submitted.size() == 1);
  CHECK(host.submitted[0].quad.material.blend ==
        VS::Render::BlendMode::kSubtract);
  CHECK(host.submitted[0].quad.uvs ==
        std::array<RingUv, 4>{{{.u = 0x08, .v = 0x5D},
                               {.u = 0x08, .v = 0x64},
                               {.u = 0x27, .v = 0x5D},
                               {.u = 0x27, .v = 0x64}}});
  // Additive colour 9 reads distortion colour 1.
  host.submitted.clear();
  REQUIRE(fx::DrawTrailSegment(TrailOf(9, 0), {.base = 8, .tip = 8}, host) ==
          fx::TrailSegmentDraw::kDrawn);
  CHECK(host.submitted.at(0).quad.colors[0] ==
        RingColor{.r = 101, .g = 121, .b = 141});
}

TEST_CASE("A distortion segment maps the frame on display behind it",
          "[bone-trail][F01417][F01452]") {
  TestSegmentHost host;
  host.projection = {.screens = {Point(130, 20), Point(70, 40), Point(200, 250),
                                 Point(90, -4)},
                     .depth = 64};
  const fx::BoneTrail trail = TrailOf(1, fx::kDistortionTrailTexture);
  REQUIRE(fx::DrawTrailSegment(trail, {.base = 2, .tip = 1}, host) ==
          fx::TrailSegmentDraw::kDrawn);
  REQUIRE(host.submitted.size() == 1);
  const RingQuad& quad = host.submitted[0].quad;
  CHECK(host.submitted[0].displayed_origin_x == 64);
  // Distortion colour 1 is (101, 121, 141): times the weight, less 128,
  // wrapping in a byte.
  const RingColor base{.r = 74, .g = 114, .b = 154};
  const RingColor tip{.r = 229, .g = 249, .b = 13};
  CHECK(quad.colors == std::array{base, base, tip, tip});
  // The leftmost corner is 70, so the clamped U values start at 64.
  CHECK(quad.uvs == std::array<RingUv, 4>{{{.u = 68, .v = 22},
                                           {.u = 8, .v = 42},
                                           {.u = 138, .v = 252},
                                           {.u = 28, .v = 1}}});
  CHECK_FALSE(quad.material.semi_transparent);
}

TEST_CASE("Unknown colours draw nothing", "[bone-trail][F01417]") {
  TestSegmentHost host;
  host.projection.depth = 100;
  CHECK(fx::DrawTrailSegment(TrailOf(15, 0), {.base = 1, .tip = 1}, host) ==
        fx::TrailSegmentDraw::kUnknownColor);
  CHECK(fx::DrawTrailSegment(TrailOf(7, fx::kDistortionTrailTexture),
                             {.base = 1, .tip = 1},
                             host) == fx::TrailSegmentDraw::kUnknownColor);
  CHECK(host.submitted.empty());
}

TEST_CASE("A texel is clamped to 1..254 on each axis", "[bone-trail][F01451]") {
  CHECK(fx::ClampTrailTexturePoint(3, -2, Point(100, 50)) ==
        RingUv{.u = 103, .v = 48});
  CHECK(fx::ClampTrailTexturePoint(0, 0, Point(-5, 300)) ==
        RingUv{.u = 1, .v = 254});
  CHECK(fx::ClampTrailTexturePoint(-100, 10, Point(100, -20)) ==
        RingUv{.u = 1, .v = 1});

  std::uint16_t uv = 0xFFFF;
  fx::LiveClampTrailTexturePoint(3, -2, static_cast<int>(Point(100, 50)), &uv);
  CHECK(uv == (103 | (48 << 8)));
  fx::LiveClampTrailTexturePoint(0, 0, 0, nullptr);
}

TEST_CASE("The framebuffer page holds the leftmost corner up to x 320",
          "[bone-trail][F01452]") {
  RingQuad quad{
      .screens = {Point(400, 0), Point(500, 0), Point(330, 0), Point(900, 0)}};
  CHECK(fx::MapTrailFramebufferTexture(quad, 0, 0) == 320);
  CHECK(quad.uvs[2].u == 10);
  // A corner left of the screen selects page -1, as the original did.
  quad.screens[1] = Point(-10, 0);
  CHECK(fx::MapTrailFramebufferTexture(quad, 0, 0) == -64);
  CHECK(quad.uvs[1] == RingUv{.u = 54, .v = 1});
}

TEST_CASE("The live map returns a strip origin and changes only texels",
          "[bone-trail][F01452]") {
  RingQuad quad{.screens = {Point(130, 20), Point(70, 40), Point(200, 250),
                            Point(90, -4)}};
  const auto before = quad;
  CHECK(fx::MapTrailFramebufferTexture(quad, 2, 2) == 64);
  CHECK(quad.uvs ==
        std::array<RingUv, 4>{{{68, 22}, {8, 42}, {138, 252}, {28, 1}}});
  CHECK(quad.screens == before.screens);
  CHECK(quad.colors == before.colors);
  CHECK(quad.material == before.material);
  CHECK(VS::Content::ResolveModuleAddress(VS::Content::ModuleSymbols(),
                                          "BATTLE/BATTLE.PRG",
                                          0x800CF988u) == nullptr);
}

TEST_CASE("A started trail unpacks its parameter and a full heap refuses",
          "[bone-trail][F01418]") {
  TestTrailHost host;
  CHECK(Send(RendererCommand::kStart, 0x0812'0503, host));
  REQUIRE(host.trail);
  const fx::BoneTrail& trail = ReadTrail(host);
  CHECK(trail.config ==
        fx::BoneTrailConfig{
            .actor = 3, .bone = 5, .color = 2, .texture = 1, .life = 8});
  CHECK(trail.newest == 0);
  CHECK(trail.age == 0);

  TestTrailHost full;
  full.room = false;
  CHECK_FALSE(Send(RendererCommand::kStart, 0, full));
  CHECK(full.refusals == std::vector{std::pair{RendererCommand::kStart,
                                               fx::BoneTrailRefusal::kNoRoom}});
}

TEST_CASE("Unknown commands keep the trail and a stop frees it",
          "[bone-trail][F01418]") {
  TestTrailHost host;
  REQUIRE(Send(RendererCommand::kStart, 0xFF00'0000, host));
  // The fixed uint32_t underlying type permits unknown renderer commands.
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
  CHECK(Send(static_cast<RendererCommand>(0), 0, host));
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
  CHECK(Send(static_cast<RendererCommand>(5), 0, host));
  CHECK(host.trail);
  CHECK_FALSE(Send(RendererCommand::kStop, 0, host));
  CHECK_FALSE(host.trail);
  CHECK(host.releases == 1);
  CHECK(host.refusals.empty());
}

TEST_CASE("Ticks and fades without a trail are refused",
          "[bone-trail][F01418]") {
  TestTrailHost host;
  CHECK_FALSE(Send(RendererCommand::kUpdate, 0, host));
  CHECK_FALSE(Send(RendererCommand::kFade, 0, host));
  CHECK(host.refusals ==
        std::vector{
            std::pair{RendererCommand::kUpdate, fx::BoneTrailRefusal::kNoTrail},
            std::pair{RendererCommand::kFade, fx::BoneTrailRefusal::kNoTrail}});
  CHECK(host.sampled.empty());
}

TEST_CASE("A tick samples the bone's base then tip", "[bone-trail][F01418]") {
  TestTrailHost host;
  REQUIRE(Send(RendererCommand::kStart, 0xFF00'0904, host));
  CHECK(Tick(host, 1));
  REQUIRE(host.sampled.size() == 2);
  CHECK(host.sampled[0].actor == 4);
  CHECK(host.sampled[0].bone == 9);
  CHECK(host.sampled[0].endpoint == BoneEndpoint::kBase);
  CHECK(host.sampled[1].endpoint == BoneEndpoint::kTip);
}

TEST_CASE("Bone samples wrap the eight-entry trail history",
          "[bone-trail][F01418]") {
  TestTrailHost host;
  REQUIRE(Send(RendererCommand::kStart, 0xFF00'0904, host));
  CHECK(Tick(host, 9));
  REQUIRE(host.trail);
  const fx::BoneTrail& trail = ReadTrail(host);
  CHECK(trail.newest == 1);
  CHECK(trail.age == 9);
  CHECK(host.sampled.size() == 18);
  // The ninth sample replaced the first.
  CHECK(trail.history[1].base.x == 9 * 64);
  CHECK(trail.history[1].tip.y == 100);
  CHECK(trail.history[0].base.x == 8 * 64);
}

TEST_CASE("Trails wait for four samples before drawing",
          "[bone-trail][F01418]") {
  TestTrailHost host;
  REQUIRE(Send(RendererCommand::kStart, 0xFF00'0000, host));
  REQUIRE(Tick(host, 3));
  CHECK(host.drawn.empty());
  CHECK(host.views == 0);
}

TEST_CASE("The fourth trail sample draws three fading segments",
          "[bone-trail][F01418]") {
  TestTrailHost host;
  REQUIRE(Send(RendererCommand::kStart, 0xFF00'0000, host));
  REQUIRE(Tick(host, 3));
  REQUIRE(Tick(host, 1));
  CHECK(host.views == 1);
  REQUIRE(host.drawn.size() == 3);
  CHECK(host.drawn[0].weights == fx::TrailSegmentWeights{.base = 2, .tip = 1});
  CHECK(host.drawn[1].weights == fx::TrailSegmentWeights{.base = 1, .tip = 1});
  CHECK(host.drawn[2].weights == fx::TrailSegmentWeights{.base = 1, .tip = 0});
}

TEST_CASE("Trail segments join the Q12 Lagrange half samples",
          "[bone-trail][F01418]") {
  TestTrailHost host;
  REQUIRE(Send(RendererCommand::kStart, 0xFF00'0000, host));
  REQUIRE(Tick(host, 4));
  REQUIRE(host.drawn.size() == 3);
  // Samples run 64 units apart: the first segment runs from the newest
  // (sample 4) to halfway to the one before, then by half samples. The Q12
  // Lagrange weights at the newest and half-span phases round down one unit.
  CHECK(host.drawn[0].previous.base.x == (4 * 64) - 1);
  CHECK(host.drawn[0].current.base.x == (4 * 64) - 32 - 1);
  CHECK(host.drawn[1].current.base.x == 3 * 64);
  CHECK(host.drawn[2].current.base.x == (3 * 64) - 32);
  CHECK(host.drawn[2].current.tip.y == 100);
  for (std::size_t segment = 1; segment < host.drawn.size(); ++segment) {
    CHECK(host.drawn[segment].previous == host.drawn[segment - 1].current);
  }
}

TEST_CASE("Trails draw at most five history spans", "[bone-trail][F01418]") {
  TestTrailHost host;
  REQUIRE(Send(RendererCommand::kStart, 0xFF00'0000, host));
  REQUIRE(Tick(host, 4));
  for (const std::size_t expected : {5U, 7U, 9U, 11U, 11U}) {
    host.drawn.clear();
    REQUIRE(Tick(host, 1));
    REQUIRE(host.drawn.size() == expected);
  }
  CHECK(host.drawn.front().weights ==
        fx::TrailSegmentWeights{.base = 6, .tip = 5});
  CHECK(host.drawn.back().weights ==
        fx::TrailSegmentWeights{.base = 1, .tip = 0});
}

TEST_CASE("An expired trail wraps from zero to endless if ticked again",
          "[bone-trail][F01418]") {
  TestTrailHost host;
  REQUIRE(Send(RendererCommand::kStart, 0x0200'0000, host));
  REQUIRE(host.trail);
  const fx::BoneTrail& trail = ReadTrail(host);
  CHECK(Tick(host, 1));
  CHECK_FALSE(Tick(host, 1));
  CHECK(trail.config.life == 0);
  // The renderer would be detached; another tick wraps to 255, as before.
  CHECK(Tick(host, 1));
  CHECK(trail.config.life == 0xFF);
  CHECK(Tick(host, 3));
  CHECK(trail.config.life == 0xFF);
}

TEST_CASE("A fade gives an endless trail eight more ticks",
          "[bone-trail][F01418]") {
  TestTrailHost host;
  REQUIRE(Send(RendererCommand::kStart, 0xFF00'0000, host));
  REQUIRE(host.trail);
  const fx::BoneTrail& trail = ReadTrail(host);
  CHECK(Send(RendererCommand::kFade, 0, host));
  CHECK(trail.config.life == fx::kFadingTrailLife);
  CHECK(Tick(host, 7));
  CHECK_FALSE(Tick(host, 1));
  CHECK(trail.config.life == 0);
}

TEST_CASE("Trail requests pack an endless effect 54 at the origin",
          "[bone-trail][F01447][F00056]") {
  CHECK(fx::MakeBoneTrailRequest(0x1234, 0x1FF, 0x17, 0x2A) ==
        fx::BoneTrailRequest{.effect_id = 54,
                             .target_count = 1,
                             .other_count = 0,
                             .source_type = 5,
                             .target_type = 5,
                             .parameter = 0xFFA7'FF34});
  CHECK(fx::MakeWeaponTrailRequest(-1, 0x102) ==
        fx::BoneTrailRequest{.effect_id = 54,
                             .target_count = 1,
                             .other_count = 0,
                             .source_type = 5,
                             .target_type = 5,
                             .parameter = 0xFF00'02FF});
}

TEST_CASE("A fade walks every instance's renderers after each fade",
          "[bone-trail][F01448][F00057]") {
  TestChains chains;
  chains.chain.slots[1].behavior = kOther;
  fx::FadeBoneTrails(chains);
  // Slot 0's fade unlinked slot 1; instance 1 still followed.
  CHECK(chains.faded ==
        std::vector{&chains.chain.slots[0], &chains.chain.slots[2]});
  chains.faded.clear();
  chains.chain.slots[0].behavior = kOther;
  fx::FadeWeaponTrails(chains);
  CHECK(chains.faded == std::vector{&chains.chain.slots[2]});
}

// An action abandoned on its first track frame leaves a trail instance whose
// script attaches the trail on its next frame (#626).
TEST_CASE("An abandon ends the trails attached and those yet to attach",
          "[bone-trail][issue-626]") {
  TestChains chains;
  auto& [other, pending] = chains.chain.instances;
  other.context.effect_id = 12;
  other.context.parameter = static_cast<std::int32_t>(0xFF00'0000U);
  pending.context.effect_id = fx::kBoneTrailEffectId;
  pending.context.parameter =
      static_cast<std::int32_t>(fx::MakeWeaponTrailRequest(3, 2).parameter);
  pending.context.renderer = nullptr;
  fx::EndBoneTrails(chains);
  CHECK(chains.faded == std::vector{&chains.chain.slots[0]});
  CHECK(static_cast<std::uint32_t>(other.context.parameter) == 0xFF00'0000U);
  const fx::BoneTrailConfig ending = fx::BoneTrailConfig::Unpack(
      static_cast<std::uint32_t>(pending.context.parameter));
  CHECK(ending == fx::BoneTrailConfig{.actor = 3,
                                      .bone = 2,
                                      .color = 0,
                                      .texture = 0,
                                      .life = fx::kFadingTrailLife});
}

TEST_CASE("The live fade commands only the secondary bone trails",
          "[bone-trail][F01448][F00057][F01418]") {
  TestChain chain;
  chain.slots[1].behavior = kOther;
  fx::LiveEffectInstance* const saved = fx::secondaryInstances;
  fx::secondaryInstances = chain.instances.data();
  otherRendererCalls = 0;
  fx::LiveFadeBoneTrails();
  CHECK(chain.trails[0].config.life == fx::kFadingTrailLife);
  CHECK(chain.trails[1].config.life == fx::kEndlessTrailLife);
  CHECK(chain.trails[2].config.life == fx::kFadingTrailLife);
  chain.trails[2].config.life = 1;
  fx::LiveFadeWeaponTrails();
  CHECK(chain.trails[2].config.life == fx::kFadingTrailLife);
  fx::secondaryInstances = saved;
  CHECK(otherRendererCalls == 0);
}

TEST_CASE("The live renderer refuses a missing trail or command",
          "[bone-trail][F01418]") {
  using VS::test_support::RunBehavior;
  const VS::test_support::FrameProjectionProbe independent;
  fx::LiveRendererSlot slot{};
  slot.behavior = kBoneTrail;
  CHECK_FALSE(RunBehavior("BATTLE.BoneTrail", slot, 2, 0));
  CHECK_FALSE(RunBehavior("BATTLE.BoneTrail", slot, 3, 0));
  CHECK_FALSE(RunBehavior("BATTLE.BoneTrail", slot, 0, 0));
  CHECK_FALSE(RunBehavior("BATTLE.BoneTrail", slot, 4, 0));
  CHECK(slot.state.Empty());
  fx::LiveDrawTrailSegment(nullptr, 1, 1);
  independent.Check();
}
