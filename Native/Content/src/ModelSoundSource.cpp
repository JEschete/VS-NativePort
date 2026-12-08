#include "Content/ModelSoundSource.hpp"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <format>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace VS::Content {
namespace {
using Bytes = std::span<const std::byte>;
template <typename T>
using Result = std::expected<T, std::string>;

constexpr std::size_t kWordBytes = sizeof(std::uint32_t);
constexpr std::uint32_t kAkaoMagic = 0x4F414B41;
constexpr std::size_t kPairCountAt = 4;
constexpr std::size_t kBankSelectorAt = 8;
constexpr std::size_t kEntryOffsetsAt = 0x10;
constexpr std::size_t kEntryOrigin = 0x20;
constexpr std::size_t kPairBytes = 4;
constexpr std::uint16_t kAbsentProgram = 0xFFFF;

std::unexpected<std::string> Fail(std::size_t at, std::string_view message) {
  return std::unexpected(
      std::format("model sound byte 0x{:X}: {}", at, message));
}

bool Contains(Bytes bytes, std::size_t at, std::size_t count) {
  return at <= bytes.size() && count <= bytes.size() - at;
}

template <typename T>
T ReadLe(Bytes bytes, std::size_t at) {
  T value{};
  std::memcpy(&value, bytes.subspan(at, sizeof value).data(), sizeof value);
  if constexpr (std::endian::native == std::endian::big) {
    value = std::byteswap(value);
  }
  return value;
}

Result<ModelSoundPairSource> ReadPair(Bytes bytes, std::size_t blob,
                                      std::size_t offset_at) {
  const auto relative =
      std::int64_t{kEntryOrigin} + ReadLe<std::int32_t>(bytes, offset_at);
  if (relative < 0 ||
      static_cast<std::uint64_t>(relative) > bytes.size() - blob) {
    return Fail(offset_at, "pair entry lies outside the effect");
  }
  const auto entry = blob + static_cast<std::size_t>(relative);
  if (!Contains(bytes, entry, kPairBytes)) {
    return Fail(offset_at, "pair entry is truncated");
  }
  ModelSoundPairSource pair{.entry_offset = entry,
                            .first_program = std::nullopt,
                            .second_program = std::nullopt};
  for (std::size_t half = 0; half < 2; ++half) {
    const auto at = entry + half * sizeof(std::uint16_t);
    const auto offset = ReadLe<std::uint16_t>(bytes, at);
    if (offset == kAbsentProgram) continue;
    const std::size_t start = entry + kPairBytes;
    if (offset >= bytes.size() - start) {
      return Fail(at, "program start lies outside the sound section");
    }
    (half == 0 ? pair.first_program : pair.second_program) = start + offset;
  }
  return pair;
}

Result<ModelSoundEffectSource> ReadEffect(Bytes bytes, std::size_t blob) {
  if (!Contains(bytes, blob, kEntryOffsetsAt)) {
    return Fail(blob, "effect header is truncated");
  }
  if (ReadLe<std::uint32_t>(bytes, blob) != kAkaoMagic) {
    return Fail(blob, "effect header lacks AKAO magic");
  }
  const auto count = ReadLe<std::int32_t>(bytes, blob + kPairCountAt);
  const std::size_t offsets = blob + kEntryOffsetsAt;
  if (count <= 0 ||
      static_cast<std::size_t>(count) > (bytes.size() - offsets) / kWordBytes) {
    return Fail(blob + kPairCountAt, "invalid or truncated pair offset table");
  }
  ModelSoundEffectSource effect{.header_offset = blob,
                                .sample_bank_selector = ReadLe<std::int32_t>(
                                    bytes, blob + kBankSelectorAt),
                                .pairs = {}};
  effect.pairs.reserve(static_cast<std::size_t>(count));
  for (std::size_t index = 0; index < static_cast<std::size_t>(count);
       ++index) {
    auto pair = ReadPair(bytes, blob, offsets + index * kWordBytes);
    if (!pair) return std::unexpected(pair.error());
    effect.pairs.push_back(*std::move(pair));
  }
  return effect;
}
}  // namespace

std::expected<ModelSoundBankSource, std::string> ReadModelSoundBankSource(
    std::span<const std::byte> bytes) {
  ModelSoundBankSource bank;
  if (bytes.empty()) return bank;
  if (!Contains(bytes, 0, kWordBytes)) {
    return Fail(0, "bank header is truncated");
  }
  const auto count = ReadLe<std::uint32_t>(bytes, 0);
  if (count > (bytes.size() - kWordBytes) / kWordBytes) {
    return Fail(0, "slot offset table is truncated");
  }
  const std::size_t table_end = (std::size_t{count} + 1) * kWordBytes;
  bank.slots.resize(count);
  std::map<std::size_t, std::size_t> effects;
  for (std::size_t slot = 0; slot < count; ++slot) {
    const std::size_t at = (slot + 1) * kWordBytes;
    const auto offset = ReadLe<std::int32_t>(bytes, at);
    if (offset == 0) continue;
    if (offset < 0 || static_cast<std::size_t>(offset) < table_end) {
      return Fail(at, "effect offset precedes the end of the slot table");
    }
    const auto blob = static_cast<std::size_t>(offset);
    const auto found = effects.find(blob);
    if (found != effects.end()) {
      bank.slots[slot] = found->second;
      continue;
    }
    auto effect = ReadEffect(bytes, blob);
    if (!effect) return std::unexpected(effect.error());
    bank.slots[slot] = bank.effects.size();
    effects.emplace(blob, bank.effects.size());
    bank.effects.push_back(*std::move(effect));
  }
  return bank;
}
}  // namespace VS::Content
