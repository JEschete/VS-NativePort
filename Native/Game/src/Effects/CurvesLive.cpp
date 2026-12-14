// Hand-maintained (tools/port/owned.csv).
#include "Effects/CurvesLive.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <span>
#include <string_view>
#include <vector>

#include "Content/EffectPackage.hpp"
#include "Core/Log.hpp"
#include "Effects/Curves.hpp"
#include "Effects/Package.hpp"
#include "Effects/Runtime.hpp"

namespace VS::Effects {
namespace {
std::uint64_t refusedSamples = 0;
std::uint64_t refusedSegments = 0;
std::uint64_t refusedSweeps = 0;

// True on the 1st, 2nd, 4th, 8th... occurrence, to keep repeated
// diagnostics readable.
[[nodiscard]] bool ShouldReport(std::uint64_t& count) {
  return std::has_single_bit(++count);
}

// The current package's curves, the first kEffectCurveCapacity of them bound;
// null without a package or a curve block.
[[nodiscard]] const LiveEffectCurves* CurrentCurves() {
  return VS::Effects::package == nullptr ? nullptr
                                         : VS::Effects::package->curves;
}

[[nodiscard]] EffectCurveBlock CurveBlockOf(const LiveEffectCurves& curves) {
  const std::span<const std::vector<std::uint8_t>> held = curves;
  return {.header_count = static_cast<std::uint32_t>(held.size()),
          .curves = held.first(std::min(held.size(), kEffectCurveCapacity))};
}

// The current package's vibration patterns, which are also its segmented
// curves; none without a package.
[[nodiscard]] std::span<const Content::EffectVibrationPattern>
SegmentedCurves() {
  return VS::Effects::package == nullptr
             ? std::span<const Content::EffectVibrationPattern>{}
             : VS::Effects::package->vibrations;
}

void ReportRefusal(std::string_view query, std::int32_t curve,
                   std::int32_t distance, CurveSampleStatus status,
                   std::uint64_t& count) {
  if (ShouldReport(count)) {
    VS::Core::LogWarn(
        "effects",
        "{}: curve {} at {} refused (status {}); sampled as 0 ({} "
        "refusals)",
        query, curve, distance, static_cast<int>(status), count);
  }
}
}  // namespace

std::span<std::int32_t> LiveEffectCurveSamples() {
  static_assert(sizeof(curveSamples[0]) == sizeof(std::int32_t));
  return {reinterpret_cast<std::int32_t*>(curveSamples),
          std::size(curveSamples)};
}

CurveSample SampleLiveEffectCurve(std::int32_t curve_id,
                                  std::int32_t distance) {
  const LiveEffectCurves* curves = CurrentCurves();
  if (curves == nullptr) {
    return {.value = 0, .status = CurveSampleStatus::kNoBlock};
  }
  return SampleEffectCurve(CurveBlockOf(*curves), curve_id, distance);
}

CurveSample SampleLiveSegmentedEffectCurve(std::int32_t curve_index,
                                           std::int32_t distance) {
  return SampleSegmentedEffectCurve(SegmentedCurves(), curve_index, distance);
}

int LiveSampleEffectCurve(int curve_id, int distance) {
  const CurveSample sample = SampleLiveEffectCurve(curve_id, distance);
  if (IsCurveRefusal(sample.status)) {
    ReportRefusal("sample curve", curve_id, distance, sample.status,
                  refusedSamples);
  }
  return sample.value;
}

void LiveSampleAllEffectCurves(int distance) {
  const LiveEffectCurves* curves = CurrentCurves();
  if (curves == nullptr) {
    ReportRefusal("sample all curves", 0, distance, CurveSampleStatus::kNoBlock,
                  refusedSweeps);
    return;
  }
  const EffectCurveBlock block = CurveBlockOf(*curves);
  const CurveSweep sweep =
      SampleAllEffectCurves(block, distance, LiveEffectCurveSamples());
  if (sweep.refused != 0 && ShouldReport(refusedSweeps)) {
    VS::Core::LogWarn(
        "effects",
        "sample all curves: {} of {} curves at {} refused and kept "
        "their previous samples ({} sweeps)",
        sweep.refused, block.header_count, distance, refusedSweeps);
  }
}

int LiveSampleSegmentedEffectCurve(int curve_index, int distance) {
  const CurveSample sample =
      SampleLiveSegmentedEffectCurve(curve_index, distance);
  if (IsCurveRefusal(sample.status)) {
    ReportRefusal("sample segmented curve", curve_index, distance,
                  sample.status, refusedSegments);
  }
  return sample.value;
}

int LiveSegmentedEffectCurveDuration(int curve_index) {
  const CurveSample duration =
      SegmentedEffectCurveDuration(SegmentedCurves(), curve_index);
  if (IsCurveRefusal(duration.status)) {
    ReportRefusal("segmented curve duration", curve_index, 0, duration.status,
                  refusedSegments);
  }
  return duration.value;
}
}  // namespace VS::Effects
