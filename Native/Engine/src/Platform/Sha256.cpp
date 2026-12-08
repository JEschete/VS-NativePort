#include "Platform/Sha256.hpp"

#include <Windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <span>
#include <string>

namespace VS::Platform {

std::expected<Core::Sha256Digest, std::string> Sha256Of(
    std::span<const std::byte> bytes) {
  BCRYPT_HASH_HANDLE hash = nullptr;
  NTSTATUS status = BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &hash, nullptr,
                                     0, nullptr, 0, 0);
  if (status < 0) {
    return std::unexpected(std::format("cannot initialize SHA-256 (0x{:08X})",
                                       static_cast<std::uint32_t>(status)));
  }
  constexpr std::size_t kChunkBytes = std::size_t{1024} * 1024;
  while (!bytes.empty() && status >= 0) {
    const auto count = std::min(bytes.size(), kChunkBytes);
    // CNG documents this input as read-only despite its non-const pointer.
    auto* input = const_cast<unsigned char*>(
        reinterpret_cast<const unsigned char*>(bytes.data()));
    status = BCryptHashData(hash, input, static_cast<ULONG>(count), 0);
    bytes = bytes.subspan(count);
  }
  Core::Sha256Digest digest{};
  if (status >= 0) {
    status = BCryptFinishHash(hash, digest.data(),
                              static_cast<ULONG>(digest.size()), 0);
  }
  const NTSTATUS released = BCryptDestroyHash(hash);
  if (status < 0 || released < 0) {
    return std::unexpected(
        std::format("SHA-256 failed (hash 0x{:08X}, release 0x{:08X})",
                    static_cast<std::uint32_t>(status),
                    static_cast<std::uint32_t>(released)));
  }
  return digest;
}

}  // namespace VS::Platform
