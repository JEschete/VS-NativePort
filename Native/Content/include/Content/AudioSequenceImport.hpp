#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/AudioSequence.hpp"
#include "Content/SequenceDirectory.hpp"
namespace VS::Content {
// Source placement belongs only to reconstruction. A range is one run of
// adjacent instructions; gaps need not be executable or even aligned.
struct SequenceRange {
  std::size_t offset = 0;
  std::size_t count = 0;
  std::size_t bytes = 0;
  bool operator==(const SequenceRange&) const = default;
};

struct SequenceImport {
  SequenceSource source;
  std::vector<std::byte> layout;
  std::vector<SequenceRange> ranges;
  bool operator==(const SequenceImport&) const = default;
};

struct ImportedSequence {
  AudioSequence sequence;
  SequenceImport original;
};

[[nodiscard]] std::expected<ImportedSequence, std::string> ImportAudioSequence(
    std::span<const std::byte> bytes, SequenceSource source,
    std::string_view id);
[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
RebuildAudioSequence(const AudioSequence& sequence,
                     const SequenceImport& original);
[[nodiscard]] std::string FormatSequenceImport(const SequenceImport& original,
                                               std::string_view id);
[[nodiscard]] std::expected<SequenceImport, std::string> ParseSequenceImport(
    std::span<const std::byte> bytes, std::string_view id);
}  // namespace VS::Content
