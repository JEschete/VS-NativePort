#pragma once

#include "Core/Types.hpp"

namespace VS::Core {

// Logical game time (replaces VSync()/vblank counters). The original runs on
// NTSC fields (59.94 Hz); game logic advances in whole ticks and some scenes
// step every 2nd/3rd tick.
class FrameClock {
 public:
  static constexpr u32 kTickRateNumerator = 60000;
  static constexpr u32 kTickRateDenominator = 1001;
  static constexpr double TicksPerSecond =
      static_cast<double>(kTickRateNumerator) / kTickRateDenominator;
  static constexpr u32 kDefaultCatchUpTicks = 4;

  explicit FrameClock(u64 now_ns = 0) : m_last_ns_(now_ns) {}
  // Absolute monotonic host samples, never a display frame count.
  u32 AdvanceTo(u64 now_ns);
  // End of one due field, with `remaining` more due in this same batch.
  [[nodiscard]] u64 FieldBoundary(u32 remaining) const;
  [[nodiscard]] float FieldFraction() const;
  void SetPaused(bool paused, u64 now_ns);
  bool Paused() const { return m_paused_; }

  u64 Ticks() const { return m_ticks_; }

 private:
  u64 m_last_ns_;
  u64 m_ticks_ = 0;
  u64 m_remainder_ = 0;
  bool m_paused_ = false;
};

}  // namespace VS::Core
