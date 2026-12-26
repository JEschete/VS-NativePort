#pragma once

#include <cstddef>
#include <expected>
#include <span>
#include <string>
#include <string_view>

#include "Content/JsonText.hpp"
#include "Content/NativeText.hpp"

namespace VS::Content::text_json {
[[nodiscard]] std::expected<JsonDocument, std::string> ParseDocument(
    std::span<const std::byte> bytes, std::string_view name);
[[nodiscard]] std::expected<NativeFont, std::string> ReadFont(
    const JsonDocument& document, const NativeImage& atlas,
    std::string_view name);
}  // namespace VS::Content::text_json
