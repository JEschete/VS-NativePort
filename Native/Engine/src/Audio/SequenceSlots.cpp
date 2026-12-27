#include "Audio/SequenceSlots.hpp"

#include <algorithm>
#include <span>

#include "Audio/Seq/Channel.hpp"
#include "Audio/SoundEffects/SoundEffects.hpp"
#include "Audio/SoundSlotsLive.hpp"

namespace VS::Audio {
SequenceSlots& LiveSequences() {
  static SequenceSlots slots;
  return slots;
}

void AdvanceSequenceLoads() {
  const auto advance = [](SequenceSlot& slot) {
    if (slot.loading_updates != 0) --slot.loading_updates;
  };
  auto& slots = LiveSequences();
  std::ranges::for_each(slots.music, advance);
  std::ranges::for_each(slots.banks, advance);
}

void ResetSequencePlayback() {
  auto& slots = LiveSequences();
  slots.playing.fill({});
  slots.saved.fill({});
  slots.effects.fill({});
  slots.pending.reset();
}

void ResetSequenceSlots() {
  auto& slots = LiveSequences();
  slots.music.fill({});
  slots.banks.fill({});
}

Content::AudioSequenceOwner MusicForCommand(std::uintptr_t token) {
  const auto matches = [token](const Content::AudioSequenceOwner& cue) {
    return cue &&
           static_cast<std::uintptr_t>(LiveBankBuffer(cue.get())) == token;
  };
  const auto& slots = LiveSequences();
  if (matches(slots.pending)) return slots.pending;
  for (const auto& slot : slots.music) {
    if (matches(slot.owner)) return slot.owner;
  }
  return {};
}

SequenceCursor* CursorOf(SeqChannel& channel) {
  auto& slots = LiveSequences();
  const auto find = [&](std::span<SeqChannel> channels,
                        auto& cursors) -> SequenceCursor* {
    for (std::size_t i = 0; i < channels.size(); ++i) {
      if (&channel == &channels[i]) return &cursors.at(i);
    }
    return nullptr;
  };
  if (auto* cursor = find(Seq::musicChannels, slots.playing)) return cursor;
  if (auto* cursor = find(Seq::savedMusicChannels, slots.saved)) return cursor;
  return find(std::span(SoundEffects::channels).first(Seq::kEffectChannelCount),
              slots.effects);
}
}  // namespace VS::Audio
