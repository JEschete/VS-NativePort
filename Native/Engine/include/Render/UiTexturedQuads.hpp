#pragma once

#include <cstdint>
#include <optional>

#include "Render/ScreenOverlay.hpp"
#include "Render/TextureRegionDraw.hpp"

namespace VS::Render {
struct UiTexturedQuad {
  ScreenVertex top_left{};
  ScreenVertex bottom_right{};
  TextureRegion texture{};
  std::optional<QuadColor> tint = std::nullopt;
  bool raw_texture = true;
  bool translucent = false;
};

}  // namespace VS::Render
