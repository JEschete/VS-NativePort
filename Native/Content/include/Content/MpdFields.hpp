#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

// Little-endian field access for the MAP\MAP*.MPD room codecs (MpdFile.hpp
// and the section families built on it). Reads and writes are unchecked:
// each codec checks a record's extent before it reads or writes the record.
namespace VS::Content::mpd {

inline constexpr std::uint32_t kByteBits = 8;
inline constexpr std::size_t kHalfBytes = 2;
inline constexpr std::size_t kWordBytes = 4;

[[nodiscard]] inline std::uint8_t U8(std::span<const std::byte> bytes,
                                     std::size_t at) {
  return std::to_integer<std::uint8_t>(bytes[at]);
}

[[nodiscard]] inline std::int8_t S8(std::span<const std::byte> bytes,
                                    std::size_t at) {
  return static_cast<std::int8_t>(U8(bytes, at));
}

[[nodiscard]] inline std::uint16_t U16(std::span<const std::byte> bytes,
                                       std::size_t at) {
  return static_cast<std::uint16_t>(U8(bytes, at) |
                                    (U8(bytes, at + 1) << kByteBits));
}

[[nodiscard]] inline std::int16_t S16(std::span<const std::byte> bytes,
                                      std::size_t at) {
  return static_cast<std::int16_t>(U16(bytes, at));
}

[[nodiscard]] inline std::uint32_t U32(std::span<const std::byte> bytes,
                                       std::size_t at) {
  std::uint32_t word = 0;
  for (std::size_t index = 0; index < kWordBytes; ++index) {
    word |= static_cast<std::uint32_t>(U8(bytes, at + index))
            << (kByteBits * index);
  }
  return word;
}

[[nodiscard]] inline std::int32_t S32(std::span<const std::byte> bytes,
                                      std::size_t at) {
  return static_cast<std::int32_t>(U32(bytes, at));
}

inline void PutU8(std::span<std::byte> bytes, std::size_t at,
                  std::uint8_t value) {
  bytes[at] = static_cast<std::byte>(value);
}

inline void PutU16(std::span<std::byte> bytes, std::size_t at,
                   std::uint16_t value) {
  for (std::size_t index = 0; index < kHalfBytes; ++index) {
    bytes[at + index] = static_cast<std::byte>(value >> (kByteBits * index));
  }
}

inline void PutU32(std::span<std::byte> bytes, std::size_t at,
                   std::uint32_t value) {
  for (std::size_t index = 0; index < kWordBytes; ++index) {
    bytes[at + index] = static_cast<std::byte>(value >> (kByteBits * index));
  }
}

inline void AppendU8(std::vector<std::byte>& bytes, std::uint8_t value) {
  bytes.push_back(static_cast<std::byte>(value));
}

inline void AppendU16(std::vector<std::byte>& bytes, std::uint16_t value) {
  for (std::size_t index = 0; index < kHalfBytes; ++index) {
    bytes.push_back(static_cast<std::byte>(value >> (kByteBits * index)));
  }
}

inline void AppendU32(std::vector<std::byte>& bytes, std::uint32_t value) {
  for (std::size_t index = 0; index < kWordBytes; ++index) {
    bytes.push_back(static_cast<std::byte>(value >> (kByteBits * index)));
  }
}

}  // namespace VS::Content::mpd
