#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstddef>
#include <cstdint>

#include "Content/EffectPackage.hpp"

// A particle's texture animation (BATTLE.PRG 5BF94.c:8501-8521): one of the
// effect package's sprite programs (Content::EffectSpriteProgram), whose
// steps select frames of one sprite channel (texture table), hold each for a
// number of ticks and move the frame offset. The functions work on the
// animation's value fields; ParticleTextureAnimationLive.hpp binds the
// LiveParticleTextureAnimation records and their program and frame pointers.
namespace VS::Effects {
// The steps the cursor addresses before it wraps to the first: the original's
// halfword byte cursor over four-byte words.
inline constexpr std::size_t kTextureAnimationCursorSteps = 0x4000;

struct TextureAnimationState {
  // Ticks the frame is held, counted down by two.
  std::uint8_t frame_timer{};
  // The last shown frame's depth (bits 24-29 of its word), which the
  // original stored with the timer.
  std::uint8_t frame_flags{};
  std::int16_t frame_offset_x{};
  std::int16_t frame_offset_y{};
  // The program's next step.
  std::uint16_t cursor{};
  std::uint8_t texture_index{};

  friend bool operator==(const TextureAnimationState&,
                         const TextureAnimationState&) = default;
};

// func_800D6CCC (5BF94.c:8501): the cleared animation.
void ClearTextureAnimation(TextureAnimationState& state) noexcept;

// func_800D6CF0 (5BF94.c:8513): restarts the animation on texture table
// `texture_index` at its program's first step with no frame held.
void RestartTextureAnimation(TextureAnimationState& state,
                             std::uint8_t texture_index) noexcept;

enum class TextureAnimationStep : std::uint8_t {
  // The timer still holds the frame.
  kHolding,
  // The program selected a new frame.
  kFrame,
  // The program stopped; the frame stays.
  kStopped,
  // A second restart in one step (which looped forever in the original) or a
  // step past the program; the state is as before the program was read.
  kRefused,
};

struct TextureAnimationAdvance {
  TextureAnimationStep step{};
  // The frame's index in the texture table, for kFrame.
  std::uint16_t frame{};

  friend bool operator==(const TextureAnimationAdvance&,
                         const TextureAnimationAdvance&) = default;
};

// func_800D6D24 (5BF94.c:8521): counts the held frame down by two ticks
// (an odd count never ends, as in the original), then runs `program` from the
// cursor: a shown frame selects the frame, its hold and its depth, a move sets
// the frame offset, a restart returns to the first step and a stop ends the
// program on itself.
[[nodiscard]] TextureAnimationAdvance AdvanceTextureAnimation(
    TextureAnimationState& state,
    const Content::EffectSpriteProgram& program) noexcept;
}  // namespace VS::Effects
