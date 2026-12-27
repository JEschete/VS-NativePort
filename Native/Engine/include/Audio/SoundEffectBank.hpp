#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "Audio/Sfx.hpp"
#include "Content/EmbeddedAudio.hpp"

// Registered banks expose typed sounds to the command dispatcher. A voice
// retains its selected program even if its parent bank goes away.
namespace VS::Audio {

struct SequenceSoundBinding {
  Content::AudioSequenceOwner owner;
  const Core::SequenceSound* sound = nullptr;
};

// No value: not a registered bank. kNone: an empty or absent sound slot.
[[nodiscard]] std::optional<Playback::DataRef> SoundInBank(
    Playback::DataRef bank, std::size_t index);
[[nodiscard]] SequenceSoundBinding BoundSound(Playback::DataRef sound);
[[nodiscard]] SequenceSoundBinding SharedSound(std::size_t index);

// Index zero selects the whole group for a stop or fade.
class SoundEffectBank {
 public:
  explicit SoundEffectBank(Content::AudioSequenceOwner sequence);
  explicit SoundEffectBank(
      std::span<const std::optional<Content::EmbeddedAudio>> sounds);
  [[nodiscard]] const void* Handle() const noexcept;
  [[nodiscard]] SequenceSoundBinding Sound(std::size_t index) const;
  [[nodiscard]] std::size_t SoundCount() const noexcept;

  ~SoundEffectBank();
  SoundEffectBank(const SoundEffectBank&) = delete;
  SoundEffectBank& operator=(const SoundEffectBank&) = delete;
  SoundEffectBank(SoundEffectBank&&) = delete;
  SoundEffectBank& operator=(SoundEffectBank&&) = delete;

  void PlayCentered(int group, unsigned index) const;
  void Play(int group, unsigned index, const SfxMix& mix) const;
  void Stop(int group, int index) const;
  void FadeVolume(int group, int index, const SfxFadeSpec& fade) const;

 private:
  friend std::optional<Playback::DataRef> SoundInBank(Playback::DataRef,
                                                      std::size_t);
  friend SequenceSoundBinding BoundSound(Playback::DataRef);
  Content::AudioSequenceOwner sequence_;
  std::vector<Content::AudioSequenceOwner> sounds_;
  mutable const SoundEffectBank* next_ = nullptr;
};
}  // namespace VS::Audio
