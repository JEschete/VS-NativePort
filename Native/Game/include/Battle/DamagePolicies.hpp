#pragma once

#include <cstdint>
#include <span>

#include "Battle/StatFactors.hpp"
#include "Items/ItemRecords.hpp"

namespace VS::Battle {
// Each limb's HP share is 32-bit (#593); armor DP losses stay 16-bit.
using HitLimbAmounts = std::span<StatValue, Items::kLimbCount>;
inline constexpr std::size_t kArmorLossSlots = 8;
using ArmorLossAmounts = std::span<std::int16_t, kArmorLossSlots>;
using DamageGem = Items::EquipmentPart;
using DamageGems = std::span<const DamageGem, Items::kWeaponGemCount>;

StatValue ApplyDamageGemMultiplier(std::uint8_t action_type, StatValue damage,
                                   DamageGems weapon, DamageGems shield);
enum class LimbDistribution { kEven, kSplash, kSelected, kNone };
LimbDistribution DamageDistribution(std::uint8_t category);
void ClearHitLimbArmorLoss(ArmorLossAmounts armor_loss);
// Only even distribution uses vitals; only splash uses its selected row.
// Missing/invalid used inputs refuse after clearing the first six DP entries.
bool DistributeHitLimbDamage(std::uint8_t category, int selected_limb,
                             StatValue amount,
                             std::span<const StatFactorVital> vitals,
                             std::span<const std::uint8_t> splash,
                             HitLimbAmounts hit, ArmorLossAmounts armor_loss);
void DistributeLimbRecovery(
    StatValue amount,
    std::span<const StatFactorVital, Items::kLimbCount> vitals,
    HitLimbAmounts hit, ArmorLossAmounts armor_loss);
// The stored 32-bit amount of the last stat change.
StatValue LastActionStatValue(std::uint32_t last_value);
// A non-negative amount scales in 64 bits and saturates (#593); a negative one
// keeps the original's wrapped unsigned product and its low half.
StatValue ScaleLastActionStatValue(std::uint32_t last_value,
                                   std::uint8_t factor);
StatValue TargetRisk(std::uint16_t risk);
}  // namespace VS::Battle
