// Hand-maintained (tools/port/owned.csv).
#include "Effects/Curves.hpp"  // NOLINT(build/include): typed API

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "Content/EffectPackage.hpp"
#include "Core/Math/ScalarMath.hpp"

namespace VS::Effects {
namespace {
namespace Math = VS::Core::Math;

[[nodiscard]] constexpr CurveSample Refused(CurveSampleStatus status) noexcept {
  return {.value = 0, .status = status};
}

[[nodiscard]] constexpr CurveSample Sampled(std::int32_t value) noexcept {
  return {.value = value, .status = CurveSampleStatus::kSampled};
}

// The checks both segmented queries share before walking a curve. An empty
// table cannot be told from no block.
[[nodiscard]] std::optional<CurveSample> SegmentedPrologue(
    std::span<const Content::EffectVibrationPattern> patterns,
    std::int32_t curve_index) noexcept {
  if (patterns.empty()) {
    return Refused(CurveSampleStatus::kNoBlock);
  }
  if (curve_index >= 0 &&
      static_cast<std::size_t>(curve_index) >= patterns.size()) {
    return Refused(CurveSampleStatus::kNoCurve);
  }
  if (curve_index < 0) {
    return Refused(CurveSampleStatus::kNegativeCurve);
  }
  return std::nullopt;
}

// A segmented curve's steps as the original walked them: those before the
// first of 0 frames, which ends the curve at its level as the end marker
// does.
struct SegmentedSteps {
  std::span<const Content::EffectVibrationStep> steps;
  std::int32_t end_level{};
};

[[nodiscard]] SegmentedSteps WalkedSteps(
    std::span<const Content::EffectVibrationPattern> patterns,
    std::int32_t curve_index) noexcept {
  const Content::EffectVibrationEnvelope& curve =
      patterns[static_cast<std::size_t>(curve_index)].large_motor;
  const std::span<const Content::EffectVibrationStep> steps = curve.steps;
  for (std::size_t i = 0; i < steps.size(); ++i) {
    if (steps[i].frames == 0) {
      return {.steps = steps.first(i), .end_level = steps[i].level};
    }
  }
  return {.steps = steps, .end_level = curve.end_level};
}
}  // namespace

// decomp: BATTLE.PRG vs_battle_sampleCurve (src/BATTLE/BATTLE.PRG/5BF94.c:5894)
CurveSample SampleEffectCurve(const EffectCurveBlock& block,
                              std::int32_t curve_id,
                              std::int32_t distance) noexcept {
  if (curve_id == 0) {
    return Refused(CurveSampleStatus::kNoCurve);
  }
  if (curve_id < 0) {
    return Refused(CurveSampleStatus::kNegativeCurve);
  }
  if (static_cast<std::uint32_t>(curve_id) > block.header_count) {
    return Refused(CurveSampleStatus::kNoCurve);
  }
  const auto index = static_cast<std::size_t>(curve_id) - 1;
  if (index >= block.curves.size()) {
    return Refused(CurveSampleStatus::kUnboundCurve);
  }
  const std::vector<std::uint8_t>& curve = block.curves[index];
  if (curve.empty()) {
    return Refused(CurveSampleStatus::kEmptyCurve);
  }
  const std::int32_t sample =
      distance % static_cast<std::int32_t>(curve.size());
  if (sample < 0) {
    return Refused(CurveSampleStatus::kNegativeDistance);
  }
  return Sampled(curve[static_cast<std::size_t>(sample)]);
}

// decomp: BATTLE.PRG func_800D1104 (src/BATTLE/BATTLE.PRG/5BF94.c:5884)
CurveSweep SampleAllEffectCurves(const EffectCurveBlock& block,
                                 std::int32_t distance,
                                 std::span<std::int32_t> samples) noexcept {
  CurveSweep sweep;
  for (std::uint32_t i = 0; i < block.header_count; ++i) {
    const std::size_t slot = static_cast<std::size_t>(i) + 1;
    if (slot >= samples.size()) {
      sweep.refused += static_cast<std::int32_t>(block.header_count - i);
      break;
    }
    const CurveSample sample =
        SampleEffectCurve(block, static_cast<std::int32_t>(slot), distance);
    if (sample.status != CurveSampleStatus::kSampled) {
      ++sweep.refused;
      continue;
    }
    samples[slot] = sample.value;
    ++sweep.written;
  }
  return sweep;
}

// decomp: BATTLE.PRG func_800D11F4 (src/BATTLE/BATTLE.PRG/5BF94.c:5905)
CurveSample SampleSegmentedEffectCurve(
    std::span<const Content::EffectVibrationPattern> patterns,
    std::int32_t curve_index, std::int32_t distance) noexcept {
  if (const auto refused = SegmentedPrologue(patterns, curve_index)) {
    return *refused;
  }
  const SegmentedSteps curve = WalkedSteps(patterns, curve_index);
  std::size_t step = 0;
  while (step < curve.steps.size()) {
    const std::int32_t remaining =
        Math::WrappingSubtract(distance, curve.steps[step].frames);
    if (remaining < 0) {
      break;
    }
    distance = remaining;
    ++step;
  }
  if (step == curve.steps.size()) {
    return Sampled(distance == 0 ? curve.end_level : -1);
  }
  const std::int32_t value = curve.steps[step].level;
  const std::int32_t next = step + 1 < curve.steps.size()
                                ? curve.steps[step + 1].level
                                : curve.end_level;
  // The R3000 MULT keeps the low word of the product (5BF94.c:6352).
  const auto span = static_cast<std::int64_t>(next) - value;
  const auto product =
      static_cast<std::int32_t>(static_cast<std::uint32_t>(span * distance));
  return Sampled((product / curve.steps[step].frames) + value);
}

// decomp: BATTLE.PRG func_800D12D8 (src/BATTLE/BATTLE.PRG/5BF94.c:5935)
CurveSample SegmentedEffectCurveDuration(
    std::span<const Content::EffectVibrationPattern> patterns,
    std::int32_t curve_index) noexcept {
  if (const auto refused = SegmentedPrologue(patterns, curve_index)) {
    return *refused;
  }
  std::int32_t frames = 0;
  for (const Content::EffectVibrationStep& step :
       WalkedSteps(patterns, curve_index).steps) {
    frames += step.frames;
  }
  return Sampled(frames + 1);
}
}  // namespace VS::Effects
