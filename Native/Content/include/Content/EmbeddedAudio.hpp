#pragma once

#include <cstddef>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/AudioSequence.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/SequenceDirectory.hpp"

namespace VS::Content {
struct EmbeddedAudio {
  std::string id;
  AudioSequenceOwner sequence;

  // Documents compare their references, not the resolved session leases.
  bool operator==(const EmbeddedAudio& other) const { return id == other.id; }
};

[[nodiscard]] std::string EmbeddedAudioPath(std::string_view id);
[[nodiscard]] std::string EmbeddedAudioImportPath(std::string_view id);
[[nodiscard]] std::expected<EmbeddedAudio, std::string> ReadEmbeddedAudio(
    const ImageFileReader& read, std::string_view id);

// Offline import and preservation only.
[[nodiscard]] std::expected<std::vector<ImageFile>, std::string>
EncodeEmbeddedAudio(std::span<const std::byte> source, SequenceSource kind,
                    std::string_view id);
[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
RebuildEmbeddedAudio(const ImageFileReader& read, const EmbeddedAudio& audio);
}  // namespace VS::Content
