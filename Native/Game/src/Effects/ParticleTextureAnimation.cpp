// Hand-maintained (tools/port/owned.csv).
#include "Effects/ParticleTextureAnimation.hpp"

#include <cstddef>
#include <cstdint>
#include <utility>
#include <variant>

#include "Content/EffectPackage.hpp"

namespace VS::Effects {
namespace {
constexpr std::uint8_t kTimerStep = 2;

// The program's cursor as one step reads it. Each return to the first step,
// by a restart or by the cursor wrapping, is counted: a second one in a step
// would repeat the same steps forever.
class ProgramCursor {
 public:
  explicit ProgramCursor(std::uint16_t cursor) : cursor_(cursor) {}

  [[nodiscard]] std::uint16_t Value() const noexcept { return cursor_; }
  [[nodiscard]] bool Advance() noexcept {
    const std::size_t next = std::size_t{cursor_} + 1;
    if (next < kTextureAnimationCursorSteps) {
      cursor_ = static_cast<std::uint16_t>(next);
      return true;
    }
    return Restart();
  }
  [[nodiscard]] bool Restart() noexcept {
    cursor_ = 0;
    return !std::exchange(restarted_, true);
  }

 private:
  std::uint16_t cursor_;
  bool restarted_ = false;
};

constexpr auto kRefusedStep = TextureAnimationStep::kRefused;
constexpr TextureAnimationAdvance kRefused{.step = kRefusedStep};
}  // namespace

// decomp: BATTLE.PRG func_800D6CCC (src/BATTLE/BATTLE.PRG/6E4CC.c:17)
void ClearTextureAnimation(TextureAnimationState& state) noexcept {
  state = {};
}

// decomp: BATTLE.PRG func_800D6CF0 (src/BATTLE/BATTLE.PRG/6E4CC.c:29)
void RestartTextureAnimation(TextureAnimationState& state,
                             std::uint8_t texture_index) noexcept {
  state.texture_index = texture_index;
  state.cursor = 0;
  state.frame_timer = 0;
}

// decomp: BATTLE.PRG func_800D6D24 (src/BATTLE/BATTLE.PRG/6E4CC.c:37)
TextureAnimationAdvance AdvanceTextureAnimation(
    TextureAnimationState& state,
    const Content::EffectSpriteProgram& program) noexcept {
  if (state.frame_timer != 0) {
    state.frame_timer =
        static_cast<std::uint8_t>(state.frame_timer - kTimerStep);
    if (state.frame_timer != 0) {
      return {.step = TextureAnimationStep::kHolding};
    }
  }
  TextureAnimationState next = state;
  ProgramCursor cursor(state.cursor);
  while (cursor.Value() < program.steps.size()) {
    const Content::EffectSpriteStep& step = program.steps[cursor.Value()];
    if (const auto* frame = std::get_if<Content::EffectShowFrame>(&step)) {
      if (!cursor.Advance()) {
        return kRefused;
      }
      next.frame_timer = frame->hold;
      next.frame_flags = frame->depth;
      next.cursor = cursor.Value();
      state = next;
      return {.step = TextureAnimationStep::kFrame, .frame = frame->frame};
    }
    if (const auto* move = std::get_if<Content::EffectMoveSprite>(&step)) {
      next.frame_offset_x = move->x;
      next.frame_offset_y = move->y;
      if (!cursor.Advance()) {
        return kRefused;
      }
      continue;
    }
    if (std::holds_alternative<Content::EffectRestartProgram>(step)) {
      if (!cursor.Restart()) {
        return kRefused;
      }
      continue;
    }
    // EffectStopProgram: the cursor stays on the stop.
    next.cursor = cursor.Value();
    state = next;
    return {.step = TextureAnimationStep::kStopped};
  }
  return kRefused;
}
}  // namespace VS::Effects
