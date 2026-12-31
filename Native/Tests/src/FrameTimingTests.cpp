#include <span>

#include <catch2/catch_test_macros.hpp>

#include "Content/ModuleData.hpp"
#include "Core/FrameTiming.hpp"
#include "Platform/LogicalTicks.hpp"

namespace {
constexpr int kCounterModulus = 65536;
constexpr int kMaximumReplayStep = 262;
}  // namespace

TEST_CASE("Host work reads cross the AI budget identically every field",
          "[core][clock][frame-budget]") {
  constexpr int kBattleBudget = 490;
  VS::Core::StepFrameCounterTicks(VS::Core::kGameWorkStep);
  for (int field = 0; field < 3; ++field) {
    VS::Platform::WaitTicks();
    int last = 0;
    for (int read = 0; read < 70; ++read) {
      last = VS::Core::ElapsedFrameCounterTicks();
    }
    CHECK(last == kBattleBudget);
    CHECK(VS::Core::ElapsedFrameCounterTicks() > kBattleBudget);
  }
  VS::Core::StepFrameCounterTicks(0);
}

TEST_CASE("A stepped frame counter wraps at sixteen bits like the root counter",
          "[core][clock][frame-budget]") {
  VS::Core::StepFrameCounterTicks(kMaximumReplayStep);
  VS::Core::ResetFrameTimingBaseline();
  int previous = 0;
  int wraps = 0;
  for (int read = 0; read < 600; ++read) {
    const int ticks = VS::Core::ElapsedFrameCounterTicks();
    CHECK(ticks >= 0);
    CHECK(ticks < kCounterModulus);
    CHECK(ticks == (previous + kMaximumReplayStep) % kCounterModulus);
    if (ticks < previous) ++wraps;
    previous = ticks;
  }
  CHECK(wraps == 2);
  VS::Core::StepFrameCounterTicks(0);
  VS::Core::ResetFrameTimingBaseline();
}

TEST_CASE("Promoted frame timing has no original module address",
          "[core][clock][redirect-binding]") {
  const auto symbols = VS::Content::ModuleSymbols();
  // func_800E45B4 is reached only by direct jal, so callers use the typed API
  // by name and the BATTLE.PRG address no longer resolves.
  CHECK(VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                          0x800E45B4u) == nullptr);
}
