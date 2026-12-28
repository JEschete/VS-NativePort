#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <tuple>
#include <vector>

#include "Content/ResultImages.hpp"
#include "Ending/DisplayHost.hpp"
#include "Render/NativeScene.hpp"
#include "Render/TextureRegionDraw.hpp"

namespace VS::Ending {
// Both stages of one ending share the two display targets. The texture
// bindings outlive the decoded image leases released by the loading steps.
class EndingScene {
 public:
  explicit EndingScene(Render::NativeRenderer& renderer);
  void Configure(const DisplayLayout& layout);
  void Environment(int buffer, const DrawEnvironment& environment);
  void Show(int buffer);
  void SetVisible(bool visible);
  void Bind(const ImageBinding& binding, const Content::NativeImage& image);
  void Begin(int buffer);
  void Submit(const SpriteDraw& sprite);
  void Submit(const GlyphDraw& glyph);
  void Submit(const TexturedQuadDraw& quad);
  void Submit(const GradientQuadDraw& quad);
  void Submit(const TileDraw& tile);
  void Submit(const Render::RegionQuad& quad);
  void Select(const TexturePageChange& change);
  void Finish(int deepest);

 private:
  struct Artwork {
    Render::NativeTextureHandle texture{};
    int left = 0;
    int top = 0;
    int pixels_per_word = 1;
  };
  struct Item {
    Render::NativeQuad vertices;
    Render::NativeSortKey order;
    Render::NativeMaterial material;
    Render::NativeMaterialHandle handle{};
    std::uint16_t palette = 0;
    bool needs_binding = false;
    bool textured = false;
  };
  using MaterialKey = std::tuple<Render::NativeTextureHandle, Render::BlendMode,
                                 Render::NativeShading, bool, bool, bool>;
  using TextureRows = std::array<Render::NativeTextureHandle, 2>;
  void BindAtlas(const ImageBinding& binding,
                 const Content::NativeImage& image);
  void Resolve(Item& item, std::uint16_t page);
  Item& Add(int depth, bool translucent);

  Render::NativeScene scene_;
  std::array<Render::NativeTargetHandle, 2> targets_{};
  std::array<DrawEnvironment, 2> environments_{};
  std::map<std::uint16_t, Artwork> artwork_;
  std::map<MaterialKey, Render::NativeMaterialHandle> materials_;
  std::array<TextureRows, Content::kResultsAtlasPageCount> atlas_{};
  std::vector<std::vector<std::uint16_t>> palettes_;
  Render::NativeTextureHandle rank_{};
  Render::NativeRect viewport_{};
  std::vector<Item> items_;
  std::size_t drawing_ = 0;
  bool visible_ = false;
};
}  // namespace VS::Ending
