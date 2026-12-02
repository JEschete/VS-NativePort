// Hand-maintained (tools/port/owned.csv).
#include "Effects/ScreenDistortion/ScreenOverlays.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "Core/Math/ScalarMath.hpp"
#include "Render/PolygonPackets.hpp"

namespace VS::Effects::ScreenDistortion {
namespace {
using Core::Math::WrappingAdd;
using Core::Math::WrappingMultiply;
using Render::CaptureBlend;

constexpr int kHalfwordShift = 16;

// Feedback tiles (0.c:22): every composite blends at brightness 0x60.
constexpr std::uint8_t kFeedbackBrightness = 0x60;
constexpr std::int32_t kTopRow = 192;
constexpr std::int32_t kRowStep = 32;
constexpr std::int32_t kLastStrip = 0x100;
constexpr std::int32_t kStripStep = 64;
constexpr std::int32_t kEdgeColumn = 0x40;
constexpr std::int32_t kEdgeStep = 0x20;
constexpr std::int32_t kLastTileColumn = 0x120;
constexpr std::int32_t kTileStep = 32;
constexpr std::int32_t kInset = 2;
constexpr std::int32_t kEdgeInset = 0x1E;
constexpr std::int32_t kEdgeTextureInset = 0x1C;
constexpr std::int16_t kEdgeLength = 0x40;
constexpr std::int16_t kEdgeThickness = 4;
constexpr std::int16_t kStripLength = 0x1C;
constexpr std::int16_t kInnerTileSize = 0x1C;
constexpr std::int16_t kTileSize = 0x20;
constexpr std::int32_t kFeedbackLayerBias = 3;

std::int16_t Coordinate(std::int32_t value) {
  return static_cast<std::int16_t>(value);
}

// The composites in the order the original queued them; each was linked in
// front of the last, so they draw in reverse.
class FeedbackPlan {
 public:
  void Add(Render::ScreenRect destination, Render::ScreenVertex source,
           CaptureBlend blend, bool semi_transparent) {
    composites_.at(count_++) = {.destination = destination,
                                .source_x = source.x,
                                .source_y = source.y,
                                .brightness = kFeedbackBrightness,
                                .semi_transparent = semi_transparent,
                                .blend = blend};
  }

  [[nodiscard]] Render::FrameCapturePass DrawingOrderPass() {
    std::ranges::reverse(composites_);
    return {.capture_area = kFeedbackCaptureArea, .composites = composites_};
  }

 private:
  std::array<Render::CaptureComposite, kFeedbackCompositeCount> composites_{};
  std::size_t count_ = 0;
};

// The right-hand and bottom edge strips of each 64-pixel page column.
void PlanEdgeStrips(FeedbackPlan& plan) {
  for (std::int32_t y = kTopRow; y >= 0; y -= kRowStep) {
    for (std::int32_t strip = kLastStrip; strip >= 0; strip -= kStripStep) {
      for (std::int32_t x = kEdgeColumn; x >= 0; x -= kEdgeStep) {
        if (x == kEdgeColumn) {
          plan.Add(
              {.x = Coordinate(strip + kInset),
               .y = Coordinate(y + kEdgeInset),
               .width = kEdgeLength,
               .height = kEdgeThickness},
              {.x = Coordinate(strip), .y = Coordinate(y + kEdgeTextureInset)},
              CaptureBlend::kAddQuarter, true);
        } else {
          plan.Add({.x = Coordinate(strip + x + kEdgeInset),
                    .y = Coordinate(y + kInset),
                    .width = kEdgeThickness,
                    .height = kStripLength},
                   {.x = Coordinate(strip + x + kEdgeTextureInset),
                    .y = Coordinate(y)},
                   CaptureBlend::kAddQuarter, true);
        }
      }
    }
  }
}

// Each 32x32 tile: inset and outset blended copies, then an opaque one.
void PlanTiles(FeedbackPlan& plan) {
  for (std::int32_t y = kTopRow; y >= 0; y -= kRowStep) {
    for (std::int32_t x = kLastTileColumn; x >= 0; x -= kTileStep) {
      const Render::ScreenVertex source{.x = Coordinate(x), .y = Coordinate(y)};
      plan.Add({.x = Coordinate(x + kInset),
                .y = Coordinate(y + kInset),
                .width = kInnerTileSize,
                .height = kInnerTileSize},
               source, CaptureBlend::kAddQuarter, true);
      plan.Add({.x = Coordinate(x - kInset),
                .y = Coordinate(y - kInset),
                .width = kTileSize,
                .height = kTileSize},
               source, CaptureBlend::kAverage, true);
      plan.Add({.x = Coordinate(x),
                .y = Coordinate(y),
                .width = kTileSize,
                .height = kTileSize},
               source, CaptureBlend::kAverage, false);
    }
  }
}

// Vignette (5E8.c): shaded semi-transparent corner triangles and rim quads,
// white at the screen corners, grey on the outer ellipse and black on the
// inner one; the rim quads add (draw mode 0xE1000220).
constexpr std::int32_t kOuterRadius = 0x80;
constexpr std::int32_t kInnerRadius = 0x60;
constexpr std::int32_t kCornerTriangles = 4;
constexpr std::int32_t kRimQuads = 0x40;
constexpr std::uint8_t kCornerWhite = 0xFF;
constexpr std::uint8_t kRimGrey = 0xA0;
constexpr std::uint8_t kRimBlack = 0;
using Render::DrawMaterial;
using Render::DrawModeSetting;
constexpr DrawModeSetting kRimDrawMode{.page = {.word = 0x20}, .dither = true};
constexpr DrawMaterial kShadedBlend{.gouraud = true, .semi_transparent = true};
struct VignetteCorner {
  std::uint32_t xy;
  std::int32_t first_step;
};
constexpr std::array<VignetteCorner, 4> kVignetteCorners{{
    {.xy = 0x00E00140, .first_step = 6},
    {.xy = 0x00E00000, .first_step = 0x16},
    {.xy = 0, .first_step = 0x26},
    {.xy = 0x140, .first_step = 0x36},
}};

constexpr std::int32_t kScallopBias = 8;
constexpr std::int32_t kScallopMask = 0xF;
constexpr std::int32_t kScallopBase = 0x40;
constexpr int kStepAngleShift = 6;
constexpr std::int32_t kWidening = 0xB;
constexpr int kWidenedShift = 0xF;
constexpr int kQ12Shift = 0xC;
constexpr int kScallopShift = 6;
constexpr std::int32_t kCentreX = 0xA0;
constexpr std::int32_t kCentreY = 0x70;

// A grey corner at a packed screen point (x in the low halfword).
Render::DrawCorner ShadedCorner(std::uint32_t packed_xy, std::uint8_t level) {
  return {.x = static_cast<std::int16_t>(static_cast<std::uint16_t>(packed_xy)),
          .y = static_cast<std::int16_t>(
              static_cast<std::uint16_t>(packed_xy >> kHalfwordShift)),
          .red = level,
          .green = level,
          .blue = level};
}

Render::DrawCorner EllipseCorner(std::int32_t angular_step, std::int32_t radius,
                                 std::uint8_t level) {
  return ShadedCorner(EllipsePoint(angular_step, radius), level);
}
}  // namespace

// decomp: GIM/SCREFF2.PRG func_800F9800 (src/GIM/SCREFF2.PRG/0.c:14).
void SetFeedbackLayer(ScreenOverlayControls& controls,
                      std::int32_t ordering_layer,
                      FeedbackTexturePages& pages) {
  controls.feedback_layer = static_cast<std::uint16_t>(ordering_layer);
  if (controls.feedback_pages_reserved == 0) {
    if (ordering_layer != 0) {
      controls.feedback_pages_reserved = 1;
      pages.Reserve(kFeedbackTexturePages);
    }
  } else if (ordering_layer == 0) {
    controls.feedback_pages_reserved = 0;
    pages.Retire(kFeedbackTexturePages);
  }
}

RadialWarpSettings RadialWarpFromWords(std::int32_t scale_word,
                                       std::int32_t growth_word) noexcept {
  return {.scale = static_cast<std::uint16_t>(scale_word),
          .growth = Core::Math::WrapSigned16(
              static_cast<std::uint32_t>(growth_word))};
}

// decomp: GIM/SCREFF2.PRG func_800F9BC0 (src/GIM/SCREFF2.PRG/0.c:120).
void SetRadialWarp(ScreenOverlayControls& controls,
                   RadialWarpSettings settings) noexcept {
  controls.radial_warp = settings;
}

// decomp: GIM/SCREFF2.PRG func_800F9DE8 (src/GIM/SCREFF2.PRG/0.c:221).
void SetVignetteEnabled(ScreenOverlayControls& controls,
                        std::int32_t enabled) noexcept {
  controls.vignette_enabled = enabled;
}

std::int32_t FeedbackOrderingSlot(std::uint16_t feedback_layer) noexcept {
  return std::int32_t{feedback_layer} - kFeedbackLayerBias;
}

// decomp: GIM/SCREFF2.PRG func_800F986C (src/GIM/SCREFF2.PRG/0.c:28).
bool DrawFeedbackTiles(Render::FrameCaptureTarget& target) {
  FeedbackPlan plan;
  PlanEdgeStrips(plan);
  PlanTiles(plan);
  return Render::SubmitFrameCapture(plan.DrawingOrderPass(), target);
}

// decomp: GIM/SCREFF2.PRG func_800F9DF8 (src/GIM/SCREFF2.PRG/0.c:223).
std::uint32_t EllipsePoint(std::int32_t angular_step,
                           std::int32_t radius) noexcept {
  std::int32_t scallop =
      kScallopBias - (WrappingAdd(angular_step, kScallopBias) & kScallopMask);
  if (scallop < 0) {
    scallop = -scallop;
  }
  scallop += kScallopBase;
  const std::int32_t angle =
      WrappingMultiply(angular_step, 1 << kStepAngleShift);
  const std::int32_t cosine = Core::Math::Cosine(angle);
  const std::int32_t sine = Core::Math::Sine(angle);
  const std::int32_t x = WrappingAdd(
      WrappingMultiply(
          WrappingMultiply(WrappingMultiply(cosine, radius), kWidening) >>
              kWidenedShift,
          scallop) >>
          kScallopShift,
      kCentreX);
  const std::int32_t y = WrappingAdd(
      WrappingMultiply(WrappingMultiply(sine, radius) >> kQ12Shift, scallop) >>
          kScallopShift,
      kCentreY);
  return (static_cast<std::uint32_t>(x) & UINT16_MAX) |
         (static_cast<std::uint32_t>(y) << kHalfwordShift);
}

// decomp: GIM/SCREFF2.PRG func_800F9EBC (src/GIM/SCREFF2.PRG/0.c:236).
void AppendVignetteCorner(std::uint32_t packed_corner_xy,
                          std::int32_t first_angular_step,
                          Render::PacketQueue& overlay) {
  // The original tests the bound after each triangle, against a wrapping end.
  const std::int32_t end = WrappingAdd(first_angular_step, kCornerTriangles);
  std::int32_t step = first_angular_step;
  do {
    const std::int32_t next = WrappingAdd(step, 1);
    const Render::DrawPolygon triangle{
        .material = kShadedBlend,
        .corner_count = Render::kDrawTriangleCorners,
        .corners = {ShadedCorner(packed_corner_xy, kCornerWhite),
                    EllipseCorner(next, kOuterRadius, kRimGrey),
                    EllipseCorner(step, kOuterRadius, kRimGrey)}};
    static_cast<void>(Render::QueuePolygon(overlay, triangle, std::nullopt));
    step = next;
  } while (step < end);
}

// decomp: GIM/SCREFF2.PRG func_800F9FB8 (src/GIM/SCREFF2.PRG/0.c:254).
void DrawVignette(Render::PacketQueue& overlay) {
  for (const VignetteCorner& corner : kVignetteCorners) {
    AppendVignetteCorner(corner.xy, corner.first_step, overlay);
  }
  for (std::int32_t step = 0; step < kRimQuads; ++step) {
    const Render::DrawPolygon quad{
        .material = kShadedBlend,
        .corner_count = Render::kDrawQuadCorners,
        .corners = {EllipseCorner(step + 1, kOuterRadius, kRimGrey),
                    EllipseCorner(step, kOuterRadius, kRimGrey),
                    EllipseCorner(step + 1, kInnerRadius, kRimBlack),
                    EllipseCorner(step, kInnerRadius, kRimBlack)}};
    static_cast<void>(Render::QueuePolygon(overlay, quad, kRimDrawMode));
  }
}
}  // namespace VS::Effects::ScreenDistortion
