#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace VS::Content {
// Reading and writing the byte fields of an original record, and the
// hexadecimal text offline provenance files keep for the rest.
namespace source_bytes {
// The little-endian unsigned value of the `width` bytes at `bytes[offset]`.
[[nodiscard]] std::uint32_t Read(std::span<const std::byte> bytes,
                                 std::size_t offset, std::size_t width);
// Appends the low `width` bytes of `value`, least significant first.
void Append(std::vector<std::byte>& bytes, std::uint32_t value,
            std::size_t width);
// Lowercase hexadecimal, two digits per byte.
[[nodiscard]] std::string Hex(std::span<const std::byte> bytes);
// The bytes `hex` spells; nothing when its length is odd or it holds a
// character other than 0-9 and a-f.
[[nodiscard]] std::optional<std::vector<std::byte>> Unhex(std::string_view hex);
}  // namespace source_bytes
}  // namespace VS::Content
