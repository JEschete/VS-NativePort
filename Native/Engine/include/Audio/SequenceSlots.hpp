#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "Audio/SeqControlCommands.hpp"
#include "Audio/SeqSequencer.hpp"
#include "Audio/SoundBanks.hpp"
#include "Content/AudioSequence.hpp"

namespace VS::Audio {
struct SeqChannel;

struct SequenceSlot {
  Content::AudioSequenceOwner owner;
  unsigned loading_updates = 0;
};

struct SequenceCursor {
  Content::AudioSequenceOwner owner;
  Seq::ProgramState position;
  std::optional<std::uint32_t> patch;
};

// Program lifetime and event positions are independent of the mixer's
// fixed-layout channel records. The two move together on layer transfers.
struct SequenceSlots {
  std::array<SequenceSlot, kMusicSlotCount> music;
  std::array<SequenceSlot, kSfxBankSlotCount> banks;
  Content::AudioSequenceOwner shared;
  Content::AudioSequenceOwner pending;
  std::array<SequenceCursor, Seq::kMusicChannelCount> playing;
  std::array<SequenceCursor, Seq::kMusicChannelCount> saved;
  std::array<SequenceCursor, Seq::kEffectChannelCount> effects;
};

SequenceSlots& LiveSequences();
void AdvanceSequenceLoads();
void ResetSequencePlayback();
void ResetSequenceSlots();
[[nodiscard]] Content::AudioSequenceOwner MusicForCommand(std::uintptr_t token);
[[nodiscard]] SequenceCursor* CursorOf(SeqChannel& channel);
namespace Seq {
void LiveStartMusicProgram(const Content::AudioSequenceOwner& cue);
}  // namespace Seq

// Presentation waits for the same two loading updates as other synchronous
// catalog resources. Polling a slot does not advance the game clock.
inline constexpr unsigned kSequenceLoadUpdates = 2;
}  // namespace VS::Audio
