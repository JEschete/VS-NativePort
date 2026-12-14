// Hand-maintained (tools/port/owned.csv).
#include "Effects/ParticleTextureAnimationLive.hpp"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <utility>

#include "Content/EffectPackage.hpp"
#include "Core/Log.hpp"
#include "Effects/Package.hpp"
#include "Effects/ParticleTextureAnimation.hpp"
#include "Effects/Particles.hpp"
#include "Effects/Runtime.hpp"

namespace VS::Effects {
namespace {
using Animation = LiveParticleTextureAnimation;

// The program an animation without one runs: no steps, so it is refused once
// its held frame runs out.
const Content::EffectSpriteProgram kNoProgram{};

std::uint64_t refusedCalls = 0;
std::uint64_t unboundFrames = 0;
std::uint64_t missingFrames = 0;

[[nodiscard]] bool ShouldReport(std::uint64_t& count) {
  return std::has_single_bit(++count);
}

void Refuse(std::string_view call, std::string_view reason) {
  if (ShouldReport(refusedCalls)) {
    VS::Core::LogWarn("effects",
                      "texture animation: {} refused: {} ({} refusals)", call,
                      reason, refusedCalls);
  }
}

// The package whose texture or animation an animation names, for reports.
struct PackageContext {
  std::string_view name;
  unsigned request_effect;
};

[[nodiscard]] PackageContext Context() {
  const bool primary = VS::Effects::package == &actionPackage;
  return {.name = primary ? "primary" : "secondary",
          .request_effect =
              primary ? actionRequest.effect_id : secondaryRequest.effect_id};
}

[[nodiscard]] std::int32_t BoundTableCount() {
  return VS::Effects::package == nullptr
             ? 0
             : VS::Effects::package->texture_table_count;
}

// The current package's frames of texture table `table`; empty when the
// package lacks the table.
[[nodiscard]] std::span<const Content::EffectSpriteFrame> BoundTextureTable(
    int table) {
  if (VS::Effects::package == nullptr || table < 0 ||
      std::cmp_greater_equal(table, kTextureTables) ||
      table >= VS::Effects::package->texture_table_count) {
    return {};
  }
  return VS::Effects::package->texture_tables.at(
      static_cast<std::size_t>(table));
}

// Program `index` of the current package's sprite programs; null when the
// package lacks it.
[[nodiscard]] const Content::EffectSpriteProgram* BoundProgram(int index) {
  if (VS::Effects::package == nullptr || index < 0 ||
      std::cmp_greater_equal(index,
                             VS::Effects::package->sprite_programs.size())) {
    return nullptr;
  }
  return &VS::Effects::package
              ->sprite_programs[static_cast<std::size_t>(index)];
}

[[nodiscard]] TextureAnimationState Load(const Animation& animation) {
  return {.frame_timer = animation.frame_timer,
          .frame_flags = animation.frame_flags,
          .frame_offset_x = animation.frame_offset_x,
          .frame_offset_y = animation.frame_offset_y,
          .cursor = animation.cursor,
          .texture_index = animation.texture_index};
}

void Store(Animation& animation, const TextureAnimationState& state) {
  animation.frame_timer = state.frame_timer;
  animation.frame_flags = state.frame_flags;
  animation.frame_offset_x = state.frame_offset_x;
  animation.frame_offset_y = state.frame_offset_y;
  animation.cursor = state.cursor;
  animation.texture_index = state.texture_index;
}

void SelectFrame(Animation& animation, std::uint16_t frame) {
  const std::span<const Content::EffectSpriteFrame> table =
      BoundTextureTable(animation.texture_index);
  if (table.empty()) {
    if (ShouldReport(unboundFrames)) {
      const PackageContext context = Context();
      VS::Core::LogWarn(
          "effects",
          "texture animation: frame {} of unbound table {} of {} "
          "kept the previous frame (context={} request_effect={}; "
          "{} reports)",
          frame, animation.texture_index, BoundTableCount(), context.name,
          context.request_effect, unboundFrames);
    }
    return;
  }
  if (frame >= table.size()) {
    if (ShouldReport(missingFrames)) {
      const PackageContext context = Context();
      VS::Core::LogWarn(
          "effects",
          "texture animation: frame {} lies past table {}'s {} frames; "
          "kept the previous frame (context={} request_effect={}; {} "
          "reports)",
          frame, animation.texture_index, table.size(), context.name,
          context.request_effect, missingFrames);
    }
    return;
  }
  animation.texture_info = &table[frame];
}
}  // namespace

// decomp: BATTLE.PRG func_800D6CCC (src/BATTLE/BATTLE.PRG/6E4CC.c:17)
void LiveClearParticleTextureState(Animation* animation) {
  if (animation == nullptr) {
    Refuse("clear", "no animation");
    return;
  }
  TextureAnimationState state = Load(*animation);
  ClearTextureAnimation(state);
  // The program and frame pointers, which the state does not carry, too.
  *animation = {};
  Store(*animation, state);
}

// decomp: BATTLE.PRG func_800D6CF0 (src/BATTLE/BATTLE.PRG/6E4CC.c:29)
void LiveInitializeParticleTextureAnimation(Animation* animation,
                                            int texture_index,
                                            int program_index) {
  if (animation == nullptr) {
    Refuse("initialize", "no animation");
    return;
  }
  if (BoundTextureTable(texture_index).empty()) {
    const PackageContext context = Context();
    VS::Core::LogDebug(
        "effects",
        "texture animation: unbound texture={} tables={} program={} "
        "context={} request_effect={}",
        texture_index, BoundTableCount(), program_index, context.name,
        context.request_effect);
  }
  TextureAnimationState state = Load(*animation);
  RestartTextureAnimation(state, static_cast<std::uint8_t>(texture_index));
  Store(*animation, state);
  animation->program = BoundProgram(program_index);
  if (animation->program == nullptr) {
    Refuse("initialize", "program index outside the sprite programs");
  }
}

// decomp: BATTLE.PRG func_800D6D24 (src/BATTLE/BATTLE.PRG/6E4CC.c:37)
void LiveAdvanceParticleTextureAnimation(Animation* animation) {
  if (animation == nullptr) {
    Refuse("advance", "no animation");
    return;
  }
  TextureAnimationState state = Load(*animation);
  const TextureAnimationAdvance advance = AdvanceTextureAnimation(
      state, animation->program != nullptr ? *animation->program : kNoProgram);
  Store(*animation, state);
  if (advance.step == TextureAnimationStep::kRefused) {
    Refuse("advance",
           "no program, or the program ends or repeats without a frame");
  } else if (advance.step == TextureAnimationStep::kFrame) {
    SelectFrame(*animation, advance.frame);
  }
}
}  // namespace VS::Effects
