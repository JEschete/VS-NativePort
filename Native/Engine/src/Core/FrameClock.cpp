#include "Core/FrameClock.hpp"

#include <algorithm>

namespace VS::Core {

u32 FrameClock::AdvanceTo(u64 now_ns) {
  if (m_paused_ || now_ns <= m_last_ns_) return 0;
  // One second already exceeds the catch-up cap. Bound before multiplying
  // so even a long machine suspension cannot overflow the rational phase.
  constexpr u64 kSecond = 1'000'000'000;
  constexpr u64 kField = kSecond * kTickRateDenominator;
  const auto elapsed = std::min(now_ns - m_last_ns_, kSecond);
  m_last_ns_ = now_ns;
  const auto phase = m_remainder_ + elapsed * kTickRateNumerator;
  const auto due = static_cast<u32>(phase / kField);
  const auto count = std::min(due, kDefaultCatchUpTicks);
  m_remainder_ = due > count ? 0 : phase % kField;
  m_ticks_ += count;
  return count;
}

void FrameClock::SetPaused(bool paused, u64 now_ns) {
  if (paused == m_paused_) return;
  m_paused_ = paused;
  m_last_ns_ = now_ns;
}

}  // namespace VS::Core
