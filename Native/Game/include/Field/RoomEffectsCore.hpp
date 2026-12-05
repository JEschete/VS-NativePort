#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

// Bounds-checked little-endian loads and stores over the room's byte
// sections, and the R3000 arithmetic the room effects keep.
namespace VS::Field::room_effects {
static_assert(std::endian::native == std::endian::little,
              "the MPD sections are little-endian");

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): a range check over
// sizes
[[nodiscard]] constexpr bool Fits(std::size_t size, std::size_t offset,
                                  std::size_t bytes) {
  return offset <= size && bytes <= size - offset;
}

// Little-endian loads and stores; the caller checks Fits first.
template <class Value>
[[nodiscard]] Value Load(std::span<const std::byte> bytes, std::size_t offset) {
  Value value{};
  std::memcpy(&value, bytes.subspan(offset, sizeof(Value)).data(),
              sizeof(Value));
  return value;
}

template <class Value>
void Store(std::span<std::byte> bytes, std::size_t offset, Value value) {
  std::memcpy(bytes.subspan(offset, sizeof(Value)).data(), &value,
              sizeof(Value));
}

// The R3000's divu: a zero divisor leaves an all-ones quotient and the
// dividend as the remainder.
struct UnsignedDivision {
  std::uint32_t quotient = 0;
  std::uint32_t remainder = 0;
};
[[nodiscard]] UnsignedDivision DivideUnsigned(std::uint32_t dividend,
                                              std::uint32_t divisor);

// Wrapping 32-bit arithmetic as the R3000 does it.
[[nodiscard]] std::int32_t WrappingAdd(std::int32_t left, std::int32_t right);
[[nodiscard]] std::int32_t WrappingNegate(std::int32_t value);
// ABS(): the most negative value stays itself.
[[nodiscard]] std::int32_t WrappingAbs(std::int32_t value);
}  // namespace VS::Field::room_effects
