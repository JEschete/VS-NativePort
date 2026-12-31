#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Audio/TickTimer.hpp"
#include "Core/FrameClock.hpp"
#include "Core/FrameTiming.hpp"
#include "Core/Log.hpp"
#include "Core/Math/Distance.hpp"
#include "Core/Math/InterpolationLive.hpp"
#include "Core/Math/Matrix.hpp"
#include "Core/Math/MatrixLive.hpp"
#include "Core/Math/Projection.hpp"
#include "Core/Math/Records.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Core/Math/VectorLive.hpp"
#include "Core/Random.hpp"
#include "Core/RandomLive.hpp"
#include "Core/Runtime.hpp"
#include "Core/RuntimeLive.hpp"
#include "Core/Sha256.hpp"
#include "Core/String/GameText.hpp"
#include "Core/String/GameTextLive.hpp"
#include "Legacy/Psx.hpp"
#include "Platform/LogicalTicks.hpp"

using VS::Core::Math::MATRIX;
using VS::Core::Math::SVECTOR;
using VS::Core::Math::VECTOR;

using VS::i32;
using VS::u64;
namespace Core = VS::Core;
namespace tick_timer = VS::Audio::tick_timer;

TEST_CASE("Empty runtime handlers change nothing and trace ignored diagnostics",
          "[core]") {
  static_assert(noexcept(Core::IgnoreCall()));
  static_assert(noexcept(Core::ReturnZero()));
  static_assert(noexcept(Core::IdleInstruction()));
  static_assert(noexcept(Core::NoOperation()));
  static_assert(noexcept(Core::IgnoreCallback()));
  static_assert(noexcept(Core::IgnoreLiveActorCallback(nullptr)));
  Core::IgnoreCall();
  Core::IdleInstruction();
  Core::NoOperation();
  Core::IgnoreCallback();
  Core::IgnoreLiveActorCallback(nullptr);
  CHECK(Core::ReturnZero() == 0);

  struct LogScope {
    Core::LogObserver previous = Core::SetLogObserver({});
    ~LogScope() {
      Core::SetLogObserver(std::move(previous));
      Core::SetLogLevel(Core::LogLevel::Info);
      Core::SetLogChannels("*");
    }
  } scope;
  std::vector<std::string> traced;
  Core::SetLogLevel(Core::LogLevel::Trace);
  REQUIRE(Core::SetLogChannels("diagnostic"));
  Core::SetLogObserver([&traced](const Core::LogRecord& record) {
    traced.emplace_back(record.message);
  });
  Core::IgnoreDiagnostic(0x66, 7);
  Core::IgnoreDiagnostic(0xA3, -1);
  REQUIRE(traced.size() == 2);
  CHECK(traced[0] == "retail error report 0x66 (7) ignored");
  CHECK(traced[1] == "retail error report 0xa3 (-1) ignored");
}

namespace {
template <typename VectorType>
void CheckVectorComponents(const VectorType& actual,
                           const VectorType& expected) {
  CHECK(actual.vx == expected.vx);
  CHECK(actual.vy == expected.vy);
  CHECK(actual.vz == expected.vz);
  CHECK(actual.pad == expected.pad);
}

void CheckRotationDiagonal(const MATRIX& matrix, int x, int y, int z) {
  const std::array<int, 9> actual{
      matrix.m[0][0], matrix.m[0][1], matrix.m[0][2],
      matrix.m[1][0], matrix.m[1][1], matrix.m[1][2],
      matrix.m[2][0], matrix.m[2][1], matrix.m[2][2]};
  const std::array<int, 9> expected{x, 0, 0, 0, y, 0, 0, 0, z};
  CHECK(actual == expected);
}

struct OriginalRandomState {
  decltype(std::to_array(VS::Core::randomShuffleTable)) table =
      std::to_array(VS::Core::randomShuffleTable);
  int index = VS::Core::randomShuffleIndex;
  unsigned int seed = VS::Core::BiosRand().State();
  unsigned int interface_state = VS::Core::interfaceRandomState;

  ~OriginalRandomState() {
    std::copy(table.begin(), table.end(), VS::Core::randomShuffleTable);
    VS::Core::randomShuffleIndex = index;
    VS::Core::SeedBiosRand(seed);
    VS::Core::interfaceRandomState = interface_state;
  }
};
}  // namespace

TEST_CASE("AI distances preserve signed GTE components and vertical offsets",
          "[core][math][distance]") {
  using Core::Math::Position3;
  using Core::Math::SquaredDistanceWithHeightOffsets;
  using Core::Math::SquaredVectorLength;
  STATIC_REQUIRE(noexcept(SquaredVectorLength(0, 0, 0)));
  STATIC_REQUIRE(std::is_same_v<decltype(SquaredDistanceWithHeightOffsets(
                                    Position3{}, Position3{}, 0, 0)),
                                std::int32_t>);
  struct LengthCase {
    int x;
    int y;
    int z;
    std::uint32_t expected;
  };
  for (const auto& [x, y, z, expected] : std::array<LengthCase, 4>{{
           {-3, 4, 12, 169},
           {0x10003, 0x10004, -0x1000C, 169},
           {-32768, -32768, -32768, 0xC0000000u},
           {32768, 0, 0, 0x40000000u},
       }}) {
    CHECK(SquaredVectorLength(x, y, z) == expected);
  }
  struct DistanceCase {
    Position3 source;
    Position3 target;
    int source_height;
    int target_height;
    std::int32_t expected;
  };
  const Position3 near{10, 20, 30};
  const Position3 far{13, 24, 30};
  // Height-raised components keep the 16-bit GTE reduction, and three maximal
  // deltas wrap the 32-bit sum and read back as signed.
  for (const auto& [source, target, source_height, target_height, expected] :
       std::array<DistanceCase, 5>{{
           {near, far, 0, 0, 25},
           {near, far, 9, 3, 13},
           {far, near, 3, 9, 13},
           {Position3{}, Position3{}, 0x10000, 0, 0},
           {Position3{-32768, -32768, -32768}, Position3{}, 0, 0,
            std::bit_cast<std::int32_t>(0xC0000000u)},
       }}) {
    CHECK(SquaredDistanceWithHeightOffsets(source, target, source_height,
                                           target_height) == expected);
  }
}

TEST_CASE("Vector-like records convert to positions without aliasing",
          "[core][math][distance]") {
  struct HalfwordVector {
    std::int16_t vx;
    std::int16_t vy;
    std::int16_t vz;
    std::int16_t pad;
  };
  constexpr HalfwordVector kVector{-32768, 7, 32767, 99};
  constexpr auto kFromRecord = Core::Math::PositionOf(kVector);
  STATIC_REQUIRE(kFromRecord.x == -32768);
  STATIC_REQUIRE(kFromRecord.y == 7);
  STATIC_REQUIRE(kFromRecord.z == 32767);
  constexpr std::int16_t kHalfwords[3] = {1, -2, 3};
  constexpr auto kFromArray = Core::Math::PositionOf(kHalfwords);
  STATIC_REQUIRE(kFromArray.x == 1);
  STATIC_REQUIRE(kFromArray.y == -2);
  STATIC_REQUIRE(kFromArray.z == 3);
  // dx = 32769 reduces to -32767 as a GTE halfword.
  CHECK(Core::Math::SquaredDistanceWithHeightOffsets(
            Core::Math::PositionOf(kHalfwords), kFromRecord, 0, 0) ==
        32767 * 32767 + 81 + 32764 * 32764);
}

TEST_CASE("Rand15 reproduces the BIOS rand() sequence for seed 1",
          "[core][random]") {
  Core::Rand15 r(1);
  CHECK(r.Next() == 16838);
  CHECK(r.Next() == 5758);
  CHECK(r.Next() == 10113);
  CHECK(r.Next() == 17515);
}

TEST_CASE("Random::Next stays in range and is deterministic",
          "[core][random]") {
  Core::Random a;
  Core::Random b;
  for (int i = 0; i < 10000; ++i) {
    const i32 max = 1 + (i % 300);
    const i32 va = a.Next(max);
    REQUIRE(va >= 0);
    REQUIRE(va < max);
    REQUIRE(va == b.Next(max));
  }
}

TEST_CASE("Random::Reset restarts the sequence", "[core][random]") {
  Core::Random a;
  const i32 first = a.Next(1000);
  a.Next(1000);
  a.Reset();
  CHECK(a.Next(1000) == first);
}

TEST_CASE("FrameClock advances at NTSC field rate", "[core][clock]") {
  Core::FrameClock c;
  CHECK(c.AdvanceTo(16'683'334) == 1);
  CHECK(c.AdvanceTo(16'683'334) == 0);
  CHECK(c.AdvanceTo(1'016'683'334) == 4);  // stall: capped, backlog dropped
  CHECK(c.AdvanceTo(1'016'683'334) == 0);
  CHECK(c.Ticks() == 5);
}

TEST_CASE("Display cadence cannot change the exact field count",
          "[core][clock][cadence]") {
  constexpr u64 kSecond = 1'000'000'000;
  for (const u64 hz : {30, 60, 75, 90, 120, 144, 165, 240}) {
    CAPTURE(hz);
    Core::FrameClock clock;
    for (u64 frame = 1; frame <= hz * 1001; ++frame) {
      clock.AdvanceTo(frame * kSecond / hz);
    }
    CHECK(clock.Ticks() == 60'000);
  }
}

TEST_CASE(
    "Presentation phase advances within a field and drops a stalled backlog",
    "[core][clock][interpolation]") {
  Core::FrameClock clock;
  CHECK(clock.AdvanceTo(25'025'000) == 1);
  CHECK(clock.FieldFraction() == 0.5f);
  CHECK(clock.AdvanceTo(33'366'667) == 1);
  CHECK(clock.FieldFraction() < 0.001f);
  CHECK(clock.AdvanceTo(1'000'000'000) == 4);
  CHECK(clock.FieldFraction() == 0);
}

TEST_CASE("Focus suspension preserves the unfinished field, not wall time",
          "[core][clock][cadence]") {
  Core::FrameClock clock;
  CHECK(clock.AdvanceTo(50'049'999) == 2);
  clock.SetPaused(true, 50'049'999);
  CHECK(clock.AdvanceTo(2'000'000'000) == 0);
  clock.SetPaused(false, 3'000'000'000);
  CHECK(clock.AdvanceTo(3'000'000'000) == 0);
  CHECK(clock.AdvanceTo(3'000'000'001) == 1);
  CHECK(clock.Ticks() == 3);
  CHECK(clock.AdvanceTo(std::numeric_limits<u64>::max()) == 4);
}

TEST_CASE("Sound tick timer handlers run at 240 Hz and follow the event",
          "[core][clock][audio]") {
  static int calls = 0;
  calls = 0;
  tick_timer::Configure(0x44E8);
  tick_timer::Start();
  const std::int32_t event = tick_timer::OpenEvent([]() -> std::int32_t {
    ++calls;
    return 0;
  });
  REQUIRE(event == tick_timer::kEvent);
  CHECK(tick_timer::OpenEvent([]() -> std::int32_t { return 0; }) ==
        tick_timer::kNoEvent);
  CHECK(tick_timer::OpenEvent(nullptr) == tick_timer::kNoEvent);
  std::vector<int> observed;
  const auto advance = [&observed](std::uint32_t clocks) {
    tick_timer::Advance(clocks);
    observed.push_back(calls);
  };
  advance(70560);
  tick_timer::EnableEvent(event);
  advance(70560);
  tick_timer::DisableEvent(event);
  advance(70560);
  tick_timer::EnableEvent(event);
  advance(35280);
  tick_timer::Stop();
  advance(70560);
  tick_timer::Start();
  tick_timer::CloseEvent(event);
  advance(70560);
  tick_timer::Stop();
  // Disabled, stopped and closed events stop the 240 Hz handler.
  CHECK(observed == std::vector<int>{0, 4, 4, 6, 6, 6});
}

TEST_CASE("Logical ticks keep the sound tick timer at 240 Hz",
          "[core][clock][audio][audio-clock]") {
  static int calls = 0;
  calls = 0;
  tick_timer::Configure(17640);
  tick_timer::Start();
  const std::int32_t event = tick_timer::OpenEvent([]() -> std::int32_t {
    ++calls;
    return 0;
  });
  REQUIRE(event == tick_timer::kEvent);
  tick_timer::EnableEvent(event);
  const std::uint32_t start = VS::Platform::ElapsedTicks();
  const std::array<std::array<int, 2>, 3> intervals{
      {{250, 1001}, {750, 4004}, {59000, 240240}}};
  for (const auto& [ticks, expected] : intervals) {
    VS::Platform::WaitTicks(ticks);
    CHECK(calls == expected);
  }
  CHECK(VS::Platform::ElapsedTicks() - start == 60000U);
  tick_timer::Stop();
  VS::Platform::WaitTicks(1000);
  CHECK(calls == 240240);
  tick_timer::Start();
  VS::Platform::WaitTicks(250);
  CHECK(calls == 241241);
  tick_timer::Configure(17640);
  VS::Platform::WaitTicks(250);
  CHECK(calls == 242242);
  tick_timer::CloseEvent(event);
  tick_timer::Stop();
}

TEST_CASE("Logical tick waits run each listener once a tick", "[core][clock]") {
  static int calls = 0;
  calls = 0;
  const VS::Platform::TickListener listener = [] { ++calls; };
  VS::Platform::AddTickListener(listener);
  VS::Platform::AddTickListener(listener);
  const std::uint32_t start = VS::Platform::ElapsedTicks();
  VS::Platform::WaitTicks();
  VS::Platform::WaitTicks(0);
  VS::Platform::WaitTicks(-3);
  VS::Platform::WaitTicks(2);
  VS::Platform::RemoveTickListener(listener);
  VS::Platform::WaitTicks();
  // Counts below one wait one tick; a listener added twice runs once.
  CHECK(VS::Platform::ElapsedTicks() - start == 6U);
  CHECK(calls == 5);
}

TEST_CASE("Fixed multiply preserves the original signed product bits",
          "[core][math]") {
  for (int left :
       {0, 1, -1, 4096, -4096, 1234567, std::numeric_limits<int>::max(),
        std::numeric_limits<int>::min()}) {
    for (int right : {0, 1, -1, 4096, -4096, 7654321}) {
      const auto product =
          static_cast<std::uint64_t>(static_cast<std::int64_t>(left) * right);
      const auto expected =
          std::bit_cast<int>(static_cast<std::uint32_t>(product >> 12));
      CHECK(VS::Core::Math::MultiplyFixed(left, right) == expected);
    }
  }
}

TEST_CASE("Integer square root retains the original normalized lookup rounding",
          "[core][math]") {
  CHECK(VS::Core::Math::SquareRootInteger(-1) == 0);
  CHECK(VS::Core::Math::SquareRootInteger(0) == 0);
  CHECK(VS::Core::Math::SquareRootInteger(1) == 1);
  CHECK(VS::Core::Math::SquareRootInteger(4) == 2);
  CHECK(VS::Core::Math::SquareRootInteger(255) == 15);
  CHECK(VS::Core::Math::SquareRootInteger(257) == 16);
  CHECK(VS::Core::Math::SquareRootInteger(65025) == 254);
  CHECK(VS::Core::Math::SquareRootInteger(65536) == 256);
  CHECK(VS::Core::Math::SquareRootInteger(std::numeric_limits<int>::max()) ==
        46152);
}

TEST_CASE("Rotation multiplication preserves translation and supports aliasing",
          "[core][math]") {
  MATRIX left{};
  left.m[0][2] = 4096;
  left.m[1][1] = 4096;
  left.m[2][0] = -4096;
  left.t[0] = 17;
  VS::Core::Math::ApplyMultiplyMatrixIntoRight(left, left);
  CHECK(left.m[0][0] == -4096);
  CHECK(left.m[1][1] == 4096);
  CHECK(left.m[2][2] == -4096);
  CHECK(left.m[0][2] == 0);
  CHECK(left.t[0] == 17);
  MATRIX right{};
  left.m[0][0] = 32767;
  left.m[1][1] = -32768;
  right.m[0][0] = right.m[1][1] = 32767;
  right.t[2] = -81;
  VS::Core::Math::ApplyMultiplyMatrixIntoRight(left, right);
  CHECK(right.m[0][0] == 32767);
  CHECK(right.m[1][1] == -32768);
  CHECK(right.t[2] == -81);
}

TEST_CASE("Actor Euler rotation and column scaling preserve translation",
          "[core][math]") {
  constexpr std::array<std::int16_t, 5> kRotated{0, -4096, 0, 4096, -4096};
  constexpr std::array<std::int16_t, 3> kScaled{4096, 2048, -8192};
  SVECTOR rotation{0, 1024, 1024, 0};
  MATRIX matrix{};
  matrix.t[0] = 17;
  VS::Core::Math::ApplyBuildEulerRotationMatrixQuadrant(rotation, matrix);
  const std::array rotated{matrix.m[0][0], matrix.m[0][1], matrix.m[0][2],
                           matrix.m[1][2], matrix.m[2][0]};
  CHECK(rotated == kRotated);
  VECTOR scale{8192, -4096, 2048, 0};
  VS::Core::Math::ApplyScaleMatrixColumns(matrix, scale);
  const std::array scaled{matrix.m[0][1], matrix.m[1][2], matrix.m[2][0]};
  CHECK(scaled == kScaled);
  CHECK(matrix.t[0] == 17);
}

TEST_CASE("Short and wide matrix inputs share signed and alias-safe arithmetic",
          "[core][math][gte]") {
  constexpr std::int16_t kFixedOne = 4096;
  constexpr std::int16_t kFixedHalf = 2048;
  constexpr std::int16_t kFixedQuarter = 1024;
  constexpr std::int16_t kInputX = -7;
  constexpr Core::Math::Vec3 kExpected{-6, 10, 10};
  Core::Math::Mat3 rotation{};
  rotation.m[0][0] = kFixedOne;
  rotation.m[0][1] = kFixedHalf;
  rotation.m[1][0] = -kFixedOne;
  rotation.m[1][2] = kFixedQuarter;
  rotation.m[2][1] = -kFixedHalf;
  rotation.m[2][2] = kFixedOne;
  const Core::Math::Transform3 rotate_only{rotation, {}};
  // Negative products floor, and a short input is the signed halfword V0
  // holds, so its high bits drop; the wide input keeps the same result.
  CHECK(Core::Math::RotateTranslate(rotate_only, {kInputX, 3, 12}) ==
        kExpected);
  CHECK(Core::Math::RotateTranslate(rotate_only, {0x10000 + kInputX, 3, 12}) ==
        kExpected);
  CHECK(Core::Math::ApplyMatrixLong(rotation, {kInputX, 3, 12}) == kExpected);
  // Inputs and results are values, so a caller may store the result over
  // its input.
  Core::Math::Vec3 in_place{kInputX, 3, 12};
  in_place = Core::Math::ApplyMatrixLong(rotation, in_place);
  CHECK(in_place == kExpected);
}

TEST_CASE("RTV0TR saturates the IR outputs while the MACs keep the product",
          "[core][math][gte]") {
  const Core::Math::Transform3 transform{
      Core::Math::Mat3{{{{4096, 4096, 0}, {-4096, -4096, 0}, {0, 0, 4096}}}},
      {}};
  const Core::Math::RotatedVertex vertex =
      Core::Math::RotateTranslateVertex(transform, {32767, 32767, 0});
  CHECK(vertex.ir == std::array<std::int16_t, 3>{32767, -32768, 0});
  CHECK(vertex.mac == Core::Math::Vec3{65534, -65534, 0});
  // IR1 and IR2 saturation (bits 24 and 23) with the error summary bit.
  CHECK(vertex.flag == 0x81800000u);
}

TEST_CASE("Shuffle RNG preserves 32-bit product wrap at range boundaries",
          "[core][random]") {
  Core::Random reference;
  Core::Random actual;
  constexpr int kUnscaledRange = 1 << Core::Rand15::kValueBits;
  const std::array ranges{1,          65536, std::numeric_limits<int>::max(),
                          0x12345678, -1,    std::numeric_limits<int>::min()};
  for (int round = 0; round < 20; ++round) {
    for (const int range : ranges) {
      const int picked = reference.Next(kUnscaledRange);
      const auto product = static_cast<std::uint32_t>(picked) *
                           static_cast<std::uint32_t>(range);
      int expected = std::bit_cast<std::int32_t>(product);
      if (expected < 0) expected += Core::Rand15::kMaximum;
      expected >>= Core::Rand15::kValueBits;
      CHECK(actual.Next(range) == expected);
    }
  }
}

TEST_CASE("Signed vector components preserve their low sixteen bits",
          "[core][math]") {
  for (const std::uint32_t value :
       {0u, 0x7FFFu, 0x8000u, 0xFFFFu, 0x12348001u, UINT32_MAX}) {
    const auto expected =
        std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(value));
    CHECK(VS::Core::Math::WrapSigned16(value) == expected);
  }
}

TEST_CASE("Vector normalization handles full-range squared lengths",
          "[core][math][normal]") {
  // VectorNormal loads each component into a 16-bit GTE register, so only
  // the low halfwords contribute (32154.s); the old native bridge read the
  // whole words.
  for (const std::int32_t component :
       {std::numeric_limits<std::int32_t>::max(),
        std::numeric_limits<std::int32_t>::min(), 0x00008000}) {
    VECTOR vector{component, component, component, 7};
    const auto low =
        Core::Math::WrapSigned16(static_cast<std::uint32_t>(component));
    const auto squared = static_cast<std::uint32_t>(low * low) * 3u;
    const auto result = Core::Math::NormalizeLiveVector(&vector, &vector);
    const int expected = low == 0 ? 0 : (low > 0 ? 2364 : -2364);
    const std::array actual{vector.vx, vector.vy, vector.vz, vector.pad};
    const std::array<decltype(vector.vx), 4> expected_values{expected, expected,
                                                             expected, 7};
    CHECK(actual == expected_values);
    CHECK(static_cast<std::uint32_t>(result) == squared);
  }
  VECTOR source{3, 4, 0, 0};
  VECTOR output{};
  CHECK(Core::Math::NormalizeLiveVector(&source, &output) == 25);
  const std::array values{output.vx, output.vy, output.vz};
  constexpr std::array<decltype(output.vx), 3> kExpected{2457, 3276, 0};
  CHECK(values == kExpected);
  source = {};
  CHECK(Core::Math::NormalizeLiveVector(&source, &output) == 0);
  const std::array zero_values{output.vx, output.vy, output.vz};
  constexpr decltype(zero_values) kZero{};
  CHECK(zero_values == kZero);
}

TEST_CASE("Frame work timing preserves source units and halfword wrap",
          "[core][clock][frame-budget]") {
  using Nanoseconds = std::chrono::nanoseconds;
  CHECK(Core::FrameCounterTicks(Nanoseconds{0}) == 0);
  CHECK(Core::FrameCounterTicks(Nanoseconds{63556}) == 0);
  CHECK(Core::FrameCounterTicks(Nanoseconds{63557}) == 1);
  CHECK(Core::FrameCounterTicks(std::chrono::seconds{1}) == 15734);
  CHECK(Core::FrameCounterTicks(std::chrono::seconds{5}) == 13134);
  for (std::int64_t seconds = 0; seconds < 65537; ++seconds) {
    CHECK(Core::FrameCounterTicks(std::chrono::seconds{seconds}) ==
          (seconds * 15734) % 65536);
  }
  const auto maximum = std::numeric_limits<std::int64_t>::max();
  const auto expected = ((maximum / 1000000000 % 65536) * 15734 +
                         (maximum % 1000000000) * 15734 / 1000000000) %
                        65536;
  CHECK(Core::FrameCounterTicks(Nanoseconds{maximum}) == expected);
}

TEST_CASE("A stepped frame counter replaces the clock until released",
          "[core][clock][frame-budget]") {
  constexpr int kStep = 7;
  Core::StepFrameCounterTicks(kStep);
  Core::ResetFrameTimingBaseline();
  std::this_thread::sleep_for(std::chrono::milliseconds{2});
  CHECK(Core::ElapsedFrameCounterTicks() == kStep);
  CHECK(Core::ElapsedFrameCounterTicks() == kStep * 2);
  Core::ResetFrameTimingBaseline();
  CHECK(Core::ElapsedFrameCounterTicks() == kStep);
  Core::StepFrameCounterTicks(0);
  Core::ResetFrameTimingBaseline();
  std::this_thread::sleep_for(std::chrono::milliseconds{2});
  CHECK(Core::ElapsedFrameCounterTicks() >= 1);
}

TEST_CASE("Frame work baseline resets at actual logical frame boundaries",
          "[core][clock][frame-budget]") {
  Core::ResetFrameTimingBaseline();
  std::this_thread::sleep_for(std::chrono::milliseconds{2});
  CHECK(Core::ElapsedFrameCounterTicks() >= 1);
  const auto before = std::chrono::steady_clock::now();
  VS::Platform::WaitTicks();
  const auto ticks = Core::ElapsedFrameCounterTicks();
  const auto duration = std::chrono::steady_clock::now() - before;
  CHECK(ticks >= 0);
  CHECK(ticks <=
        Core::FrameCounterTicks(
            std::chrono::duration_cast<std::chrono::nanoseconds>(duration)) +
            1);
}

TEST_CASE("Copied shuffled random draws match the native sequence",
          "[core][random]") {
  OriginalRandomState state;
  Core::InitializeLiveRandomShuffleTable();
  Core::Random expected;
  for (int maximum : {0, 1, 2, 255, 1024, 65536}) {
    CHECK(Core::NextLiveRandomBounded(maximum) == expected.Next(maximum));
    CHECK(Core::NextLiveRandomAveraged(maximum) ==
          expected.NextSmoothed(maximum));
    CHECK(VS::Core::NextBiosRand() == expected.Raw());
  }
}

TEST_CASE("Original random ranges preserve unordered and equal bounds",
          "[core][random]") {
  OriginalRandomState state;
  constexpr std::array<std::array<int, 2>, 8> kBounds{{{0, 0},
                                                       {-3, -3},
                                                       {2, 10},
                                                       {10, 2},
                                                       {-8, -2},
                                                       {-2, -8},
                                                       {-7, 5},
                                                       {5, -7}}};
  for (const auto& [first, second] : kBounds) {
    VS::Core::SeedBiosRand(1);
    Core::Rand15 expected(1);
    const auto [low, high] = std::minmax(first, second);
    for (int sample = 0; sample < 64; ++sample) {
      const auto value =
          low == high ? low : low + expected.Next() % (high - low);
      CHECK(Core::LiveRandomRangeExclusive(first, second) == value);
      CHECK(VS::Core::BiosRand().State() == expected.State());
    }
  }
}

TEST_CASE("Interface random requests return high bits of the previous state",
          "[core][random]") {
  OriginalRandomState state;
  constexpr unsigned int kInitial = 0x81234567;
  for (int bits : {1, 8, 10, 31, 32}) {
    VS::Core::interfaceRandomState = kInitial;
    CHECK(Core::NextLiveInterfaceRandomBits(bits) == (kInitial >> (32 - bits)));
    CHECK(VS::Core::interfaceRandomState == kInitial * 0x19660Du);
  }
}

TEST_CASE("An interface random request for no bits returns the whole state",
          "[core][random]") {
  // vs_battle_keystreamBits shifts with srlv, which takes the count modulo 32
  // (#277).
  std::uint32_t keystream = 0x81234567;
  CHECK(Core::Random::NextInterfaceRandomBits(keystream, 0) == 0x81234567u);
  CHECK(keystream == 0x81234567u * 0x19660Du);
  CHECK(Core::Random::NextInterfaceRandomBits(keystream, 32) ==
        0x81234567u * 0x19660Du);
}

TEST_CASE("Random ranges wrap their span and sum like the original",
          "[core][random]") {
  constexpr i32 kLow = std::numeric_limits<i32>::min();
  constexpr i32 kHigh = std::numeric_limits<i32>::max();
  Core::Rand15 source(1);
  Core::Rand15 expected(1);
  // high - low wraps to -1, so every draw is 0 past the lower bound.
  CHECK(Core::Random::RandomRangeExclusive(source, kHigh, kLow) == kLow);
  expected.Next();
  CHECK(source.State() == expected.State());
  CHECK(Core::Random::RandomRangeExclusive(source, 7, 7) == 7);
  CHECK(source.State() == expected.State());
}

TEST_CASE("A corrupt shuffle cursor restarts from the last table entry",
          "[core][random]") {
  std::array<i32, Core::Random::TableSize> table{};
  std::array<i32, Core::Random::TableSize> reference{};
  Core::Rand15 source;
  Core::Rand15 reference_source;
  i32 index = 0;
  i32 reference_index = 0;
  Core::Random::InitializeShuffleTable(source, table, index);
  Core::Random::InitializeShuffleTable(reference_source, reference,
                                       reference_index);
  CHECK(index == 96);
  for (const i32 corrupt : {-1, 97, 0x10000}) {
    index = corrupt;
    reference_index = 96;
    CHECK(Core::Random::NextBounded(source, table, index, 1000) ==
          Core::Random::NextBounded(reference_source, reference,
                                    reference_index, 1000));
    CHECK(index == reference_index);
    CHECK(table == reference);
  }
  // 0x7FFFFFFF * 97 wraps to 0x7FFFFF9F, which selects entry 65535; the
  // selection is clamped the same way.
  table[static_cast<std::size_t>(index)] = 0x7FFFFFFF;
  static_cast<void>(Core::Random::NextBounded(source, table, index, 1000));
  CHECK(index == 96);
  CHECK(table[96] >= 0);
  CHECK(table[96] <= Core::Rand15::kMaximum);
}

TEST_CASE("Game text copies are bounded and keep the terminator",
          "[core][text]") {
  namespace text = VS::Core::String;
  const std::array<std::uint8_t, 4> source{1, 2, text::kGameTextTerminator, 9};
  std::array<std::uint8_t, 6> destination{};
  destination.fill(0xAA);
  CHECK(text::CopyGameText(destination, source) == 3);
  CHECK(destination ==
        std::array<std::uint8_t, 6>{1, 2, 0xE7, 0xAA, 0xAA, 0xAA});

  CHECK(text::AppendGameText(destination, source) == 3);
  CHECK(destination == std::array<std::uint8_t, 6>{1, 2, 1, 2, 0xE7, 0xAA});
  CHECK(text::AppendGameText(destination, source) == 0);
  CHECK(destination == std::array<std::uint8_t, 6>{1, 2, 1, 2, 0xE7, 0xAA});

  std::array<std::uint8_t, 2> small{0xAA, 0xAA};
  CHECK(text::CopyGameText(small, source) == 0);
  CHECK(small == std::array<std::uint8_t, 2>{0xAA, 0xAA});
  const std::array<std::uint8_t, 3> unterminated{1, 2, 3};
  CHECK(text::CopyGameText(destination, unterminated) == 0);
}

TEST_CASE("Game numbers encode digits, sign, terminator and percent glyph",
          "[core][text]") {
  namespace text = VS::Core::String;
  std::array<std::uint8_t, 16> buffer{};
  CHECK(text::FormatGameInteger(buffer, -12) == 4);
  CHECK(std::equal(buffer.begin(), buffer.begin() + 4,
                   std::array<std::uint8_t, 4>{0xFD, 1, 2, 0xE7}.begin()));
  CHECK(text::GameIntegerBytes(std::numeric_limits<std::int32_t>::min()) == 12);

  // The original copies the four-byte vsstring literal {%, terminator, 0, 0}
  // rather than an unencoded "%" (#277).
  buffer.fill(0xAA);
  CHECK(text::FormatGamePercent(buffer, 42) == 6);
  CHECK(std::equal(
      buffer.begin(), buffer.begin() + 7,
      std::array<std::uint8_t, 7>{4, 2, 0x94, 0xE7, 0, 0, 0xAA}.begin()));
  CHECK(text::GamePercentBytes(100) == 7);

  std::array<std::uint8_t, 6> tight{};
  tight.fill(0xAA);
  CHECK(text::FormatGamePercent(tight, 100) == 0);
  CHECK(std::all_of(tight.begin(), tight.end(),
                    [](auto byte) { return byte == 0xAA; }));
}

TEST_CASE("Live game text bounds array destinations and reports refusals",
          "[core][text]") {
  namespace text = VS::Core::String;
  char tight[6];
  std::fill(std::begin(tight), std::end(tight), '\x55');
  const auto before = text::RefusedLiveTextCount();
  text::FormatLiveGamePercent(tight, 100);
  CHECK(text::RefusedLiveTextCount() == before + 1);
  CHECK(std::all_of(std::begin(tight), std::end(tight),
                    [](char byte) { return byte == '\x55'; }));

  char roomy[16];
  text::FormatLiveGameInteger(roomy, 305);
  CHECK(text::RefusedLiveTextCount() == before + 1);
  CHECK(static_cast<std::uint8_t>(roomy[3]) == text::kGameTextTerminator);

  const std::uint8_t name[] = {7, 8, text::kGameTextTerminator};
  std::uint8_t* destination = reinterpret_cast<std::uint8_t*>(roomy) + 4;
  text::CopyLiveGameText(destination, name);
  CHECK(roomy[4] == 7);
  CHECK(roomy[5] == 8);
  CHECK(static_cast<std::uint8_t>(roomy[6]) == text::kGameTextTerminator);
  CHECK(text::RefusedLiveTextCount() == before + 1);
}

TEST_CASE("Vector arithmetic preserves destination order and aliases",
          "[core][math][semantic-names]") {
  VECTOR left{7, -3, 11, 101};
  VECTOR right{-2, 5, -4, 102};
  VECTOR result{0, 0, 0, 103};
  CHECK(Core::Math::AddLiveVectors(&result, &left, &right) == &result);
  CheckVectorComponents(result, VECTOR{5, 2, 7, 103});
  CHECK(Core::Math::SubtractLiveVectors(&left, &left, &right) == &left);
  CheckVectorComponents(left, VECTOR{9, -8, 15, 101});
  CHECK(Core::Math::CopyLiveVector(&result, &right) == &result);
  CheckVectorComponents(result, VECTOR{-2, 5, -4, 103});
}

TEST_CASE("Wide and short vector helpers preserve widths and output positions",
          "[core][math][semantic-names]") {
  SVECTOR narrow{2, -3, 4, 91};
  VECTOR wide{9, 8, 7, 93};
  VECTOR result{0, 0, 0, 95};
  Core::Math::AddLiveVectorsTo(&wide, &wide, &result);
  CheckVectorComponents(result, VECTOR{18, 16, 14, 95});
  Core::Math::AddLiveVectorsTo(&wide, &narrow, &wide);
  CheckVectorComponents(wide, VECTOR{11, 5, 11, 93});
  Core::Math::CopyLiveVectorTo(&narrow, &result);
  CheckVectorComponents(result, VECTOR{2, -3, 4, 95});
  wide = {-65535, 65534, 98304, 93};
  Core::Math::CopyLiveVectorTo(&wide, &narrow);
  CheckVectorComponents(narrow, SVECTOR{1, -2, -32768, 91});
}

TEST_CASE("Fixed vectors preserve scaling and destination padding",
          "[core][math][semantic-names]") {
  SVECTOR source{2, -3, 4, 91};
  VECTOR result{0, 0, 0, 95};
  CHECK(Core::Math::WidenLiveShortVectorToFixed(&result, &source) == &result);
  CheckVectorComponents(result, VECTOR{8192, -12288, 16384, 95});
  CHECK(Core::Math::ScaleLiveFixedVector(&result, &result, 2048) == &result);
  CheckVectorComponents(result, VECTOR{4096, -6144, 8192, 95});
  VECTOR magnitude{3 * 4096, 4 * 4096, 0, 73};
  CHECK(Core::Math::MeasureLiveFixedVector(&magnitude) == 5 * 4096);
  VECTOR direction{4096, 0, 0, 71};
  Core::Math::NormalizeLiveFixedVector(&direction, &result);
  CheckVectorComponents(result, VECTOR{4096, 0, 0, 95});
}

TEST_CASE("Signed clamp preserves unordered bound semantics",
          "[core][math][semantic-names]") {
  using Core::Math::ClampSignedShort;
  for (const std::int16_t first : {std::int16_t{-7}, std::int16_t{3}}) {
    const std::int16_t second = first == -7 ? 3 : -7;
    CHECK(ClampSignedShort(-8, first, second) == -7);
    CHECK(ClampSignedShort(-7, first, second) == -7);
    CHECK(ClampSignedShort(0, first, second) == 0);
    CHECK(ClampSignedShort(3, first, second) == 3);
    CHECK(ClampSignedShort(4, first, second) == 3);
  }
  CHECK(ClampSignedShort(5, 2, 2) == 2);
}

TEST_CASE("Magnitude selection retains signs and first-component ties",
          "[core][math][semantic-names]") {
  CHECK(Core::Math::SelectLiveGreatestMagnitude(-7, 7, 3) == -7);
  CHECK(Core::Math::SelectLiveGreatestMagnitude(3, -7, 7) == -7);
  CHECK(Core::Math::SelectLiveGreatestMagnitude(-1, 2, -3) == -3);
  CHECK(Core::Math::SelectLiveGreatestMagnitude(0, 0, 0) == 0);
  CHECK(Core::Math::LargerMagnitude(-7, 7) == -7);
  CHECK(Core::Math::LargerMagnitude(1, -3) == -3);
}

TEST_CASE("Packed screen addition does not carry between coordinates",
          "[core][math][semantic-names]") {
  CHECK(Core::Math::AddPackedScreenCoordinates(0x0001FFFF, 0x00020001) ==
        0x00030000);
  CHECK(Core::Math::AddPackedScreenCoordinates(std::bit_cast<int>(0xFFFF0001u),
                                               0x00010002) == 3);
}

TEST_CASE("Look-at orientation preserves its negative vertical reference",
          "[core][math][semantic-names]") {
  VECTOR from{10, 20, 30, 0};
  VECTOR to{10, 20, 40, 0};
  MATRIX matrix{};
  matrix.t[0] = 77;
  matrix.t[1] = 88;
  matrix.t[2] = 99;
  Core::Math::BuildLiveLookAtOrientation(&from, &to, &matrix);
  // VectorNormal's 8-bit D_80040D98 lookup: {0,0,10} -> 4095, then the
  // cross-product normals overshoot to 4102 and -4101 as on the console.
  CheckRotationDiagonal(matrix, 4102, -4101, 4095);
  CHECK(matrix.t[0] == 77);
  CHECK(matrix.t[1] == 88);
  CHECK(matrix.t[2] == 99);
}

TEST_CASE("Direction rotations and fixed headings preserve angle units",
          "[core][math][semantic-names]") {
  VECTOR direction{0, 0, 4096, 0};
  MATRIX matrix{};
  matrix.t[0] = 73;
  Core::Math::BuildLiveDirectionRotationMatrix(&direction, &matrix);
  CheckRotationDiagonal(matrix, 4096, 4096, 4096);
  CHECK(matrix.t[0] == 73);
  CHECK(Core::Math::FixedAtan2(0, 4096) == 0);
  CHECK(Core::Math::FixedAtan2(4096, 0) == 1024);
  CHECK(Core::Math::FixedAtan2(-4096, 0) == -1024);
  // D_80040A14[512] is the byte cap 255, so the diagonal is 510 (#278).
  CHECK(Core::Math::FixedAtan2(4096, 4096) == 510);
}

TEST_CASE("Identity and translation setters preserve their separate contracts",
          "[core][math][semantic-names]") {
  MATRIX matrix{};
  matrix.t[0] = 73;
  Core::Math::SetLiveIdentityRotation(&matrix);
  CheckRotationDiagonal(matrix, 4096, 4096, 4096);
  CHECK(matrix.t[0] == 73);
  SVECTOR translation{-3, 17, 29, 0};
  Core::Math::SetLiveTranslationTransform(&translation, &matrix);
  CheckRotationDiagonal(matrix, 4096, 4096, 4096);
  CHECK(matrix.t[0] == -3);
  CHECK(matrix.t[1] == 17);
  CHECK(matrix.t[2] == 29);
}

TEST_CASE("Interpolation weights preserve distinct scales and signed rounding",
          "[core][math][interpolation-names]") {
  CHECK(Core::Math::InterpolateLiveSevenBitScalar(10, -10, 0) == 10);
  CHECK(Core::Math::InterpolateLiveSevenBitScalar(10, -10, 64) == 0);
  CHECK(Core::Math::InterpolateLiveSevenBitScalar(10, -10, 128) == -10);
  std::array<std::int16_t, 2> endpoints{10, -11};
  CHECK(Core::Math::InterpolateLiveShortPair(endpoints, 64) == -1);
  CHECK(Core::Math::InterpolateLiveThirteenBitScalar(10, -11, 4096) == 0);
  CHECK(Core::Math::InterpolateLiveFixedPointRatio(10, -11, 1, 2) == 0);
  CHECK(Core::Math::InterpolateLiveFixedPointRatio(0, 8192, 1, 3) == 2730);
}

TEST_CASE("Timed scalar interpolation keeps duration before elapsed steps",
          "[core][math][interpolation-names]") {
  CHECK(Core::Math::InterpolateLiveTimedScalar(10, -10, 8, 2) == 5);
  // func_800CFC8C and func_800D18B4 share one typed kernel.
  const auto interpolate = Core::Math::InterpolateLiveCosineScalar;
  CHECK(interpolate(10, -10, 8, 0) == 10);
  CHECK(interpolate(10, -10, 8, 2) == 8);
  CHECK(interpolate(10, -10, 8, 4) == 0);
  CHECK(interpolate(10, -10, 8, 8) == -10);
}

TEST_CASE("Short-vector interpolation retains aliasing and fixed-point phases",
          "[core][math][interpolation-names]") {
  SVECTOR start{0, 32, -32, 71};
  SVECTOR end{16, -16, 48, 73};
  Core::Math::InterpolateLiveThirteenBitVector(&start, &end, 4096, &start);
  CheckVectorComponents(start, SVECTOR{8, 8, 8, 71});
  start = {0, 32, -32, 71};
  Core::Math::InterpolateLiveTimedVector(&start, &end, 8, 2, &start);
  CheckVectorComponents(start, SVECTOR{4, 20, -12, 71});
  start = {0, 32, -32, 71};
  Core::Math::InterpolateLiveCosineVector(&start, &end, 8, 2, &start);
  CheckVectorComponents(start, SVECTOR{2, 25, -21, 71});
}

TEST_CASE("Wide-vector interpolation preserves units and destination padding",
          "[core][math][interpolation-names]") {
  VECTOR start{0, 32, -32, 71};
  VECTOR end{16, -16, 48, 73};
  Core::Math::InterpolateLiveThirteenBitVector(&start, &end, 4096, &start);
  CheckVectorComponents(start, VECTOR{8, 8, 8, 71});
  start = {0, 32, -32, 71};
  Core::Math::InterpolateLiveTimedVector(&start, &end, 8, 2, &start);
  CheckVectorComponents(start, VECTOR{4, 20, -12, 71});
  start = {0, 32, -32, 71};
  Core::Math::InterpolateLiveCosineVector(&start, &end, 8, 2, &start);
  CheckVectorComponents(start, VECTOR{2, 25, -21, 71});
}

TEST_CASE("Lagrange interpolation preserves original fixed-point coefficients",
          "[core][math][interpolation-names]") {
  SVECTOR point0{8, -16, 24, 0};
  SVECTOR point1{16, -8, 32, 0};
  SVECTOR point2{32, 24, -16, 0};
  SVECTOR point3{64, -32, 8, 0};
  constexpr std::array<std::array<int, 4>, 5> kSamples{{{-4096, 7, -16, 23},
                                                        {0, 16, -8, 32},
                                                        {2048, 22, 12, 7},
                                                        {4096, 32, 24, -16},
                                                        {8192, 63, -32, 7}}};
  for (const auto& [phase, x, y, z] : kSamples) {
    SVECTOR result{0, 0, 0, 75};
    Core::Math::InterpolateLiveLagrangeVector(&point0, &point1, &point2,
                                              &point3, phase, &result);
    CheckVectorComponents(result, SVECTOR{static_cast<std::int16_t>(x),
                                          static_cast<std::int16_t>(y),
                                          static_cast<std::int16_t>(z), 75});
    int scalar = 0;
    Core::Math::InterpolateLiveLagrangeScalar(8, 16, 32, 64, phase, &scalar);
    CHECK(scalar == x);
  }
}

TEST_CASE("SHA-256 digests match the FIPS 180-4 examples", "[core][sha256]") {
  const auto bytes_of = [](std::string_view text) {
    return std::as_bytes(std::span(text.data(), text.size()));
  };
  CHECK(VS::Core::Sha256Hex(bytes_of("")) ==
        "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  CHECK(VS::Core::Sha256Hex(bytes_of("abc")) ==
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  const std::string_view two_blocks =
      "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
  CHECK(VS::Core::Sha256Hex(bytes_of(two_blocks)) ==
        "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
  const std::string million(1'000'000, 'a');
  CHECK(VS::Core::Sha256Hex(bytes_of(million)) ==
        "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");

  // Pieces that straddle block boundaries give the one-shot digest.
  const auto whole = VS::Core::Sha256Of(bytes_of(million));
  for (const std::size_t piece :
       {std::size_t{1}, std::size_t{55}, std::size_t{63}, std::size_t{64},
        std::size_t{65}, std::size_t{1000}}) {
    CAPTURE(piece);
    VS::Core::Sha256 hasher;
    const auto all = bytes_of(million);
    for (std::size_t at = 0; at < all.size(); at += piece) {
      hasher.Update(all.subspan(at, std::min(piece, all.size() - at)));
    }
    CHECK(hasher.Finish() == whole);
  }
}
