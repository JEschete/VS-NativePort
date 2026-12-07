#pragma once

#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Content/AudioBank.hpp"

namespace VS::Content {

class DataStore;

struct AudioBankResource {
  std::string id;
  AudioBank bank;
  // One registered SFZ path per available instrument; unavailable entries
  // are absent. Playback remains responsible for loading SFZ/WAV payloads.
  std::vector<std::optional<std::filesystem::path>> instrument_files;
};

// Resolves a wave-bank conversion output or its alias, not a numeric bank
// directory or an original music selector. Validates source freshness,
// metadata and declared sample files without decoding/rebuilding WAVE bytes.
[[nodiscard]] std::expected<AudioBankResource, std::string>
LoadAudioBankResource(const DataStore& store, std::string_view id);

}  // namespace VS::Content
