#pragma once
// Native player settings and save identity. This value has no wire layout;
// Save/MemoryCard/GameFiles.hpp owns the packed memory-card representation.
#include <array>
#include <cstddef>
#include <cstdint>

namespace VS::Input {
inline constexpr std::size_t kMappedAbilitySlots = 4;

// decomp: vs_main_settings_t (src/SLUS_010.40/main.h:132)
struct Settings {
  // Bit 3 set turns puzzle mode off in the cleared-game save
  // (TITLE _packageGameSaveData).
  std::uint8_t mode_flags = 0;
  bool container_empty = false;
  bool ability_timing_display = false;
  bool weapon_stat_change = false;
  bool armor_stat_change = false;
  std::uint8_t cursor_memory = 0;
  std::uint16_t menu_flags = 0;
  std::uint32_t slot_state = 0;
  std::uint8_t information = 0;
  std::uint8_t simple_map = 0;
  std::uint8_t mono_sound = 0;
  std::uint8_t vibration_on = 0;
  std::array<std::uint8_t, kMappedAbilitySlots> mapped_chain_abilities{};
  std::array<std::uint8_t, kMappedAbilitySlots> mapped_defense_abilities{};
  std::uint32_t key = 0;
  std::uint16_t cumulative_save_count = 0;
  std::uint16_t current_game_save_count = 0;
  std::uint32_t save_file_generation = 0;

  bool operator==(const Settings&) const = default;
};

enum class SoundOutput : std::uint8_t { kStereo, kMono };
enum class Vibration : std::uint8_t { kOff, kOn };

// The defaults are what a soft reset and a first title visit select.
struct DeviceSettings {
  SoundOutput sound_output = SoundOutput::kStereo;
  Vibration vibration = Vibration::kOn;

  friend constexpr bool operator==(const DeviceSettings&,
                                   const DeviceSettings&) noexcept = default;
};

// The saved byte as the audio output applies it: only 1 selects mono.
// decomp: SLUS_010.40 Sound_SetSpeakerMode (src/SLUS_010.40/25AC.c:451)
[[nodiscard]] constexpr SoundOutput DecodeSoundOutput(
    std::uint8_t mono_sound) noexcept {
  return mono_sound == 1 ? SoundOutput::kMono : SoundOutput::kStereo;
}

// The saved byte as the motors apply it: any nonzero value drives them.
// decomp: SLUS_010.40 vs_main_setVibrateParams (src/SLUS_010.40/main.c:1653)
[[nodiscard]] constexpr Vibration DecodeVibration(
    std::uint8_t vibration_on) noexcept {
  return vibration_on != 0 ? Vibration::kOn : Vibration::kOff;
}

struct DecodedDeviceSettings {
  DeviceSettings settings;
  // False when a byte is neither 0 nor 1, which only an altered save or
  // snapshot holds. The title normalized such bytes with `!= 0`
  // (TITLE.PRG initEnvironment, 22C.c:1487); the port keeps the values the
  // devices applied, so a mono byte of 2 stays stereo.
  bool exact = true;
};

[[nodiscard]] constexpr DecodedDeviceSettings DecodeDeviceSettings(
    const Settings& record) noexcept {
  const auto is_flag = [](std::uint8_t byte) { return byte <= 1; };
  return {
      .settings = {.sound_output = DecodeSoundOutput(record.mono_sound),
                   .vibration = DecodeVibration(record.vibration_on)},
      .exact = is_flag(record.mono_sound) && is_flag(record.vibration_on),
  };
}

// Writes the two bytes as 0 or 1.
constexpr void EncodeDeviceSettings(DeviceSettings device,
                                    Settings& record) noexcept {
  record.mono_sound = device.sound_output == SoundOutput::kMono ? 1 : 0;
  record.vibration_on = device.vibration == Vibration::kOn ? 1 : 0;
}
}  // namespace VS::Input
