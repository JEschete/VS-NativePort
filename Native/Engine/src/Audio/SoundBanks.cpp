// Copied from the decomp by tools/port/copy_to_native.py; see each item's
// decomp line.
#include "Audio/SoundBanks.hpp"

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>

#include "Audio/SoundState.hpp"
#include "Content/DiscQueue.hpp"
#include "Legacy/Psx.hpp"

// decomp: _sfxData (_sfxData@SLUS_010.40)
std::uint16_t VS::Audio::menuSoundEffects[VS::Audio::kMenuSoundEffectWords];

// decomp: vs_main_soundData (vs_main_soundData@SLUS_010.40)
VS::Audio::SoundState VS::Audio::soundState;

// decomp: _soundFileMap (_soundFileMap@SLUS_010.40)
const std::uint8_t VS::Audio::kWaveBankFileMap[] = {
    0,  65, 66, 66, 68, 69, 67, 85, 68, 93, 69, 68, 0,  69, 69, 0,  69, 69, 69,
    69, 69, 68, 62, 61, 68, 68, 68, 68, 68, 57, 56, 72, 74, 77, 76, 86, 87, 80,
    88, 55, 70, 81, 70, 73, 75, 78, 89, 90, 79, 84, 10, 10, 10, 10, 11, 11, 11,
    11, 12, 12, 12, 12, 13, 13, 13, 13, 14, 14, 15, 15, 16, 16, 17, 17, 18, 18,
    18, 18, 19, 19, 19, 19, 20, 20, 21, 21, 21, 21, 22, 22, 22, 22, 23, 23, 23,
    23, 24, 24, 25, 25, 25, 25, 0,  0,  0,  0,  0,  85, 0,  0,  91, 91, 91, 91,
    91, 91, 91, 0,  60, 94, 98, 95, 96, 97, 97, 82, 83, 0,  0,  59, 58, 72, 74,
    77, 76, 86, 87, 80, 88, 0,  0,  0,  0,  0,  0,  78, 89, 90, 79, 84, 0,  99,
    99, 99, 99, 92, 64, 64, 64, 54, 53, 53, 53, 53, 53, 63, 63, 63, 52, 51, 50,
    52, 49, 47, 46, 45, 45, 45, 44, 44, 43, 42, 41, 40, 39, 38, 0,  0,  0,  0,
    0,  0,  0,  0,  0,  0,  0,  0,  0,  0};

std::optional<std::int32_t> VS::Audio::WaveBankFileOfMusic(
    std::int32_t music_id) {
  if (music_id < 0 ||
      static_cast<std::size_t>(music_id) >= std::size(kWaveBankFileMap)) {
    return std::nullopt;
  }
  return kWaveBankFileMap[static_cast<std::size_t>(music_id)];
}
