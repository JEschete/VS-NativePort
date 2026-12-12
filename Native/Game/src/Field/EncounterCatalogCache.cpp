#include "Field/EncounterCatalogCache.hpp"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "Platform/AtomicFile.hpp"
#include "Platform/Sha256.hpp"

namespace VS::Game::encounter_cache {
namespace {

constexpr std::string_view kMagic = "VSEC";
// Bump when projection or source-validation semantics change, not just layout.
// 2: each zone carries the key of its own inputs.
constexpr std::uint32_t kVersion = 2;
constexpr std::size_t kMaxCacheBytes = std::size_t{64} * 1024 * 1024;
constexpr std::size_t kBitsPerByte = 8;
constexpr std::size_t kPrefixBytes = kMagic.size() + sizeof(kVersion);
constexpr auto kHeaderBytes = kPrefixBytes + 2 * Core::kSha256DigestBytes;

std::string_view DigestText(const Core::Sha256Digest& digest) {
  return {reinterpret_cast<const char*>(digest.data()), digest.size()};
}

template <typename T>
auto Fields(T& value) {
  using Plain = std::remove_const_t<T>;
  if constexpr (std::is_same_v<Plain, EncounterPosition>) {
    return std::tie(value.x, value.z, value.facing, value.surface);
  } else if constexpr (std::is_same_v<Plain, EncounterEnemy>) {
    return std::tie(value.index, value.name, value.hp, value.mp,
                    value.secondary_model, value.unavailable_reason,
                    value.spawn_asset, value.spawn_index);
  } else if constexpr (std::is_same_v<Plain, EncounterDoor>) {
    return std::tie(value.index, value.destination_zone, value.destination_room,
                    value.tile_x, value.tile_z, value.layer, value.destination,
                    value.required_flag, value.required_value, value.door_id,
                    value.entry_step);
  } else if constexpr (std::is_same_v<Plain, EncounterRoom>) {
    return std::tie(value.index, value.asset, value.width, value.depth,
                    value.entrance, value.unavailable_reason, value.floor,
                    value.doors);
  } else if constexpr (std::is_same_v<Plain, CachedZone>) {
    return std::tie(value.key, value.zone);
  } else {
    static_assert(std::is_same_v<Plain, EncounterZone>);
    return std::tie(value.id, value.asset, value.music, value.rooms,
                    value.enemies);
  }
}

class Encoder {
 public:
  void Unsigned(std::uint32_t value) {
    for (std::size_t index = 0; index < sizeof(value); ++index) {
      bytes.push_back(static_cast<char>(value >> (index * kBitsPerByte)));
    }
  }
  void Put(int value) { Unsigned(std::bit_cast<std::uint32_t>(value)); }
  void Put(bool value) { bytes.push_back(value ? '\1' : '\0'); }
  void Put(EncounterFloor value) {
    if (value < EncounterFloor::kSupported ||
        value > EncounterFloor::kNoFloor) {
      throw std::runtime_error("invalid cached floor classification");
    }
    bytes.push_back(static_cast<char>(value));
  }
  void Put(const Core::Sha256Digest& value) { bytes.append(DigestText(value)); }
  void Put(const std::string& value) {
    Count(value.size());
    bytes.append(value);
  }
  template <typename T>
  void Put(std::span<const T> values) {
    Count(values.size());
    for (const auto& value : values) Put(value);
  }
  template <typename T>
  void Put(const std::vector<T>& values) {
    Put(std::span(values));
  }
  template <typename T>
  void Put(const T& value) {
    std::apply([this](const auto&... fields) { (this->Put(fields), ...); },
               Fields(value));
  }
  std::string bytes;

 private:
  void Count(std::size_t count) {
    if (!std::in_range<std::uint32_t>(count)) {
      throw std::runtime_error("encounter cache field is too large");
    }
    Unsigned(static_cast<std::uint32_t>(count));
  }
};

class Decoder {
 public:
  explicit Decoder(std::string_view bytes) : remaining_(bytes) {}

  std::string_view Take(std::size_t count) {
    if (count > remaining_.size()) {
      throw std::runtime_error("truncated encounter cache");
    }
    const auto value = remaining_.substr(0, count);
    remaining_.remove_prefix(count);
    return value;
  }
  std::uint32_t Unsigned() {
    const auto bytes = Take(sizeof(std::uint32_t));
    std::uint32_t value = 0;
    for (std::size_t index = 0; index < bytes.size(); ++index) {
      value |=
          static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[index]))
          << (index * kBitsPerByte);
    }
    return value;
  }
  void Get(int& value) { value = std::bit_cast<int>(Unsigned()); }
  void Get(bool& value) {
    const auto byte = static_cast<unsigned char>(Take(1).front());
    if (byte > 1) throw std::runtime_error("invalid cached boolean");
    value = byte != 0;
  }
  void Get(EncounterFloor& value) {
    const auto byte = static_cast<unsigned char>(Take(1).front());
    if (byte > static_cast<unsigned char>(EncounterFloor::kNoFloor)) {
      throw std::runtime_error("invalid cached floor classification");
    }
    value = static_cast<EncounterFloor>(byte);
  }
  void Get(Core::Sha256Digest& value) {
    const auto bytes = Take(value.size());
    std::ranges::transform(bytes, value.begin(), [](char byte) {
      return static_cast<std::uint8_t>(byte);
    });
  }
  void Get(std::string& value) { value = Take(Unsigned()); }
  template <typename T>
  void Get(std::vector<T>& values) {
    const auto count = Unsigned();
    if (count > remaining_.size()) {
      throw std::runtime_error("invalid encounter cache count");
    }
    // Do not allocate from an unvalidated count. Each record must decode
    // successfully before it can grow the result.
    for (std::uint32_t index = 0; index < count; ++index) {
      T value{};
      Get(value);
      values.push_back(std::move(value));
    }
  }
  template <typename T>
  void Get(T& value) {
    std::apply([this](auto&... fields) { (this->Get(fields), ...); },
               Fields(value));
  }
  void Finish() const {
    if (!remaining_.empty()) {
      throw std::runtime_error("trailing encounter cache bytes");
    }
  }

 private:
  std::string_view remaining_;
};

std::expected<std::string, std::string> ReadBytes(
    const std::filesystem::path& path) {
  std::ifstream file(path, std::ios::binary | std::ios::ate);
  if (!file) return std::unexpected("cannot open encounter cache");
  const auto size = file.tellg();
  if (size < 0 || size > static_cast<std::streamoff>(kMaxCacheBytes)) {
    return std::unexpected("invalid encounter cache file size");
  }
  std::string bytes(static_cast<std::size_t>(size), '\0');
  file.seekg(0);
  if (!file.read(bytes.data(), static_cast<std::streamsize>(bytes.size()))) {
    return std::unexpected("cannot read encounter cache");
  }
  return bytes;
}

}  // namespace

std::expected<std::optional<Contents>, std::string> Read(
    const std::filesystem::path& path, const Core::Sha256Digest& identity) {
  std::error_code error;
  const bool exists = std::filesystem::exists(path, error);
  if (error) return std::unexpected(error.message());
  if (!exists) return std::nullopt;
  auto bytes = ReadBytes(path);
  if (!bytes) return std::unexpected(bytes.error());
  try {
    Decoder file(*bytes);
    if (file.Take(kMagic.size()) != kMagic) {
      return std::unexpected("invalid encounter cache signature");
    }
    if (file.Unsigned() != kVersion) return std::nullopt;
    const bool current = file.Take(identity.size()) == DigestText(identity);
    const auto expected = file.Take(Core::kSha256DigestBytes);
    const std::string_view payload =
        std::string_view(*bytes).substr(kHeaderBytes);
    const auto digest = Platform::Sha256Of(std::as_bytes(std::span(payload)));
    if (!digest) return std::unexpected(digest.error());
    if (expected != DigestText(*digest)) {
      return std::unexpected("encounter cache checksum mismatch");
    }
    Decoder records(payload);
    Contents contents{.current = current, .zones = {}};
    records.Get(contents.zones);
    records.Finish();
    if (contents.zones.empty()) {
      return std::unexpected("empty encounter cache");
    }
    return contents;
  } catch (const std::runtime_error& error) {
    return std::unexpected(error.what());
  }
}

std::expected<void, std::string> Write(const std::filesystem::path& path,
                                       const Core::Sha256Digest& identity,
                                       std::span<const CachedZone> zones) {
  try {
    Encoder payload;
    payload.Put(zones);
    if (payload.bytes.size() > kMaxCacheBytes - kHeaderBytes) {
      return std::unexpected("encounter cache exceeds its size limit");
    }
    const auto digest =
        Platform::Sha256Of(std::as_bytes(std::span(payload.bytes)));
    if (!digest) return std::unexpected(digest.error());
    Encoder file;
    file.bytes = kMagic;
    file.Unsigned(kVersion);
    file.bytes.append(DigestText(identity));
    file.bytes.append(DigestText(*digest));
    file.bytes.append(payload.bytes);
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    if (error) return std::unexpected(error.message());
    return Platform::WriteFileAtomically(path, file.bytes);
  } catch (const std::runtime_error& error) {
    return std::unexpected(error.what());
  }
}

}  // namespace VS::Game::encounter_cache
