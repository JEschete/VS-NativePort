#pragma once

#include <cstdint>
#include <optional>

#include "Battle/StatValues.hpp"

namespace VS::Battle {
struct StatFactorHit {
  StatValue hp{};
  StatValue mp{};
};
struct StatFactorVital {
  StatValue current{};
  StatValue maximum{};
};
enum class StatFactorResource { kHp, kMp };

// Reads are deliberately separate: an incoming spell's type/effect gates do
// not require the current action, its hit index, or either hit amount.
class StatFactorWorld {
 public:
  virtual ~StatFactorWorld() = default;
  virtual std::optional<std::uint16_t> QueueIndex() = 0;
  virtual std::optional<std::uint8_t> Factor(int hit) = 0;
  virtual std::optional<StatFactorHit> PreviousTarget() = 0;
  virtual std::optional<StatFactorVital> SourceVital(StatFactorResource) = 0;
  virtual std::optional<StatFactorVital> TargetVital(StatFactorResource) = 0;
  virtual std::optional<StatValue> TargetHp() = 0;
  virtual std::optional<std::uint16_t> WeaponPp() = 0;
  virtual std::optional<std::uint16_t> ShieldPp() = 0;
  virtual std::optional<std::uint8_t> SelectedActionType() = 0;
  virtual std::optional<std::uint32_t> SelectedActionCost() = 0;
  virtual std::optional<std::uint8_t> PrimaryHpEffect() = 0;
  virtual std::optional<StatFactorHit> PrimaryHit() = 0;
};

// Original F00412/F00414/F00426 are byte-identical aliases of this kernel.
std::optional<StatValue> ScalePreviousTargetHit(int hit,
                                                StatFactorWorld& world);
std::optional<StatValue> ScaleSourceMissingHp(int hit, StatFactorWorld& world);
std::optional<StatValue> ScaleTargetCurrentHp(int hit, StatFactorWorld& world);
std::optional<StatValue> WeaponPpWithChainOffset(StatFactorWorld& world);
std::optional<StatValue> ScaleIncomingSpellDamage(int hit,
                                                  StatFactorWorld& world);
std::optional<StatValue> ScaleSourceMissingMp(int hit, StatFactorWorld& world);
// F00417/F00427 share ScaleIncomingSpellDamage; F00418/F00428 share this.
std::optional<StatValue> ScaleIncomingPhysicalDamage(int hit,
                                                     StatFactorWorld& world);
std::optional<StatValue> TargetMissingHp(StatFactorWorld& world);
std::optional<StatValue> TargetMissingMp(StatFactorWorld& world);
std::optional<StatValue> ScaleIncomingSpellCost(int hit,
                                                StatFactorWorld& world);
std::optional<StatValue> ScaleIncomingDamage(int hit, StatFactorWorld& world);
std::optional<StatValue> SourceShieldPp(StatFactorWorld& world);
}  // namespace VS::Battle
