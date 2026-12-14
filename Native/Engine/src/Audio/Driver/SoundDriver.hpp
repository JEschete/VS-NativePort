#pragma once
// The sound driver's command arguments, control latches, tick costs and its
// tick timer event.
#include <bit>
#include <cstddef>
#include <cstdint>
#include <variant>

#include "Audio/SeqSequencer.hpp"
#include "Audio/SoundPlayback.hpp"

namespace VS::Audio {
// The arguments of the last mixer command. A command writes only the
// arguments it passes; the rest keep their earlier values.
// decomp: D_800378C0_t (src/SLUS_010.40/25AC.c:76)
struct DriverArguments {
  // A sequence or effect program, or a number (an id, a music id or an
  // effect selector); kStartMusicPair leaves the first track's music id.
  Playback::FirstArgument first{};
  std::int32_t param2 = 0;
  std::int32_t param3 = 0;
  std::int32_t param4 = 0;
  std::int32_t ext_param1 = 0;
  // Also the music transition timer (the decomp's D_800378D4 view).
  std::int32_t ext_param2 = 0;
};

// The first argument as the parameter word the command handlers read
// (CommandParams::param1): the data's address, the number, or zero.
inline std::uintptr_t ArgumentWord(const Playback::FirstArgument& argument) {
  if (const auto* const data = std::get_if<Playback::DataRef>(&argument)) {
    return static_cast<std::uintptr_t>(*data);
  }
  if (const auto* const number = std::get_if<std::intptr_t>(&argument)) {
    return std::bit_cast<std::uintptr_t>(*number);
  }
  return 0;
}

// decomp: FSoundGlobalFlags (src/include/sound.h:203)
struct DriverFlags {
  std::uint32_t control_latches;  // one-shot / transactional engine state flags
  std::uint32_t mix_behavior;     // global mixing & music-stack behavior flags
  std::uint32_t update_flags;     // deferred voice-mode (noise/reverb) updates
};

namespace layout {
inline constexpr std::size_t kDriverFlagsBytes = 0xC;
static_assert(sizeof(DriverFlags) == kDriverFlagsBytes);
}  // namespace layout
}  // namespace VS::Audio

namespace VS::Audio::Driver {
// The tick timer event the driver opened, which commands disable while they
// run; zero before the driver starts.
// decomp: _soundEvent (_soundEvent@SLUS_010.40)
extern std::int32_t tickEvent;
// decomp: D_8002F548 (D_8002F548@SLUS_010.40)
extern std::int32_t recentTickCostTotal;
// decomp: D_8002F550 (D_8002F550@SLUS_010.40)
extern std::int32_t recentTickCosts[Seq::kRecentTickCostCount];
// decomp: D_800378C0 (D_800378C0@SLUS_010.40)
extern DriverArguments commandArguments;
// The decomp's views into it: D_80039AFC (mix_behavior) and D_80039B00
// (update_flags).
// decomp: g_Sound_GlobalFlags (g_Sound_GlobalFlags@SLUS_010.40)
extern DriverFlags controlLatches;
}  // namespace VS::Audio::Driver
