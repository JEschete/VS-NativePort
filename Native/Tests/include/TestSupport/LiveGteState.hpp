#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <iterator>
#include <span>

#include <catch2/catch_test_macros.hpp>

#include "Core/Gte.hpp"
#include "Core/Math/Projection.hpp"
#include "Render/Render.hpp"

// GTE state shared by the live draw tests of the register-bridge retirement.
namespace VS::test_support {
// Register contents unrelated to a live draw, which the draw must neither read
// nor overwrite: an identity rotation translated by `translation`, and `point`
// projected through it.
class GteRegisterProbe {
 public:
  GteRegisterProbe(const std::array<Core::Gte::Word, 3>& translation,
                   const std::array<std::int16_t, 3>& point)
      : translated_{translation[0] + point[0], translation[1] + point[1],
                    translation[2] + point[2]} {
    Core::Gte::MATRIX transform{{{4096, 0, 0}, {0, 4096, 0}, {0, 0, 4096}}, {}};
    std::ranges::copy(translation, std::begin(transform.t));
    const Core::Gte::SVECTOR vector{point[0], point[1], point[2], 0};
    Core::Gte::SetRotMatrix(&transform);
    Core::Gte::SetTransMatrix(&transform);
    Core::Gte::LoadV0(&vector);
    Core::Gte::Rtps();
    Core::Gte::StoreSxy2(&screen_);
  }

  // The probe's screen word, the shared projection and the probe point's
  // rotate/translate result are still in place.
  void CheckResults() const {
    Core::Gte::Word screen{};
    Core::Gte::StoreSxy2(&screen);
    CHECK(screen == screen_);
    CHECK(Core::Gte::SharedProjection() == projection_);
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
    Core::Gte::VECTOR current{};
    Core::Gte::StoreLvnl(&current);
    CHECK(std::array<Core::Gte::Word, 3>{current.vx, current.vy, current.vz} ==
          translated_);
  }

  Core::Math::PerspectiveProjection projection_ = Core::Gte::SharedProjection();
  std::array<Core::Gte::Word, 3> translated_;
  Core::Gte::Word screen_{};
};

// Loads the frame view and projection of draw `draw` (0 or 1) of the
// two-draw live packet tests, with the view translated to `depth`.
inline void LoadAlternatingDrawView(int draw, int depth) {
  Render::FrameScratchpad().view_matrix = {
      {{4096, 1024, 0}, {0, 4096, 0}, {0, 0, 4096}},
      {draw == 0 ? 32 : -128, -16, depth}};
  Core::Gte::SetGeomOffset(draw == 0 ? 160 : -90, 120);
  Core::Gte::SetGeomScreen(draw == 0 ? 256 : 65535);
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
