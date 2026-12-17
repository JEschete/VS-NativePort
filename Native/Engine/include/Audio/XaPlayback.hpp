#pragma once

#include "Content/DiscReader.hpp"

namespace VS::Audio {

// Starts the request's converted XA track (Content::ResolveXaStream) at its
// volume and start offset; false, with the reason logged, when no data is
// open, the track does not resolve or decode, the volume is outside
// 0-0x7FFF or the start is negative or past the track's end.
[[nodiscard]] bool StartXaStream(const Content::DiscXaRequest& request);
void StopXaStream();
// One while playing, zero at EOF, negative on an output failure.
int XaStreamStatus();
void UpdateXaControls();

}  // namespace VS::Audio
