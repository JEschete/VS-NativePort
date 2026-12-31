#include <algorithm>
#include <array>
#include <cstdint>
#include <deque>
#include <format>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Core/Math/MatrixLive.hpp"
#include "Core/RandomLive.hpp"
#include "Effects/WeatherPool.hpp"
#include "Effects/WeatherPoolLiveSupport.hpp"
#include "Effects/WeatherRender.hpp"
#include "Effects/WeatherRenderLive.hpp"
#include "Field/Background.hpp"
#include "Field/BackgroundLiveState.hpp"
#include "Field/EnvironmentLiveState.hpp"
#include "Field/RoomRenderingLiveState.hpp"
#include "Legacy/Psx.hpp"
#include "Render/Display.hpp"
#include "Render/Frame.hpp"
#include "Render/FrameDrawListProbe.hpp"
#include "Render/FrameProjection.hpp"
#include "Render/PageSpace.hpp"
#include "Render/Render.hpp"
#include "State/Timers.hpp"
#include "TestSupport/LiveProjection.hpp"
#include "TestSupport/RoomInstances.hpp"

namespace {
namespace fx = VS::Effects;
namespace math = VS::Core::Math;
namespace field = VS::Field;
namespace render = VS::Render;
using VS::Field::WeatherArea;
using Calls = std::vector<std::string>;
using Words = std::vector<std::uint32_t>;

template <typename Value>
Value Pop(std::deque<Value>& values) {
  if (values.empty()) return Value{};
  Value value = values.front();
  values.pop_front();
  return value;
}

class FakePoolHost final : public fx::WeatherPoolHost {
 public:
  explicit FakePoolHost(Calls& calls) : calls_(calls) {}

  [[nodiscard]] std::int32_t Random() override {
    calls_.emplace_back("Random");
    return Pop(randoms);
  }
  [[nodiscard]] std::int32_t Sine(std::int32_t angle) override {
    calls_.push_back(std::format("Sine {}", angle));
    return Pop(trig);
  }
  [[nodiscard]] std::int32_t Cosine(std::int32_t angle) override {
    calls_.push_back(std::format("Cosine {}", angle));
    return Pop(trig);
  }
  [[nodiscard]] VS::Field::WeatherParticlesId AllocateParticles(
      std::int32_t /*bytes*/) override {
    return VS::Field::WeatherParticlesId::kNone;
  }
  void FreeParticles(VS::Field::WeatherParticlesId /*particles*/) override {}
  void SetRoomWeather(std::int32_t /*kind*/) override {}

  std::deque<std::int32_t> randoms;
  std::deque<std::int32_t> trig;

 private:
  Calls& calls_;
};

struct Submitted {
  std::int32_t slot = 0;
  render::DrawPolygon draw;
};

class FakeRenderHost : public fx::WeatherRenderHost {
 public:
  explicit FakeRenderHost(Calls& calls) : calls_(calls) {}

  void BeginProjection() override { calls_.emplace_back("Begin"); }
  [[nodiscard]] fx::WeatherProjection Project(
      const fx::WeatherPoint& point) override {
    calls_.push_back(
        std::format("Project {} {} {}", point.x, point.y, point.z));
    return Pop(projections);
  }
  [[nodiscard]] fx::WeatherQuadProjection ProjectQuad(
      const std::array<fx::WeatherPoint, fx::kWeatherQuadCorners>& corners)
      override {
    std::string call = "Quad";
    for (const fx::WeatherPoint& corner : corners) {
      call += std::format(" {} {} {}", corner.x, corner.y, corner.z);
    }
    calls_.push_back(std::move(call));
    return Pop(quads);
  }
  [[nodiscard]] fx::WeatherTransform Transform(
      const fx::WeatherPoint& point) override {
    calls_.push_back(
        std::format("Transform {} {} {}", point.x, point.y, point.z));
    return Pop(transforms);
  }
  [[nodiscard]] std::optional<std::uint8_t> CollisionSurface(
      std::int32_t tile_x, std::int32_t tile_z) override {
    calls_.push_back(std::format("Surface {} {}", tile_x, tile_z));
    return surface;
  }
  [[nodiscard]] std::int32_t FloorHeight(std::int16_t x,
                                         std::int16_t z) override {
    calls_.push_back(std::format("Floor {} {}", x, z));
    return floor;
  }
  void SubmitSplash(std::uint32_t depth,
                    VS::Render::DrawPolygon splash) override {
    splashes.emplace_back(depth, splash);
  }
  void Submit(std::int32_t slot, const render::DrawPolygon& draw) override {
    calls_.push_back(std::format("Submit {}", slot));
    submitted.push_back({slot, draw});
  }

  std::deque<fx::WeatherProjection> projections;
  std::deque<fx::WeatherQuadProjection> quads;
  std::deque<fx::WeatherTransform> transforms;
  std::optional<std::uint8_t> surface;
  std::int32_t floor = 0;
  std::vector<Submitted> submitted;
  std::vector<std::pair<std::uint32_t, VS::Render::DrawPolygon>> splashes;

 private:
  Calls& calls_;
};

struct Hosts {
  Calls calls;
  FakePoolHost pool{calls};
  FakeRenderHost render{calls};
};

constexpr fx::WeatherProjection Projected(std::int16_t x, std::int16_t y,
                                          std::int32_t depth) {
  return {.screen = {.x = x, .y = y}, .depth = depth};
}

constexpr fx::WeatherFrame Running(std::int32_t tick_speed,
                                   fx::WeatherVelocity velocity = {}) {
  return {.paused = false, .tick_speed = tick_speed, .velocity = velocity};
}

constexpr fx::WeatherFrame kPaused{.paused = true, .tick_speed = 4};

void CheckTile(const Submitted& submitted, int depth, int x, int y, int size,
               std::uint8_t brightness, render::BlendMode blend) {
  const auto& draw = submitted.draw;
  CHECK(submitted.slot == depth);
  CHECK(draw.material ==
        render::DrawMaterial{.semi_transparent = true, .solid_blend = blend});
  REQUIRE(draw.corner_count == 4);
  for (std::size_t i = 0; i < draw.corners.size(); ++i) {
    CHECK(draw.corners.at(i) ==
          render::DrawCorner{static_cast<std::int16_t>(x + (i % 2 ? size : 0)),
                             static_cast<std::int16_t>(y + (i >= 2 ? size : 0)),
                             brightness, brightness, brightness});
  }
}

fx::WeatherScreenPoint WeatherScreen(std::int32_t screen) {
  return {static_cast<std::int16_t>(screen),
          static_cast<std::int16_t>(static_cast<std::uint32_t>(screen) >> 16)};
}

class ReferenceRenderHost final : public FakeRenderHost {
 public:
  using FakeRenderHost::FakeRenderHost;

  void BeginProjection() override {
    view_ = render::FrameScratchpad().view_matrix;
  }
  fx::WeatherProjection Project(const fx::WeatherPoint& point) override {
    const auto vertex =
        VS::test_support::ProjectThrough(view_, {point.x, point.y, point.z});
    return {WeatherScreen(vertex.PackedScreen()), vertex.QuarterDepth()};
  }
  fx::WeatherQuadProjection ProjectQuad(
      const std::array<fx::WeatherPoint, fx::kWeatherQuadCorners>& corners)
      override {
    std::array<math::Position3, fx::kWeatherQuadCorners> vertices{};
    std::ranges::transform(corners, vertices.begin(),
                           [](const fx::WeatherPoint& point) {
                             return math::Position3{point.x, point.y, point.z};
                           });
    const auto projected =
        VS::test_support::ProjectQuadThrough(view_, vertices);
    fx::WeatherQuadProjection result;
    result.depth = projected.last_quarter_depth;
    std::ranges::transform(projected.screens, result.screens.begin(),
                           WeatherScreen);
    return result;
  }
  fx::WeatherTransform Transform(const fx::WeatherPoint& point) override {
    const auto transformed = VS::test_support::RotateTranslateThrough(
        view_, {point.x, point.y, point.z});
    return {transformed.x, transformed.y, transformed.z};
  }

 private:
  math::MATRIX view_{};
};

struct LiveWeatherFixture {
  render::FrameScratch saved_frame = render::FrameScratchpad();
  math::PerspectiveProjection saved_projection =
      VS::Render::LiveFrameProjection();
  fx::WeatherPoolState saved_state = fx::weather_live::LoadState();
  field::WeatherParticleRecord* saved_particles = field::weatherParticles;
  fx::WeatherVelocity saved_velocity{field::weatherParameters[0],
                                     field::weatherParameters[1],
                                     field::weatherParameters[2]};
  math::VECTOR saved_reference = field::backgroundReferenceVectors[0];
  decltype(field::areRoomUpdatesPaused) saved_pause =
      field::areRoomUpdatesPaused;
  decltype(VS::State::tickSpeed) saved_ticks = VS::State::tickSpeed;
  std::uint32_t saved_random = VS::Core::BiosRand().State();
  int saved_framebuffer = render::frameBuf;
  void* saved_buffer = render::legacyPrimitiveBuffers[0];
  void* saved_table = render::legacyOrderingTables[0];
  void* saved_overlay = render::legacyCurrentOrderingTable;
  VS::test_support::ScopedRoomInstance room;
  std::array<field::WeatherParticleRecord, fx::kWeatherParticleCapacity>
      particles{};
  Words storage = Words(0x20000 / sizeof(std::uint32_t));
  Words ordering = Words(0x2088 / sizeof(std::uint32_t));
  const WeatherArea area{.extent_x = 4096, .extent_z = 4096};
  const fx::WeatherVelocity velocity{4, 8, -2};

  LiveWeatherFixture() {
    room.Room().gameplay.environment.emplace();
    room.Instance().weather_area = area;
    field::weatherParticles = particles.data();
    field::weatherParameters[0] = velocity.x;
    field::weatherParameters[1] = velocity.y;
    field::weatherParameters[2] = velocity.z;
    field::backgroundReferenceVectors[0] = {0x00050003, 7, 0, 0};
    field::areRoomUpdatesPaused = 0;
    VS::State::tickSpeed = 2;
    render::frameBuf = 0;
    render::legacyPrimitiveBuffers[0] = storage.data();
    render::legacyOrderingTables[0] = ordering.data();
    render::legacyCurrentOrderingTable = ordering.data();
    render::packetScratch.ordering_table = ordering.data() + 18;
    VS::test_support::SetProjectionDistance(256);
    VS::test_support::SetScreenOffset(160, 120);
    const math::Transform3 view{math::BuildRotationXyz({512, 0, 0}),
                                {0, 0, 512}};
    math::StoreTransform(render::FrameScratchpad().view_matrix, view);
    ResetDraw(false);
  }
  ~LiveWeatherFixture() {
    static_cast<void>(render::GameFrameDrawList().Abandon());
    render::FrameScratchpad() = saved_frame;
    render::frameBuf = saved_framebuffer;
    render::legacyPrimitiveBuffers[0] = saved_buffer;
    render::legacyOrderingTables[0] = saved_table;
    render::legacyCurrentOrderingTable = saved_overlay;
    field::weatherParticles = saved_particles;
    fx::weather_live::StoreState(saved_state);
    field::weatherParameters[0] = saved_velocity.x;
    field::weatherParameters[1] = saved_velocity.y;
    field::weatherParameters[2] = saved_velocity.z;
    field::backgroundReferenceVectors[0] = saved_reference;
    field::areRoomUpdatesPaused = saved_pause;
    VS::State::tickSpeed = saved_ticks;
    VS::Core::BiosRand().Seed(saved_random);
    VS::test_support::SetProjection(saved_projection);
  }
  void ResetDraw(bool landed) {
    particles.fill({});
    particles[0] = {{32, -100, 512, 22},
                    12,
                    34,
                    static_cast<std::uint8_t>(landed),
                    2,
                    0,
                    11};
    particles[1] = {{64, -50, 384, 23},
                    56,
                    78,
                    static_cast<std::uint8_t>(landed),
                    3,
                    0,
                    12};
    fx::weather_live::StoreState(
        {.particle_count = 2,
         .particle_capacity = static_cast<std::int16_t>(particles.size()),
         .kind = 1,
         .screen_fade = 16});
    VS::Core::BiosRand().Seed(495);
    render::packetScratch.primitive_cursor = storage.data();
    VS::Legacy::ClearOTagR(ordering.data(), static_cast<int>(ordering.size()));
    auto& list = render::GameFrameDrawList();
    static_cast<void>(list.Abandon());
    REQUIRE(list.OpenField(18, ordering.size()));
  }
  fx::WeatherFrame Frame() const {
    return {.paused = field::areRoomUpdatesPaused != 0,
            .tick_speed = VS::State::tickSpeed,
            .velocity = velocity};
  }
};

enum class WeatherDraw { kRain, kEmber, kSnow, kScreen };

bool DrawReferenceWeather(WeatherDraw draw, LiveWeatherFixture& fixture,
                          ReferenceRenderHost& render,
                          fx::WeatherPoolState& state,
                          std::span<fx::WeatherParticle> particles) {
  fx::weather_live::PoolHost pool;
  switch (draw) {
    case WeatherDraw::kRain:
      return fx::DrawRainParticles(pool, render, fixture.Frame(), particles,
                                   state.particle_count, fixture.area);
    case WeatherDraw::kEmber:
      return fx::DrawRisingEmberParticles(pool, render, fixture.Frame(),
                                          particles, state.particle_count,
                                          fixture.area);
    case WeatherDraw::kSnow:
      return fx::DrawSnowParticles(pool, render, fixture.Frame(), particles,
                                   state.particle_count, fixture.area);
    case WeatherDraw::kScreen:
      return fx::DrawScreenWeatherParticles(pool, render, fixture.Frame(),
                                            {3, 5, 7}, state, particles);
  }
  throw std::logic_error("Unknown weather test draw");
}

void DrawLiveWeather(WeatherDraw draw) {
  switch (draw) {
    case WeatherDraw::kRain:
      fx::LiveDrawRainParticles();
      break;
    case WeatherDraw::kEmber:
      fx::LiveDrawRisingEmberParticles();
      break;
    case WeatherDraw::kSnow:
      fx::LiveDrawSnowParticles();
      break;
    case WeatherDraw::kScreen:
      fx::LiveDrawScreenWeatherParticles();
      break;
  }
}

void CheckWeatherDraws(const LiveWeatherFixture& fixture,
                       const std::vector<Submitted>& submitted) {
  const auto items = render_tests::ListedItems();
  std::size_t index = 0;
  for (const auto& expected : submitted) {
    constexpr int kSceneStart = 18;
    if (expected.slot < 0 || static_cast<std::size_t>(expected.slot) >=
                                 fixture.ordering.size() - kSceneStart) {
      continue;
    }
    REQUIRE(index < items.size());
    CHECK(items.at(index).slot ==
          static_cast<std::size_t>(kSceneStart + expected.slot));
    CHECK(items.at(index).polygon == expected.draw);
    ++index;
  }
  CHECK(items.size() == index);
  CHECK(std::ranges::all_of(fixture.storage,
                            [](auto word) { return word == 0; }));
}

void CheckLiveWeatherDraw(WeatherDraw draw, LiveWeatherFixture& fixture) {
  Calls calls;
  ReferenceRenderHost reference(calls);
  auto particles = fx::weather_live::LoadParticles(fixture.particles);
  auto state = fx::weather_live::LoadState();
  REQUIRE(DrawReferenceWeather(draw, fixture, reference, state, particles));
  const auto expected_random = VS::Core::BiosRand().State();
  VS::Core::BiosRand().Seed(495);
  const VS::test_support::FrameViewProbe independent;
  const auto ordering = fixture.ordering;
  DrawLiveWeather(draw);
  CHECK(fx::weather_live::LoadParticles(fixture.particles) == particles);
  CHECK(fx::weather_live::LoadState() == state);
  CHECK(VS::Core::BiosRand().State() == expected_random);
  CheckWeatherDraws(fixture, reference.submitted);
  CHECK(fixture.ordering == ordering);
  independent.Check();
}
}  // namespace

TEST_CASE("Live weather draws preserve packets and independent transforms",
          "[weather-render][weather-explicit-projection]") {
  LiveWeatherFixture fixture;
  const auto draw = GENERATE(WeatherDraw::kRain, WeatherDraw::kEmber,
                             WeatherDraw::kSnow, WeatherDraw::kScreen);
  const auto distance = GENERATE(0, 256, 65535);
  const bool landed = GENERATE(false, true);
  field::areRoomUpdatesPaused = GENERATE(0, 1);
  VS::test_support::SetProjectionDistance(distance);
  for (const int translation : {512, 1536}) {
    CAPTURE(draw, distance, landed, translation);
    fixture.ResetDraw(landed);
    render::FrameScratchpad().view_matrix.t[2] = translation;
    CheckLiveWeatherDraw(draw, fixture);
  }
}

TEST_CASE("Live weather refusals preserve independent transforms",
          "[weather-render][weather-explicit-projection]") {
  enum class Refusal { kNoBuffer, kNoArea, kFull };
  LiveWeatherFixture fixture;
  const auto refusal =
      GENERATE(Refusal::kNoBuffer, Refusal::kNoArea, Refusal::kFull);
  if (refusal == Refusal::kNoBuffer) field::weatherParticles = nullptr;
  if (refusal == Refusal::kNoArea) {
    fixture.room.Room().gameplay.environment.reset();
  }
  if (refusal == Refusal::kFull) {
    render_tests::LeaveDrawCapacity(0);
  }
  const VS::test_support::FrameViewProbe independent;
  const auto before = render::FieldDrawCount();
  const auto storage = fixture.storage;
  const auto ordering = fixture.ordering;
  DrawLiveWeather(refusal == Refusal::kNoArea ? WeatherDraw::kEmber
                                              : WeatherDraw::kRain);
  CHECK(render::FieldDrawCount() == before);
  CHECK(fixture.storage == storage);
  CHECK(fixture.ordering == ordering);
  independent.Check();
}

TEST_CASE("Rain draws a streak back along the velocity after its ticks",
          "[weather-render]") {
  Hosts hosts;
  std::vector<fx::WeatherParticle> particles{
      {.x = 100, .y = -500, .z = 200, .fall_shift = 0}};
  hosts.render.projections = {Projected(50, 60, 300), Projected(40, 45, 7)};

  CHECK(fx::DrawRainParticles(hosts.pool, hosts.render,
                              Running(5, {.x = 3, .y = 10, .z = -4}), particles,
                              1, std::nullopt));
  CHECK(hosts.calls == Calls{"Begin", "Project 106 -480 192",
                             "Project 103 -490 196", "Submit 300"});
  REQUIRE(hosts.render.submitted.size() == 1);
  const auto& line = hosts.render.submitted.front().draw;
  CHECK(line.material ==
        render::DrawMaterial{.gouraud = true,
                             .semi_transparent = true,
                             .solid_blend = render::BlendMode::kAddQuarter});
  CHECK(line.corner_count == 2);
  CHECK(line.corners[0] == render::DrawCorner{50, 60, 96, 96, 128});
  CHECK(line.corners[1] == render::DrawCorner{40, 45, 32, 32, 100});
  CHECK(particles[0].fall_shift == 0);
}

TEST_CASE("Rain in the side band draws without changing particle advancement",
          "[weather-render][aspect]") {
  auto run = [](int side) {
    Hosts hosts;
    std::vector<fx::WeatherParticle> particles{{.x = 100, .y = -500, .z = 200}};
    hosts.render.projections = {Projected(-20, 60, 300), Projected(-25, 45, 7)};
    auto frame = Running(5, {.x = 3, .y = 10, .z = -4});
    frame.side = side;
    REQUIRE(fx::DrawRainParticles(hosts.pool, hosts.render, frame, particles, 1,
                                  std::nullopt));
    CHECK(hosts.render.submitted.size() == (side ? 1 : 0));
    return particles.front();
  };
  const auto base = run(0);
  CHECK(run(53) == base);
}

TEST_CASE("Rain shifts the fall by the low five bits of the fall shift",
          "[weather-render]") {
  Hosts hosts;
  std::vector<fx::WeatherParticle> particles{
      {.x = 100, .y = -500, .z = 200, .fall_shift = 33}};
  hosts.render.projections = {Projected(1000, 60, 300)};
  hosts.pool.randoms = {5, 6, 7, 8};

  CHECK(fx::DrawRainParticles(hosts.pool, hosts.render,
                              Running(2, {.x = 3, .y = 10, .z = -4}), particles,
                              1, std::nullopt));
  CHECK(hosts.calls[1] == "Project 100 -480 200");
  // Off the guard band: respawned over the open area.
  CHECK(particles[0] ==
        fx::WeatherParticle{
            .x = 5, .y = -2553, .z = 6, .fall_shift = 2, .speed = 8});
  CHECK(hosts.render.submitted.empty());
}

// Two drops paused: the first in range but too near to draw and above the
// floor, the second (odd) below it.
struct RainLandingRun {
  explicit RainLandingRun(std::uint8_t surface) {
    hosts.render.projections = {Projected(10, 10, 2), Projected(50, 60, 100),
                                Projected(0, 0, 0)};
    hosts.render.floor = 0x4123;
    hosts.render.surface = surface;
    hosts.pool.randoms = {1, 2, 3, 4};
    fitted = fx::DrawRainParticles(hosts.pool, hosts.render, kPaused, particles,
                                   2, std::nullopt);
  }

  Hosts hosts;
  std::vector<fx::WeatherParticle> particles{{.y = -5, .fall_shift = 2},
                                             {.x = -300, .y = 40, .z = 700}};
  bool fitted = false;
};

TEST_CASE("Rain splashes an odd drop at the floor's 15-bit height",
          "[weather-render]") {
  const RainLandingRun run(3);
  CHECK(run.fitted);
  CHECK(run.particles[1].has_landed == 1);
  CHECK(run.particles[1].y == 0x4123 - 0x8000);
  CHECK(run.hosts.calls.back() == "Floor -300 700");
  CHECK(run.hosts.calls[run.hosts.calls.size() - 2] == "Surface -2 5");
  CHECK(run.particles[0].fall_shift == 2);
  CHECK(run.particles[0].y == -5);
}

TEST_CASE("Rain respawns a drop landing on the no-floor surface",
          "[weather-render]") {
  const RainLandingRun run(31);
  CHECK(run.fitted);
  CHECK(run.particles[1].has_landed == 0);
  CHECK(run.particles[1].y == 3 - 2560);
  CHECK(run.hosts.calls.back() == "Random");
  CHECK(run.particles[0].y == -5);
}

// A splash on its fifth frame, drawn at depth `depth`.
struct RainSplashRun {
  RainSplashRun(const fx::WeatherFrame& frame, std::uint8_t sway_phase,
                std::int32_t depth) {
    particles[0].sway_phase = sway_phase;
    hosts.render.quads = {
        {.screens = {{{1, 2}, {3, 4}, {5, 6}, {7, 8}}}, .depth = depth}};
    hosts.pool.randoms = {1, 2, 3, 4};
    fitted = fx::DrawRainParticles(hosts.pool, hosts.render, frame, particles,
                                   1, std::nullopt);
  }

  Hosts hosts;
  std::vector<fx::WeatherParticle> particles{{.y = 10, .has_landed = 1}};
  bool fitted = false;
};

TEST_CASE("Rain splash frames advance by half the tick speed",
          "[weather-render]") {
  const RainSplashRun run(Running(4), 5, 100);
  CHECK(run.fitted);
  CHECK(run.hosts.calls[1] == "Quad -24 10 -24 24 10 -24 -24 10 24 24 10 24");
  REQUIRE(run.hosts.render.splashes.size() == 1);
  const auto& [depth, splash] = run.hosts.render.splashes.front();
  CHECK(depth == 36);
  CHECK(splash == VS::Render::DrawPolygon{
                      .material = {.textured = true, .semi_transparent = true},
                      .corner_count = 4,
                      .corners = {{{1, 2, 128, 128, 128, 32, 192},
                                   {3, 4, 128, 128, 128, 48, 192},
                                   {5, 6, 128, 128, 128, 32, 208},
                                   {7, 8, 128, 128, 128, 48, 208}}}});
  CHECK(run.hosts.render.submitted.empty());
  CHECK(run.particles[0].sway_phase == 7);
  CHECK(run.particles[0].has_landed == 1);
}

TEST_CASE("Rain splash past its frames respawns after drawing",
          "[weather-render]") {
  const RainSplashRun run(kPaused, 9, 100);
  CHECK(run.hosts.render.splashes.size() == 1);
  CHECK(run.particles[0].has_landed == 0);
  CHECK(run.particles[0].sway_phase == 0);
}

TEST_CASE("Rain splash at the near plane respawns undrawn",
          "[weather-render]") {
  const RainSplashRun run(kPaused, 5, 64);
  CHECK(run.hosts.render.splashes.empty());
  CHECK(run.hosts.render.submitted.empty());
  CHECK(run.particles[0].has_landed == 0);
}

TEST_CASE("Ember respawn draws four randoms over the weather area",
          "[weather-render]") {
  Hosts hosts;
  hosts.pool.randoms = {123, 77, -700, 0x1F};
  const fx::WeatherParticle marked{.pad = 1,
                                   .screen_x = 2,
                                   .screen_y = 3,
                                   .has_landed = 4,
                                   .sway_phase = 5,
                                   .fall_shift = 6,
                                   .speed = 7};
  // A zero extent leaves the random value, as the R3000's DIV does.
  CHECK(fx::ResetRisingEmberParticle(hosts.pool, marked,
                                     WeatherArea{.origin_x = 100,
                                                 .origin_z = 200,
                                                 .extent_x = 50,
                                                 .extent_z = 0}) ==
        fx::WeatherParticle{.x = 123,
                            .y = 324,
                            .z = 277,
                            .pad = 1,
                            .screen_x = 2,
                            .screen_y = 3,
                            .has_landed = 0,
                            .sway_phase = 5,
                            .fall_shift = 6,
                            .speed = 23});
  CHECK(hosts.calls.size() == 4);
}

TEST_CASE("Ember spawn sets the pool and refuses more than the storage",
          "[weather-render]") {
  Hosts hosts;
  fx::WeatherPoolState state{};
  std::vector<fx::WeatherParticle> particles(2);
  CHECK_FALSE(fx::InitializeRisingEmberParticles(
      hosts.pool, state, particles, WeatherArea{.extent_x = 10, .extent_z = 10},
      3, 0x105));
  CHECK(state == fx::WeatherPoolState{
                     .particle_count = 3, .particle_capacity = 3, .kind = 5});
  CHECK(hosts.calls.size() == 8);
  CHECK(particles[1].speed == 8);
}

TEST_CASE("Embers rise and draw a flame to the point 192 below",
          "[weather-render]") {
  Hosts hosts;
  const WeatherArea area{.extent_x = 10, .extent_z = 10};
  std::vector<fx::WeatherParticle> particles{
      {.x = 1, .y = 100, .z = 2, .speed = 10}, {.has_landed = 1}};
  hosts.render.projections = {Projected(100, 100, 200),
                              Projected(132, 164, 5000)};

  CHECK(fx::DrawRisingEmberParticles(hosts.pool, hosts.render, Running(3),
                                     particles, 2, area));
  CHECK(hosts.calls ==
        Calls{"Begin", "Project 1 70 2", "Project 1 262 2", "Submit 5000"});
  CHECK(particles[0].y == 70);
  REQUIRE(hosts.render.submitted.size() == 1);
  const auto& flame = hosts.render.submitted.front().draw;
  CHECK(flame.material ==
        render::DrawMaterial{.gouraud = true,
                             .semi_transparent = true,
                             .solid_blend = render::BlendMode::kAdd});
  CHECK(flame.corner_count == 4);
  CHECK(flame.corners ==
        std::array<render::DrawCorner, 4>{{{103, 101, 32, 8, 32},
                                           {100, 100, 192, 64, 64},
                                           {132, 164, 0, 0, 0},
                                           {99, 103, 32, 8, 32}}});
}

TEST_CASE("Embers above the ceiling respawn and near embers are not drawn",
          "[weather-render]") {
  Hosts hosts;
  const WeatherArea area{.extent_x = 10, .extent_z = 10};
  std::vector<fx::WeatherParticle> particles{{.y = -1000, .speed = 10}};
  hosts.pool.randoms = {3, 4, 5, 6};
  hosts.render.projections = {Projected(100, 100, 64)};

  CHECK(fx::DrawRisingEmberParticles(hosts.pool, hosts.render, Running(3),
                                     particles, 1, area));
  CHECK(particles[0].y == 5 + 512);
  CHECK(particles[0].speed == 14);
  CHECK(hosts.render.submitted.empty());
}

TEST_CASE("Snow drifts with a random speed and a sway", "[weather-render]") {
  Hosts hosts;
  std::vector<fx::WeatherParticle> particles{{.y = -100, .speed = 20}};
  hosts.render.projections = {Projected(0, 0, 2)};
  const fx::WeatherVelocity velocity{.x = 16, .y = 8, .z = -24};

  SECTION("a still flake drifts at a quarter of the sway") {
    hosts.pool.randoms = {9, 0x81};
    hosts.pool.trig = {1024, 2048};
    CHECK(fx::DrawSnowParticles(hosts.pool, hosts.render, Running(2, velocity),
                                particles, 1, std::nullopt));
    CHECK(hosts.calls == Calls{"Begin", "Random", "Sine 704", "Cosine 704",
                               "Random", "Project 3 -99 -5"});
    CHECK(particles[0].sway_phase == 0);
    CHECK(particles[0].speed == 22);
  }
  SECTION("a swaying flake ends its sway after 32 ticks") {
    particles[0].sway_phase = 32;
    hosts.pool.randoms = {7};
    hosts.pool.trig = {512, 0, 1024};
    CHECK(fx::DrawSnowParticles(hosts.pool, hosts.render, Running(2, velocity),
                                particles, 1, std::nullopt));
    CHECK(hosts.calls == Calls{"Begin", "Random", "Sine 640", "Cosine 640",
                               "Sine 2048", "Project 3 -101 -3"});
    CHECK(particles[0].sway_phase == 0);
  }
}

TEST_CASE("Snow draws a flake pair and settles odd flakes",
          "[weather-render]") {
  Hosts hosts;
  std::vector<fx::WeatherParticle> particles{
      {.y = -10, .fall_shift = 2}, {.x = 5, .y = 30, .z = 6, .fall_shift = 2}};
  hosts.render.projections = {Projected(0, 0, 2048), Projected(100, 100, 50)};
  hosts.pool.randoms = {1, 2, 3, 4};
  hosts.pool.trig = {640, 1280};
  hosts.render.floor = 0x8010;

  CHECK(fx::DrawSnowParticles(hosts.pool, hosts.render, kPaused, particles, 2,
                              std::nullopt));
  // The first flake is beyond the far plane and respawns.
  CHECK(particles[0].y == 3 - 2560);
  REQUIRE(hosts.render.submitted.size() == 2);
  CheckTile(hosts.render.submitted[0], 50, 100, 100, 2, 255,
            render::BlendMode::kAddQuarter);
  CheckTile(hosts.render.submitted[1], 50, 110, 80, 1, 255,
            render::BlendMode::kAddQuarter);
  CHECK(particles[1].has_landed == 1);
  CHECK(particles[1].y == 0x10);
  CHECK(hosts.calls.back() == "Floor 5 6");
}

TEST_CASE("Settled snow fades out over its frames", "[weather-render]") {
  Hosts hosts;
  std::vector<fx::WeatherParticle> particles{
      {.y = 10, .has_landed = 1, .sway_phase = 3}};
  hosts.render.projections = {Projected(20, 30, 40)};
  hosts.pool.randoms = {1, 2, 3, 4};

  CHECK(fx::DrawSnowParticles(hosts.pool, hosts.render, Running(10), particles,
                              1, std::nullopt));
  REQUIRE(hosts.render.submitted.size() == 1);
  CheckTile(hosts.render.submitted[0], 40, 20, 30, 2, 80,
            render::BlendMode::kAddQuarter);
  // Three plus five frames is past the fourth: respawned.
  CHECK(particles[0].has_landed == 0);
  CHECK(particles[0].y == 3 - 2560);
}

struct ScreenTrailRun {
  Hosts hosts;
  fx::WeatherPoolState state{.particle_count = 1, .screen_fade = 4};
  std::vector<fx::WeatherParticle> particles{
      {.x = 200, .y = 60, .z = -768, .screen_x = 150, .screen_y = 100}};
  bool fitted = fx::DrawScreenWeatherParticles(
      hosts.pool, hosts.render, Running(1), {.x = 1, .y = 2, .z = 3}, state,
      particles);
};

TEST_CASE("Screen weather divides like the R3000 and wraps its fade",
          "[weather-render]") {
  const ScreenTrailRun run;
  CHECK(run.fitted);
  CHECK(run.hosts.calls[1] == "Transform 1 2 3");
  // The fade steps down past zero, as the byte does.
  CHECK(run.state.screen_fade == 252);
  CHECK(run.particles[0].screen_x == 159);
  CHECK(run.particles[0].screen_y == 121);
}

TEST_CASE("Screen weather draws a fading trail of tiles", "[weather-render]") {
  const ScreenTrailRun run;
  const std::vector<Submitted>& submitted = run.hosts.render.submitted;
  REQUIRE(submitted.size() == 3);
  CheckTile(submitted[0], 4, 159, 121, 1, 35, render::BlendMode::kAdd);
  CheckTile(submitted[1], 4, 150, 100, 1, 17, render::BlendMode::kAdd);
  CheckTile(submitted[2], 4, 141, 79, 1, 8, render::BlendMode::kAdd);
}

TEST_CASE("Screen weather drifts by the transformed velocity and wraps",
          "[weather-render]") {
  Hosts hosts;
  fx::WeatherPoolState state{.particle_count = 1};
  std::vector<fx::WeatherParticle> particles{{.x = 318, .y = 1, .z = 300}};
  hosts.render.transforms = {{.x = 8, .y = 16, .z = -8},
                             {.x = 40, .y = 0, .z = 8}};
  hosts.pool.randoms = {7, 1};

  CHECK(fx::DrawScreenWeatherParticles(
      hosts.pool, hosts.render, Running(2, {.x = 4, .y = 5, .z = 6}),
      {.x = 1, .y = 2, .z = 3}, state, particles));
  CHECK(hosts.calls[2] == "Transform 4 5 6");
  CHECK(particles[0].x == 2);
  CHECK(particles[0].y == 239);
  CHECK(particles[0].z == (302 & 0xFF));
}

TEST_CASE("Screen weather fade eases in while paused", "[weather-render]") {
  Hosts hosts;
  std::vector<fx::WeatherParticle> particles;
  fx::WeatherPoolState state{.screen_fade = 90};
  CHECK(fx::DrawScreenWeatherParticles(hosts.pool, hosts.render, kPaused, {},
                                       state, particles));
  CHECK(state.screen_fade == 98);
  CHECK(fx::DrawScreenWeatherParticles(hosts.pool, hosts.render, kPaused, {},
                                       state, particles));
  CHECK(state.screen_fade == 98);
}

TEST_CASE("Weather draws refuse counts beyond the storage",
          "[weather-render]") {
  Hosts hosts;
  std::vector<fx::WeatherParticle> particles{{.y = -10, .fall_shift = 2}};
  hosts.render.projections = {Projected(0, 0, 2)};
  CHECK_FALSE(fx::DrawRainParticles(hosts.pool, hosts.render, kPaused,
                                    particles, 2, std::nullopt));
  CHECK(hosts.calls == Calls{"Begin", "Project 0 -10 0"});
}
