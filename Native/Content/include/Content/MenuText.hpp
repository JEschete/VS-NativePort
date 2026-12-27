#pragma once

#include <array>
#include <expected>
#include <string>
#include <string_view>

#include "Content/AbilityText.hpp"
#include "Content/BreakArtText.hpp"
#include "Content/ContainerText.hpp"
#include "Content/InventoryText.hpp"
#include "Content/MagicText.hpp"
#include "Content/MapText.hpp"
#include "Content/SettingsText.hpp"
#include "Content/SetupText.hpp"
#include "Content/StatusText.hpp"

namespace VS::Content {
inline constexpr std::string_view kScoreTextSource = "MENU/MENU9.PRG";
// Overview and LeaveOverview select the first four pages; the last field
// has no corresponding cursor position or page.
inline constexpr auto kScoreChoices = std::to_array<std::string_view>({
    "text.menu.score.choice.titles",
    "text.menu.score.choice.statistics",
    "text.menu.score.choice.record-time",
    "text.menu.score.choice.encyclopedia",
    "text.menu.score.choice.reserved",
});

[[nodiscard]] std::expected<void, std::string> ValidateScoreText(
    const NativeTextCatalog& catalog);
[[nodiscard]] std::expected<void, std::string> ValidateSetupText(
    const NativeTextCatalog& catalog);
[[nodiscard]] std::expected<void, std::string> ValidateInventoryText(
    const NativeTextCatalog& catalog);
[[nodiscard]] std::expected<void, std::string> ValidateLootText(
    const NativeTextCatalog& catalog);
[[nodiscard]] std::expected<void, std::string> ValidateStoragePrompts(
    const NativeTextCatalog& catalog);
[[nodiscard]] std::expected<void, std::string> ValidateTransferText(
    const NativeTextCatalog& catalog);
[[nodiscard]] std::expected<void, std::string> ValidateBreakArtText(
    const NativeTextCatalog& catalog);
[[nodiscard]] std::expected<void, std::string> ValidateAbilityText(
    const NativeTextCatalog& catalog);
[[nodiscard]] std::expected<void, std::string> ValidateMagicText(
    const NativeTextCatalog& catalog);
[[nodiscard]] std::expected<void, std::string> ValidateMapText(
    const NativeTextCatalog& catalog);

struct MenuTextSource {
  std::string_view path;
  std::expected<void, std::string> (*validate)(const NativeTextCatalog&);
};
inline constexpr auto kMenuTextSources = std::to_array<MenuTextSource>({
    {kStatusTextSource, ValidateStatusText},
    {kScoreTextSource, ValidateScoreText},
    {kSetupTextSource, ValidateSetupText},
    {kInventoryTextSource, ValidateInventoryText},
    {kLootTextSource, ValidateLootText},
    {kSettingsTextSource, ValidateSettingsText},
    {kStoragePromptSource, ValidateStoragePrompts},
    {kTransferTextSource, ValidateTransferText},
    {kBreakArtTextSource, ValidateBreakArtText},
    {kAbilityTextSource, ValidateAbilityText},
    {kMagicTextSource, ValidateMagicText},
    {kMapTextSource, ValidateMapText},
});
}  // namespace VS::Content
