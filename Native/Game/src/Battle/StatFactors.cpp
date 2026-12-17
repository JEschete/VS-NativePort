// Hand-maintained (tools/port/owned.csv).
#include "Battle/StatFactors.hpp"

#include "Core/Math/ScalarMath.hpp"

namespace VS::Battle {
namespace {
constexpr int kTenths = 10;
constexpr int kPercent = 100;
constexpr std::uint8_t kDrainEffect = 3;
// HP and MP are 32-bit (#593): the scaling runs in 64 bits and saturates
// where the original's halfword results wrapped.
std::int64_t ScaleHit(StatFactorHit amount, std::uint8_t factor) {
  return ((std::int64_t{amount.hp} + amount.mp) * factor) / kTenths;
}
std::optional<StatValue> WithQueueOffset(std::int64_t amount,
                                         StatFactorWorld& world) {
  const auto queue = world.QueueIndex();
  if (!queue) return std::nullopt;
  return SaturateStat(amount + queue.value() - 1);
}
std::optional<StatValue> MissingVital(int hit, StatFactorResource resource,
                                      StatFactorWorld& world) {
  const auto vital = world.SourceVital(resource);
  if (!vital) return std::nullopt;
  const auto factor = world.Factor(hit);
  if (!factor) return std::nullopt;
  const auto missing =
      std::int64_t{vital.value().maximum} - vital.value().current;
  return WithQueueOffset((missing * factor.value()) / kTenths, world);
}
std::optional<StatValue> TargetMissingVital(StatFactorResource resource,
                                            StatFactorWorld& world) {
  const auto vital = world.TargetVital(resource);
  if (!vital) return std::nullopt;
  return SaturateStat(std::int64_t{vital.value().maximum} -
                      vital.value().current);
}
}  // namespace

// decomp: previousHitFactor0 (src/BATTLE/BATTLE.PRG/146C.c:11571; was
// _previousHitFactor0), _previousHitFactor1 (:11659), _previousHitFactor2
// (:12146). Original entries 0x80082144, 0x80082234, 0x80083524 share all 27
// instructions.
std::optional<StatValue> ScalePreviousTargetHit(int hit,
                                                StatFactorWorld& world) {
  const auto factor = world.Factor(hit);
  if (!factor) return std::nullopt;
  const auto amount = world.PreviousTarget();
  if (!amount) return std::nullopt;
  return WithQueueOffset(ScaleHit(amount.value(), factor.value()), world);
}
// decomp: hpLostFactor (src/BATTLE/BATTLE.PRG/146C.c:11581; was _hpLostFactor).
std::optional<StatValue> ScaleSourceMissingHp(int hit, StatFactorWorld& world) {
  return MissingVital(hit, StatFactorResource::kHp, world);
}
// decomp: factorCurrentHp (src/BATTLE/BATTLE.PRG/146C.c:11599; was
// _factorCurrentHp).
std::optional<StatValue> ScaleTargetCurrentHp(int hit, StatFactorWorld& world) {
  const auto hp = world.TargetHp();
  if (!hp) return std::nullopt;
  const auto factor = world.Factor(hit);
  if (!factor) return std::nullopt;
  return WithQueueOffset((std::int64_t{hp.value()} * factor.value()) / kPercent,
                         world);
}
// decomp: getWeaponPp (src/BATTLE/BATTLE.PRG/146C.c:11607; was _getWeaponPp).
std::optional<StatValue> WeaponPpWithChainOffset(StatFactorWorld& world) {
  const auto pp = world.WeaponPp();
  if (!pp) return std::nullopt;
  return WithQueueOffset(pp.value(), world);
}
// decomp: factorMagicDamageReceived (src/BATTLE/BATTLE.PRG/146C.c:11614; was
// _factorMagicDamageReceived), _factorMagicDamageReceivedOfType (:12156);
// byte-identical F00417/F00427.
std::optional<StatValue> ScaleIncomingSpellDamage(int hit,
                                                  StatFactorWorld& world) {
  const auto type = world.SelectedActionType();
  if (!type) return std::nullopt;
  if (type.value() != 1) return 0;
  return ScaleIncomingDamage(hit, world);
}
// decomp: factorDamageReceived (src/BATTLE/BATTLE.PRG/146C.c:12126; was
// _factorDamageReceived).
std::optional<StatValue> ScaleIncomingDamage(int hit, StatFactorWorld& world) {
  const auto effect = world.PrimaryHpEffect();
  if (!effect) return std::nullopt;
  if (effect.value() != 1 && effect.value() != kDrainEffect) return 0;
  const auto amount = world.PrimaryHit();
  if (!amount) return std::nullopt;
  const auto factor = world.Factor(hit);
  if (!factor) return std::nullopt;
  return SaturateStat(ScaleHit(amount.value(), factor.value()));
}
// decomp: mpLostFactor (src/BATTLE/BATTLE.PRG/146C.c:11646; was _mpLostFactor).
std::optional<StatValue> ScaleSourceMissingMp(int hit, StatFactorWorld& world) {
  return MissingVital(hit, StatFactorResource::kMp, world);
}
// decomp: factorPhysicalDamageReceived0 (src/BATTLE/BATTLE.PRG/146C.c:11630;
// was _factorPhysicalDamageReceived0), _factorPhysicalDamageReceived1 (:12174);
// byte-identical F00418/F00428.
std::optional<StatValue> ScaleIncomingPhysicalDamage(int hit,
                                                     StatFactorWorld& world) {
  const auto type = world.SelectedActionType();
  if (!type) return std::nullopt;
  if (type.value() == 1) return 0;
  return ScaleIncomingDamage(hit, world);
}
// decomp: getRecoverableHp (src/BATTLE/BATTLE.PRG/146C.c:12053; was
// _getRecoverableHp).
std::optional<StatValue> TargetMissingHp(StatFactorWorld& world) {
  return TargetMissingVital(StatFactorResource::kHp, world);
}
// decomp: getRecoverableMp (src/BATTLE/BATTLE.PRG/146C.c:12060; was
// _getRecoverableMp).
std::optional<StatValue> TargetMissingMp(StatFactorWorld& world) {
  return TargetMissingVital(StatFactorResource::kMp, world);
}
// decomp: factorSpellCost (src/BATTLE/BATTLE.PRG/146C.c:12110; was
// _factorSpellCost).
std::optional<StatValue> ScaleIncomingSpellCost(int hit,
                                                StatFactorWorld& world) {
  const auto type = world.SelectedActionType();
  if (!type) return std::nullopt;
  if (type.value() != 1) return 0;
  const auto cost = world.SelectedActionCost();
  if (!cost) return std::nullopt;
  const auto factor = world.Factor(hit);
  if (!factor) return std::nullopt;
  return (cost.value() * factor.value()) / kTenths;
}
// decomp: getEquippedShieldDp (src/BATTLE/BATTLE.PRG/146C.c:12138; was
// _getEquippedShieldDp).
std::optional<StatValue> SourceShieldPp(StatFactorWorld& world) {
  const auto pp = world.ShieldPp();
  if (!pp) return std::nullopt;
  return Core::Math::WrapSigned16(pp.value());
}
}  // namespace VS::Battle
