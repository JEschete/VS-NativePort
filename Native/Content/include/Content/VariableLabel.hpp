#pragma once

#include <cstddef>
#include <expected>
#include <format>
#include <span>
#include <string>
#include <string_view>

#include "Content/NativeText.hpp"
#include "Content/VariableFont.hpp"

namespace VS::Content {
// A bound label uses the variable atlas, not a byte-record encoding.
[[nodiscard]] inline std::expected<void, std::string> ValidateVariableLabel(
    std::span<const TextToken> tokens, std::string_view id,
    bool multiline = false) {
  bool visible = false;
  for (std::size_t i = 0; i < tokens.size(); ++i) {
    const auto& token = tokens[i];
    if ((!multiline && token.kind == TextTokenKind::kNewline) ||
        token.kind == TextTokenKind::kArgument ||
        (token.kind == TextTokenKind::kGlyph &&
         !VariableFontCell(token.identity))) {
      return std::unexpected(std::format("{}: invalid label token {} '{}'", id,
                                         i, token.identity));
    }
    if (token.kind == TextTokenKind::kGlyph && token.identity != " ") {
      visible = true;
    }
  }
  if (!visible) return std::unexpected(std::string(id) + ": empty label");
  return {};
}
}  // namespace VS::Content
