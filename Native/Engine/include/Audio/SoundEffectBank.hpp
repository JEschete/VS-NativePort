#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "Audio/SeqRecordsLive.hpp"
#include "Audio/Sfx.hpp"

// A sound-effect bank the game builds from typed effect records and owns
// (#198), in place of a bank the game read into its heap. Its sounds play
// through the bank sound functions (LivePlayBankSfx and the rest), which run
// each effect's programs from the bank's memory: the programs stay AKAO bytes
// until the sequence formats are typed (#501) and playback owns its sessions
// (#253).
namespace VS::Audio {

// One effect of a bank: its AKAO header's fields and its programs.
struct SoundBankEffect {
  std::uint32_t sample_bank = 0;
  std::uint32_t entries = 0;
  std::span<const std::byte> programs;
};

// Effects are numbered from 1, as the bank functions number them. Index 0
// names the bank's start for a play, which plays nothing, and the group's
// every sound for a stop or a fade.
class SoundEffectBank {
 private:
  // Build's laid-out bank, so only Build constructs one.
  struct Layout {
    std::vector<std::byte> bytes;
  };

 public:
  // The bank holding `effects`; null when they do not fit the bank's 32-bit
  // offsets.
  [[nodiscard]] static std::unique_ptr<const SoundEffectBank> Build(
      std::span<const SoundBankEffect> effects);

  explicit SoundEffectBank(Layout layout);
  ~SoundEffectBank() = default;
  SoundEffectBank(const SoundEffectBank&) = delete;
  SoundEffectBank& operator=(const SoundEffectBank&) = delete;
  SoundEffectBank(SoundEffectBank&&) = delete;
  SoundEffectBank& operator=(SoundEffectBank&&) = delete;

  // The bank as the sequencer reads it: the count word (the effects and index
  // 0), an offset word per index, then each effect's AKAO header and
  // programs.
  [[nodiscard]] std::span<const std::byte> Bytes() const noexcept {
    return bytes_;
  }

  void PlayCentered(int group, unsigned index) const;
  void Play(int group, unsigned index, const SfxMix& mix) const;
  void Stop(int group, int index) const;
  void FadeVolume(int group, int index, const SfxFadeSpec& fade) const;

 private:
  std::vector<std::byte> bytes_;
  // Declared after the bytes, so the sequencer stops recognising them first.
  Seq::ProgramMemoryRegistration registration_;
};
}  // namespace VS::Audio
