#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Actors/SequencePlayback.hpp"
#include "Content/JsonText.hpp"
#include "Core/Math/Matrix.hpp"

namespace VS::Content {
class DataStore;
struct SeqBank;
struct ShpBone;
struct ShpModelDocument;
}  // namespace VS::Content

// glTF animation previews of a character model's clips (#205, #206): every
// clip of one of the model's own SEQ banks, or of the shared animation set
// entry production binds to the model, sampled once per logical animation
// frame through the production pose tracks and written as a self-contained
// .glb for standard tools. A preview is a derivative for viewing and editor
// round trips, never an authoring or load format: the model's payload stays
// in its .gltf, the motion in its bank or set.
namespace VS::Game {

inline constexpr std::string_view kAnimationPreviewSchema =
    // NOLINTNEXTLINE(whitespace/indent_namespace): wrapped constant.
    "vs.animation-preview";
inline constexpr int kAnimationPreviewSchemaVersion = 1;
// tickSpeed 2: one logical animation frame per 1/30 s game frame.
inline constexpr int kAnimationPreviewFramesPerSecond = 30;
inline constexpr std::size_t kPreviewQuaternionParts = 4;
using PreviewQuaternion = std::array<double, kPreviewQuaternionParts>;  // xyzw
// The largest skinned-vertex or bone-head distance, in model units, at which
// a candidate still plays the reference's motion.
inline constexpr double kAnimationPreviewTolerance = 0.05;

struct AnimationPreviewSource {
  std::string model;  // a character model id, e.g. model.character.sydney
  // One of its SEQ banks, an animation set id, or an archetype whose body it
  // is (its battle bank, or its common bank when it has no battle bank).
  std::string animation;
};

struct AnimationPreviewClip {
  std::size_t clip = 0;
  std::vector<std::size_t> animations;   // the map entries that play it
  std::vector<Actors::PoseKeys> frames;  // the pose after each frame
};

struct AnimationPreviewUnplayable {
  std::size_t clip = 0;
  std::string reason;
};

struct AnimationPreview {
  AnimationPreviewSource source;
  // The set entry production bound; none for an own bank.
  std::optional<std::size_t> entry;
  std::shared_ptr<const Content::ShpModelDocument> model;
  std::shared_ptr<const Content::SeqBank> bank;
  std::vector<AnimationPreviewClip> clips;
  std::vector<AnimationPreviewUnplayable> unplayable;
  // Pose-locked or camera-facing bones: production replaces their keyed
  // rotation while drawing, so the preview shows only the keys.
  std::vector<std::size_t> live_only_bones;
};

[[nodiscard]] std::expected<AnimationPreview, std::string>
SampleAnimationPreview(const Content::DataStore& store,
                       const AnimationPreviewSource& source);

// The drawn bone matrices of one pose as BuildActorModelPose builds them for
// an unattached, unscaled actor at the origin seen by an identity camera,
// with every bone posed by its keys (no pose lock or bone adjustment).
[[nodiscard]] std::vector<Core::Math::Transform3> PreviewProductionPose(
    std::span<const Content::ShpBone> bones, const Actors::PoseKeys& keys);

// The quaternion (x, y, z, w) of the actor-model Euler rotation
// (BuildEulerRotationMatrixQuadrant) of 4096-per-turn angles.
[[nodiscard]] PreviewQuaternion PreviewRotation(
    Core::Math::Angles3 angles) noexcept;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, std::string>
WriteAnimationPreviewGlb(const Content::DataStore& store,
                         const AnimationPreview& preview);

// Joint world matrices (column-major, glTF space) of `glb` at every frame of
// every clip, for tools that evaluate the file themselves.
[[nodiscard]] std::expected<Content::JsonDocument, std::string>
AnimationPreviewJoints(std::span<const std::uint8_t> glb);

// How far the preview `glb` plays from PreviewProductionPose: the largest
// bone translation and matrix element differences over every frame, and the
// frames a non-uniform parent scale puts outside what glTF can hold.
[[nodiscard]] std::expected<Content::JsonDocument, std::string>
AnimationPreviewFidelity(const AnimationPreview& preview,
                         std::span<const std::uint8_t> glb);

struct AnimationPreviewCheck {
  Content::JsonDocument report;
  bool passed = false;
};

// Compares `candidate` (an edited or re-exported preview) with the native
// `reference` preview: the marker and clip metadata (stripped or altered),
// the clips, every bone head and every skinned vertex at every frame.
[[nodiscard]] std::expected<AnimationPreviewCheck, std::string>
CheckAnimationPreview(std::span<const std::uint8_t> reference,
                      std::span<const std::uint8_t> candidate);

}  // namespace VS::Game
