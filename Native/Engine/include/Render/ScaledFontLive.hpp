#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <vector>

#include "Render/DrawPolygon.hpp"
#include "Render/InterfaceArt.hpp"
#include "Render/ScaledFont.hpp"

namespace VS::Render {
class LiveScaledGlyphTarget final : public ScaledGlyphTarget {
 public:
  LiveScaledGlyphTarget(const InterfaceArt& art,
                        std::vector<DrawPolygon>& layer)
      : art_(art), layer_(layer) {}

  [[nodiscard]] bool CanDraw() const override { return true; }
  void Draw(const ScaledGlyphQuad& quad) override;

 private:
  const InterfaceArt& art_;
  std::vector<DrawPolygon>& layer_;
};
}  // namespace VS::Render
