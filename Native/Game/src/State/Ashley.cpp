// Copied from the decomp by tools/port/copy_to_native.py; see each item's
// decomp line.
#include "State/Ashley.hpp"

#include <algorithm>
#include <iterator>

// decomp: D_80060068 (D_80060068@SLUS_010.40)
VS::State::AshleySnapshot VS::State::ashleySnapshot;

namespace VS::State {
namespace {
template <typename To, typename From>
To CopyAshley(const From& source) {
  To result{};
  const auto& from = source.stats;
  auto& to = result.stats;
  to.is_pending = from.is_pending;
  to.current_hp = from.current_hp;
  to.max_hp = from.max_hp;
  to.current_mp = from.current_mp;
  to.max_mp = from.max_mp;
  to.strength = from.strength;
  to.total_strength = from.total_strength;
  to.intelligence = from.intelligence;
  to.total_intelligence = from.total_intelligence;
  to.agility = from.agility;
  to.total_agility = from.total_agility;
  to.risk = from.risk;
  to.action_recovery_timer = static_cast<decltype(to.action_recovery_timer)>(
      from.action_recovery_timer);
  to.statuses = from.statuses;
  std::ranges::copy(from.status_timers, std::begin(to.status_timers));
  std::ranges::copy(from.limbs, std::begin(to.limbs));
  to.weapon_drawn = from.weapon_drawn;
  to.camera_pitch = from.camera_pitch;
  to.camera_distance = from.camera_distance;
  std::ranges::copy(source.reserved_dc, std::begin(result.reserved_dc));
  return result;
}
}  // namespace

std::optional<CardAshleySnapshot> EncodeCardAshley(
    const AshleySnapshot& source) {
  if (source.stats.action_recovery_timer > UINT16_MAX) return std::nullopt;
  return CopyAshley<CardAshleySnapshot>(source);
}

AshleySnapshot DecodeCardAshley(const CardAshleySnapshot& source) {
  return CopyAshley<AshleySnapshot>(source);
}
}  // namespace VS::State
