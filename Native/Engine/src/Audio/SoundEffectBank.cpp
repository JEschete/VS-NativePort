#include "Audio/SoundEffectBank.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#include "Audio/Sfx.hpp"
#include "Audio/SfxLive.hpp"
#include "Audio/SoundEffectPrograms.hpp"
#include "Audio/SoundPlayback.hpp"

namespace VS::Audio {
namespace {
constexpr std::size_t kWordBytes = sizeof(std::uint32_t);
constexpr unsigned kByteBits = 8;
constexpr std::uint32_t kByteMask = 0xFF;

// An effect's AKAO header: the magic, the entry count, the sample bank
// selector and a zero word, then the entry offsets the programs begin with.
constexpr std::size_t kAkaoHeaderWords = 4;
static_assert(SoundEffects::kBlobCountWord == 1);
static_assert(SoundEffects::kBlobSelectorWord == 2);
static_assert(SoundEffects::kBlobOffsetsStart == kAkaoHeaderWords * kWordBytes);

void AppendWord(std::vector<std::byte>& bytes, std::uint32_t word) {
  for (unsigned shift = 0; shift < kWordBytes * kByteBits; shift += kByteBits) {
    bytes.push_back(static_cast<std::byte>((word >> shift) & kByteMask));
  }
}
}  // namespace

std::unique_ptr<const SoundEffectBank> SoundEffectBank::Build(
    std::span<const SoundBankEffect> effects) {
  // The count word and an offset word for index 0 and each effect.
  const std::size_t count = effects.size() + 1;
  const std::size_t tables = (count + 1) * kWordBytes;
  std::size_t size = tables;
  for (const SoundBankEffect& effect : effects) {
    size += SoundEffects::kBlobOffsetsStart + effect.programs.size();
  }
  if (size > std::numeric_limits<std::uint32_t>::max()) return nullptr;

  Layout layout;
  layout.bytes.reserve(size);
  AppendWord(layout.bytes, static_cast<std::uint32_t>(count));
  AppendWord(layout.bytes, 0);
  std::size_t at = tables;
  for (const SoundBankEffect& effect : effects) {
    AppendWord(layout.bytes, static_cast<std::uint32_t>(at));
    at += SoundEffects::kBlobOffsetsStart + effect.programs.size();
  }
  for (const SoundBankEffect& effect : effects) {
    AppendWord(layout.bytes, Playback::kAkaoMagic);
    AppendWord(layout.bytes, effect.entries);
    AppendWord(layout.bytes, effect.sample_bank);
    AppendWord(layout.bytes, 0);
    layout.bytes.insert(layout.bytes.end(), effect.programs.begin(),
                        effect.programs.end());
  }
  return std::make_unique<const SoundEffectBank>(std::move(layout));
}

SoundEffectBank::SoundEffectBank(Layout layout)
    : bytes_(std::move(layout.bytes)), registration_(bytes_) {}

void SoundEffectBank::PlayCentered(int group, unsigned index) const {
  LivePlayBankSfxCentered(group, bytes_.data(), index);
}

void SoundEffectBank::Play(int group, unsigned index, const SfxMix& mix) const {
  LivePlayBankSfx(group, bytes_.data(), index, mix.pan, mix.volume);
}

void SoundEffectBank::Stop(int group, int index) const {
  LiveStopBankSfx(group, bytes_.data(), index);
}

void SoundEffectBank::FadeVolume(int group, int index,
                                 const SfxFadeSpec& fade) const {
  LiveFadeBankSfxVolume(group, bytes_.data(), index, fade.target, fade.ticks);
}
}  // namespace VS::Audio
