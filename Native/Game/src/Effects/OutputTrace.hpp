#pragma once
// What the effect timelines asked the renderer, audio and controller for
// (#216): sounds, streams, renderer attachments, particle emissions,
// vibrations and camera shakes, each with its instance's effect and timeline
// frame. Diagnostic only: the gameplay scene inspection takes the record each
// tick (InspectGameplayScene in Boot/Encounter.cpp) and nothing reads it back
// into the game.

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace VS::Effects {
enum class EffectOutputKind : std::uint8_t {
  kSound,
  kWorldSound,
  kStream,
  kRenderer,
  kParticles,
  kVibration,
  kShake,
};

[[nodiscard]] std::string_view EffectOutputName(EffectOutputKind kind);

inline constexpr std::size_t kEffectOutputValues = 5;

struct EffectOutput {
  EffectOutputKind kind{};
  std::int16_t effect_id{};
  std::int16_t frame{};
  // The request's arguments, `count` of them: sound {group, sound}, world
  // sound {group, sound, x, y, z}, stream {handle}, renderer {renderer,
  // parameters}, particles {event, transparency, variant}, vibration
  // {pattern}, shake {mask, shape, amplitude, step, random}.
  std::array<std::int32_t, kEffectOutputValues> values{};
  std::uint8_t count{};
};

// The outputs noted since the last take; past the capacity only counted.
struct EffectOutputRecord {
  std::vector<EffectOutput> outputs;
  std::size_t dropped{};
};
inline constexpr std::size_t kEffectOutputCapacity = 64;

void NoteEffectOutput(const EffectOutput& output);
[[nodiscard]] EffectOutputRecord TakeEffectOutputs();
}  // namespace VS::Effects
