#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <iterator>
#include <span>

#include <catch2/catch_test_macros.hpp>

#include "Core/Gte.hpp"
#include "Core/Math/Distance.hpp"
#include "Core/Math/Matrix.hpp"
#include "Core/Math/Projection.hpp"
#include "Render/FrameProjection.hpp"
#include "Render/Render.hpp"

// GTE state shared by the live draw tests of the register-bridge retirement.
namespace VS::test_support {
// Register contents unrelated to a live draw, which the draw must neither read
// nor overwrite: an identity rotation translated by `translation`, and `point`
// projected through it.
class GteRegisterProbe {
 public:
  GteRegisterProbe(const std::array<Core::Math::Word, 3>& translation,
                   const std::array<std::int16_t, 3>& point)
      : translated_{translation[0] + point[0], translation[1] + point[1],
                    translation[2] + point[2]} {
    Core::Math::MATRIX transform{{{4096, 0, 0}, {0, 4096, 0}, {0, 0, 4096}},
                                 {}};
    std::ranges::copy(translation, std::begin(transform.t));
    const Core::Math::SVECTOR vector{point[0], point[1], point[2], 0};
    Core::Gte::SetRotMatrix(&transform);
    Core::Gte::SetTransMatrix(&transform);
    Core::Gte::LoadV0(&vector);
    Core::Gte::Rtps();
    Core::Gte::StoreSxy2(&screen_);
  }

  // The probe's screen word, the frame projection and the probe point's
  // rotate/translate result are still in place.
  void CheckResults() const {
    Core::Math::Word screen{};
    Core::Gte::StoreSxy2(&screen);
    CHECK(screen == screen_);
    CHECK(Render::LiveFrameProjection() == projection_);
    CheckTranslated();
  }

  // As CheckResults, and the registers still rotate and translate the probe
  // point.
  void Check() const {
    CheckResults();
    Core::Gte::Rtv0Tr();
    CheckTranslated();
  }

 private:
  void CheckTranslated() const {
    Core::Math::VECTOR current{};
    Core::Gte::StoreLvnl(&current);
    CHECK(std::array<Core::Math::Word, 3>{current.vx, current.vy, current.vz} ==
          translated_);
  }

  Core::Math::PerspectiveProjection projection_ = Render::LiveFrameProjection();
  std::array<Core::Math::Word, 3> translated_;
  Core::Math::Word screen_{};
};

// Gives the bridge `projection`, for expected values computed through its
// RotTransPers, RotTransPers4 or Rtps.
inline void LoadProjectionIntoBridge(
    const Core::Math::PerspectiveProjection& projection) {
  Core::Gte::SetGeomOffset(Core::Math::ScreenOffsetPixels(projection.offset_x),
                           Core::Math::ScreenOffsetPixels(projection.offset_y));
  Core::Gte::SetGeomScreen(projection.distance);
  Core::Gte::SetDepthCue(projection.depth_cue_coefficient,
                         projection.depth_cue_offset);
}

// Gives the bridge the frame projection.
inline void LoadFrameProjectionIntoBridge() {
  LoadProjectionIntoBridge(Render::LiveFrameProjection());
}

// The projection a test draws with: the frame projection the live draws read,
// with the bridge given the same values for expected results computed through
// it.
inline void SetProjection(const Core::Math::PerspectiveProjection& projection) {
  Render::LiveFrameProjection() = projection;
  LoadProjectionIntoBridge(projection);
}

inline void SetScreenOffset(std::int32_t x, std::int32_t y) {
  Render::LiveFrameProjection().SetScreenOffset(x, y);
  Core::Gte::SetGeomOffset(x, y);
}

inline void SetProjectionDistance(std::int32_t distance) {
  Render::LiveFrameProjection().SetDistance(distance);
  Core::Gte::SetGeomScreen(distance);
}

inline void SetProjectionDepthCue(std::int32_t coefficient,
                                  std::int32_t offset) {
  Render::LiveFrameProjection().SetDepthCue(coefficient, offset);
  Core::Gte::SetDepthCue(coefficient, offset);
}

// GTE projection registers unrelated to a projection producer, which must
// leave them alone: a screen offset, distance and depth cue, read back through
// GetGeomOffset and the bridge's own projection of a probe point.
class GteProjectionProbe {
 public:
  GteProjectionProbe() {
    Core::Gte::SetGeomOffset(kOffsetX, kOffsetY);
    Core::Gte::SetGeomScreen(kDistance);
    Core::Gte::SetDepthCue(kCueCoefficient, kCueOffset);
  }

  void Check() const {
    Core::Math::Word x{};
    Core::Math::Word y{};
    Core::Gte::GetGeomOffset(&x, &y);
    CHECK(x == kOffsetX);
    CHECK(y == kOffsetY);
    Core::Math::MATRIX identity{{{4096, 0, 0}, {0, 4096, 0}, {0, 0, 4096}}, {}};
    Core::Gte::SetRotMatrix(&identity);
    Core::Gte::SetTransMatrix(&identity);
    Core::Math::SVECTOR point{kPoint.x, kPoint.y, kPoint.z, 0};
    Core::Math::Word screen{};
    Core::Math::Word cue{};
    Core::Math::Word flag{};
    Core::Gte::RotTransPers(&point, &screen, &cue, &flag);
    const Core::Math::PerspectiveVertex expected = Core::Math::ProjectVertex(
        Core::Math::TranslationTransform({}),
        {.offset_x = Core::Math::ScreenOffsetFixed(kOffsetX),
         .offset_y = Core::Math::ScreenOffsetFixed(kOffsetY),
         .distance = kDistance,
         .depth_cue_coefficient = kCueCoefficient,
         .depth_cue_offset = kCueOffset},
        kPoint);
    CHECK(screen == expected.PackedScreen());
    CHECK(cue == expected.ir0);
  }

 private:
  static constexpr std::int32_t kOffsetX = -77;
  static constexpr std::int32_t kOffsetY = 55;
  static constexpr std::uint16_t kDistance = 333;
  static constexpr std::int16_t kCueCoefficient = -300;
  static constexpr std::int32_t kCueOffset = 0xA00000;
  static constexpr Core::Math::Position3 kPoint{600, -450, 3000};
};

// Loads the frame view and projection of draw `draw` (0 or 1) of the
// two-draw live packet tests, with the view translated to `depth`; the
// bridge gets the same projection for expected values computed through it.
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
  Render::FrameScratchpad().primitive_cursor =
      storage.subspan(exhausted ? 0x8001 : 1).data();
  LoadAlternatingDrawView(draw, depth);
}
}  // namespace VS::test_support
