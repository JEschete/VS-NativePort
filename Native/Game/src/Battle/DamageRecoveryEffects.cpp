// Hand-maintained (tools/port/owned.csv).
#include "Battle/DamageRecoveryEffects.hpp"

#include <bit>
#include <cstdint>

namespace VS::Battle {
namespace {
constexpr std::uint8_t kCriticalHpDamage = 3;
// Pending changes saturate in 32 bits (#593) where the original wrapped its
// halfwords; the writers clamp the equipment fields to their halfwords.
ActionResultChange AddedChange(ActionResultChange change, StatValue amount,
                               std::uint8_t mode) {
  change.amount = SaturateStat(std::int64_t{change.amount} + amount);
  change.mode = mode;
  return change;
}
void AddChange(DamageRecoveryQueue& queue, ActionResultField field,
               StatValue amount, std::uint8_t mode) {
  queue.WriteChange(field, AddedChange(queue.ReadChange(field), amount, mode));
}
}  // namespace

// decomp: func_80084B70 (src/BATTLE/BATTLE.PRG/146C.c:12641).
void QueueHitDamageAndEquipmentWear(DamageRecoveryQueue& queue, bool execute) {
  queue.CaptureDamageOwners();
  queue.ClearCriticalHit();
  const auto amount = queue.Calculate();
  const auto pending = queue.ReadChange(ActionResultField::kHp);
  queue.WriteChange(ActionResultField::kHp,
                    AddedChange(pending, amount,
                                queue.CriticalHit() ? kCriticalHpDamage : 1));
  if (queue.TargetsPosition()) return;
  queue.DistributeDamage(amount);
  queue.QueueRemovalStatuses(queue.TargetRemovalStatuses());
  if (execute) {
    queue.ConsumeEquipmentDp(amount);
    queue.AccumulateEquipmentPp(amount);
  }
}

// decomp: func_80084CAC (src/BATTLE/BATTLE.PRG/146C.c:12671).
void QueueMpDrain(DamageRecoveryQueue& queue) {
  queue.CaptureTargetOwner();
  auto amount = queue.Calculate();
  const auto current = queue.TargetMp();
  if (current < amount) {
    amount = current;
    queue.StoreLastValue(current);
  }
  AddChange(queue, ActionResultField::kMp, amount, 1);
}

// decomp: func_80084D44 (src/BATTLE/BATTLE.PRG/146C.c:12685).
void QueueWeaponPpDrain(DamageRecoveryQueue& queue) {
  queue.CaptureTargetOwner();
  if (queue.HasWeapon()) {
    AddChange(queue, ActionResultField::kWeaponPp,
              std::bit_cast<std::int16_t>(queue.WeaponPp()), 1);
  }
}

// decomp: func_80084DA8 (src/BATTLE/BATTLE.PRG/146C.c:12696).
void QueueShieldPpDrain(DamageRecoveryQueue& queue) {
  queue.CaptureTargetOwner();
  const auto mode = queue.SelectedPrimaryHpMode();
  if ((mode == 1 || mode == kCriticalHpDamage) && queue.HasShield()) {
    AddChange(queue, ActionResultField::kShieldPp,
              std::bit_cast<std::int16_t>(queue.ShieldPp()), 1);
  }
}

// decomp: func_80084E28 (src/BATTLE/BATTLE.PRG/146C.c:12710).
void QueueHpRecovery(DamageRecoveryQueue& queue) {
  const auto amount = queue.Calculate();
  AddChange(queue, ActionResultField::kHp, amount, 2);
  if (!queue.TargetsPosition()) queue.RecoverLimbs(amount);
}

// decomp: func_80084EA0 (src/BATTLE/BATTLE.PRG/146C.c:12721).
void QueueMpRecovery(DamageRecoveryQueue& queue) {
  const auto amount = queue.Calculate();
  AddChange(queue, ActionResultField::kMp, amount, 2);
}

// decomp: func_80084EEC (src/BATTLE/BATTLE.PRG/146C.c:12728).
void QueueWeaponPpRecovery(DamageRecoveryQueue& queue) {
  const auto amount = queue.Calculate();
  AddChange(queue, ActionResultField::kWeaponPp, amount, 2);
}

// decomp: func_80084F40 (src/BATTLE/BATTLE.PRG/146C.c:12735).
void QueueWeaponDpRecovery(DamageRecoveryQueue& queue) {
  const auto amount = queue.Calculate();
  AddChange(queue, ActionResultField::kWeaponDp, amount, 2);
}

// decomp: func_80084F94 (src/BATTLE/BATTLE.PRG/146C.c:12742).
void QueueRiskRecovery(DamageRecoveryQueue& queue) {
  const auto amount = queue.Calculate();
  if (amount != 0) AddChange(queue, ActionResultField::kRisk, amount, 2);
}
}  // namespace VS::Battle
