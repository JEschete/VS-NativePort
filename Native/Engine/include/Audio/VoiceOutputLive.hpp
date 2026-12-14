#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstdint>

#include "Audio/SampleBanks.hpp"

namespace VS::Audio {
struct SeqChannel;
}  // namespace VS::Audio

// Bindings from the generated sound driver to the typed voice writes and bank
// upload (VoiceOutput.cpp) over the native voice engine. None is stored in a
// module table, so each takes typed arguments. A voice outside the 24 SPU
// voices, a sample rate outside the 16-bit pitch register and an attack,
// sustain or release rate or mode outside its ADSR field are refused with a
// diagnostic; mask bits above voice 23 are ignored with one.
namespace VS::Audio::Driver {
void KeyOnLiveVoices(unsigned mask);
void KeyOffLiveVoices(unsigned mask);
void SetLiveVoiceReverbMask(unsigned mask);
void SetLiveVoiceNoiseMask(unsigned mask);
void SetLiveVoiceFrequencyModulationMask(unsigned mask);
void SetLiveVoiceVolume(int voice, unsigned left, unsigned right,
                        unsigned scale);
void SetLiveVoiceSampleRate(int voice, int sample_rate);
void SetLiveVoiceAttackRateAndMode(int voice, int rate, unsigned mode);
void SetLiveVoiceSustainRateAndMode(int voice, int rate, unsigned mode);
void SetLiveVoiceReleaseRateAndMode(int voice, int rate, unsigned mode);

// The native voice output the sequencer, mixer and cutscene stream drive in
// place of the SPU (VoiceOutputLive.cpp).
void ResetVoiceOutput();
void TickVoiceOutput();
void ConfigureOutputChannel(VS::Audio::SeqChannel* channel);
std::int16_t OutputVoiceEnvelope(unsigned voice);
void SetOutputNoiseClock(int clock);
int OutputReverbMode();
void SetOutputReverbMode(int mode);
void SetOutputReverbDepth(std::int16_t left, std::int16_t right);
void EnableOutputReverb(bool enabled);
int StartOutputStreamVoice(unsigned voice, const char* instrument, float rate,
                           unsigned left, unsigned right, int reverb);
void PauseOutputVoice(unsigned voice, int paused);
int OutputVoiceActive(unsigned voice);
}  // namespace VS::Audio::Driver

namespace VS::Audio::Samples {
// Binds the decoded assets of the AKAO bank whose 32-byte header `bank`
// points at to instrument table slots from `first_instrument`, relocated by
// `sample_address`. Records and returns kFinished, or kFailed when the bank
// is refused. `wait` has no native transfer to wait for.
BankTransfer UploadLiveBank(const void* bank, int wait, int first_instrument,
                            int sample_address);
// The last UploadLiveBank's result, kFinished before any upload: the state
// the original kept in _isSpuTransfer.
[[nodiscard]] BankTransfer LiveBankTransfer();
}  // namespace VS::Audio::Samples
