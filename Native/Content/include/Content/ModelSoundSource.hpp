#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace VS::Content {

struct ModelSoundPairSource {
  std::size_t entry_offset = 0;
  std::optional<std::size_t> first_program;
  std::optional<std::size_t> second_program;

  bool operator==(const ModelSoundPairSource&) const = default;
};

struct ModelSoundEffectSource {
  std::size_t header_offset = 0;
  std::int32_t sample_bank_selector = 0;
  std::vector<ModelSoundPairSource> pairs;

  bool operator==(const ModelSoundEffectSource&) const = default;
};

struct ModelSoundBankSource {
  // Original slot positions, including empty slots and aliases. Nonempty
  // entries index effects; only identical source addresses are shared.
  std::vector<std::optional<std::size_t>> slots;
  std::vector<ModelSoundEffectSource> effects;

  bool operator==(const ModelSoundBankSource&) const = default;
};

// Import-only layout of ShpModel::sound. All offsets are relative to that
// complete section, not a guessed extent ending at the next effect.
// Original bytes remain with the model; this reads no program instructions
// and is neither an authoring format nor a playback bank.
[[nodiscard]] std::expected<ModelSoundBankSource, std::string>
ReadModelSoundBankSource(std::span<const std::byte> bytes);

}  // namespace VS::Content
