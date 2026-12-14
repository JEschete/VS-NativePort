#pragma once
// Hand-maintained (tools/port/owned.csv).

// Live bindings for SoundDriver.hpp over the SDK root counter and event calls
// and the voice output. Generated callers keep the original call shapes
// (copy_fixups.py OWNED_CALL_BINDINGS).
namespace VS::Audio::Driver {
void LiveStart();
void LiveStop();
}  // namespace VS::Audio::Driver
