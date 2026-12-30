#pragma once

#include <expected>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "Content/RoomGeometry.hpp"
#include "Content/TimFile.hpp"
#include "Render/DrawPolygon.hpp"
#include "Render/PaletteAnimation.hpp"
#include "Render/TextureInstance.hpp"

namespace VS::Render {
// Each converted zone image has its own texels. Draws retain their instance
// across a zone switch; palette animation and image copies affect this set.
class RoomTextures {
 public:
  [[nodiscard]] static std::expected<RoomTextures, std::string> Create(
      std::span<const Content::TimBlock> images);
  [[nodiscard]] std::expected<void, std::string> Bind(
      DrawPolygon& polygon) const;
  enum class Surface { kBackdrop, kRainSplash };
  [[nodiscard]] std::expected<void, std::string> BindSurface(
      DrawPolygon& polygon, Surface surface) const;
  [[nodiscard]] std::expected<NativeTextureMaterial, std::string> BindGimmick(
      std::size_t slot, bool pulse,
      std::span<const std::uint16_t, Content::kRoomPaletteColors> colors);
  [[nodiscard]] std::expected<void, std::string> Refresh(
      std::span<const ClutRowColors, kRoomClutRowCount> colors);
  [[nodiscard]] std::span<const Content::RoomZoneTexture> Images() const {
    return images_;
  }
  // Source coordinates are relative to the converted zone, in packed words.
  [[nodiscard]] std::expected<void, std::string> Copy(Content::TimRect source,
                                                      int x, int y);

 private:
  std::vector<Content::RoomZoneTexture> images_;
  std::vector<std::shared_ptr<TextureInstance>> textures_;
};
}  // namespace VS::Render
