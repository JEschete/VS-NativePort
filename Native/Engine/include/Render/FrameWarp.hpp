#pragma once
// Hand-maintained (tools/port/owned.csv).

#include "Render/DisplayControl.hpp"
#include "Render/DrawPolygon.hpp"

// Screen-space warp post-processing: every polygon corner queued for a frame
// is moved through a caller's point mapping before the frame is drawn.
namespace VS::Render {
class ScreenPointWarp {
 public:
  ScreenPointWarp() = default;
  ScreenPointWarp(const ScreenPointWarp&) = delete;
  ScreenPointWarp& operator=(const ScreenPointWarp&) = delete;
  ScreenPointWarp(ScreenPointWarp&&) = delete;
  ScreenPointWarp& operator=(ScreenPointWarp&&) = delete;
  virtual ~ScreenPointWarp() = default;

  [[nodiscard]] virtual ScreenVertex Warp(ScreenVertex point) const = 0;
};

// Moves every corner of the polygon; nothing for an invalid corner count.
void WarpPolygon(const ScreenPointWarp& warp, DrawPolygon& polygon);

// Scene depths 1..2046, excluding the sky and foreground overlays.
void WarpFieldScene(const ScreenPointWarp& warp);
}  // namespace VS::Render
