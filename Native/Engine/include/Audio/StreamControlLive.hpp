#pragma once
// Hand-maintained (tools/port/owned.csv).

namespace VS::Audio {
struct CommandParams;
}  // namespace VS::Audio

namespace VS::Content {
struct AudioStreamInfo;
}  // namespace VS::Content

// Bindings from the sound command table and the effect package loader to the
// typed cutscene stream commands (StreamControl.cpp) over the driver's stream
// state, the sequencer's voice scheduler and the native voice engine. The
// command handlers keep the table's callback signature; a handler that reads
// its parameters refuses a null block with a diagnostic.
namespace VS::Audio::Cutscene {
void PauseLiveStream(VS::Audio::CommandParams* params);
void ResumeLiveStream(VS::Audio::CommandParams* params);
void ReplaceLiveStream(VS::Audio::CommandParams* params);
void StopLiveStream(VS::Audio::CommandParams* params);
void SetLiveStreamVolume(VS::Audio::CommandParams* params);
void SlideLiveStreamVolume(VS::Audio::CommandParams* params);
void SetLiveStreamPan(VS::Audio::CommandParams* params);
// Whether `identity` names the stream bound to the room stream slot.
bool LiveIsBoundStream(const void* identity);
}  // namespace VS::Audio::Cutscene

namespace VS::Audio {
// Binds the converted stream `info` describes to the room stream slot under
// `identity`, the pointer stream commands name it by (compared, never read
// through); returns its handle, or 0 when the slot is taken, `identity` is
// null or the stream's exported assets are missing.
int BindLiveRoomCutsceneStream(const Content::AudioStreamInfo& info,
                               void* identity);
int UnbindLiveRoomCutsceneStream();
}  // namespace VS::Audio
