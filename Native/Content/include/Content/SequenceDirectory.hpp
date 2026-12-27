#pragma once

#include <cstddef>
#include <expected>
#include <span>
#include <string>

#include "Core/Sequence.hpp"

namespace VS::Content {
enum class SequenceSource { kMusic, kShared, kShortShared, kBank, kEffect };

// Import only. Roots are byte positions in the complete source, not event
// indices. Disabled channels and absent halves use Core::kNoSequenceTarget.
// kBank includes its slot table; kEffect starts at a single effect header.
[[nodiscard]] std::expected<Core::SequenceProgram, std::string>
DecodeSequenceDirectory(std::span<const std::byte> bytes, SequenceSource kind);

// Inverse for the original import layout, with the same byte-position roots.
// Leaves instructions, padding and unrelated source fields alone.
[[nodiscard]] std::expected<void, std::string> WriteSequenceDirectory(
    std::span<std::byte> bytes, SequenceSource kind,
    const Core::SequenceProgram& program);
}  // namespace VS::Content
