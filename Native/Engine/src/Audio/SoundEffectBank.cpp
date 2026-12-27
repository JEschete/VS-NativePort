#include "Audio/SoundEffectBank.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include "Audio/SequenceSlots.hpp"
#include "Audio/Sfx.hpp"
#include "Audio/SfxLive.hpp"
#include "Audio/SoundPlayback.hpp"

namespace VS::Audio {
namespace {
using Playback::DataRef;
// The registry must outlive the function-local actor and room caches.
constinit std::optional<std::vector<const SoundEffectBank*>> registry;

auto& Banks() {
  if (!registry) registry.emplace();
  return *registry;
}

DataRef Token(const void* identity) {
  return identity ? std::bit_cast<DataRef>(identity) : DataRef::kNone;
}

SequenceSoundBinding Select(const Content::AudioSequenceOwner& owner,
                            std::size_t slot) {
  if (!owner || slot >= owner->program.sounds.size()) return {};
  const auto& sound = owner->program.sounds[slot];
  return sound ? SequenceSoundBinding{owner, &*sound} : SequenceSoundBinding{};
}
}  // namespace

SoundEffectBank::SoundEffectBank(Content::AudioSequenceOwner sequence)
    : sequence_(std::move(sequence)) {
  Banks().push_back(this);
}

SoundEffectBank::SoundEffectBank(
    std::span<const std::optional<Content::EmbeddedAudio>> sounds) {
  for (const auto& sound : sounds) {
    sounds_.push_back(sound ? sound->sequence : nullptr);
  }
  Banks().push_back(this);
}

SoundEffectBank::~SoundEffectBank() { std::erase(Banks(), this); }

const void* SoundEffectBank::Handle() const noexcept {
  return sequence_ ? static_cast<const void*>(sequence_.get()) : this;
}

SequenceSoundBinding SoundEffectBank::Sound(std::size_t index) const {
  if (sequence_) return Select(sequence_, index);
  if (index >= sounds_.size()) return {};
  return Select(sounds_.at(index), 0);
}

std::size_t SoundEffectBank::SoundCount() const noexcept {
  return sequence_ ? sequence_->program.sounds.size() : sounds_.size();
}

std::optional<DataRef> SoundInBank(DataRef bank, std::size_t index) {
  if (bank == DataRef::kNone) return std::nullopt;
  for (const auto& slot : LiveSequences().banks) {
    if (slot.owner && Token(slot.owner.get()) == bank) {
      return Token(Select(slot.owner, index).sound);
    }
  }
  for (const auto* bound : Banks()) {
    if (Token(bound->Handle()) == bank) return Token(bound->Sound(index).sound);
  }
  return std::nullopt;
}

SequenceSoundBinding BoundSound(DataRef sound) {
  if (sound == DataRef::kNone) return {};
  for (const auto& slot : LiveSequences().banks) {
    if (!slot.owner) continue;
    for (const auto& entry : slot.owner->program.sounds) {
      if (entry && Token(&*entry) == sound) return {slot.owner, &*entry};
    }
  }
  for (const auto* bank : Banks()) {
    for (std::size_t i = 0; i < bank->SoundCount(); ++i) {
      auto entry = bank->Sound(i);
      if (Token(entry.sound) == sound) return entry;
    }
  }
  return {};
}

SequenceSoundBinding SharedSound(std::size_t index) {
  return Select(LiveSequences().shared, index);
}

void SoundEffectBank::PlayCentered(int group, unsigned index) const {
  LivePlayBankSfxCentered(group, Handle(), index);
}

void SoundEffectBank::Play(int group, unsigned index, const SfxMix& mix) const {
  LivePlayBankSfx(group, Handle(), index, mix.pan, mix.volume);
}

void SoundEffectBank::Stop(int group, int index) const {
  LiveStopBankSfx(group, Handle(), index);
}

void SoundEffectBank::FadeVolume(int group, int index,
                                 const SfxFadeSpec& fade) const {
  LiveFadeBankSfxVolume(group, Handle(), index, fade.target, fade.ticks);
}
}  // namespace VS::Audio
