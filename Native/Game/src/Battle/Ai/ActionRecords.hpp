#pragma once
// The action records the AI planner and targeting read: the candidate
// entry, the action timing, the reaction record and the action range.

#include <array>
#include <cstddef>
#include <cstdint>

namespace VS::Battle {
struct ActorStats;
}  // namespace VS::Battle

namespace VS::Battle::Ai {

struct ActionRangeView2;

// decomp: actionCandidateEntry (src/BATTLE/BATTLE.PRG/6FC00.c:500)
struct CandidateEntryView {
  std::int32_t score;
  std::uint32_t row : 3;
  std::uint32_t column : 2;
  std::uint32_t action : 8;
  std::uint32_t threshold : 16;
  std::uint32_t reserved7_bit5 : 3;
  std::uint32_t distance_squared;
  std::uint32_t target_id : 4;
  std::uint32_t reserved_c_bit4 : 3;
  std::uint32_t reserved_c_bit7 : 12;
  std::uint32_t weight : 8;
  std::uint32_t reserved_f_bit3 : 5;
  std::uint32_t reserved10_bit0 : 1;
  std::uint32_t opaque10_bit1 : 1;
  std::uint32_t reserved10_bit2 : 1;
  std::uint32_t reserved10_bit3 : 1;
  std::uint32_t reserved10_bit4 : 1;
  std::uint32_t reserved10_bit5 : 1;
  std::uint32_t range : 16;
  std::uint32_t reserved12_bit6 : 10;
};
inline constexpr std::size_t kCandidateEntryViewBytes = 0x14;
static_assert(sizeof(CandidateEntryView) == kCandidateEntryViewBytes,
              "CandidateEntryView must keep its PS1 layout");

// A native row: HP and MP are 32-bit (#593).
// decomp: func_800DC888_t (src/BATTLE/BATTLE.PRG/6E4CCShared.h:37)
struct ActionTiming {
  std::uint32_t actor_id : 4;
  std::uint32_t reserved0_bit4 : 28;
  std::int32_t hp;
  std::int32_t max_hp;
  std::int32_t mp;
  std::int32_t max_mp;
  std::uint32_t statuses;
  std::uint16_t weapon_dp;
  std::uint16_t weapon_max_dp;
  std::uint16_t shield_dp;
  std::uint16_t shield_max_dp;
};

// decomp: func_800E5568_t (src/BATTLE/BATTLE.PRG/7CD68.c:48)
struct ActionRangeShape {
  std::uint8_t range_x;
  std::uint8_t range_y;
  std::uint8_t range_z;
  std::uint8_t shape : 3;
  std::uint8_t angle : 5;
};
inline constexpr std::size_t kActionRangeShapeBytes = 0x4;
static_assert(sizeof(ActionRangeShape) == kActionRangeShapeBytes,
              "ActionRangeShape must keep its PS1 layout");

inline constexpr std::size_t kActionRangeViewReserved00Bytes = 84;

// decomp: func_800E5698_t (src/BATTLE/BATTLE.PRG/7CD68.c:58)
struct ActionRangeView {
  std::array<std::uint8_t, kActionRangeViewReserved00Bytes> reserved0_0;
  void* native_pointer54;  // PS1 pointer slot 0x54
  void* native_pointer58;  // PS1 pointer slot 0x58
  VS::Battle::ActorStats* stats;
};

inline constexpr std::size_t kActionRangeView2Reserved0Bytes = 0x38;

// decomp: func_800E5698_t2 (src/BATTLE/BATTLE.PRG/7CD68.c:53)
struct ActionRangeView2 {
  std::array<std::uint8_t, kActionRangeView2Reserved0Bytes> reserved0;
  ActionRangeShape weapon_range;
};
inline constexpr std::size_t kActionRangeView2Bytes = 0x3C;
static_assert(sizeof(ActionRangeView2) == kActionRangeView2Bytes,
              "ActionRangeView2 must keep its PS1 layout");

}  // namespace VS::Battle::Ai
