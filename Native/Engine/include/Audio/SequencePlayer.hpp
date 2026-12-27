#pragma once

#include <cstdint>

#include "Audio/SeqSequencer.hpp"
#include "Core/Sequence.hpp"

namespace VS::Audio::Seq {
// Run through the next note, tie, rest or stop. All program positions index
// events; channel.keymap_offset indexes music.patches, never source bytes.
// The host provides instruments, scalar tables, waveforms and refusals only.
void ExecuteSequenceStep(StepState& state, NoteHost& host,
                         std::uint32_t channel_bit,
                         const Core::SequenceProgram& program,
                         std::uint32_t& music_loops_remaining,
                         EffectIdentity& effect);

namespace detail {
inline constexpr std::uint32_t kCommandLimit = 0x10000;
inline constexpr std::uint32_t kLookaheadLimit = 0x10000;
inline constexpr std::uint16_t kHeldPlay = kLegatoPlay | kFullLengthPlay;
inline constexpr std::int16_t kUnsetKey = 0xFF;

// Shared note core after validation and lookahead. Only the source adapter
// passes a null program to select NoteHost's byte keymaps.
void ApplyNoteStep(StepState& state, NoteHost& host, std::uint32_t channel_bit,
                   const ResolvedNote& note, NoteKind next,
                   const Core::SequenceProgram* program);
}  // namespace detail
}  // namespace VS::Audio::Seq
