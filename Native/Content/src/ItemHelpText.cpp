#include "Content/ItemHelpText.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <expected>
#include <format>
#include <span>
#include <string>
#include <string_view>

#include "Content/GameplayDomains.hpp"
#include "Content/VariableLabel.hpp"

namespace VS::Content {
namespace {
PrestigeTitles Prestige(std::string_view family) {
  PrestigeTitles result;
  std::size_t next = 0;
  const auto add = [&](std::string_view key) {
    auto& pair = result.at(next++);
    pair[0] = std::format("text.equipment.prestige.{}.{}.high", family, key);
    pair[1] = std::format("text.equipment.prestige.{}.{}.highest", family, key);
  };
  for (const auto& type : kEnemyClasses) add(type.name);
  for (const auto& type : kPartAffinities) add(type.name);
  return result;
}

std::span<const std::string_view> RequiredRoles(std::string_view id) {
  constexpr std::size_t kGrip = 5;
  constexpr std::size_t kHands = 6;
  constexpr std::size_t kCategory = 8;
  const auto roles = std::span(kEquipmentRoles);
  if (id == kClassLine) return roles.first(2);
  if (id == kWeaponLine) return roles.subspan(kHands);
  if (id == kGripLine) return roles.subspan(kGrip, 1);
  if (id == kArmorLine) return roles.subspan(kCategory);
  return {};
}

std::expected<void, std::string> ValidateField(const NativeTextCatalog& catalog,
                                               std::string_view id,
                                               bool multiline) {
  const auto tokens = catalog.Find(id);
  if (!tokens) return std::unexpected(tokens.error());
  if (id == kNoEquipmentPrefix || id == kEquipmentStatHelp.back()) {
    if (!tokens->empty()) {
      return std::unexpected(std::string(id) + ": expected blank");
    }
    return {};
  }
  const auto roles = RequiredRoles(id);
  if (roles.empty()) return ValidateVariableLabel(*tokens, id, multiline);
  std::array<bool, kEquipmentRoles.size()> seen{};
  for (std::size_t i = 0; i < tokens->size(); ++i) {
    const auto& token = (*tokens)[i];
    if (token.kind != TextTokenKind::kArgument) continue;
    const auto role = std::ranges::find(roles, token.identity);
    if (role == roles.end()) {
      return std::unexpected(std::format("{}: unexpected role {} at token {}",
                                         id, token.identity, i));
    }
    auto& used = seen.at(static_cast<std::size_t>(role - roles.begin()));
    if (used) {
      return std::unexpected(std::format("{}: duplicate role {} at token {}",
                                         id, token.identity, i));
    }
    used = true;
  }
  for (std::size_t i = 0; i < roles.size(); ++i) {
    if (!seen.at(i)) {
      return std::unexpected(std::format("{}: missing {} at end (token {})", id,
                                         roles[i], tokens->size()));
    }
  }
  return {};
}
}  // namespace

const ItemSortLabels& ItemSortText() {
  static const auto labels = [] {
    ItemSortLabels result;
    for (std::size_t i = 0; i < result.size(); ++i) {
      const auto id =
          std::format("text.equipment.sort.{}", kItemSortKeys.at(i));
      result.at(i) = {id, id + ".help"};
    }
    return result;
  }();
  return labels;
}

const PrestigeTitles& WeaponPrestigeTitles() {
  static const auto names = Prestige("weapon");
  return names;
}

const PrestigeTitles& ArmorPrestigeTitles() {
  static const auto names = Prestige("armor");
  return names;
}

std::expected<void, std::string> ValidateEquipmentText(
    const NativeTextCatalog& catalog) {
  const auto fields = [&](const auto& ids,
                          bool multiline) -> std::expected<void, std::string> {
    for (const auto& id : ids) {
      if (auto valid = ValidateField(catalog, id, multiline); !valid) {
        return valid;
      }
    }
    return {};
  };
  for (const auto& group :
       {std::span<const std::string_view>(kMaterialTextIds),
        std::span<const std::string_view>(kEquipmentPrefixes),
        std::span<const std::string_view>(kWeaponBaseTitles),
        std::span<const std::string_view>(kArmorBaseTitles),
        std::span<const std::string_view>(kWeaponTypeLabels),
        std::span<const std::string_view>(kAttackTypeLabels),
        std::span<const std::string_view>(kWeaponHandLabels),
        std::span<const std::string_view>(kArmorTypeLabels)}) {
    if (auto valid = fields(group, false); !valid) {
      return valid;
    }
  }
  if (auto valid = ValidateField(catalog, kNoEquipmentPrefix, false); !valid) {
    return valid;
  }
  for (const auto group :
       {std::span<const std::string_view>(kEquipmentStatHelp),
        std::span<const std::string_view>(kGripDescriptions),
        std::span<const std::string_view>(kItemConfirmations).subspan(2)}) {
    if (auto valid = fields(group, true); !valid) {
      return valid;
    }
    if (auto valid = fields(std::span(kItemConfirmations).first<2>(), false);
        !valid) {
      return valid;
    }
    for (const auto id : kItemDetailIds) {
      const bool action = id.starts_with("text.equipment.item.") &&
                          !id.ends_with(".help") && !id.ends_with(".invalid");
      if (auto valid = ValidateField(catalog, id, !action); !valid) {
        return valid;
      }
    }
  }
  for (const auto& row : ItemSortText()) {
    if (auto valid = ValidateField(catalog, row.name, false); !valid) {
      return valid;
    }
    if (auto valid = ValidateField(catalog, row.help, true); !valid) {
      return valid;
    }
  }
  for (const auto* titles : {&WeaponPrestigeTitles(), &ArmorPrestigeTitles()}) {
    for (const auto& row : *titles) {
      if (auto valid = fields(row, false); !valid) {
        return valid;
      }
    }
  }
  return {};
}
}  // namespace VS::Content
