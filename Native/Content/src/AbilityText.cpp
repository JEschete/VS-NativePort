#include "Content/AbilityText.hpp"

#include <algorithm>
#include <cstdint>
#include <span>
#include <string>

#include "Content/GameplayDomains.hpp"

namespace VS::Content {
std::expected<NativeText, std::string> BindUnlockMessage(
    const NativeTextCatalog& catalog, std::string_view action,
    std::optional<int> weapon) {
  const auto id = weapon ? kArtNotice : kSkillNotice;
  const auto message = catalog.Find(id);
  if (!message) return std::unexpected(message.error());
  const auto name = ParseNativeText(action, id);
  if (!name) return std::unexpected(name.error());
  std::span<const TextToken> family;
  if (weapon) {
    if (*weapon < 1 || *weapon > static_cast<int>(kBladeCategories.size())) {
      return std::unexpected(std::string(id) + ": invalid weapon category");
    }
    const auto found = catalog.Find(kAbilityUnlockIds.at(*weapon));
    if (!found) return std::unexpected(found.error());
    family = *found;
  }
  NativeText result;
  std::uint8_t palette = 0;
  bool used_weapon = false;
  bool used_action = false;
  for (const auto& token : *message) {
    if (token.kind != TextTokenKind::kArgument) {
      if (token.kind == TextTokenKind::kPalette) palette = token.palette;
      result.push_back(token);
      continue;
    }
    std::span<const TextToken> value;
    if (token.identity == "action" && !used_action) {
      value = *name;
      used_action = true;
    } else if (token.identity == "weapon" && weapon && !used_weapon) {
      value = family;
      used_weapon = true;
    }
    if (value.empty() || std::ranges::any_of(value, [](const auto& part) {
          return part.kind == TextTokenKind::kNewline ||
                 part.kind == TextTokenKind::kArgument;
        })) {
      return std::unexpected(std::string(id) + ": invalid " + token.identity);
    }
    result.insert(result.end(), value.begin(), value.end());
    result.push_back({TextTokenKind::kPalette, {}, 0, palette});
  }
  if (!used_action || used_weapon != weapon.has_value()) {
    return std::unexpected(std::string(id) + ": missing unlock argument");
  }
  return result;
}
}  // namespace VS::Content
