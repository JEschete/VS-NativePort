#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <tuple>
#include <vector>

#include "Render/DrawPolygon.hpp"
#include "Render/NativeScene.hpp"

namespace VS::Render {
[[nodiscard]] bool ValidFieldBlend(const DrawMaterial& material);

// A frame can be presented after the next simulation update. Bind the
// current image and palette before either can change under a pending draw.
class FieldGeometry {
 public:
  explicit FieldGeometry(NativeRenderer& renderer) : renderer_(renderer) {}
  void Begin(bool retain_displayed = false);
  [[nodiscard]] bool Tracking() const { return retain_; }
  bool stable_textures = false;
  std::shared_ptr<const TextureInstance> variable_font;
  void Reset();
  [[nodiscard]] NativeMaterialHandle Bind(const DrawMaterial& source,
                                          bool dither);

 private:
  using Key = std::tuple<std::shared_ptr<const TextureInstance>, std::uint32_t>;
  using Style = std::tuple<BlendMode, NativeShading, bool, bool, bool>;
  struct Image {
    std::unique_ptr<NativeScene> index_texture;
    std::shared_ptr<const NativePalette> palette;
    std::unique_ptr<NativeScene> resources;
    NativeTextureHandle texture{};
    std::map<Style, NativeMaterialHandle> materials;
    std::vector<std::uint8_t> indices;
    std::vector<std::uint16_t> colors;
    bool used = false;
  };
  void BindIndexed(Image& entry, const Content::NativeImage& image,
                   const std::vector<std::uint16_t>& colors);
  NativeRenderer& renderer_;
  std::map<Key, Image> images_;
  std::vector<std::unique_ptr<NativeScene>> displayed_;
  bool retain_ = false;
};
}  // namespace VS::Render
