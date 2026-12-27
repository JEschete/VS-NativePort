#pragma once

#include <array>
#include <expected>
#include <optional>
#include <string>
#include <string_view>

#include "Content/NativeText.hpp"

namespace VS::Content {
inline constexpr std::string_view kAbilityTextSource = "MENU/MENU2.PRG";
inline constexpr std::string_view kChainLocked = "text.ability.chain.locked";
inline constexpr std::string_view kNoDefense = "text.ability.defense.locked";
inline constexpr std::string_view kArtNotice = "text.ability.unlock.break-art";
inline constexpr std::string_view kSkillNotice = "text.ability.unlock.learned";
inline constexpr auto kUnlockRoles = std::to_array<std::string_view>({
    "weapon",
    "action",
});

// UpdateLearnedAbilities keeps the original slot when skipping locked
// abilities. The two lists follow chainAbilityActionIds and
// defenseAbilityActionIds.
inline constexpr auto kAbilityTextIds = std::to_array<std::string_view>({
    "text.ability.chain",
    "text.ability.chain.help",
    kChainLocked,
    "text.ability.defense",
    "text.ability.defense.help",
    kNoDefense,
    "text.ability.heavy-shot.help",
    "text.ability.gain-life.help",
    "text.ability.mind-assault.help",
    "text.ability.gain-magic.help",
    "text.ability.raging-ache.help",
    "text.ability.mind-ache.help",
    "text.ability.temper.help",
    "text.ability.crimson-pain.help",
    "text.ability.instill.help",
    "text.ability.phantom-pain.help",
    "text.ability.paralysis-pulse.help",
    "text.ability.numbing-claw.help",
    "text.ability.dulling-impact.help",
    "text.ability.snake-venom.help",
    "text.ability.ward.help",
    "text.ability.siphon-soul.help",
    "text.ability.reflect-magic.help",
    "text.ability.reflect-damage.help",
    "text.ability.absorb-magic.help",
    "text.ability.absorb-damage.help",
    "text.ability.impact-guard.help",
    "text.ability.windbreak.help",
    "text.ability.fireproof.help",
    "text.ability.terra-ward.help",
    "text.ability.aqua-ward.help",
    "text.ability.shadow-guard.help",
    "text.ability.demonscale.help",
    "text.ability.phantom-shield.help",
});

// UpdateBreakArtUnlock uses equipment order. The two question-mark fields
// are distinct; only the last is used by UnlockDescription.
inline constexpr auto kAbilityUnlockIds = std::to_array<std::string_view>({
    kArtNotice,
    "text.ability.unlock.weapon.dagger",
    "text.ability.unlock.weapon.sword",
    "text.ability.unlock.weapon.great-sword",
    "text.ability.unlock.weapon.axe-mace",
    "text.ability.unlock.weapon.great-axe",
    "text.ability.unlock.weapon.staff",
    "text.ability.unlock.weapon.heavy-mace",
    "text.ability.unlock.weapon.polearm",
    "text.ability.unlock.weapon.crossbow",
    "text.ability.unlock.weapon.bare-hands",
    "text.ability.unlock.placeholder.before-select",
    "text.ability.unlock.select",
    kSkillNotice,
    "text.ability.unlock.chain",
    "text.ability.unlock.defense",
    "text.ability.unlock.all",
    "text.ability.unlock.placeholder.unknown-action",
});

[[nodiscard]] std::expected<NativeText, std::string> BindUnlockMessage(
    const NativeTextCatalog& catalog, std::string_view action,
    std::optional<int> weapon);
}  // namespace VS::Content
