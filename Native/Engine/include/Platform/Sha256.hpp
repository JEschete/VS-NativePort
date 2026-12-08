#pragma once

#include <cstddef>
#include <expected>
#include <span>
#include <string>

#include "Core/Sha256.hpp"

namespace VS::Platform {

// Hash every byte using the system provider; failures never produce a digest.
[[nodiscard]] std::expected<Core::Sha256Digest, std::string> Sha256Of(
    std::span<const std::byte> bytes);

}  // namespace VS::Platform
