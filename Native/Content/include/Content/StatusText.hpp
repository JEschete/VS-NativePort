#pragma once

#include <array>
#include <expected>
#include <string>
#include <string_view>

#include "Content/NativeText.hpp"
#include "Content/StringTables.hpp"

namespace VS::Content {
inline constexpr std::string_view kStatusTextSource = "MENU/MENU4.PRG";
inline constexpr std::string_view kLimbCondition{
    "text.menu.status.limb.condition",
};
inline constexpr std::array<std::string_view, 2> kConditionRoles{
    "limb",
    "condition",
};

// MENU4: TerminalController stat/defense navigation, equipment categories,
// LiveLimbCondition and the effect order in NavigateStatusEffects.
inline constexpr auto kStatusTextIds = std::to_array<std::string_view>({
    "text.menu.status.stat.strength",
    "text.menu.status.stat.intelligence",
    "text.menu.status.stat.agility",
    "text.menu.status.stat.hp",
    "text.menu.status.stat.mp",
    "text.menu.status.stat.risk",
    "text.menu.status.stat.empty",
    "text.menu.status.equipment.none",
    "text.menu.status.equipment.nothing-equipped",
    "text.menu.status.equipment.weapon",
    "text.menu.status.equipment.shield",
    "text.menu.status.equipment.armor",
    kLimbCondition,
    "text.menu.status.limb.critical",
    "text.menu.status.limb.damaged",
    "text.menu.status.limb.wounded",
    "text.menu.status.limb.good",
    "text.menu.status.limb.excellent",
    "text.menu.status.effect.strength-down",
    "text.menu.status.effect.strength-up",
    "text.menu.status.effect.intelligence-down",
    "text.menu.status.effect.intelligence-up",
    "text.menu.status.effect.agility-down",
    "text.menu.status.effect.agility-up",
    "text.menu.status.effect.quicken",
    "text.menu.status.effect.silence",
    "text.menu.status.effect.paralysis",
    "text.menu.status.effect.poison",
    "text.menu.status.effect.numbness",
    "text.menu.status.effect.curse",
    "text.menu.status.effect.regeneration",
    "text.menu.status.effect.magic-ward",
    "text.menu.status.effect.equipment-down",
    "text.menu.status.effect.equipment-up",
    "text.menu.status.effect.weapon-air-up",
    "text.menu.status.effect.weapon-fire-up",
    "text.menu.status.effect.weapon-earth-up",
    "text.menu.status.effect.weapon-water-up",
    "text.menu.status.effect.weapon-air-down",
    "text.menu.status.effect.weapon-fire-down",
    "text.menu.status.effect.weapon-earth-down",
    "text.menu.status.effect.weapon-water-down",
    "text.menu.status.effect.armor-air-up",
    "text.menu.status.effect.armor-fire-up",
    "text.menu.status.effect.armor-earth-up",
    "text.menu.status.effect.armor-water-up",
    "text.menu.status.effect.armor-air-down",
    "text.menu.status.effect.armor-fire-down",
    "text.menu.status.effect.armor-earth-down",
    "text.menu.status.effect.armor-water-down",
    "text.menu.status.defense.physical",
    "text.menu.status.defense.air",
    "text.menu.status.defense.fire",
    "text.menu.status.defense.earth",
    "text.menu.status.defense.water",
    "text.menu.status.defense.light",
    "text.menu.status.defense.dark",
    "text.menu.status.defense.blunt",
    "text.menu.status.defense.edged",
    "text.menu.status.defense.piercing",
});

[[nodiscard]] constexpr std::string_view StatusEquipmentTitle(int row) {
  namespace role = text::menu4_prg::status::index;
  return kStatusTextIds.at(row == 0   ? role::kWeapon
                           : row == 1 ? role::kShield
                                      : role::kArmor);
}

[[nodiscard]] std::expected<void, std::string> ValidateStatusText(
    const NativeTextCatalog& catalog);
}  // namespace VS::Content
