#pragma once

#include <cstdint>
#include <span>

#include "Render/ModelGeometry.hpp"

namespace VS::Render {
// Words in the largest polygon packet (a Gouraud quad).
inline constexpr std::size_t kModelPacketWords = 13;
// Compatibility texture page, palette and atlas placement for packet output.
struct ModelSurface {
  std::uint32_t palette = 0;
  std::uint32_t texture_page = 0;
  std::uint8_t texture_v = 0;
};

class ModelPacketQueue : public ModelFaceSink {
 public:
  [[nodiscard]] ModelPaletteRows Bind(ModelSurface surface);
  ModelDrawStatus Write(
      const ProjectedModelFace& polygon,
      const std::array<std::int32_t, kModelPolygonCorners>& screen,
      std::uint32_t depth) override;
  virtual bool Emit(std::span<const std::uint32_t> packet,
                    std::uint32_t depth) = 0;

 private:
  ModelSurface surface_{};
};
}  // namespace VS::Render
