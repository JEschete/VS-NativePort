// Hand-maintained (tools/port/owned.csv).
#include "Battle/DamagePolicies.hpp"

#include <algorithm>
#include <bit>
#include <limits>

#include "Content/ActionCategoryCatalog.hpp"
#include "Core/Math/ScalarMath.hpp"

namespace VS::Battle {
namespace {
constexpr int kPercent = 100;
constexpr int kGemAdjustment = 5;
bool HasGem(DamageGems gems, std::uint8_t effect) {
  return std::any_of(gems.begin(), gems.end(),
                     [effect](const Items::EquipmentPart& gem) {
                       return gem.gem_effects == effect;
                     });
}
std::int16_t Narrow(std::uint32_t value) {
  return Core::Math::WrapSigned16(value);
}
// Armor DP stays 16-bit: a wider share saturates there.
std::int16_t ArmorLoss(std::int64_t share) {
  return static_cast<std::int16_t>(
      std::clamp<std::int64_t>(share, std::numeric_limits<std::int16_t>::min(),
                               std::numeric_limits<std::int16_t>::max()));
}
void AddShare(HitLimbAmounts hit, ArmorLossAmounts armor_loss, std::size_t limb,
              std::int64_t share, int hp_multiplier = 1) {
  armor_loss[limb] = ArmorLoss(share);
  hit[limb] = SaturateStat(hit[limb] + share * hp_multiplier);
}
}  // namespace

// decomp: func_8007FE5C (src/BATTLE/BATTLE.PRG/146C.c:10469).
// Original [0x8007FE5C,0x8007FF8C): presence, not a stacking per-gem bonus.
StatValue ApplyDamageGemMultiplier(std::uint8_t action_type, StatValue damage,
                                   DamageGems weapon, DamageGems shield) {
  constexpr std::uint8_t kPhysicalSource = 3, kSpellSource = 4;
  constexpr std::uint8_t kPhysicalTarget = 7, kSpellTarget = 8;
  const bool spell = action_type == 1;
  const int percent =
      kPercent +
      (HasGem(weapon, spell ? kSpellSource : kPhysicalSource) ? kGemAdjustment
                                                              : 0) -
      (HasGem(shield, spell ? kSpellTarget : kPhysicalTarget) ? kGemAdjustment
                                                              : 0);
  return SaturateStat(std::int64_t{damage} * percent / kPercent);
}

LimbDistribution DamageDistribution(Content::ActionCategoryPolicy category) {
  if (category == Content::ActionCategoryPolicy::kEnvironment) {
    return LimbDistribution::kEven;
  }
  switch (Content::PartTargetOf(category)) {
    case Content::ActionPartTarget::kActor:
      return LimbDistribution::kEven;
    case Content::ActionPartTarget::kDirectLimb:
      return LimbDistribution::kSplash;
    case Content::ActionPartTarget::kAreaLimbs:
      return LimbDistribution::kSelected;
    default:
      return LimbDistribution::kNone;
  }
}
void ClearHitLimbArmorLoss(ArmorLossAmounts armor_loss) {
  std::ranges::fill(armor_loss, 0);
}

// decomp: func_80080000 (src/BATTLE/BATTLE.PRG/146C.c:10547).
// Original [0x80080000,0x800801E0), SLUS jump table at 0x80068A90.
bool DistributeHitLimbDamage(Content::ActionCategoryPolicy category,
                             int selected_limb, StatValue amount,
                             std::span<const StatFactorVital> vitals,
                             std::span<const std::uint8_t> splash,
                             HitLimbAmounts hit, ArmorLossAmounts armor_loss) {
  if (armor_loss.size() < hit.size()) return false;
  ClearHitLimbArmorLoss(armor_loss.first(hit.size()));
  const auto kind = DamageDistribution(category);
  if (kind == LimbDistribution::kNone) return true;
  if (kind == LimbDistribution::kEven) {
    if (vitals.size() != hit.size()) return false;
    const auto count =
        std::count_if(vitals.begin(), vitals.end(),
                      [](StatFactorVital vital) { return vital.maximum != 0; });
    if (count == 0) return true;
    for (std::size_t i = 0; i < hit.size(); ++i) {
      if (vitals[i].maximum != 0) {
        AddShare(hit, armor_loss, i, amount / static_cast<int>(count));
      }
    }
    return true;
  }
  if (selected_limb < 0 ||
      static_cast<std::size_t>(selected_limb) >= hit.size()) {
    return false;
  }
  if (kind == LimbDistribution::kSelected) {
    AddShare(hit, armor_loss, selected_limb, amount);
    return true;
  }
  if (splash.size() != hit.size()) return false;
  for (std::size_t i = 0; i < hit.size(); ++i) {
    AddShare(hit, armor_loss, i, std::int64_t{amount} * splash[i] / kPercent);
  }
  return true;
}

// decomp: func_800801E0 (src/BATTLE/BATTLE.PRG/146C.c:10599).
// Original [0x800801E0,0x800802C4): no DP reset, including total cancellation.
bool DistributeLimbRecovery(StatValue amount,
                            std::span<const StatFactorVital> vitals,
                            HitLimbAmounts hit, ArmorLossAmounts armor_loss) {
  if (vitals.size() != hit.size() || armor_loss.size() < hit.size()) {
    return false;
  }
  std::int64_t total = 0;
  for (const auto vital : vitals) {
    if (vital.maximum != 0)
      total += std::int64_t{vital.maximum} - vital.current;
  }
  if (total == 0) return true;
  for (std::size_t i = 0; i < hit.size(); ++i) {
    if (vitals[i].maximum != 0) {
      const auto share = std::int64_t{amount} *
                         (std::int64_t{vitals[i].maximum} - vitals[i].current) /
                         total;
      // The original doubled the share it stored (SLL 16/SRA 15).
      AddShare(hit, armor_loss, i, share, 2);
    }
  }
  return true;
}

// decomp: getLastValue (src/BATTLE/BATTLE.PRG/146C.c:11170; was _getLastValue).
StatValue LastActionStatValue(std::uint32_t last_value) {
  return std::bit_cast<StatValue>(last_value);
}
// decomp: factorLastValue (src/BATTLE/BATTLE.PRG/146C.c:12144; was
// _factorLastValue).
StatValue ScaleLastActionStatValue(std::uint32_t last_value,
                                   std::uint8_t factor) {
  constexpr std::uint32_t kTenths = 10;
  const auto amount = std::bit_cast<StatValue>(last_value);
  if (amount < 0) return Narrow(last_value * factor / kTenths);
  return SaturateStat(std::int64_t{amount} * factor / kTenths);
}
// decomp: getRisk (src/BATTLE/BATTLE.PRG/146C.c:12156; was _getRisk).
StatValue TargetRisk(std::uint16_t risk) { return Narrow(risk); }
}  // namespace VS::Battle
