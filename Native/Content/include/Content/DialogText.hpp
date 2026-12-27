#pragma once

#include <array>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "Core/String/DialogText.hpp"

namespace VS::Content {
struct EventScriptImport;

// Event 59 supplies these slots from scene timer flags A2, A1 and A0.
inline constexpr auto kDialogTimerRoles = std::to_array<std::string_view>({
    "minutes",
    "seconds",
    "frames",
});

[[nodiscard]] std::optional<std::uint8_t> DialogHexByte(std::string_view text);

[[nodiscard]] std::expected<Core::String::DialogText, std::string>
ParseDialogText(std::string_view markup, std::string_view id);

// Offline only. Record the operands which have no editable spelling.
[[nodiscard]] std::expected<std::string, std::string> ImportDialogLine(
    std::string_view markup, std::string_view id,
    std::span<const std::uint16_t> widths, EventScriptImport& provenance);
[[nodiscard]] std::expected<std::string, std::string> OriginalDialogLine(
    std::string_view markup, std::string_view id,
    const EventScriptImport& provenance);
}  // namespace VS::Content
