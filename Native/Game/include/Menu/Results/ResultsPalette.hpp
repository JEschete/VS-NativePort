#pragma once
// Hand-maintained (tools/port/owned.csv).
// MENUF.PRG results palette (clutBuf) and the palette pulse of the time-attack
// and cube-puzzle end screens (F03023, F03024). Both pulses blend two of the
// palette's rows into a third. The presentation owns the resulting colors.

#include <cstddef>
#include <cstdint>
#include <span>

namespace VS::Menu::Results {
// Each 32-color group contains a normal and fading 16-color palette.
inline constexpr std::size_t kResultsClutRowColors = 32;
inline constexpr std::size_t kResultsClutWords = 160;
// A pulse's blend weight is in sixteenths.
inline constexpr std::int32_t kResultsPulseWeights = 16;

// The time-attack pulse mixes the second row (weighted by the blend weight)
// with the fourth (weighted by 16 minus it) into the fifth.
inline constexpr std::size_t kTimeAttackPulseFirstRow = 32;
inline constexpr std::size_t kTimeAttackPulseSecondRow = 96;
inline constexpr std::size_t kTimeAttackPulseTargetRow = 128;

// The first color of each 32-color row a palette pulse reads and writes: the
// row weighted by the blend weight (which also supplies the mask bits), the
// row weighted by 16 minus it, and the row the mix replaces.
struct ResultsClutPulseRows {
  std::size_t weighted = 0;
  std::size_t complement = 0;
  std::size_t target = 0;
};

// The fourth palette row weighted by `blend_weight` sixteenths (its mask bits
// kept) and the third by the rest, into the fifth.
inline constexpr ResultsClutPulseRows kCubePuzzlePulseRows{
    .weighted = 96,
    .complement = 64,
    .target = 128,
};

// Mixes the second and fourth palette rows by `blend_weight` sixteenths into
// the fifth, keeping the second row's mask bits.
// Each component's weighted sum wraps in 32 bits as on the R3000.
void PulseTimeAttackClut(std::span<std::uint16_t, kResultsClutWords> clut,
                         std::int32_t blend_weight);

// The cube-puzzle pulse: kCubePuzzlePulseRows mixed as PulseTimeAttackClut.
void PulseCubePuzzleClut(std::span<std::uint16_t, kResultsClutWords> clut,
                         std::int32_t blend_weight);

// False with the palette untouched if any row lies outside the palette.
bool PulseResultsClut(std::span<std::uint16_t, kResultsClutWords> clut,
                      ResultsClutPulseRows rows, std::int32_t blend_weight);
}  // namespace VS::Menu::Results
