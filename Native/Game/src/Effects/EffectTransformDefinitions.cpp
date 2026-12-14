// Hand-maintained (tools/port/owned.csv).
#include "Effects/EffectTransformDefinitions.hpp"  // NOLINT(build/include): typed API

#include <array>
#include <cstdint>
#include <utility>

#include "Content/EffectPackage.hpp"
#include "Core/Math/Interpolation.hpp"
#include "Core/Math/Matrix.hpp"
#include "Effects/Transforms.hpp"

namespace VS::Effects {
namespace {
namespace Math = VS::Core::Math;

// Content rejects packages past the instance's transform slots.
static_assert(kEffectTransformSlots == Content::kEffectTransformBudget);

// A field of a definition halfword: its low bit and its width, as Content's
// block-10 codec places it.
struct Field {
  unsigned bit = 0;
  unsigned width = 0;
};

// The flags halfword.
constexpr Field kAnimated{.bit = 0, .width = 1};
constexpr Field kAttached{.bit = 1, .width = 1};
constexpr Field kKeepEndpointBone{.bit = 2, .width = 1};
constexpr Field kAttachSource{.bit = 3, .width = 2};
constexpr Field kTrackAttachment{.bit = 5, .width = 1};
constexpr Field kAbsolute{.bit = 6, .width = 1};
constexpr Field kTargeted{.bit = 7, .width = 1};
constexpr Field kTrackTarget{.bit = 8, .width = 1};
constexpr Field kKeepTargetBone{.bit = 9, .width = 1};
constexpr Field kTargetSource{.bit = 10, .width = 2};
constexpr Field kMotion{.bit = 12, .width = 2};
constexpr Field kFacing{.bit = 14, .width = 2};
// The mode halfword.
constexpr Field kTargetActor{.bit = 0, .width = 5};
constexpr Field kEasing{.bit = 5, .width = 2};
constexpr Field kFromSavedTarget{.bit = 7, .width = 1};
constexpr Field kTargetBone{.bit = 8, .width = 8};
// The spline shape halfword.
constexpr Field kAngle{.bit = 0, .width = 4};
constexpr Field kAngleJitter{.bit = 4, .width = 4};
constexpr Field kControlDepth1{.bit = 8, .width = 4};
constexpr Field kControlDepth2{.bit = 12, .width = 4};
// The radius and its jitter share a byte, a nibble each.
constexpr std::uint32_t kNibbleMask = 0xF;

[[nodiscard]] constexpr std::uint32_t Packed(std::uint32_t value,
                                             Field field) noexcept {
  const std::uint32_t mask = (std::uint32_t{1} << field.width) - 1;
  return (value & mask) << field.bit;
}

[[nodiscard]] constexpr std::uint32_t Flag(bool value, Field field) noexcept {
  return Packed(value ? 1U : 0U, field);
}

[[nodiscard]] constexpr std::uint8_t Nibble(std::uint8_t value) noexcept {
  return static_cast<std::uint8_t>(value & kNibbleMask);
}

// A curve reference as the definition stores it: the curve plus one, 0 none.
[[nodiscard]] constexpr std::uint8_t StoredCurve(
    const Content::EffectCurveRef& curve) noexcept {
  return curve ? static_cast<std::uint8_t>(*curve + 1) : std::uint8_t{0};
}

[[nodiscard]] constexpr Math::ScalarSpan SpanOf(
    const Content::EffectSpan& span) noexcept {
  return {.start = span[0], .end = span[1]};
}

[[nodiscard]] constexpr std::array<Math::ScalarSpan, Math::kMatrixOrder>
RangesOf(const Content::EffectAxes& axes) noexcept {
  return {SpanOf(axes.x), SpanOf(axes.y), SpanOf(axes.z)};
}

[[nodiscard]] std::uint16_t FlagsOf(
    const Content::EffectTransform& transform) noexcept {
  return static_cast<std::uint16_t>(
      Flag(transform.animated, kAnimated) |
      Flag(transform.attached, kAttached) |
      Flag(transform.keep_endpoint_bone, kKeepEndpointBone) |
      Packed(std::to_underlying(transform.attach_source), kAttachSource) |
      Flag(transform.track_attachment, kTrackAttachment) |
      Flag(transform.absolute, kAbsolute) |
      Flag(transform.targeted, kTargeted) |
      Flag(transform.track_target, kTrackTarget) |
      Flag(transform.keep_target_bone, kKeepTargetBone) |
      Packed(std::to_underlying(transform.target_source), kTargetSource) |
      Packed(std::to_underlying(transform.motion), kMotion) |
      Packed(std::to_underlying(transform.facing), kFacing));
}

[[nodiscard]] std::uint16_t ModeOf(
    const Content::EffectTransform& transform) noexcept {
  return static_cast<std::uint16_t>(
      Packed(transform.target_actor, kTargetActor) |
      Packed(std::to_underlying(transform.easing), kEasing) |
      Flag(transform.from_saved_target, kFromSavedTarget) |
      Packed(transform.target_bone, kTargetBone));
}

[[nodiscard]] std::uint16_t ShapeOf(
    const Content::EffectTransform& transform) noexcept {
  return static_cast<std::uint16_t>(
      Packed(transform.angle, kAngle) |
      Packed(transform.angle_jitter, kAngleJitter) |
      Packed(transform.control_depth1, kControlDepth1) |
      Packed(transform.control_depth2, kControlDepth2));
}
}  // namespace

TransformDefinition TransformDefinitionOf(
    const Content::EffectTransform& transform) noexcept {
  return {.flags = FlagsOf(transform),
          .attach_actor = transform.attach_actor,
          .attach_bone = transform.attach_bone,
          .translation_curve = StoredCurve(transform.translation.curve),
          .curve = transform.motion_curve,
          .rotation_curve = StoredCurve(transform.rotation.curve),
          .scale_curve = StoredCurve(transform.scale.curve),
          .rotation_x = transform.rotation_x,
          .mode = ModeOf(transform),
          .rotation_y = transform.rotation_y,
          .limit = transform.steps,
          .radius = Nibble(transform.radius),
          .radius_jitter = Nibble(transform.radius_jitter),
          .rotation_z = transform.rotation_z,
          .shape = ShapeOf(transform),
          .rotation_range = RangesOf(transform.rotation.axes),
          .translation_range = RangesOf(transform.translation.axes),
          .scale_range = RangesOf(transform.scale.axes)};
}
}  // namespace VS::Effects
