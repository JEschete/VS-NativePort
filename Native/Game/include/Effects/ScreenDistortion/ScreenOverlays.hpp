#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "Effects/ScreenDistortion/RadialWarp.hpp"
#include "Render/DrawPolygon.hpp"
#include "Render/FrameCapture.hpp"

// The SCREFF2 controls that select the screen overlays, and the two 2D
// overlays drawn from them: the framebuffer feedback tiles and the elliptical
// vignette. The cores read and write a typed copy of the controller words,
// plan feedback composites and build the vignette as shaded field polygons.
namespace VS::Effects::ScreenDistortion {
// The controller words SCREFF2 owns (D_800EB9B4_t +1 to +0xB).
struct ScreenOverlayControls {
  // +2: the feedback layer; 0 disables the feedback tiles.
  std::uint16_t feedback_layer{};
  // +4 and +6: the radial warp words func_800F9BD8 reads.
  RadialWarpSettings radial_warp{};
  // +8: nonzero draws the vignette.
  std::int32_t vignette_enabled{};
};

// func_800F9800: stores the layer's low halfword.
void SetFeedbackLayer(ScreenOverlayControls& controls,
                      std::int32_t ordering_layer);

// The settings the original's two halfword stores keep from argument words
// (the event camera passes whole words).
[[nodiscard]] RadialWarpSettings RadialWarpFromWords(
    std::int32_t scale_word, std::int32_t growth_word) noexcept;
// func_800F9BC0.
void SetRadialWarp(ScreenOverlayControls& controls,
                   RadialWarpSettings settings) noexcept;
// func_800F9DE8.
void SetVignetteEnabled(ScreenOverlayControls& controls,
                        std::int32_t enabled) noexcept;

// Scene depth of the feedback capture: the layer less 3.
[[nodiscard]] std::int32_t FeedbackOrderingSlot(
    std::uint16_t feedback_layer) noexcept;

inline constexpr std::size_t kTilePasses = 315;
using FeedbackComposites = std::array<Render::CaptureComposite, kTilePasses>;

// func_800F986C: blend the isolated scene back over the display at
// brightness 0x60. In drawing order, each 32x32 tile (bottom
// row first, left column first) is copied opaque, then averaged outset by 2
// and quarter-added inset by 2; then quarter-added strips cover the right and
// bottom edges of each 64-pixel column.
[[nodiscard]] FeedbackComposites DrawFeedbackTiles();

// func_800F9DF8: the packed screen point (x in the low halfword, y in the
// high) at `angular_step` (64 per turn) on an ellipse of `radius` around
// (160, 112), widened 11/8 horizontally and scalloped every 16 steps.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
[[nodiscard]] std::uint32_t EllipsePoint(std::int32_t angular_step,
                                         std::int32_t radius) noexcept;

// func_800F9EBC: four shaded triangles fanning from the screen corner
// `packed_corner_xy` to the outer ellipse, starting at `first_angular_step`.
void AppendVignetteCorner(std::uint32_t packed_corner_xy,
                          std::int32_t first_angular_step,
                          std::vector<Render::DrawPolygon>& overlay);

// func_800F9FB8: the four corner fans, then 64 shaded quads between the outer
// and inner ellipses, in submission order.
[[nodiscard]] std::vector<Render::DrawPolygon> DrawVignette();
}  // namespace VS::Effects::ScreenDistortion
