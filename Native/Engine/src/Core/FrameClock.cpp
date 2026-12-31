#include "Core/FrameClock.hpp"

#include <algorithm>

namespace VS::Core {
namespace {
constexpr u64 kSecond = 1'000'000'000;
constexpr u64 kField = kSecond * FrameClock::kTickRateDenominator;
}  // namespace

u32 FrameClock::AdvanceTo(u64 now_ns) {
  if (m_paused_ || now_ns <= m_last_ns_) return 0;
  // One second already exceeds the catch-up cap. Bound before multiplying
  // so even a long machine suspension cannot overflow the rational phase.
  const auto elapsed = std::min(now_ns - m_last_ns_, kSecond);
  m_last_ns_ = now_ns;
  const auto phase = m_remainder_ + elapsed * kTickRateNumerator;
  const auto due = static_cast<u32>(phase / kField);
  const auto count = std::min(due, kDefaultCatchUpTicks);
  m_remainder_ = due > count ? 0 : phase % kField;
  m_ticks_ += count;
  return count;
}

float FrameClock::FieldFraction() const {
  return static_cast<float>(static_cast<double>(m_remainder_) / kField);
}

u64 FrameClock::FieldBoundary(u32 remaining) const {
  const auto earlier = (m_remainder_ + remaining * kField) / kTickRateNumerator;
  return m_last_ns_ - earlier;
}

void FrameClock::SetPaused(bool paused, u64 now_ns) {
  if (paused == m_paused_) return;
  m_paused_ = paused;
  m_last_ns_ = now_ns;
}

}  // namespace VS::Core
