#pragma once

#include <array>
#include <cstddef>
#include <expected>
#include <functional>
#include <set>
#include <span>
#include <string>

#include "Content/ActionCatalog.hpp"

namespace VS::Save::MemoryCard {

inline constexpr std::size_t kActionUnlockBytes = 32;
using ActionUnlockImage = std::array<std::byte, kActionUnlockBytes>;

[[nodiscard]] std::expected<ActionUnlockImage, std::string> EncodeActionUnlocks(
    const std::set<std::string, std::less<>>& identities,
    const Content::ActionCatalog& catalog);
[[nodiscard]] std::expected<std::set<std::string, std::less<>>, std::string>
DecodeActionUnlocks(std::span<const std::byte> image,
                    const Content::ActionCatalog& catalog);

}  // namespace VS::Save::MemoryCard
