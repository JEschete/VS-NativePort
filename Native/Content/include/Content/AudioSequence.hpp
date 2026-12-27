#pragma once

#include <cstddef>
#include <expected>
#include <memory>
#include <span>
#include <string>
#include <string_view>

#include "Content/ConversionManifest.hpp"
#include "Core/Sequence.hpp"

namespace VS::Content {
class DataStore;
inline constexpr ConverterVersion kAudioSequenceConverter{
    .name = "audio-sequence-json",
    .version = 1,
};
inline constexpr auto kAudioSequenceSchemaPath = "audio/sequence.schema.json";

struct AudioSequence {
  std::string id;
  Core::SequenceProgram program;
  bool operator==(const AudioSequence&) const = default;
};

[[nodiscard]] std::expected<AudioSequence, std::string> ParseAudioSequence(
    std::span<const std::byte> json, std::string_view where);
[[nodiscard]] std::expected<std::string, std::string> FormatAudioSequence(
    const AudioSequence& sequence);
[[nodiscard]] std::string FormatAudioSequenceSchema();

using AudioSequenceOwner = std::shared_ptr<const AudioSequence>;
[[nodiscard]] std::expected<AudioSequenceOwner, std::string> LoadAudioSequence(
    const DataStore& store, std::string_view id);
[[nodiscard]] std::expected<AudioSequenceOwner, std::string>
LoadAudioSequenceForSource(const DataStore& store, std::string_view source);
}  // namespace VS::Content
