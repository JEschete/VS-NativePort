#include "Content/SettingsText.hpp"

#include <format>
#include <string>

#include "Content/VariableFont.hpp"

namespace VS::Content {
namespace {
std::expected<std::uint8_t, std::string> KeyboardCell(const TextToken& token,
                                                      std::string_view id,
                                                      std::size_t position) {
  if (token.kind == TextTokenKind::kGlyph) {
    if (const auto cell = VariableFontCell(token.identity)) {
      return static_cast<std::uint8_t>(*cell);
    }
  }
  return std::unexpected(
      std::format("{}: expected a keyboard glyph at token {}", id, position));
}
}  // namespace

std::expected<RenameKeyboard, std::string> ResolveRenameKeyboard(
    const NativeTextCatalog& catalog) {
  RenameKeyboard keyboard;
  const auto grid = catalog.Find(kRenameGrid);
  if (!grid) return std::unexpected(grid.error());
  std::size_t at = 0;
  for (auto& row : keyboard.cells) {
    if (at != 0) {
      if (at == grid->size() || (*grid)[at].kind != TextTokenKind::kNewline) {
        return std::unexpected(std::format(
            "{}: expected a row break at token {}", kRenameGrid, at));
      }
      ++at;
    }
    for (auto& cell : row) {
      if (at == grid->size()) {
        return std::unexpected(
            std::format("{}: missing cell at token {}", kRenameGrid, at));
      }
      const auto glyph = KeyboardCell((*grid)[at], kRenameGrid, at);
      if (!glyph) return std::unexpected(glyph.error());
      cell = *glyph;
      ++at;
    }
  }
  if (at != grid->size()) {
    return std::unexpected(
        std::format("{}: extra cells at token {}", kRenameGrid, at));
  }
  // The fixed command bars leave 48 pixels at six pixels per column.
  constexpr std::size_t kCommandColumns = 8;
  for (std::size_t i = 0; i < keyboard.commands.size(); ++i) {
    const auto id = kRenameCommands.at(i);
    const auto label = catalog.Find(id);
    if (!label) return std::unexpected(label.error());
    if (label->empty() || label->size() > kCommandColumns) {
      return std::unexpected(
          std::format("{}: expected 1..{} glyphs", id, kCommandColumns));
    }
    auto& command = keyboard.commands.at(i);
    for (const auto& token : *label) {
      const auto glyph = KeyboardCell(token, id, command.size());
      if (!glyph) return std::unexpected(glyph.error());
      command.push_back(*glyph);
    }
  }
  return keyboard;
}
}  // namespace VS::Content
