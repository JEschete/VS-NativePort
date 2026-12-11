// Hand-maintained (tools/port/owned.csv).
// Live binding for depth cueing (DepthCue.cpp): the frame projection's cue and
// the frame far colour.
#include "Render/DepthCueLive.hpp"

#include <cstdint>

#include "Core/Math/ScalarMath.hpp"
#include "Render/FrameProjection.hpp"

using VS::Core::Math::CVECTOR;

namespace VS::Render {
namespace {
class LiveDepthCueRegisters final : public DepthCueRegisters {
 public:
  void SetDepthCue(const DepthCue& cue) override {
    LiveFrameProjection().SetDepthCue(cue.coefficient, cue.offset);
  }
};
}  // namespace

FarColor& LiveFarColor() noexcept {
  static FarColor far_color{};
  return far_color;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): SetFarColor's shape.
void SetLiveFarColor(std::int32_t red, std::int32_t green,
                     std::int32_t blue) noexcept {
  constexpr std::int32_t kFarColorScale = 16;
  LiveFarColor() = {Core::Math::WrappingMultiply(red, kFarColorScale),
                    Core::Math::WrappingMultiply(green, kFarColorScale),
                    Core::Math::WrappingMultiply(blue, kFarColorScale)};
}

void ApplyLiveDepthCueColor(const CVECTOR* color, VS::Core::Math::Word cue,
                            CVECTOR* output) {
  if (color == nullptr || output == nullptr) {
    return;
  }
  // Read the whole colour before writing: callers may pass one record.
  const ColorCode blended = ApplyDepthCueColor(
      {.red = color->r, .green = color->g, .blue = color->b, .code = color->cd},
      static_cast<std::int32_t>(cue), LiveFarColor());
  output->r = blended.red;
  output->g = blended.green;
  output->b = blended.blue;
  output->cd = blended.code;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): SetFogNear's shape.
void SetLiveFogNearDistance(VS::Core::Math::Word near_distance,
                            VS::Core::Math::Word projection_distance) {
  LiveDepthCueRegisters registers;
  SetFogNearDistance(registers, static_cast<std::int32_t>(near_distance),
                     static_cast<std::int32_t>(projection_distance));
}
}  // namespace VS::Render
