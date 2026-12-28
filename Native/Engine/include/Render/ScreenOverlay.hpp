#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <array>
#include <cstddef>
#include <cstdint>

#include "Core/Math/Matrix.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Render/BlendMode.hpp"
#include "Render/DisplayControl.hpp"

// The full-screen overlays drawn over the scene: the framebuffer effect, which
// redraws the current or previous frame in five tinted strips that can be
// rotated, scaled and offset, and the room transition's fades and wipe. The
// policies plan strips and transitions as values. The field compositor owns
// the capture textures; neither producer selects a physical buffer.
namespace VS::Render {
inline constexpr std::size_t kEffectStripCount = 5;
inline constexpr std::int32_t kFramebufferEffectStripWidth = 64;
inline constexpr std::int32_t kFramebufferEffectStripHeight = 223;
// Ordering-table entries; a deeper request is ignored.
inline constexpr std::uint32_t kFramebufferEffectDepthLimit = 0x800;
// Q12 one: the scale that leaves the frame its size.
inline constexpr std::int32_t kFramebufferEffectUnitScale = 4096;
inline constexpr std::uint8_t kFramebufferEffectNeutralTint = 0x80;
inline constexpr std::size_t kQuadCornerCount = 4;

// The original state word. kStarting shows the effect from the next frame;
// kStopping and kReleasing draw nothing, and the frame storage is released as
// kReleasing ends.
enum class FramebufferEffectPhase : std::uint8_t {
  kOff,
  kStarting,
  kDrawing,
  kStopping,
  kReleasing,
};

struct FramebufferEffectTint {
  std::uint8_t red = kFramebufferEffectNeutralTint;
  std::uint8_t green = kFramebufferEffectNeutralTint;
  std::uint8_t blue = kFramebufferEffectNeutralTint;

  friend bool operator==(const FramebufferEffectTint&,
                         const FramebufferEffectTint&) = default;
};

// An offset in pixels or a Q12 scale.
struct FramebufferEffectPair {
  std::int32_t x = 0;
  std::int32_t y = 0;

  friend bool operator==(const FramebufferEffectPair&,
                         const FramebufferEffectPair&) = default;
};

struct FramebufferEffectSettings {
  // 4096 units per turn about the screen centre.
  std::int16_t roll = 0;
  FramebufferEffectPair scale{kFramebufferEffectUnitScale,
                              kFramebufferEffectUnitScale};
  FramebufferEffectPair offset{};
  FramebufferEffectTint tint{};
  // The word the script set; the blend uses its low two bits.
  std::int32_t blend_mode = 0;
  // Kept for the scripts that set it; the effect never reads it.
  std::int32_t parameter = 0;
  std::uint32_t depth = 0;
  // Nonzero draws the frame shown last instead of the one being drawn.
  std::int32_t uses_previous_frame = 0;

  friend bool operator==(const FramebufferEffectSettings&,
                         const FramebufferEffectSettings&) = default;
};

struct FramebufferEffect {
  FramebufferEffectPhase phase = FramebufferEffectPhase::kOff;
  FramebufferEffectSettings settings{};

  friend bool operator==(const FramebufferEffect&,
                         const FramebufferEffect&) = default;
};

// kTransformed when the effect is rolled or scaled: each strip is a textured
// quad through the GTE transform. kFlat draws each strip as a sprite.
enum class FramebufferEffectLayout : std::uint8_t { kFlat, kTransformed };

struct FramebufferEffectStrip {
  std::uint16_t source_x = 0;
  std::uint8_t transformed_width = 0;
  // kTransformed: top-left, top-right, bottom-left, bottom-right.
  std::array<ScreenVertex, kQuadCornerCount> corners{};
  // kFlat: the sprite's top-left corner.
  ScreenVertex origin{};

  friend bool operator==(const FramebufferEffectStrip&,
                         const FramebufferEffectStrip&) = default;
};

using EffectStrips = std::array<FramebufferEffectStrip, kEffectStripCount>;
[[nodiscard]] EffectStrips BuildFramebufferEffectTemplates() noexcept;

struct FramebufferEffectFrame {
  FramebufferEffectLayout layout = FramebufferEffectLayout::kFlat;
  FramebufferEffectTint tint{};
  BlendMode blend = BlendMode::kAverage;
  std::uint32_t depth = 0;
  EffectStrips strips = BuildFramebufferEffectTemplates();
  // The field swaps buffers after planning and before drawing.
  bool samples_drawing_buffer = false;

  friend bool operator==(const FramebufferEffectFrame&,
                         const FramebufferEffectFrame&) = default;
};

// The GTE rotation and translation the strips and the wipe are placed with.
class ScreenTransformer {
 public:
  ScreenTransformer() = default;
  ScreenTransformer(const ScreenTransformer&) = delete;
  ScreenTransformer& operator=(const ScreenTransformer&) = delete;
  ScreenTransformer(ScreenTransformer&&) = delete;
  ScreenTransformer& operator=(ScreenTransformer&&) = delete;
  virtual ~ScreenTransformer() = default;

  virtual void LoadTransform(const Core::Math::Transform3& transform) = 0;
  // (x, y, 0) through the loaded transform.
  [[nodiscard]] virtual Core::Math::Vec3 Transform(std::int16_t x,
                                                   std::int16_t y) = 0;
};

// Two independent plans, one per draw buffer, share the original heap lifetime.
class FramebufferEffectTarget {
 public:
  FramebufferEffectTarget() = default;
  FramebufferEffectTarget(const FramebufferEffectTarget&) = delete;
  FramebufferEffectTarget& operator=(const FramebufferEffectTarget&) = delete;
  FramebufferEffectTarget(FramebufferEffectTarget&&) = delete;
  FramebufferEffectTarget& operator=(FramebufferEffectTarget&&) = delete;
  virtual ~FramebufferEffectTarget() = default;

  [[nodiscard]] virtual bool Ready() const = 0;
  // False when the frame storage cannot be allocated.
  virtual bool Acquire(const FramebufferEffectTint& tint) = 0;
  virtual void Release() = 0;
  // Drops the block without freeing it (start-up, over a fresh heap).
  virtual void Forget() = 0;
  [[nodiscard]] virtual bool Submit(const FramebufferEffectFrame& frame) = 0;
};

enum class FramebufferEffectDraw : std::uint8_t {
  kHidden,
  kDrawn,
  // kDrawing without storage or a valid drawing target.
  kRefused,
};

struct FramebufferEffectAdvance {
  FramebufferEffectPhase phase = FramebufferEffectPhase::kOff;
  bool release_workspace = false;

  friend bool operator==(const FramebufferEffectAdvance&,
                         const FramebufferEffectAdvance&) = default;
};

void ResetFramebufferEffect(FramebufferEffect& effect) noexcept;
void InitializeFramebufferEffect(FramebufferEffect& effect,
                                 FramebufferEffectTarget& target);
[[nodiscard]] bool FramebufferEffectIsTransformed(
    const FramebufferEffectSettings& settings) noexcept;
// Roll about the screen centre, offset and scale (z scale 0).
[[nodiscard]] Core::Math::Transform3 FramebufferEffectTransform(
    const FramebufferEffectSettings& settings) noexcept;
// The transformer must hold FramebufferEffectTransform(settings).
[[nodiscard]] FramebufferEffectFrame PlanFramebufferEffectFrame(
    const FramebufferEffectSettings& settings, ScreenTransformer& transformer);
[[nodiscard]] FramebufferEffectAdvance AdvanceFramebufferEffectPhase(
    FramebufferEffectPhase phase) noexcept;
// In kDrawing loads the transform and submits the frame's strips; then
// advances the phase, releasing the target as kReleasing ends.
FramebufferEffectDraw DrawFramebufferEffect(FramebufferEffect& effect,
                                            FramebufferEffectTarget& target,
                                            ScreenTransformer& transformer);
// Enabling acquires the workspace if needed and starts the effect.
// Allocation failure returns false without changing the phase.
// Disabling starts the release.
bool SetFramebufferEffectEnabled(FramebufferEffect& effect,
                                 FramebufferEffectTarget& target, bool enabled);

// The roll keeps the low 16 bits of `angle`.
void SetFramebufferEffectRoll(FramebufferEffectSettings& settings,
                              std::int32_t angle) noexcept;
void SetFramebufferEffectScale(FramebufferEffectSettings& settings,
                               FramebufferEffectPair scale) noexcept;
void SetFramebufferEffectTint(FramebufferEffectSettings& settings,
                              FramebufferEffectTint tint) noexcept;
void SetFramebufferEffectOffset(FramebufferEffectSettings& settings,
                                FramebufferEffectPair offset) noexcept;
void SetFramebufferEffectBlendMode(FramebufferEffectSettings& settings,
                                   std::int32_t blend_mode) noexcept;
void SetFramebufferEffectParameter(FramebufferEffectSettings& settings,
                                   std::int32_t parameter) noexcept;
// False, leaving the depth unchanged, at kFramebufferEffectDepthLimit and up.
bool SetFramebufferEffectDepth(FramebufferEffectSettings& settings,
                               std::uint32_t depth) noexcept;
void SetFramebufferEffectPreviousFrame(
    FramebufferEffectSettings& settings,
    std::int32_t uses_previous_frame) noexcept;

// The original state word (0 to 4).
[[nodiscard]] std::int32_t FramebufferEffectStateCode(
    const FramebufferEffect& effect) noexcept;
[[nodiscard]] std::int16_t ReadFramebufferEffectRoll(
    const FramebufferEffectSettings& settings) noexcept;
// The original reports the x scale for both axes.
[[nodiscard]] FramebufferEffectPair ReadFramebufferEffectScale(
    const FramebufferEffectSettings& settings) noexcept;
[[nodiscard]] FramebufferEffectTint ReadFramebufferEffectTint(
    const FramebufferEffectSettings& settings) noexcept;
[[nodiscard]] FramebufferEffectPair ReadFramebufferEffectOffset(
    const FramebufferEffectSettings& settings) noexcept;
[[nodiscard]] std::int32_t ReadFramebufferEffectBlendMode(
    const FramebufferEffectSettings& settings) noexcept;
[[nodiscard]] std::int32_t ReadFramebufferEffectParameter(
    const FramebufferEffectSettings& settings) noexcept;
[[nodiscard]] std::uint32_t ReadFramebufferEffectDepth(
    const FramebufferEffectSettings& settings) noexcept;
[[nodiscard]] std::int32_t ReadFramebufferEffectPreviousFrame(
    const FramebufferEffectSettings& settings) noexcept;

// --- Room transition --------------------------------------------------------

inline constexpr std::int32_t kScreenTransitionOpaque = 255;
// Columns of the wipe: the covered edge, the solid front, the edge quad's far
// side and the gradient's far side.
inline constexpr std::size_t kScreenTransitionWipeColumns = 4;

enum class ScreenTransitionStyle : std::uint8_t {
  kNone,
  kFadeToBlack,
  kFadeToWhite,
  kWipe,
};

// The Field transition the draw reads and steps.
struct ScreenTransition {
  // 0 clear to 255 covered.
  std::int32_t alpha = 0;
  // Steps 1, 2 and 5 cover the screen (5 becomes 6 once covered); 4 and 7
  // uncover it and end at step 0.
  std::uint32_t step = 0;
  std::int32_t effect = 0;
  std::int32_t wipe_angle = 0;
  std::int32_t speed = 0;

  friend bool operator==(const ScreenTransition&,
                         const ScreenTransition&) = default;
};

// A full-screen quad of grey `level`: subtractive for black, additive for
// white.
struct ScreenTransitionFade {
  std::uint8_t level = 0;
  bool semi_transparent = true;
  BlendMode blend = BlendMode::kSubtract;

  friend bool operator==(const ScreenTransitionFade&,
                         const ScreenTransitionFade&) = default;
};

// The wipe's columns, each as its top (y -200) and bottom (y 200) points:
// the covered quad spans columns 0 and 1, the edge quad 1 and 2 and the
// gradient 2 and 3.
struct ScreenTransitionWipe {
  struct Column {
    ScreenVertex top{};
    ScreenVertex bottom{};

    friend bool operator==(const Column&, const Column&) = default;
  };
  std::array<Column, kScreenTransitionWipeColumns> columns{};
  BlendMode blend = BlendMode::kSubtract;

  friend bool operator==(const ScreenTransitionWipe&,
                         const ScreenTransitionWipe&) = default;
};

class ScreenTransitionTarget {
 public:
  ScreenTransitionTarget() = default;
  ScreenTransitionTarget(const ScreenTransitionTarget&) = delete;
  ScreenTransitionTarget& operator=(const ScreenTransitionTarget&) = delete;
  ScreenTransitionTarget(ScreenTransitionTarget&&) = delete;
  ScreenTransitionTarget& operator=(ScreenTransitionTarget&&) = delete;
  virtual ~ScreenTransitionTarget() = default;

  virtual void DrawFade(const ScreenTransitionFade& fade) = 0;
  virtual void DrawWipe(const ScreenTransitionWipe& wipe) = 0;
};

[[nodiscard]] ScreenTransitionStyle ScreenTransitionStyleOf(
    std::int32_t effect) noexcept;
[[nodiscard]] ScreenTransitionFade PlanScreenTransitionFade(
    ScreenTransitionStyle style, std::int32_t alpha) noexcept;
// The x of columns 1 to 3 for `alpha`.
[[nodiscard]] std::array<std::int16_t, kScreenTransitionWipeColumns - 1>
ScreenTransitionWipeEdges(std::int32_t alpha) noexcept;
// Rotation by the wipe angle (half a turn more while uncovering) about the
// screen centre.
[[nodiscard]] Core::Math::Transform3 ScreenTransitionWipeTransform(
    const ScreenTransition& transition) noexcept;
// The transformer must hold ScreenTransitionWipeTransform(transition).
[[nodiscard]] ScreenTransitionWipe PlanScreenTransitionWipe(
    const ScreenTransition& transition, ScreenTransformer& transformer);
void AdvanceScreenTransition(ScreenTransition& transition) noexcept;
// Draws the fade or wipe while alpha is nonzero, then steps the alpha.
void DrawScreenTransition(ScreenTransition& transition,
                          ScreenTransitionTarget& target,
                          ScreenTransformer& transformer);
}  // namespace VS::Render
