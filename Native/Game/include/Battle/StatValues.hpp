#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <algorithm>
#include <concepts>
#include <cstdint>
#include <limits>

// Native actor stat values (#593): HP, MP, strength, intelligence and agility
// are 32-bit. Arithmetic on them runs in 64 bits and saturates back into the
// 32-bit range instead of wrapping at 16 bits as the original's halfword
// stores did. Original values never left 16 bits, so their results are
// unchanged.
namespace VS::Battle {
using StatValue = std::int32_t;
inline constexpr StatValue kMaxStatValue = INT32_MAX;
inline constexpr StatValue kMinStatValue = INT32_MIN;
// The original's ceiling for HP, MP and attribute growth.
inline constexpr StatValue kOriginalStatCap = 999;

[[nodiscard]] constexpr StatValue SaturateStat(std::int64_t value) noexcept {
  return static_cast<StatValue>(
      std::clamp<std::int64_t>(value, kMinStatValue, kMaxStatValue));
}

// The growth ceiling of a stat currently at `value`: the original 999, or
// the value itself when it was authored above it, so growth never lowers it.
[[nodiscard]] constexpr StatValue StatCeiling(StatValue value) noexcept {
  return std::max(kOriginalStatCap, value);
}

// Truncating division like the R3000 DIV instruction for the original's
// ranges: a zero divisor gives 1 for a negative dividend and -1 otherwise.
[[nodiscard]] constexpr StatValue StatQuotient(std::int64_t dividend,
                                               std::int64_t divisor) noexcept {
  if (divisor == 0) return dividend < 0 ? 1 : -1;
  return SaturateStat(dividend / divisor);
}

// Equipment DP and PP changes stay 16-bit: a wider amount saturates there.
[[nodiscard]] constexpr std::int16_t ClampHalfword(
    std::int64_t value) noexcept {
  return static_cast<std::int16_t>(
      std::clamp<std::int64_t>(value, std::numeric_limits<std::int16_t>::min(),
                               std::numeric_limits<std::int16_t>::max()));
}

// Narrows a stat into a field that keeps the original's range, such as the
// PS1 save layouts or Ashley's 999-capped records. A value outside `Field`
// saturates and clears `exact`, so the caller can report it.
template <std::integral Field>
[[nodiscard]] constexpr Field NarrowStat(std::int64_t value,
                                         bool& exact) noexcept {
  static_assert(sizeof(Field) < sizeof(std::int64_t));
  const std::int64_t clamped =
      std::clamp<std::int64_t>(value, std::numeric_limits<Field>::min(),
                               std::numeric_limits<Field>::max());
  if (clamped != value) exact = false;
  return static_cast<Field>(clamped);
}
}  // namespace VS::Battle
