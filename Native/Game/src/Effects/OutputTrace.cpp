#include "Effects/OutputTrace.hpp"

#include <stdexcept>
#include <string_view>
#include <utility>

namespace VS::Effects {
namespace {
EffectOutputRecord pending;
}  // namespace

std::string_view EffectOutputName(EffectOutputKind kind) {
  switch (kind) {
    case EffectOutputKind::kSound:
      return "sound";
    case EffectOutputKind::kWorldSound:
      return "world_sound";
    case EffectOutputKind::kStream:
      return "stream";
    case EffectOutputKind::kRenderer:
      return "renderer";
    case EffectOutputKind::kParticles:
      return "particles";
    case EffectOutputKind::kVibration:
      return "vibration";
    case EffectOutputKind::kShake:
      return "shake";
  }
  throw std::invalid_argument("invalid effect output kind");
}

void NoteEffectOutput(const EffectOutput& output) {
  if (pending.outputs.size() < kEffectOutputCapacity) {
    pending.outputs.push_back(output);
  } else {
    ++pending.dropped;
  }
}

EffectOutputRecord TakeEffectOutputs() { return std::exchange(pending, {}); }
}  // namespace VS::Effects
