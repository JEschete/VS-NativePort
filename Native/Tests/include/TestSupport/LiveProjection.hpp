#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include <catch2/catch_test_macros.hpp>

#include "Core/Math/Distance.hpp"
#include "Core/Math/Matrix.hpp"
#include "Core/Math/MatrixLive.hpp"
#include "Core/Math/Projection.hpp"
#include "Core/Math/Records.hpp"
#include "Render/Frame.hpp"
#include "Render/FrameProjection.hpp"
#include "Render/Render.hpp"

// The frame projection the live draw tests set, and reference projections
// through explicit transforms for their expected values.
namespace VS::test_support {
// The frame projection a draw reads, which the draw must leave alone.
class FrameProjectionProbe {
 public:
  void Check() const { CHECK(Render::LiveFrameProjection() == projection_); }

 private:
  Core::Math::PerspectiveProjection projection_ = Render::LiveFrameProjection();
};

// The frame view and projection a draw reads, which the draw must leave alone.
class FrameViewProbe {
 public:
  void Check() const {
    projection_.Check();
    CHECK(Core::Math::TransformOf(Render::FrameScratchpad().view_matrix) ==
          view_);
  }

 private:
  FrameProjectionProbe projection_;
  Core::Math::Transform3 view_ =
      Core::Math::TransformOf(Render::FrameScratchpad().view_matrix);
};

// RTPS of `point` through `view` and `projection`: RotTransPers's screen,
// quarter depth, depth cue and flags.
[[nodiscard]] inline Core::Math::PerspectiveVertex ProjectThrough(
    const Core::Math::MATRIX& view,
    const Core::Math::PerspectiveProjection& projection,
    Core::Math::Position3 point) {
  return Core::Math::ProjectVertex(Core::Math::TransformOf(view), projection,
                                   point);
}

// As above, through the frame projection.
[[nodiscard]] inline Core::Math::PerspectiveVertex ProjectThrough(
    const Core::Math::MATRIX& view, Core::Math::Position3 point) {
  return ProjectThrough(view, Render::LiveFrameProjection(), point);
}

// RTV0TR of `point` through `transform`: RotTrans's MAC.
[[nodiscard]] inline Core::Math::Vec3 RotateTranslateThrough(
    const Core::Math::MATRIX& transform, Core::Math::Position3 point) {
  return Core::Math::RotateTranslateVertex(Core::Math::TransformOf(transform),
                                           point)
      .mac;
}

inline constexpr std::size_t kQuadCorners = 4;
// RotAverage4's ZSF4: the four depths' sum scaled to their average.
inline constexpr std::int64_t kQuadAverageScale = 0x400;
inline constexpr unsigned kQuadAverageShift = 12;

// A quad projected corner by corner through the frame projection: each
// corner's packed screen point, the last corner's quarter depth (which
// RotTransPers4 returned) and the average of the full depths (RotAverage4's).
struct QuadProjection {
  std::array<std::int32_t, kQuadCorners> screens{};
  std::int32_t last_quarter_depth = 0;
  std::int32_t average_depth = 0;
};

[[nodiscard]] inline QuadProjection ProjectQuadThrough(
    const Core::Math::MATRIX& view,
    const std::array<Core::Math::Position3, kQuadCorners>& corners) {
  QuadProjection result;
  std::int64_t depths = 0;
  for (std::size_t corner = 0; corner < corners.size(); ++corner) {
    const Core::Math::PerspectiveVertex vertex =
        ProjectThrough(view, corners[corner]);
    result.screens[corner] = vertex.PackedScreen();
    result.last_quarter_depth = vertex.QuarterDepth();
    depths += vertex.depth;
  }
  result.average_depth = static_cast<std::int32_t>(std::clamp<std::int64_t>(
      (kQuadAverageScale * depths) >> kQuadAverageShift, 0, UINT16_MAX));
  return result;
}

// The projection a test draws with: the frame projection the live draws read.
inline void SetProjection(const Core::Math::PerspectiveProjection& projection) {
  Render::LiveFrameProjection() = projection;
}

inline void SetScreenOffset(std::int32_t x, std::int32_t y) {
  Render::LiveFrameProjection().SetScreenOffset(x, y);
}

inline void SetProjectionDistance(std::int32_t distance) {
  Render::LiveFrameProjection().SetDistance(distance);
}

inline void SetProjectionDepthCue(std::int32_t coefficient,
                                  std::int32_t offset) {
  Render::LiveFrameProjection().SetDepthCue(coefficient, offset);
}

// Loads the frame view and projection of draw `draw` (0 or 1) of the
// two-draw live packet tests, with the view translated to `depth`.
inline void LoadAlternatingDrawView(int draw, int depth) {
  Render::FrameScratchpad().view_matrix = {
      {{4096, 1024, 0}, {0, 4096, 0}, {0, 0, 4096}},
      {draw == 0 ? 32 : -128, -16, depth}};
  SetScreenOffset(draw == 0 ? 160 : -90, 120);
  SetProjectionDistance(draw == 0 ? 256 : 65535);
}

// Poisons the packet `storage`, clears `ordering`, and starts the primitive
// cursor one word in, or at the buffer limit 0x8000 words later when
// `exhausted`; then loads draw `draw`'s view.
inline void BeginPacketDraw(std::span<std::uint32_t> storage,
                            std::span<std::uint32_t> ordering, int draw,
                            int depth, bool exhausted) {
  std::ranges::fill(storage, 0xDEADBEEF);
  std::ranges::fill(ordering, 0xFFFFFF);
  Render::packetScratch.primitive_cursor =
      storage.subspan(exhausted ? 0x8001 : 1).data();
  LoadAlternatingDrawView(draw, depth);
}
}  // namespace VS::test_support
