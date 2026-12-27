#include "Content/SequenceDirectory.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/ModelSoundSource.hpp"

namespace VS::Content {
namespace {
using Bytes = std::span<const std::byte>;
using Output = std::span<std::byte>;
using Core::kNoSequenceTarget;
template <typename T>
using Result = std::expected<T, std::string>;

constexpr std::uint32_t kMagic = 0x4F414B41;
constexpr std::size_t kHalf = sizeof(std::uint16_t);
constexpr std::size_t kWord = sizeof(std::uint32_t);
constexpr std::size_t kId = 4;
constexpr std::size_t kLength = 6;
constexpr std::size_t kReverb = 8;
constexpr std::size_t kSampleBank = 0x14;
constexpr std::size_t kEnabled = 0x20;
constexpr std::size_t kKeyed = 0x24;
constexpr std::size_t kAllocated = 0x28;
constexpr std::size_t kPatchOffset = 0x30;
constexpr std::size_t kDrumOffset = 0x34;
constexpr std::size_t kResume = 0x38;
constexpr std::size_t kRelease = 0x3C;
constexpr std::size_t kMusicHeader = 0x40;
constexpr std::size_t kChannels = 32;
constexpr std::size_t kPatches = 16;
constexpr std::size_t kPatchHeader = kPatches * kHalf;
constexpr std::uint16_t kMutedPatch = 0x8000;
constexpr std::size_t kEntryBytes = 8;
constexpr std::size_t kZoneMode = 5;
constexpr std::uint8_t kPan = 0x7F;
constexpr std::uint8_t kDrumReverb = 0x80;
constexpr std::size_t kSharedCount = 384;
constexpr std::size_t kShortCount = 128;
constexpr std::size_t kEffectHeader = 0x10;
constexpr std::size_t kPairCount = 4;
constexpr std::size_t kSelector = 8;
constexpr std::size_t kPairOrigin = 0x20;
constexpr std::uint16_t kAbsent = 0xFFFF;
constexpr std::uint16_t kBankMask = 0x7FFF;
constexpr std::uint16_t kUsesTags = 0x8000;

std::unexpected<std::string> Fail(std::size_t at, std::string_view reason) {
  return std::unexpected(
      std::format("sequence directory byte 0x{:X}: {}", at, reason));
}

template <typename T>
T Read(Bytes bytes, std::size_t at) {
  T value{};
  std::memcpy(&value, bytes.subspan(at, sizeof value).data(), sizeof value);
  if constexpr (std::endian::native == std::endian::big) {
    value = std::byteswap(value);
  }
  return value;
}

template <typename T>
void Write(Output bytes, std::size_t at, T value) {
  if constexpr (std::endian::native == std::endian::big) {
    value = std::byteswap(value);
  }
  std::memcpy(bytes.subspan(at, sizeof value).data(), &value, sizeof value);
}

struct PatchRange {
  std::size_t first = 0;
  std::size_t end = 0;
};

struct MusicLayout {
  std::size_t code_start = 0;
  std::size_t code_end = 0;
  std::size_t drums = 0;
  std::size_t end = 0;
  std::vector<PatchRange> patches;
};

// Offset words are relative to their own fields. A missing table leaves
// the following region as the limit, never the end of the padded file.
Result<MusicLayout> MusicRegions(Bytes bytes, std::uint32_t enabled) {
  if (bytes.size() < kMusicHeader) return Fail(0, "short music header");
  MusicLayout layout;
  layout.end = Read<std::uint16_t>(bytes, kLength);
  layout.code_start = kMusicHeader + kHalf * std::popcount(enabled);
  if (layout.end > bytes.size() || layout.end < layout.code_start) {
    return Fail(kLength, "invalid music extent or truncated channel offsets");
  }
  layout.drums = layout.end;
  const auto drums = Read<std::uint32_t>(bytes, kDrumOffset);
  if (drums != 0) {
    if (drums >= layout.end - kDrumOffset ||
        kDrumOffset + drums < layout.code_start ||
        (layout.end - kDrumOffset - drums) % kEntryBytes != 0) {
      return Fail(kDrumOffset, "invalid drum region");
    }
    layout.drums = kDrumOffset + drums;
  }
  layout.code_end = layout.drums;
  const auto patches = Read<std::uint32_t>(bytes, kPatchOffset);
  if (patches == 0) return layout;
  if (patches > layout.drums - kPatchOffset ||
      kPatchOffset + patches < layout.code_start ||
      layout.drums - kPatchOffset - patches < kPatchHeader) {
    return Fail(kPatchOffset, "invalid patch region");
  }
  layout.code_end = kPatchOffset + patches;
  layout.patches.resize(kPatches);
  std::size_t field = layout.code_end;
  for (auto& patch : layout.patches) {
    const auto offset = Read<std::uint16_t>(bytes, field);
    if (offset <= kMutedPatch) {
      patch.first = layout.code_end + kPatchHeader + offset;
      if (offset % kEntryBytes != 0 || patch.first >= layout.drums) {
        return Fail(field, "patch points outside the zone records");
      }
      patch.end = layout.drums;
    }
    field += kHalf;
  }
  for (auto& patch : layout.patches) {
    for (const auto& next : layout.patches) {
      if (next.first > patch.first) patch.end = std::min(patch.end, next.first);
    }
  }
  return layout;
}

using Entry = std::array<std::uint8_t, kEntryBytes>;

Entry ReadEntry(Bytes bytes, std::size_t at) {
  Entry entry{};
  std::memcpy(entry.data(), bytes.subspan(at, kEntryBytes).data(), kEntryBytes);
  return entry;
}

void WriteEntry(Output bytes, std::size_t at, const Entry& entry) {
  std::memcpy(bytes.subspan(at, kEntryBytes).data(), entry.data(), kEntryBytes);
}

Result<void> ReadKeymaps(Bytes bytes, const MusicLayout& layout,
                         Core::SequenceMusic& music) {
  for (const auto& patch : layout.patches) {
    auto& zones = music.patches.emplace_back();
    if (patch.first == 0) continue;
    for (std::size_t at = patch.first;; at += kEntryBytes) {
      if (at + kEntryBytes > patch.end) {
        return Fail(at, "unterminated patch zones");
      }
      const auto [instrument, low, high, attack, sustain, mode, release,
                  scale] = ReadEntry(bytes, at);
      // The player selects the first zone unconditionally and tests the
      // *next* zone's mode, not a key bound or an all-zero instrument.
      if (!zones.empty() && mode == 0) break;
      zones.push_back(
          {instrument, low, high, {attack, sustain, mode, release}, scale});
    }
  }
  for (std::size_t at = layout.drums; at < layout.end; at += kEntryBytes) {
    const auto [instrument, note, attack, sustain, mode, release, scale,
                flags] = ReadEntry(bytes, at);
    music.drums.push_back({instrument,
                           note,
                           {attack, sustain, mode, release},
                           scale,
                           static_cast<std::uint8_t>(flags & kPan),
                           (flags & kDrumReverb) != 0});
  }
  return {};
}

Result<void> WriteKeymaps(Output bytes, const MusicLayout& layout,
                          const Core::SequenceMusic& music) {
  if (music.patches.size() != layout.patches.size() ||
      music.drums.size() != (layout.end - layout.drums) / kEntryBytes) {
    return Fail(kPatchOffset, "keymaps do not fit the music layout");
  }
  for (std::size_t i = 0; i < layout.patches.size(); ++i) {
    const auto& patch = layout.patches[i];
    const auto& zones = music.patches[i];
    if (patch.first == 0 && zones.empty()) continue;
    if (zones.empty() ||
        zones.size() >= (patch.end - patch.first) / kEntryBytes) {
      return Fail(layout.code_end + i * kHalf, "zones do not fit the patch");
    }
    std::size_t at = patch.first;
    for (const auto& zone : zones) {
      const auto& env = zone.envelope;
      if (at != patch.first && env.sustain_mode == 0) {
        return Fail(at, "zone mode would terminate the patch");
      }
      WriteEntry(bytes, at,
                 {zone.instrument, zone.low_key, zone.high_key, env.attack_rate,
                  env.sustain_rate, env.sustain_mode, env.release_rate,
                  zone.volume_scale});
      at += kEntryBytes;
    }
    bytes[at + kZoneMode] = std::byte{};
  }
  std::size_t at = layout.drums;
  for (const auto& drum : music.drums) {
    if (drum.pan > kPan) return Fail(at, "drum pan exceeds seven bits");
    const auto flags =
        static_cast<std::uint8_t>(drum.pan | (drum.reverb ? kDrumReverb : 0));
    const auto& env = drum.envelope;
    WriteEntry(bytes, at,
               {drum.instrument, drum.note, env.attack_rate, env.sustain_rate,
                env.sustain_mode, env.release_rate, drum.volume_scale, flags});
    at += kEntryBytes;
  }
  return {};
}

Result<Core::SequenceProgram> ReadMusic(Bytes bytes) {
  if (bytes.size() < kMusicHeader) return Fail(0, "short music header");
  const auto enabled = Read<std::uint32_t>(bytes, kEnabled);
  const auto layout = MusicRegions(bytes, enabled);
  if (!layout) return std::unexpected(layout.error());
  Core::SequenceProgram program;
  auto& music = program.music.emplace();
  music.sequence_id = Read<std::uint16_t>(bytes, kId);
  music.reverb_mode = Read<std::uint16_t>(bytes, kReverb);
  music.sample_bank = Read<std::uint32_t>(bytes, kSampleBank);
  music.keyed = Read<std::uint32_t>(bytes, kKeyed);
  music.allocated = Read<std::uint32_t>(bytes, kAllocated);
  music.resume_key_on = Read<std::uint32_t>(bytes, kResume);
  music.push_release = Read<std::uint32_t>(bytes, kRelease);
  program.channels.resize(kChannels, kNoSequenceTarget);
  std::size_t field = kMusicHeader;
  for (std::size_t i = 0; i < kChannels; ++i) {
    if ((enabled & (1U << i)) == 0) continue;
    const auto root = field + Read<std::uint16_t>(bytes, field);
    if (root < layout->code_start || root >= layout->code_end) {
      return Fail(field, "channel start outside music program data");
    }
    program.channels[i] = root;
    field += kHalf;
  }
  auto maps = ReadKeymaps(bytes, *layout, music);
  if (!maps) return std::unexpected(maps.error());
  return program;
}

Result<void> WriteMusic(Output bytes, const Core::SequenceProgram& program) {
  if (!program.music || program.channels.size() != kChannels ||
      !program.sounds.empty()) {
    return Fail(0, "expected a music directory with 32 channel slots");
  }
  std::uint32_t enabled = 0;
  for (std::size_t i = 0; i < kChannels; ++i) {
    if (program.channels[i] != kNoSequenceTarget) enabled |= 1U << i;
  }
  const auto layout = MusicRegions(bytes, enabled);
  if (!layout) return std::unexpected(layout.error());
  const auto& music = *program.music;
  Write(bytes, kId, music.sequence_id);
  Write(bytes, kReverb, music.reverb_mode);
  Write(bytes, kSampleBank, music.sample_bank);
  Write(bytes, kEnabled, enabled);
  Write(bytes, kKeyed, music.keyed);
  Write(bytes, kAllocated, music.allocated);
  Write(bytes, kResume, music.resume_key_on);
  Write(bytes, kRelease, music.push_release);
  std::size_t field = kMusicHeader;
  for (const auto root : program.channels) {
    if (root == kNoSequenceTarget) continue;
    if (root < layout->code_start || root >= layout->code_end) {
      return Fail(field, "channel start outside music program data");
    }
    Write(bytes, field, static_cast<std::uint16_t>(root - field));
    field += kHalf;
  }
  return WriteKeymaps(bytes, *layout, music);
}

Core::SequenceSound Sound(std::uint16_t selector) {
  Core::SequenceSound sound;
  sound.sample_bank = selector & kBankMask;
  sound.uses_tags = (selector & kUsesTags) != 0;
  return sound;
}

Result<void> WriteSelector(Output bytes, std::size_t at,
                           const Core::SequenceSound& sound) {
  if (sound.sample_bank > kBankMask) {
    return Fail(at, "sample bank exceeds fifteen bits");
  }
  // Only the low half of a blob's selector word participates in playback.
  Write(bytes, at,
        static_cast<std::uint16_t>(sound.sample_bank |
                                   (sound.uses_tags ? kUsesTags : 0)));
  return {};
}

struct PairLocation {
  std::size_t field;
  std::size_t origin;
};

Result<Core::SequencePair> ReadPair(Bytes bytes, PairLocation location) {
  Core::SequencePair pair;
  for (auto* root : {&pair.first, &pair.second}) {
    const auto offset = Read<std::uint16_t>(bytes, location.field);
    if (offset != kAbsent) {
      if (offset >= bytes.size() - location.origin) {
        return Fail(location.field, "sound start outside program data");
      }
      *root = location.origin + offset;
    }
    location.field += kHalf;
  }
  return pair;
}

Result<void> WritePair(Output bytes, PairLocation location,
                       Core::SequencePair pair) {
  for (const auto root : {pair.first, pair.second}) {
    std::uint16_t offset = kAbsent;
    if (root != kNoSequenceTarget) {
      if (root < location.origin || root >= bytes.size() ||
          root - location.origin >= kAbsent) {
        return Fail(location.field, "sound start cannot be represented");
      }
      offset = static_cast<std::uint16_t>(root - location.origin);
    }
    Write(bytes, location.field, offset);
    location.field += kHalf;
  }
  return {};
}

struct SharedLayout {
  std::size_t count;
  std::size_t selectors;
  std::size_t origin;
};

Result<SharedLayout> SharedTables(Bytes bytes, SequenceSource kind) {
  const auto count =
      kind == SequenceSource::kShared ? kSharedCount : kShortCount;
  const auto selectors = kEffectHeader + count * kWord;
  const auto origin = selectors + count * kHalf;
  if (bytes.size() < origin) return Fail(0, "truncated shared effect tables");
  return SharedLayout{count, selectors, origin};
}

Result<Core::SequenceProgram> ReadShared(Bytes bytes, SequenceSource kind) {
  const auto layout = SharedTables(bytes, kind);
  if (!layout) return std::unexpected(layout.error());
  Core::SequenceProgram program;
  program.sounds.resize(layout->count);
  for (std::size_t i = 0; i < layout->count; ++i) {
    const auto pair =
        ReadPair(bytes, {kEffectHeader + i * kWord, layout->origin});
    if (!pair) return std::unexpected(pair.error());
    if (*pair == Core::SequencePair{}) continue;
    auto& sound = program.sounds[i].emplace(
        Sound(Read<std::uint16_t>(bytes, layout->selectors + i * kHalf)));
    sound.pairs.push_back(*pair);
  }
  return program;
}

Result<void> WriteShared(Output bytes, SequenceSource kind,
                         const Core::SequenceProgram& program) {
  const auto layout = SharedTables(bytes, kind);
  if (!layout) return std::unexpected(layout.error());
  if (program.sounds.size() != layout->count) {
    return Fail(0, "wrong shared effect slot count");
  }
  for (std::size_t i = 0; i < layout->count; ++i) {
    const auto& sound = program.sounds[i];
    const auto field = kEffectHeader + i * kWord;
    Core::SequencePair pair;
    if (sound) {
      if (sound->pairs.size() != 1 || sound->pairs.front() == pair) {
        return Fail(field, "shared sound needs one nonempty pair");
      }
      auto selector =
          WriteSelector(bytes, layout->selectors + i * kHalf, *sound);
      if (!selector) return selector;
      pair = sound->pairs.front();
    }
    auto result = WritePair(bytes, {field, layout->origin}, pair);
    if (!result) return result;
  }
  return {};
}

// Standalone effects start at zero. In a bank the slot offsets supply the
// header positions. Neither form uses the next header as a program limit.
Result<std::vector<PairLocation>> EffectPairs(Bytes bytes, std::size_t header) {
  if (header > bytes.size() || bytes.size() - header < kEffectHeader ||
      Read<std::uint32_t>(bytes, header) != kMagic) {
    return Fail(header, "missing AKAO effect header");
  }
  const auto count = Read<std::int32_t>(bytes, header + kPairCount);
  const auto offsets = header + kEffectHeader;
  if (count <= 0 ||
      static_cast<std::size_t>(count) > (bytes.size() - offsets) / kWord) {
    return Fail(header + kPairCount, "invalid pair offset table");
  }
  std::vector<PairLocation> pairs;
  const auto end = offsets + static_cast<std::size_t>(count) * kWord;
  for (std::size_t field = offsets; field < end; field += kWord) {
    const auto relative =
        std::int64_t{kPairOrigin} + Read<std::int32_t>(bytes, field);
    if (relative < 0 ||
        static_cast<std::uint64_t>(relative) > bytes.size() - header - kWord) {
      return Fail(field, "pair outside sound section");
    }
    const auto at = header + static_cast<std::size_t>(relative);
    if (at < end) return Fail(field, "pair overlaps the effect header");
    pairs.push_back({at, at + kWord});
  }
  return pairs;
}

// Identical references can share a pair or a root. Partial overlaps would
// let edits to a root overwrite header data, another pair or program code.
class EffectRanges {
 public:
  void Header(std::size_t at, std::size_t count) {
    ranges_.emplace_back(at, at + kEffectHeader + count * kWord);
  }

  void Pair(std::size_t at, const Core::SequencePair& pair) {
    ranges_.emplace_back(at, at + kWord);
    for (const auto root : {pair.first, pair.second}) {
      if (root != kNoSequenceTarget) ranges_.emplace_back(root, root + 1);
    }
  }

  Result<void> Check() {
    std::ranges::sort(ranges_);
    for (std::size_t i = 1; i < ranges_.size(); ++i) {
      const auto& previous = ranges_[i - 1];
      const auto& current = ranges_[i];
      if (current != previous && current.first < previous.second) {
        return Fail(current.first, "overlapping effect directory fields");
      }
    }
    return {};
  }

 private:
  std::vector<std::pair<std::size_t, std::size_t>> ranges_;
};

Result<Core::SequenceProgram> ReadEffect(Bytes bytes) {
  const auto pairs = EffectPairs(bytes, 0);
  if (!pairs) return std::unexpected(pairs.error());
  EffectRanges ranges;
  ranges.Header(0, pairs->size());
  Core::SequenceProgram program;
  auto& sound = program.sounds.emplace_back().emplace(
      Sound(Read<std::uint16_t>(bytes, kSelector)));
  for (const auto& location : *pairs) {
    auto pair = ReadPair(bytes, location);
    if (!pair) return std::unexpected(pair.error());
    ranges.Pair(location.field, *pair);
    sound.pairs.push_back(*pair);
  }
  if (auto valid = ranges.Check(); !valid) {
    return std::unexpected(valid.error());
  }
  return program;
}

Result<Core::SequenceProgram> ReadBank(Bytes bytes) {
  const auto source = ReadModelSoundBankSource(bytes);
  if (!source) return std::unexpected(source.error());
  EffectRanges ranges;
  Core::SequenceProgram program;
  program.sounds.resize(source->slots.size());
  for (std::size_t i = 0; i < source->slots.size(); ++i) {
    const auto slot = source->slots[i];
    if (!slot) continue;
    const auto& effect = source->effects[*slot];
    auto& sound = program.sounds[i].emplace(
        Sound(static_cast<std::uint16_t>(effect.sample_bank_selector)));
    ranges.Header(effect.header_offset, effect.pairs.size());
    for (const auto& pair : effect.pairs) {
      sound.pairs.push_back({pair.first_program.value_or(kNoSequenceTarget),
                             pair.second_program.value_or(kNoSequenceTarget)});
      ranges.Pair(pair.entry_offset, sound.pairs.back());
    }
  }
  if (auto valid = ranges.Check(); !valid) {
    return std::unexpected(valid.error());
  }
  return program;
}

Result<void> WriteEffect(Output bytes, std::size_t header,
                         const Core::SequenceSound& sound) {
  const auto pairs = EffectPairs(bytes, header);
  if (!pairs) return std::unexpected(pairs.error());
  if (sound.pairs.size() != pairs->size()) {
    return Fail(header + kPairCount, "wrong effect pair count");
  }
  auto selector = WriteSelector(bytes, header + kSelector, sound);
  if (!selector) return selector;
  for (std::size_t i = 0; i < pairs->size(); ++i) {
    auto result = WritePair(bytes, (*pairs)[i], sound.pairs[i]);
    if (!result) return result;
  }
  return {};
}

Result<void> WriteBank(Output bytes, const Core::SequenceProgram& program) {
  if (bytes.empty() && program.sounds.empty()) return {};
  if (bytes.size() < kWord ||
      program.sounds.size() != Read<std::uint32_t>(bytes, 0) ||
      program.sounds.size() > (bytes.size() - kWord) / kWord) {
    return Fail(0, "invalid bank slot count");
  }
  const auto table_end = (program.sounds.size() + 1) * kWord;
  for (std::size_t i = 0; i < program.sounds.size(); ++i) {
    const auto& sound = program.sounds[i];
    const auto field = (i + 1) * kWord;
    const auto offset = Read<std::int32_t>(bytes, field);
    if (offset == 0 && !sound) continue;
    if (!sound || offset < 0 || static_cast<std::size_t>(offset) < table_end) {
      return Fail(field, "bank slot does not match the layout");
    }
    auto result = WriteEffect(bytes, static_cast<std::size_t>(offset), *sound);
    if (!result) return result;
  }
  return {};
}

Result<void> WriteFields(Output bytes, SequenceSource kind,
                         const Core::SequenceProgram& program) {
  if (kind == SequenceSource::kMusic) return WriteMusic(bytes, program);
  if (program.music || !program.channels.empty()) {
    return Fail(0, "sound directory cannot contain music channels");
  }
  if (kind == SequenceSource::kBank) return WriteBank(bytes, program);
  if (kind == SequenceSource::kEffect) {
    if (program.sounds.size() != 1 || !program.sounds.front()) {
      return Fail(0, "expected one standalone effect");
    }
    return WriteEffect(bytes, 0, *program.sounds.front());
  }
  return WriteShared(bytes, kind, program);
}
}  // namespace

std::expected<Core::SequenceProgram, std::string> DecodeSequenceDirectory(
    std::span<const std::byte> bytes, SequenceSource kind) {
  if (kind == SequenceSource::kBank) return ReadBank(bytes);
  if (bytes.size() < kWord || Read<std::uint32_t>(bytes, 0) != kMagic) {
    return Fail(0, "missing AKAO magic");
  }
  if (kind == SequenceSource::kMusic) return ReadMusic(bytes);
  if (kind == SequenceSource::kEffect) return ReadEffect(bytes);
  if (kind == SequenceSource::kShared || kind == SequenceSource::kShortShared) {
    return ReadShared(bytes, kind);
  }
  return Fail(0, "unknown sequence source");
}

std::expected<void, std::string> WriteSequenceDirectory(
    std::span<std::byte> bytes, SequenceSource kind,
    const Core::SequenceProgram& program) {
  // The template's old roots and typed values need not even be valid. Verify
  // the resulting directory before publishing it: aliased slots, pairs and
  // patch records must agree at every reference, not merely the last write.
  std::vector<std::byte> output(bytes.begin(), bytes.end());
  auto written = WriteFields(output, kind, program);
  if (!written) return written;
  const auto check = DecodeSequenceDirectory(output, kind);
  if (!check) return std::unexpected(check.error());
  if (check->music != program.music || check->channels != program.channels ||
      check->sounds != program.sounds) {
    return Fail(0, "conflicting aliases in the sequence directory");
  }
  std::ranges::copy(output, bytes.begin());
  return {};
}
}  // namespace VS::Content
