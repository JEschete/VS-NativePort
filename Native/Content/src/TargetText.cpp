#include "Content/TargetText.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <expected>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "Content/MenuText.hpp"
#include "Content/ScoreText.hpp"

namespace VS::Content {
namespace {
constexpr std::size_t kDetail = 1;
constexpr std::size_t kStatus = 6;
constexpr std::size_t kSummaryRoles = 6;

bool InventoryLabel(std::string_view id) {
  if (id.ends_with(".help")) return false;
  return id.starts_with("text.inventory.category.") ||
         id.starts_with("text.storage.choice.") ||
         id == "text.storage.heading" ||
         (id.starts_with("text.transfer.") && !id.ends_with(".confirm") &&
          !id.starts_with("text.transfer.restriction.") &&
          !id.starts_with("text.transfer.empty.")) ||
         id.starts_with("text.inventory.manage.") ||
         id.starts_with("text.inventory.equip.") ||
         id.starts_with("text.loot.category.") ||
         id.starts_with("text.loot.manage.") ||
         id.starts_with("text.loot.choice.") ||
         id.starts_with("text.loot.action.");
}

std::span<const std::string_view> Roles(std::string_view id) {
  if (id == kLimbCondition) return kConditionRoles;
  if (id == kArtNotice) return kUnlockRoles;
  if (id == kSkillNotice) return std::span(kUnlockRoles).last(1);
  if (id == kRenameConfirm || id == "text.loot.leave.protected" ||
      id == "text.loot.disassemble.confirm" ||
      id == "text.loot.organize.confirm") {
    return kMenuItemRole;
  }
  if (id == "text.setup.attach.weapon.slots" ||
      id == "text.setup.attach.shield.slots") {
    return kSlotCountRole;
  }
  if (id == kTargetSummary) return std::span(kTargetRoles).first(kSummaryRoles);
  if (id == "text.target.detail.hp" || id == "text.target.detail.mp") {
    return kTargetNumbers;
  }
  if (id == kStatusDetail) {
    static constexpr std::array kRoles{kTargetRoles.at(kStatus),
                                       kTargetNumbers.back()};
    return kRoles;
  }
  return {};
}
std::expected<void, std::string> ValidateText(
    const NativeTextCatalog& catalog, std::span<const std::string_view> ids) {
  for (const auto id : ids) {
    const auto text = catalog.Find(id);
    if (!text) return std::unexpected(text.error());
    const auto roles = Roles(id);
    const bool blank = id == "text.target.part.unspecified" ||
                       id == "text.target.part.whole-actor" ||
                       id == "text.target.part.reserved" ||
                       id == "text.target.detail.breakable" ||
                       id == kEmptyTarget ||
                       id.starts_with("text.map.area.unused-") ||
                       id.starts_with("text.map.exit.unused-") ||
                       id.starts_with("text.map.door.reserved.") ||
                       id.starts_with("text.setup.reserved.") ||
                       id.starts_with("text.rename.reserved.") ||
                       id.starts_with("text.transfer.reserved.") ||
                       id == "text.menu.status.stat.empty" ||
                       id.starts_with("text.loot.reserved.") ||
                       id.starts_with("text.inventory.reserved.");
    if (id != kBlockerLabel && text->empty() != blank) {
      return std::unexpected(std::string(id) +
                             (blank ? ": expected blank" : ": missing text"));
    }
    for (const auto& token : *text) {
      if (token.kind == TextTokenKind::kNewline && id != kTargetSummary &&
          (InventoryLabel(id) || id.starts_with("text.target.") ||
           id.starts_with("text.map.") || id == "text.ability.chain" ||
           id == "text.ability.defense" || id == "text.ability.unlock.chain" ||
           id == "text.ability.unlock.defense" ||
           id.starts_with("text.ability.unlock.weapon.") ||
           ((id.starts_with("text.break-arts.") ||
             id.starts_with("text.magic.") ||
             id.starts_with("text.teleport.")) &&
            !id.ends_with(".help") && !id.ends_with(".locked")) ||
           id.starts_with("text.rename.choice.") ||
           (id.starts_with("text.options.") && !id.ends_with(".help")) ||
           id.starts_with("text.riskbreaker-rank.") ||
           (id.starts_with("text.score.") && !id.ends_with(".help")) ||
           id.starts_with("text.menu.status.equipment."))) {
        return std::unexpected(std::string(id) + ": expected a single line");
      }
      if (token.kind != TextTokenKind::kArgument) continue;
      if (std::ranges::find(roles, token.identity) == roles.end()) {
        return std::unexpected(
            std::format("{}: unknown role {}", id, token.identity));
      }
    }
    for (auto role : roles) {
      const auto uses = std::ranges::count_if(*text, [&](const auto& token) {
        return token.kind == TextTokenKind::kArgument && token.identity == role;
      });
      if (uses != 1) {
        return std::unexpected(std::format("{}: expected one {}", id, role));
      }
    }
  }
  return {};
}
}  // namespace

std::expected<void, std::string> ValidateTargetText(
    const NativeTextCatalog& catalog) {
  return ValidateText(catalog, kTargetTextIds);
}

std::expected<void, std::string> ValidateStatusText(
    const NativeTextCatalog& catalog) {
  return ValidateText(catalog, kStatusTextIds);
}

std::expected<void, std::string> ValidateSetupText(
    const NativeTextCatalog& catalog) {
  return ValidateText(catalog, kSetupTextIds);
}

std::expected<void, std::string> ValidateInventoryText(
    const NativeTextCatalog& catalog) {
  return ValidateText(catalog, kInventoryTextIds);
}

std::expected<void, std::string> ValidateLootText(
    const NativeTextCatalog& catalog) {
  return ValidateText(catalog, kLootTextIds);
}

std::expected<void, std::string> ValidateStoragePrompts(
    const NativeTextCatalog& catalog) {
  return ValidateText(catalog, kStoragePromptIds);
}

std::expected<void, std::string> ValidateTransferText(
    const NativeTextCatalog& catalog) {
  return ValidateText(catalog, kTransferTextIds);
}

std::expected<void, std::string> ValidateBreakArtText(
    const NativeTextCatalog& catalog) {
  return ValidateText(catalog, kBreakArtTextIds);
}

std::expected<void, std::string> ValidateAbilityText(
    const NativeTextCatalog& catalog) {
  if (auto valid = ValidateText(catalog, kAbilityTextIds); !valid) {
    return valid;
  }
  return ValidateText(catalog, kAbilityUnlockIds);
}

std::expected<void, std::string> ValidateMagicText(
    const NativeTextCatalog& catalog) {
  if (auto valid = ValidateText(catalog, kMagicTextIds); !valid) {
    return valid;
  }
  return ValidateText(catalog, kTeleportTextIds);
}

std::expected<void, std::string> ValidateMapText(
    const NativeTextCatalog& catalog) {
  for (const auto ids : {std::span<const std::string_view>(kMapAreaIds),
                         std::span<const std::string_view>(kMapExitIds),
                         std::span<const std::string_view>(kMapDoorIds),
                         std::span<const std::string_view>(kMapCaptionIds)}) {
    if (auto valid = ValidateText(catalog, ids); !valid) {
      return valid;
    }
  }
  return {};
}

std::expected<void, std::string> ValidateSettingsText(
    const NativeTextCatalog& catalog) {
  if (auto valid = ValidateText(catalog, kOptionsTextIds); !valid) {
    return valid;
  }
  if (auto valid = ValidateText(catalog, kRenameTextIds); !valid) {
    return valid;
  }
  auto keyboard = ResolveRenameKeyboard(catalog);
  if (!keyboard) return std::unexpected(keyboard.error());
  return {};
}

std::expected<void, std::string> ValidateScoreText(
    const NativeTextCatalog& catalog) {
  if (auto valid = ValidateText(catalog, kScoreRankIds); !valid) {
    return valid;
  }
  for (const auto id : kScoreChoices) {
    auto choice = catalog.Find(id);
    if (!choice) return std::unexpected(choice.error());
    if (choice->empty() != (id == kScoreChoices.back()) ||
        std::ranges::any_of(*choice, [](const TextToken& token) {
          return token.kind == TextTokenKind::kArgument ||
                 token.kind == TextTokenKind::kNewline;
        })) {
      return std::unexpected(std::string(id) + ": invalid Score choice");
    }
  }
  for (const auto rows : {std::span<const ScoreLabel>(kScoreTitles),
                          std::span<const ScoreLabel>(kScoreStatistics),
                          std::span<const ScoreLabel>(kScoreTrials)}) {
    for (const auto& row : rows) {
      const std::array ids{row.name, row.help};
      if (auto valid = ValidateText(catalog, ids); !valid) {
        return valid;
      }
    }
  }
  return ValidateText(catalog, kScoreMissing);
}

std::expected<NativeText, std::string> BindTargetSummary(
    const NativeTextCatalog& catalog, const TargetArguments& arguments) {
  const auto summary = catalog.Find(kTargetSummary);
  if (!summary) return std::unexpected(summary.error());
  NativeText result;
  for (const auto& token : *summary) {
    if (token.kind != TextTokenKind::kArgument) {
      result.push_back(token);
      continue;
    }
    const auto slot = std::ranges::find(kTargetRoles, token.identity);
    if (slot == kTargetRoles.end()) {
      return std::unexpected("unknown target argument");
    }
    const auto index = static_cast<std::size_t>(slot - kTargetRoles.begin());
    const auto& value = arguments.text.at(index);
    if (index != kDetail) {
      result.insert(result.end(), value.begin(), value.end());
      continue;
    }
    for (const auto& part : value) {
      if (part.kind != TextTokenKind::kArgument) {
        result.push_back(part);
      } else if (part.identity == kTargetRoles.at(kStatus)) {
        const auto& status = arguments.text.at(kStatus);
        result.insert(result.end(), status.begin(), status.end());
      } else {
        const auto number = std::ranges::find(kTargetNumbers, part.identity);
        if (number == kTargetNumbers.end()) {
          return std::unexpected("unknown target number: " + part.identity);
        }
        const auto at =
            static_cast<std::size_t>(number - kTargetNumbers.begin());
        const auto digits = ParseNativeText(
            std::to_string(arguments.numbers.at(at)), part.identity);
        if (!digits) return std::unexpected(digits.error());
        result.insert(result.end(), digits->begin(), digits->end());
      }
    }
  }
  return result;
}
}  // namespace VS::Content
