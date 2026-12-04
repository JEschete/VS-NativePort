// Hand-maintained (tools/port/owned.csv).
#include "Field/RoomEffectsCore.hpp"

#include <cstdint>
#include <limits>

namespace VS::Field::room_effects {
UnsignedDivision DivideUnsigned(std::uint32_t dividend, std::uint32_t divisor) {
  if (divisor == 0) {
    return {std::numeric_limits<std::uint32_t>::max(), dividend};
  }
  return {dividend / divisor, dividend % divisor};
}

std::int32_t WrappingAdd(std::int32_t left, std::int32_t right) {
  return static_cast<std::int32_t>(static_cast<std::uint32_t>(left) +
                                   static_cast<std::uint32_t>(right));
}

std::int32_t WrappingNegate(std::int32_t value) {
  return static_cast<std::int32_t>(0U - static_cast<std::uint32_t>(value));
}

std::int32_t WrappingAbs(std::int32_t value) {
  return value < 0 ? WrappingNegate(value) : value;
}
}  // namespace VS::Field::room_effects
