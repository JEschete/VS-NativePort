#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <span>
#include <stdexcept>
#include <string_view>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Core/Gte.hpp"
#include "Core/Math/MatrixLive.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Effects/AnalyzeGrid.hpp"
#include "Effects/AnalyzeGridLive.hpp"
#include "Effects/Package.hpp"
#include "Effects/PackageExtents.hpp"
#include "Effects/Particles.hpp"
#include "Effects/PurgeTables.hpp"
#include "Effects/Runtime.hpp"
#include "Legacy/Psx.hpp"
#include "Render/Camera.hpp"
#include "Render/Display.hpp"
#include "Render/Frame.hpp"
#include "Render/FrameProjection.hpp"
#include "Render/Render.hpp"
#include "Render/UiPrimitives.hpp"
#include "TestSupport/EffectBehaviors.hpp"
#include "TestSupport/LiveGteState.hpp"

using VS::Core::Math::MATRIX;
using VS::test_support::ReleaseTestState;
using VS::test_support::RunBehavior;
using VS::test_support::SetProjectionDistance;
using VS::test_support::SetScreenOffset;

namespace {
namespace effects = VS::Effects;
namespace memory = VS::Core::Memory;
namespace math = VS::Core::Math;
namespace gte = VS::Core::Gte;
namespace grid = effects::Templates;
constexpr std::size_t kPrimitiveWords = 0x20000 / sizeof(std::uint32_t);
constexpr std::size_t kOrderingWords = 0x2088 / sizeof(std::uint32_t);
constexpr std::size_t kSceneOffset = 32;
constexpr std::uint32_t kInitialLink = 0xC4000007;

VS::Effects::LiveParticleEmitterScratch& Emitter() {
  return VS::Effects::EmitterWorkspace();
}

struct Definitions {
  std::uint32_t reserved{};
  std::array<VS::Effects::LiveParticleDefinition, 2> entries{};
};
static_assert(offsetof(Definitions, entries) == 4);

class LiveGrid {
 public:
  LiveGrid() {
    VS::Effects::package = &package;
    VS::Effects::currentInstance = &instance;
    effects::ForgetLivePackageExtents();
    package.particle_definitions =
        reinterpret_cast<effects::LiveParticleDefinitionTable*>(&definitions);
    effects::RecordLiveParticleDefinitions(
        std::as_bytes(std::span{&definitions, 1}));
    definitions.entries[1].pair_ranges[3][0] = 37;
    definitions.entries[1].pair_ranges[3][2] = 19;
    VS::Render::frameBuf = 0;
    VS::Render::nearClip = 0;
    VS::Render::legacyPrimitiveBuffers[0] = primitives.data();
    VS::Render::legacyOrderingTables[0] = ordering.data();
    VS::Render::FrameScratchpad().primitive_cursor = primitives.data();
    VS::Render::FrameScratchpad().ordering_table =
        ordering.data() + kSceneOffset;
    VS::Render::FrameScratchpad().view_matrix = MATRIX{};
    for (std::size_t axis = 0; axis < 3; ++axis) {
      VS::Render::FrameScratchpad().view_matrix.m[axis][axis] = 4096;
    }
    VS::Render::FrameScratchpad().view_matrix.t[2] = 400;
    ordering.fill(kInitialLink);
    VS::Core::Gte::Reset();
    SetProjectionDistance(256);
    SetScreenOffset(160, 120);
  }
  ~LiveGrid() {
    ReleaseTestState(slot);
    VS::Effects::package = &package;
    effects::ForgetLivePackageExtents();
    VS::Effects::package = saved_package_;
    VS::Effects::currentInstance = saved_instance_;
    VS::Effects::actionRequest = saved_request_;
    VS::Render::frameBuf = saved_frame_buf_;
    VS::Render::nearClip = saved_near_clip_;
    VS::Render::FrameScratchpad() = saved_frame_;
    Emitter() = saved_emitter_;
    VS::Render::legacyPrimitiveBuffers[0] = saved_primitives_;
    VS::Render::legacyOrderingTables[0] = saved_ordering_;
    VS::test_support::SetProjection(saved_projection_);
  }
  LiveGrid(const LiveGrid&) = delete;
  LiveGrid& operator=(const LiveGrid&) = delete;
  LiveGrid(LiveGrid&&) = delete;
  LiveGrid& operator=(LiveGrid&&) = delete;

  effects::AnalyzeGridState& State() {
    const auto capacity = memory::LivePayloadCapacity(slot.state.Payload());
    auto* state = slot.state.As<effects::AnalyzeGridState>();
    if (state == nullptr || !capacity.has_value() ||
        *capacity < sizeof(effects::AnalyzeGridState)) {
      throw std::logic_error("grid test has no complete state");
    }
    return *state;
  }

  std::array<std::byte, 4096> arena{};
  memory::ScopedLiveGameHeap heap{arena};
  Definitions definitions{};
  VS::Effects::LiveEffectPackage package{};
  VS::Effects::LiveEffectInstance instance{};
  VS::Effects::LiveRendererSlot slot{};
  std::array<std::uint32_t, kPrimitiveWords> primitives{};
  std::array<std::uint32_t, kOrderingWords> ordering{};

 private:
  VS::Effects::LiveEffectPackage* saved_package_ = VS::Effects::package;
  VS::Effects::LiveEffectInstance* saved_instance_ =
      VS::Effects::currentInstance;
  VS::Effects::LiveActionEffectRequest saved_request_ =
      VS::Effects::actionRequest;
  int saved_frame_buf_ = VS::Render::frameBuf;
  int saved_near_clip_ = VS::Render::nearClip;
  VS::Render::FrameScratch saved_frame_ = VS::Render::FrameScratchpad();
  VS::Effects::LiveParticleEmitterScratch saved_emitter_ = Emitter();
  void* saved_primitives_ = VS::Render::legacyPrimitiveBuffers[0];
  void* saved_ordering_ = VS::Render::legacyOrderingTables[0];
  math::PerspectiveProjection saved_projection_ =
      VS::Render::LiveFrameProjection();
};

void SeedIndependentGridView() {
  MATRIX matrix{};
  math::StoreTransform(matrix, math::TranslationTransform({19, 23, 123}));
  gte::SetRotMatrix(&matrix);
  gte::SetTransMatrix(&matrix);
  const gte::SVECTOR input{2, 3, 7, 0};
  gte::LoadV0(&input);
  gte::Rtps();
}

void CheckIndependentGridView() {
  gte::Word depth = 0;
  gte::StoreSz3Otz(&depth);
  CHECK(depth == 32);
  gte::SVECTOR ir{};
  gte::StoreIr(&ir);
  CHECK(math::PositionOf(ir) == math::Position3{21, 26, 130});
  gte::Rtv0Tr();
  gte::VECTOR mac{};
  gte::StoreLvnl(&mac);
  CHECK(math::VectorOf(mac) == math::Vec3{21, 26, 130});
}

std::array<grid::RingProjection, grid::kGridPoints> ReferenceGridPoints(
    const MATRIX& view) {
  gte::SetRotMatrix(&view);
  gte::SetTransMatrix(&view);
  std::array<grid::RingProjection, grid::kGridPoints> points{};
  for (std::size_t row = 0; row < grid::kGridLines; ++row) {
    for (std::size_t column = 0; column < grid::kGridLines; ++column) {
      gte::SVECTOR point{
          static_cast<std::int16_t>(23 + 10 * (static_cast<int>(column) - 4)),
          -17, static_cast<std::int16_t>(31 + 20 * (static_cast<int>(row) - 4)),
          0};
      gte::Word screen = 0, cue = 0, flags = 0;
      const auto depth = gte::RotTransPers(&point, &screen, &cue, &flags);
      points[row * grid::kGridLines + column] = {
          static_cast<std::uint32_t>(screen), static_cast<std::int32_t>(depth)};
    }
  }
  return points;
}

void CheckGridPackets(
    LiveGrid& live,
    const std::array<grid::RingProjection, grid::kGridPoints>& points) {
  std::size_t offset = 0;
  std::map<int, const void*> last;
  for (std::size_t row = 0; row < 8; ++row) {
    for (std::size_t column = 0; column < 8; ++column) {
      const std::size_t first = row * grid::kGridLines + column;
      const std::array corners{first, first + 1, first + grid::kGridLines,
                               first + grid::kGridLines + 1};
      grid::GridQuad quad{.color = {128, 128, 128},
                          .clut = live.State().clut,
                          .tpage = live.State().tpage};
      int total = 0;
      for (std::size_t corner = 0; corner < corners.size(); ++corner) {
        const auto& point = points[corners[corner]];
        quad.screens[corner] = point.screen;
        total += point.depth;
        quad.uvs[corner] = {
            static_cast<std::uint8_t>((column + (corner & 1)) * 8),
            static_cast<std::uint8_t>((row + (corner >> 1)) * 4)};
      }
      const int depth = total / 4 - 3;
      if (!grid::SurfaceDepthVisible(depth, 12)) continue;
      const auto expected = grid::EncodeGridPacket(quad);
      const auto actual =
          std::span(live.primitives).subspan(offset, expected.size());
      CHECK(std::ranges::equal(actual.subspan(1),
                               std::span(expected).subspan(1)));
      last[depth] = live.primitives.data() + offset;
      offset += expected.size();
    }
  }
  CHECK(VS::Render::FrameScratchpad().primitive_cursor ==
        live.primitives.data() + offset);
  for (const auto& [depth, packet] : last) {
    CHECK(VS::Legacy::nextPrim(live.ordering.data() + kSceneOffset + depth) ==
          packet);
  }
}

void CheckLiveLifecycle(std::string_view entry) {
  LiveGrid live;
  REQUIRE(RunBehavior(entry, live.slot, 1, 0x0102));
  CHECK(live.State().u == 37);
  void* allocation = live.slot.state.Payload();
  live.State().age = 99;
  REQUIRE(RunBehavior(entry, live.slot, 1, 0x0102));
  CHECK(live.slot.state.Payload() == allocation);
  CHECK(live.State().age == 0);
  REQUIRE(RunBehavior(entry, live.slot, 3, 0));
  CHECK(live.State().lifetime == 1);
  CHECK_FALSE(RunBehavior(entry, live.slot, 2, 0));
  CHECK(live.State().lifetime == 0);
}

void CheckLiveCleanup(std::string_view entry) {
  LiveGrid live;
  REQUIRE(RunBehavior(entry, live.slot, 1, 0));
  void* allocation = live.slot.state.Payload();
  CHECK_FALSE(RunBehavior(entry, live.slot, 4, 0));
  CHECK(live.slot.state.Payload() == allocation);
  CHECK(memory::LivePayloadCapacity(allocation).has_value());
  // EffectInstancesLive::LiveRendererChain::Free owns both allocations.
  live.slot.state.Release();
  CHECK_FALSE(memory::LivePayloadCapacity(allocation).has_value());
  CHECK_FALSE(RunBehavior(entry, live.slot, 2, 0));
  CHECK_FALSE(RunBehavior(entry, live.slot, 3, 0));
}

void CheckLiveUnknownCommands(std::string_view entry) {
  const unsigned int command = GENERATE(0U, 5U, 0xFFFFFFFFU);
  LiveGrid live;
  CHECK_FALSE(RunBehavior(entry, live.slot, command, 0));
  CHECK(live.slot.state.Empty());
  REQUIRE(RunBehavior(entry, live.slot, 1, 5));
  const auto before = live.State();
  CHECK_FALSE(RunBehavior(entry, live.slot, command, 0));
  CHECK(live.State() == before);
  CHECK(VS::Render::FrameScratchpad().primitive_cursor ==
        live.primitives.data());
}

void CheckLiveRefusals(std::string_view entry) {
  const int failure = GENERATE(0, 1, 2, 3, 4);
  LiveGrid live;
  REQUIRE(RunBehavior(entry, live.slot, 1, 0x0105));
  const auto before = live.State();
  if (failure == 0) {
    VS::Effects::package = nullptr;
  } else if (failure == 1) {
    VS::Effects::currentInstance = nullptr;
  } else if (failure == 2) {
    live.definitions.entries[1].transform_index = 255;
  } else if (failure == 3) {
    live.definitions.entries[1].position_curve = 1;
  } else {
    effects::ForgetLivePackageExtents();
  }
  SeedIndependentGridView();
  CHECK_FALSE(RunBehavior(entry, live.slot, 2, 0));
  CheckIndependentGridView();
  CHECK(live.State() == before);
  CHECK(VS::Render::FrameScratchpad().primitive_cursor ==
        live.primitives.data());
}

void CheckLiveCreateRefusals(std::string_view entry) {
  LiveGrid live;
  CHECK_FALSE(RunBehavior(entry, live.slot, 1, 0x0201));
  CHECK(live.slot.state.Empty());
  std::array<std::byte, 32> exhausted_arena{};
  memory::ScopedLiveGameHeap exhausted(exhausted_arena);
  CHECK_FALSE(RunBehavior(entry, live.slot, 1, 1));
  CHECK(live.slot.state.Empty());
}

void CheckLiveStateExtent(std::string_view entry) {
  LiveGrid live;
  effects::AnalyzeGridState outside_heap{};
  live.slot.state.Adopt(&outside_heap);
  CHECK_FALSE(RunBehavior(entry, live.slot, 2, 0));
  CHECK_FALSE(RunBehavior(entry, live.slot, 3, 0));
  CHECK_FALSE(RunBehavior(entry, live.slot, 1, 0));
  live.slot.state.Adopt(static_cast<effects::AnalyzeGridState*>(
      memory::AllocateLiveFromHighEnd(1)));
  REQUIRE_FALSE(live.slot.state.Empty());
  CHECK_FALSE(RunBehavior(entry, live.slot, 2, 0));
  CHECK_FALSE(RunBehavior(entry, live.slot, 1, 0));
  live.slot.state.Release();
  live.slot.state.Adopt(static_cast<std::uint32_t*>(
      memory::AllocateLiveFromHighEnd(sizeof(effects::AnalyzeGridState))));
  REQUIRE_FALSE(live.slot.state.Empty());
  CHECK_FALSE(RunBehavior(entry, live.slot, 2, 0));
  CHECK_FALSE(RunBehavior(entry, live.slot, 1, 0));
}

void CheckLiveDrawCapacity(std::string_view entry) {
  const int capacity = GENERATE(0, 1, 2);
  LiveGrid live;
  REQUIRE(RunBehavior(entry, live.slot, 1, 0));
  if (capacity == 1) {
    VS::Render::FrameScratchpad().primitive_cursor =
        live.primitives.data() + live.primitives.size() - 1;
  } else if (capacity == 2) {
    VS::Render::legacyOrderingTables[0] = nullptr;
  }
  void* before = VS::Render::FrameScratchpad().primitive_cursor;
  SeedIndependentGridView();
  REQUIRE(RunBehavior(entry, live.slot, 2, 0));
  CheckIndependentGridView();
  CHECK(live.State().age == 1);
  if (capacity != 0) {
    CHECK(VS::Render::FrameScratchpad().primitive_cursor == before);
    CHECK(live.ordering[kSceneOffset + 100] == kInitialLink);
  } else {
    CHECK(VS::Render::FrameScratchpad().primitive_cursor ==
          live.primitives.data() + 64 * effects::Templates::kGridPacketWords);
    CHECK((live.ordering[kSceneOffset + 100] & 0xFF000000U) ==
          (kInitialLink & 0xFF000000U));
    CHECK(live.primitives[2] == 0x2E808080U);
  }
}
}  // namespace

TEST_CASE("Analyze grids preserve packets and independent projection state",
          "[effects-analyze-grid][analyze-grid-explicit-projection]") {
  const auto* entry = GENERATE("PLG005.AnalyzeGrid", "PLG054.AnalyzeGrid",
                               "PLG055.AnalyzeGrid", "PLG074.AnalyzeGrid");
  const bool effect_view = GENERATE(false, true);
  const int distance = GENERATE(0, 256, 65535);
  LiveGrid live;
  auto& definition = live.definitions.entries[0];
  definition.flags = effect_view ? grid::kRingEffectView : 0;
  definition.position_range = {23, 23, -17, -17, 31, 31};
  definition.extent_range = {10, 10, 20, 20, -3, -3};
  definition.pair_ranges[0][0] = 64;
  definition.pair_ranges[0][2] = 32;
  REQUIRE(RunBehavior(entry, live.slot, 1, 0));
  auto& camera = VS::Render::FrameScratchpad().view_matrix;
  auto& attached = live.instance.transforms[0].view;
  math::StoreMatrix(camera, math::BuildRotationXyz({.x = 512}));
  math::StoreMatrix(attached, math::BuildRotationXyz({.x = -256}));
  SetProjectionDistance(distance);
  VS::Render::nearClip = 12;
  for (const int translation : {0, 400, 9000}) {
    camera.t[2] = translation;
    attached.t[2] = translation + 64;
    VS::Render::FrameScratchpad().primitive_cursor = live.primitives.data();
    live.ordering.fill(kInitialLink);
    const auto expected = ReferenceGridPoints(effect_view ? attached : camera);
    SeedIndependentGridView();
    REQUIRE(RunBehavior(entry, live.slot, 2, 0));
    CheckIndependentGridView();
    CheckGridPackets(live, expected);
  }
}

TEST_CASE("F01893 Live Analyze resets and expires its own slot",
          "[effects-analyze-grid][F01893][live]") {
  CheckLiveLifecycle("PLG005.AnalyzeGrid");
}
TEST_CASE("F01893 Live Analyze leaves deallocation to the renderer owner",
          "[effects-analyze-grid][F01893][live]") {
  CheckLiveCleanup("PLG005.AnalyzeGrid");
}
TEST_CASE("F01893 Live Analyze refuses unknown commands",
          "[effects-analyze-grid][F01893][live]") {
  CheckLiveUnknownCommands("PLG005.AnalyzeGrid");
}
TEST_CASE("F01893 Live Analyze refuses missing or stale tick inputs",
          "[effects-analyze-grid][F01893][live]") {
  CheckLiveRefusals("PLG005.AnalyzeGrid");
}
TEST_CASE(
    "F01893 Live Analyze refuses invalid definitions and allocation failure",
    "[effects-analyze-grid][F01893][live]") {
  CheckLiveCreateRefusals("PLG005.AnalyzeGrid");
}
TEST_CASE("F01893 Live Analyze validates state extents",
          "[effects-analyze-grid][F01893][live]") {
  CheckLiveStateExtent("PLG005.AnalyzeGrid");
}
TEST_CASE("F01893 Live Analyze draws only within frame capacity",
          "[effects-analyze-grid][F01893][live]") {
  CheckLiveDrawCapacity("PLG005.AnalyzeGrid");
}

TEST_CASE("F01926 Live Analyze resets and expires its own slot",
          "[effects-analyze-grid][F01926][live]") {
  CheckLiveLifecycle("PLG054.AnalyzeGrid");
}
TEST_CASE("F01926 Live Analyze leaves deallocation to the renderer owner",
          "[effects-analyze-grid][F01926][live]") {
  CheckLiveCleanup("PLG054.AnalyzeGrid");
}
TEST_CASE("F01926 Live Analyze refuses unknown commands",
          "[effects-analyze-grid][F01926][live]") {
  CheckLiveUnknownCommands("PLG054.AnalyzeGrid");
}
TEST_CASE("F01926 Live Analyze refuses missing or stale tick inputs",
          "[effects-analyze-grid][F01926][live]") {
  CheckLiveRefusals("PLG054.AnalyzeGrid");
}
TEST_CASE(
    "F01926 Live Analyze refuses invalid definitions and allocation failure",
    "[effects-analyze-grid][F01926][live]") {
  CheckLiveCreateRefusals("PLG054.AnalyzeGrid");
}
TEST_CASE("F01926 Live Analyze validates state extents",
          "[effects-analyze-grid][F01926][live]") {
  CheckLiveStateExtent("PLG054.AnalyzeGrid");
}
TEST_CASE("F01926 Live Analyze draws only within frame capacity",
          "[effects-analyze-grid][F01926][live]") {
  CheckLiveDrawCapacity("PLG054.AnalyzeGrid");
}

TEST_CASE("F01928 Live Analyze resets and expires its own slot",
          "[effects-analyze-grid][F01928][live]") {
  CheckLiveLifecycle("PLG055.AnalyzeGrid");
}
TEST_CASE("F01928 Live Analyze leaves deallocation to the renderer owner",
          "[effects-analyze-grid][F01928][live]") {
  CheckLiveCleanup("PLG055.AnalyzeGrid");
}
TEST_CASE("F01928 Live Analyze refuses unknown commands",
          "[effects-analyze-grid][F01928][live]") {
  CheckLiveUnknownCommands("PLG055.AnalyzeGrid");
}
TEST_CASE("F01928 Live Analyze refuses missing or stale tick inputs",
          "[effects-analyze-grid][F01928][live]") {
  CheckLiveRefusals("PLG055.AnalyzeGrid");
}
TEST_CASE(
    "F01928 Live Analyze refuses invalid definitions and allocation failure",
    "[effects-analyze-grid][F01928][live]") {
  CheckLiveCreateRefusals("PLG055.AnalyzeGrid");
}
TEST_CASE("F01928 Live Analyze validates state extents",
          "[effects-analyze-grid][F01928][live]") {
  CheckLiveStateExtent("PLG055.AnalyzeGrid");
}
TEST_CASE("F01928 Live Analyze draws only within frame capacity",
          "[effects-analyze-grid][F01928][live]") {
  CheckLiveDrawCapacity("PLG055.AnalyzeGrid");
}

TEST_CASE("F01996 Live Analyze resets and expires its own slot",
          "[effects-analyze-grid][F01996][live]") {
  CheckLiveLifecycle("PLG074.AnalyzeGrid");
}
TEST_CASE("F01996 Live Analyze leaves deallocation to the renderer owner",
          "[effects-analyze-grid][F01996][live]") {
  CheckLiveCleanup("PLG074.AnalyzeGrid");
}
TEST_CASE("F01996 Live Analyze refuses unknown commands",
          "[effects-analyze-grid][F01996][live]") {
  CheckLiveUnknownCommands("PLG074.AnalyzeGrid");
}
TEST_CASE("F01996 Live Analyze refuses missing or stale tick inputs",
          "[effects-analyze-grid][F01996][live]") {
  CheckLiveRefusals("PLG074.AnalyzeGrid");
}
TEST_CASE(
    "F01996 Live Analyze refuses invalid definitions and allocation failure",
    "[effects-analyze-grid][F01996][live]") {
  CheckLiveCreateRefusals("PLG074.AnalyzeGrid");
}
TEST_CASE("F01996 Live Analyze validates state extents",
          "[effects-analyze-grid][F01996][live]") {
  CheckLiveStateExtent("PLG074.AnalyzeGrid");
}
TEST_CASE("F01996 Live Analyze draws only within frame capacity",
          "[effects-analyze-grid][F01996][live]") {
  CheckLiveDrawCapacity("PLG074.AnalyzeGrid");
}

TEST_CASE("Analyze plugin dispatch retains overlay lifecycle bindings",
          "[effects-analyze-grid][integration]") {
  struct Binding {
    std::size_t index;
    std::string_view entry;
  };
  constexpr std::array<Binding, 4> kBindings{{
      {0, "PLG005.AnalyzeGrid"},
      {16, "PLG054.AnalyzeGrid"},
      {18, "PLG055.AnalyzeGrid"},
      {91, "PLG074.AnalyzeGrid"},
  }};
  for (const auto& binding : kBindings) {
    CAPTURE(binding.index);
    REQUIRE(VS::Effects::kEffectEntryPoints[binding.index] == binding.entry);
    CheckLiveLifecycle(VS::Effects::kEffectEntryPoints[binding.index]);
  }
}
