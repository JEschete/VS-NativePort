#pragma once

#include <cstdint>
#include <expected>
#include <string>
#include <string_view>

#include "Content/AudioStream.hpp"
#include "Content/JsonText.hpp"

// The stream.json of an effect-package sample stream (ASSET_PIPELINE.md §6.5,
// #520), in schema vs.audio-stream (Native/Content/schemas/
// audio-stream.schema.json). It names what the stream's 64-byte AKAO header
// holds (AudioStreamInfo): channels, frames, pitch and sample rate, the loop
// and the unread start page. Effects bind this metadata by ID with the WAV
// and SFZ files beside it (AudioStreamInstrumentPath).
namespace VS::Content {

inline constexpr std::string_view kAudioStreamSchema = "vs.audio-stream";
inline constexpr std::uint32_t kAudioStreamSchemaVersion = 2;

// The document of `info`.
[[nodiscard]] JsonDocument AudioStreamJson(const AudioStreamInfo& info);
// The stream `json` describes; errors name the member at fault under `where`.
// Length and loop positions count PCM frames, not compressed blocks.
[[nodiscard]] std::expected<AudioStreamInfo, std::string> AudioStreamInfoOf(
    const JsonDocument& json, std::string_view where);

}  // namespace VS::Content
