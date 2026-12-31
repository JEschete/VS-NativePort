#pragma once
// Hand-maintained (tools/port/owned.csv).
#include <chrono>

namespace VS::Core {
// Converts a frame-work duration to original root-counter units (15,734 per
// second), wrapped to 16 bits.
[[nodiscard]] int FrameCounterTicks(std::chrono::nanoseconds elapsed);

// Units elapsed since the last baseline, or the stepped replay value.
[[nodiscard]] int ElapsedFrameCounterTicks();

// Starts a new frame-work measurement and restarts the stepped sequence.
void ResetFrameTimingBaseline();

// Both gameplay hosts use the established odd replay step: budget reads
// also advance the masked actor RNG. Zero is for wall-time diagnostics only.
inline constexpr int kGameWorkStep = 7;
void StepFrameCounterTicks(int step);
}  // namespace VS::Core
