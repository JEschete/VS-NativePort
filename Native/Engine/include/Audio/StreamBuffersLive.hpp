#pragma once
// Hand-maintained (tools/port/owned.csv).

// Live binding for StreamBuffers.hpp over the sequencer's voice scheduler and
// the sound effect voices.
namespace VS::Audio::Cutscene {
// The first voice of the highest free stream voice pair, or -1.
int LiveFindFreeVoicePair();
}  // namespace VS::Audio::Cutscene
