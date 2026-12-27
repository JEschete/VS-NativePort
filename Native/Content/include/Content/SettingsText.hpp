#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <string>
#include <string_view>
#include <vector>

#include "Content/NativeText.hpp"

namespace VS::Content {
inline constexpr std::string_view kSettingsTextSource = "MENU/MENU8.PRG";

// OpenSettingsRows and the nine ChoiceSpecs select name/help pairs. The
// separate default and reset choices have no row in the current screen.
inline constexpr auto kOptionsTextIds = std::to_array<std::string_view>({
    "text.options.simple-map",
    "text.options.simple-map.help",
    "text.options.ability-timing",
    "text.options.ability-timing.help",
    "text.options.weapon-status",
    "text.options.weapon-status.help",
    "text.options.armor-status",
    "text.options.armor-status.help",
    "text.options.cursor-memory",
    "text.options.cursor-memory.help",
    "text.options.information",
    "text.options.information.help",
    "text.options.puzzle-mode",
    "text.options.puzzle-mode.help",
    "text.options.sound",
    "text.options.sound.help",
    "text.options.vibration",
    "text.options.vibration.help",
    "text.options.defaults",
    "text.options.defaults.help",
    "text.options.simple-map.frame",
    "text.options.simple-map.frame.help",
    "text.options.simple-map.simple",
    "text.options.simple-map.simple.help",
    "text.options.simple-map.off",
    "text.options.simple-map.off.help",
    "text.options.ability-timing.on",
    "text.options.ability-timing.on.help",
    "text.options.ability-timing.off",
    "text.options.ability-timing.off.help",
    "text.options.weapon-status.on",
    "text.options.weapon-status.on.help",
    "text.options.weapon-status.off",
    "text.options.weapon-status.off.help",
    "text.options.armor-status.on",
    "text.options.armor-status.on.help",
    "text.options.armor-status.off",
    "text.options.armor-status.off.help",
    "text.options.cursor-memory.on",
    "text.options.cursor-memory.on.help",
    "text.options.cursor-memory.off",
    "text.options.cursor-memory.off.help",
    "text.options.information.on",
    "text.options.information.on.help",
    "text.options.information.off",
    "text.options.information.off.help",
    "text.options.puzzle-mode.on",
    "text.options.puzzle-mode.on.help",
    "text.options.puzzle-mode.off",
    "text.options.puzzle-mode.off.help",
    "text.options.sound.stereo",
    "text.options.sound.stereo.help",
    "text.options.sound.mono",
    "text.options.sound.mono.help",
    "text.options.vibration.on",
    "text.options.vibration.on.help",
    "text.options.vibration.off",
    "text.options.vibration.off.help",
    "text.options.defaults.yes",
    "text.options.defaults.yes.help",
    "text.options.defaults.no",
    "text.options.defaults.no.help",
    "text.options.puzzle-mode.disabled.help",
});

inline constexpr std::string_view kRenameConfirm = "text.rename.confirm";
inline constexpr std::string_view kRenameGrid = "text.rename.keyboard";
inline constexpr auto kRenameChoices = std::to_array<std::string_view>({
    "text.rename.choice.yes",
    "text.rename.choice.no",
    "text.rename.choice.cancel",
});
inline constexpr auto kRenameCommands = std::to_array<std::string_view>({
    "text.rename.command.ok",
    "text.rename.command.back",
    "text.rename.command.delete",
    "text.rename.command.insert",
});

// The first five original fields are empty and not keyboard rows.
inline constexpr auto kRenameTextIds = std::to_array<std::string_view>({
    "text.rename.reserved.before-confirm-1",
    "text.rename.reserved.before-confirm-2",
    "text.rename.reserved.before-confirm-3",
    "text.rename.reserved.before-confirm-4",
    "text.rename.reserved.before-confirm-5",
    kRenameConfirm,
    kRenameChoices[0],
    kRenameChoices[1],
    kRenameChoices[2],
    kRenameCommands[0],
    kRenameCommands[1],
    kRenameCommands[2],
    kRenameCommands[3],
    kRenameGrid,
});

// DrawGrid and UpdateGrid share one keyboard; cells are base-font glyphs,
// including selectable spaces, not a byte stream with control characters.
struct RenameKeyboard {
  static constexpr int kRows = 9;
  static constexpr int kColumns = 14;
  std::array<std::array<std::uint8_t, kColumns>, kRows> cells{};
  std::array<std::vector<std::uint8_t>, kRenameCommands.size()> commands;
};

[[nodiscard]] std::expected<RenameKeyboard, std::string> ResolveRenameKeyboard(
    const NativeTextCatalog& catalog);
[[nodiscard]] std::expected<void, std::string> ValidateSettingsText(
    const NativeTextCatalog& catalog);
}  // namespace VS::Content
