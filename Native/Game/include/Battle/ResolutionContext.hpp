#pragma once

#include <cstdint>

namespace VS::Battle {
struct ResolutionContext {
  // decomp: D_800F1A00 (D_800F1A00@BATTLE/BATTLE.PRG)
  // decomp: D_800F1A00 (src/BATTLE/BATTLE.PRG/146C.c:338)
  std::uint32_t prerequisite{};
  // decomp: D_800F1A04 (D_800F1A04@BATTLE/BATTLE.PRG)
  // decomp: D_800F1A04 (src/BATTLE/BATTLE.PRG/146C.c:339)
  std::uint32_t previous{};
  // decomp: _lastValue (_lastValue@BATTLE/BATTLE.PRG)
  // decomp: _lastValue, upstream lastValue (src/BATTLE/BATTLE.PRG/146C.c:340)
  std::uint32_t last_value{};
};
}  // namespace VS::Battle
