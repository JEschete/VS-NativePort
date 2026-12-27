#pragma once

#include <array>
#include <cstddef>
#include <expected>
#include <span>
#include <string>
#include <string_view>

#include "Content/NativeText.hpp"

namespace VS::Content {
// Original selection roles in DescribeTarget, not the order of the editable
// catalog. Equal labels still belong to different targeting policies.
inline constexpr auto kTargetTextIds = std::to_array<std::string_view>({
    "text.target.part.unspecified",
    "text.target.part.head",
    "text.target.part.right-arm",
    "text.target.part.left-arm",
    "text.target.part.legs",
    "text.target.part.tail",
    "text.target.part.body",
    "text.target.part.chest",
    "text.target.part.abdomen",
    "text.target.part.right-leg",
    "text.target.part.left-leg",
    "text.target.part.mouth",
    "text.target.part.neck",
    "text.target.part.wings",
    "text.target.part.right-arm-alternate",
    "text.target.part.left-arm-alternate",
    "text.target.part.whole-actor",
    "text.target.part.reserved",
    "text.target.object.blocker",
    "text.target.object.chest",
    "text.target.summary",
    "text.target.detail.hp",
    "text.target.detail.mp",
    "text.target.detail.status",
    "text.target.detail.breakable",
    "text.target.detail.indestructible",
    "text.target.policy.direct-actor-including-user",
    "text.target.policy.ground-area-including-user",
    "text.target.policy.direct-actor",
    "text.target.policy.ground-area",
    "text.target.policy.direct-limb-including-user",
    "text.target.policy.ground-area-limb-including-user",
    "text.target.policy.direct-limb",
    "text.target.policy.ground-area-limb",
    "text.target.policy.cloudstone",
    "text.target.policy.treasure-chest",
    "text.target.policy.source-area-limb-including-user",
    "text.target.policy.source-area-limb",
    "text.target.policy.trap",
    "text.target.policy.direct-limb-or-object",
    "text.target.empty",
    "text.target.damage.blunt",
    "text.target.damage.edged",
    "text.target.damage.piercing",
    "text.target.affinity.physical",
    "text.target.affinity.air",
    "text.target.affinity.fire",
    "text.target.affinity.earth",
    "text.target.affinity.water",
    "text.target.affinity.light",
    "text.target.affinity.dark",
    "text.target.class.human",
    "text.target.class.beast",
    "text.target.class.undead",
    "text.target.class.phantom",
    "text.target.class.dragon",
    "text.target.class.evil",
    "text.target.status.strength-down",
    "text.target.status.strength-up",
    "text.target.status.intelligence-down",
    "text.target.status.intelligence-up",
    "text.target.status.agility-down",
    "text.target.status.agility-up",
    "text.target.status.quicken",
    "text.target.status.silence",
    "text.target.status.paralysis",
    "text.target.status.poison",
    "text.target.status.numbness",
    "text.target.status.curse",
    "text.target.status.regeneration",
    "text.target.status.magic-ward",
    "text.target.status.equipment-down",
    "text.target.status.equipment-up",
    "text.target.status.air-attack-up",
    "text.target.status.fire-attack-up",
    "text.target.status.earth-attack-up",
    "text.target.status.water-attack-up",
    "text.target.status.air-defense-up",
    "text.target.status.fire-defense-up",
    "text.target.status.earth-defense-up",
    "text.target.status.water-defense-up",
});

inline constexpr auto kTargetRoles = std::to_array<std::string_view>({
    "name",
    "detail",
    "policy",
    "damage",
    "affinity",
    "class",
    "status",
});
inline constexpr auto kTargetNumbers = std::to_array<std::string_view>({
    "amount",
    "chance",
});
inline constexpr std::string_view kTargetSummary = "text.target.summary";
inline constexpr std::string_view kBlockerLabel = "text.target.object.blocker";
inline constexpr std::string_view kStatusDetail = "text.target.detail.status";
inline constexpr std::string_view kEmptyTarget = "text.target.empty";

[[nodiscard]] std::expected<void, std::string> ValidateTargetText(
    const NativeTextCatalog& catalog);

struct TargetArguments {
  std::array<NativeText, kTargetRoles.size()> text{};
  std::array<int, kTargetNumbers.size()> numbers{};
};
[[nodiscard]] std::expected<NativeText, std::string> BindTargetSummary(
    const NativeTextCatalog& catalog, const TargetArguments& arguments);
}  // namespace VS::Content
