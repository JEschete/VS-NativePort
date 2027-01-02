#ifdef _WIN32
#include <Windows.h>
#include <bcrypt.h>
#else
#include <openssl/evp.h>
#include <sys/file.h>
#include <sys/stat.h>

#include <cerrno>
#include <cstdio>
#endif

#include <algorithm>
#include <array>
#include <cctype>
#include <cwchar>
#include <format>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "Content/Disc.hpp"
#include "Core/Log.hpp"
#include "Launcher/Setup.hpp"
#include "Platform/Paths.hpp"

namespace VS::Launcher {
namespace {
std::string FileError(const std::filesystem::path& path) {
#ifdef _WIN32
  const auto error =
      std::system_category().message(static_cast<int>(GetLastError()));
#else
  const auto error = std::generic_category().message(errno);
#endif
  return "Cannot read disc file " + Platform::PathText(path) + ": " + error +
         "\nClose programs that are modifying the image and try again.";
}

std::expected<std::unique_ptr<void, CloseDiscHandle>, std::string> Lock(
    const std::filesystem::path& path) {
#ifdef _WIN32
  const HANDLE handle =
      CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                  OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
  if (handle == INVALID_HANDLE_VALUE) return std::unexpected(FileError(path));
  return std::unique_ptr<void, CloseDiscHandle>(handle);
#else
  std::unique_ptr<void, CloseDiscHandle> handle(
      std::fopen(path.c_str(), "rbe"));
  if (!handle || flock(fileno(static_cast<std::FILE*>(handle.get())),
                       LOCK_SH | LOCK_NB) != 0) {
    return std::unexpected(FileError(path));
  }
  return handle;
#endif
}

#ifdef _WIN32
struct CryptoHandles {
  BCRYPT_ALG_HANDLE algorithm = nullptr;
  BCRYPT_HASH_HANDLE hash = nullptr;
  ~CryptoHandles() {
    const bool hash_failed = hash && BCryptDestroyHash(hash) < 0;
    const bool provider_failed =
        algorithm && BCryptCloseAlgorithmProvider(algorithm, 0) < 0;
    try {
      if (hash_failed) {
        VS::Core::LogWarn("launcher.verify",
                          "Cannot release SHA-256 hash handle");
      }
      if (provider_failed) {
        VS::Core::LogWarn("launcher.verify", "Cannot release SHA-256 provider");
      }
    } catch (...) {
      OutputDebugStringW(L"Cannot log the SHA-256 handle release failure");
    }
  }
};

std::expected<std::uint64_t, std::string> FileSize(
    HANDLE handle, const std::filesystem::path& path) {
  LARGE_INTEGER bytes{};
  if (!GetFileSizeEx(handle, &bytes) || bytes.QuadPart < 0) {
    return std::unexpected(FileError(path));
  }
  return static_cast<std::uint64_t>(bytes.QuadPart);
}
#else
std::expected<std::uint64_t, std::string> FileSize(
    void* handle, const std::filesystem::path& path) {
  struct stat info{};
  if (fstat(fileno(static_cast<std::FILE*>(handle)), &info) != 0) {
    return std::unexpected(FileError(path));
  }
  if (!S_ISREG(info.st_mode) || info.st_size < 0) {
    return std::unexpected("Not a regular file: " + Platform::PathText(path));
  }
  return static_cast<std::uint64_t>(info.st_size);
}
#endif

// Fills the buffer it is given and returns how many bytes it wrote, 0 at the
// end.
using ReadChunk = std::function<std::expected<std::size_t, std::string>(
    std::span<unsigned char>)>;

ReadChunk FileChunks(void* handle, const std::filesystem::path& path) {
  return [handle, &path](std::span<unsigned char> buffer)
             -> std::expected<std::size_t, std::string> {
#ifdef _WIN32
    DWORD count = 0;
    if (!ReadFile(handle, buffer.data(), static_cast<DWORD>(buffer.size()),
                  &count, nullptr)) {
      return std::unexpected(FileError(path));
    }
    return count;
#else
    auto* file = static_cast<std::FILE*>(handle);
    const auto count = std::fread(buffer.data(), 1, buffer.size(), file);
    if (std::ferror(file)) return std::unexpected(FileError(path));
    return count;
#endif
  };
}

std::expected<std::string, std::string> Hash(const ReadChunk& read,
                                             std::uint64_t bytes,
                                             const HashProgress& progress) {
#ifdef _WIN32
  CryptoHandles crypto;
  NTSTATUS status = BCryptOpenAlgorithmProvider(
      &crypto.algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0);
  if (status >= 0) {
    status = BCryptCreateHash(crypto.algorithm, &crypto.hash, nullptr, 0,
                              nullptr, 0, 0);
  }
  if (status < 0) {
    return std::unexpected(std::format("Cannot initialize SHA-256 (0x{:08X}).",
                                       static_cast<std::uint32_t>(status)));
  }
#else
  std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> crypto(
      EVP_MD_CTX_new(), &EVP_MD_CTX_free);
  if (!crypto || EVP_DigestInit_ex(crypto.get(), EVP_sha256(), nullptr) != 1) {
    return std::unexpected("Cannot initialize SHA-256.");
  }
#endif
  constexpr std::size_t kChunkBytes = std::size_t{1024} * 1024;
  std::vector<unsigned char> buffer(
      std::clamp<std::uint64_t>(bytes, 1, kChunkBytes));
  std::uint64_t total = 0;
  int previous_percent = 0;
  if (progress) progress(0);
  for (;;) {
    const auto count = read(buffer);
    if (!count) return std::unexpected(count.error());
    if (*count == 0) break;
#ifdef _WIN32
    status = BCryptHashData(crypto.hash, buffer.data(),
                            static_cast<ULONG>(*count), 0);
    if (status < 0) {
      return std::unexpected(std::format("Cannot hash disc bytes (0x{:08X}).",
                                         static_cast<std::uint32_t>(status)));
    }
#else
    if (EVP_DigestUpdate(crypto.get(), buffer.data(), *count) != 1) {
      return std::unexpected("Cannot hash disc bytes.");
    }
#endif
    total += *count;
    const int percent =
        bytes == 0
            ? kPercentComplete
            : static_cast<int>(static_cast<double>(total) /
                               static_cast<double>(bytes) * kPercentComplete);
    if (progress && percent != previous_percent) {
      progress(percent);
      previous_percent = percent;
    }
  }
  if (total != bytes) {
    return std::unexpected("The disc file changed while being read.");
  }
  constexpr std::size_t kDigestBytes = 32;
  std::array<unsigned char, kDigestBytes> digest{};
#ifdef _WIN32
  status = BCryptFinishHash(crypto.hash, digest.data(),
                            static_cast<ULONG>(digest.size()), 0);
  if (status < 0) return std::unexpected("Cannot finish the SHA-256 checksum.");
#else
  unsigned length = 0;
  if (EVP_DigestFinal_ex(crypto.get(), digest.data(), &length) != 1 ||
      length != digest.size()) {
    return std::unexpected("Cannot finish the SHA-256 checksum.");
  }
#endif
  constexpr char kHex[] = "0123456789ABCDEF";
  constexpr int kNibbleBits = 4;
  constexpr int kNibbleMask = 0xF;
  std::string result;
  result.reserve(digest.size() * 2);
  for (const auto value : digest) {
    result.push_back(kHex[value >> kNibbleBits]);
    result.push_back(kHex[value & kNibbleMask]);
  }
  if (progress && previous_percent != kPercentComplete) {
    progress(kPercentComplete);
  }
  return result;
}

std::string ChecksumMismatch(std::string_view checksum) {
  return std::format(
      "Unsupported or modified disc: checksum mismatch.\n"
      "Required: Vagrant Story USA (SLUS-01040), unmodified raw dump.\n"
      "Expected SHA-256: {}\n"
      "Selected SHA-256: {}\n"
      "Expected SHA-1: {}\n"
      "Use your own matching dump. No extraction or game launch was started.",
      kSupportedDiscSha256, checksum, kSupportedDiscSha1);
}

// A CHD is compressed, so its identity is that of the sectors it decodes to.
std::expected<VerifiedDisc, std::string> VerifyChd(
    const std::filesystem::path& chd, const HashProgress& progress) {
  auto handle = Lock(chd);
  if (!handle) return std::unexpected(handle.error());
  const auto disc = Content::Disc::Open(chd);
  if (!disc) {
    return std::unexpected("Unsupported or damaged CHD.\n" + disc.error() +
                           "\nNo extraction or game launch was started.");
  }
  const std::uint64_t sectors = (*disc)->SectorCount();
  const std::uint64_t bytes = sectors * Content::Disc::SectorRaw;
  if (bytes != kSupportedDiscBytes) {
    return std::unexpected(std::format(
        "Wrong CHD size: it holds {} bytes of disc data.\n"
        "This build requires the unmodified Vagrant Story USA (SLUS-01040) "
        "raw dump: exactly {} bytes.\n"
        "Renaming a different image will not make it compatible. "
        "No extraction or game launch was started.",
        bytes, kSupportedDiscBytes));
  }
  std::uint64_t sector = 0;
  const auto checksum = Hash(
      [&](std::span<unsigned char> buffer)
          -> std::expected<std::size_t, std::string> {
        const auto count = static_cast<std::uint32_t>(std::min<std::uint64_t>(
            sectors - sector, buffer.size() / Content::Disc::SectorRaw));
        if (count == 0) return 0;
        if (auto result = (*disc)->ReadRawSectors(
                static_cast<std::uint32_t>(sector), count, buffer);
            !result) {
          return std::unexpected(result.error());
        }
        sector += count;
        return std::size_t{count} * Content::Disc::SectorRaw;
      },
      bytes, progress);
  if (!checksum) return std::unexpected(checksum.error());
  if (*checksum != kSupportedDiscSha256) {
    return std::unexpected(ChecksumMismatch(*checksum));
  }
  return VerifiedDisc{std::filesystem::absolute(chd).lexically_normal(),
                      *checksum, std::move(*handle)};
}
}  // namespace

void CloseDiscHandle::operator()(void* handle) const {
#ifdef _WIN32
  if (handle && !CloseHandle(handle)) {
#else
  if (handle && std::fclose(static_cast<std::FILE*>(handle)) != 0) {
#endif
    VS::Core::LogWarn("launcher.verify",
                      "Cannot close disc verification handle");
  }
}

std::expected<std::string, std::string> Sha256File(
    const std::filesystem::path& file, const HashProgress& progress) {
  auto handle = Lock(file);
  if (!handle) return std::unexpected(handle.error());
  const auto bytes = FileSize(handle->get(), file);
  if (!bytes) return std::unexpected(bytes.error());
  return Hash(FileChunks(handle->get(), file), *bytes, progress);
}

std::expected<VerifiedDisc, std::string> VerifyDisc(
    const std::filesystem::path& cue, const HashProgress& progress) {
  auto extension = Platform::PathText(cue.extension());
  std::ranges::transform(extension, extension.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  if (extension == ".chd") {
    return VerifyChd(cue, progress);
  }
  // The checksum below is what identifies the disc, so a BIN needs no CUE.
  const auto image =
      extension == ".bin"
          ? std::expected<std::filesystem::path, std::string>(
                std::filesystem::absolute(cue).lexically_normal())
          : ValidateCue(cue);
  if (!image) return std::unexpected(image.error());
  auto handle = Lock(*image);
  if (!handle) return std::unexpected(handle.error());
  const auto bytes = FileSize(handle->get(), *image);
  if (!bytes) return std::unexpected(bytes.error());
  if (*bytes != kSupportedDiscBytes) {
    return std::unexpected(std::format(
        "Wrong BIN size: {} bytes.\n"
        "This build requires the unmodified Vagrant Story USA (SLUS-01040) "
        "raw dump: exactly {} bytes.\n"
        "Renaming a different image will not make it compatible. "
        "No extraction or game launch was started.",
        *bytes, kSupportedDiscBytes));
  }
  const auto checksum =
      Hash(FileChunks(handle->get(), *image), *bytes, progress);
  if (!checksum) return std::unexpected(checksum.error());
  if (*checksum != kSupportedDiscSha256) {
    return std::unexpected(ChecksumMismatch(*checksum));
  }
  return VerifiedDisc{*image, *checksum, std::move(*handle)};
}
}  // namespace VS::Launcher
