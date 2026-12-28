#include "Ending/EndingScene.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <stdexcept>
#include <string>

#include "Content/EndingArt.hpp"
#include "Content/EndingResultsCatalog.hpp"
#include "Content/NativeImage.hpp"
#include "Core/Log.hpp"

namespace VS::Ending {
namespace {
constexpr int kDisplayHeight = 240;
constexpr int kRegionDepth = -7;
constexpr int kPageWidth = 64;
constexpr int kPageHeight = 256;
constexpr unsigned kColumnMask = 15;
constexpr unsigned kBottomBand = 16;
constexpr unsigned kBlendShift = 5;
constexpr unsigned kBlendMask = 3;
constexpr int kFirstAtlasColumn = 13;
constexpr auto kFirstPalette = PaletteBits(768, 511);
constexpr int kSmallGlyph = 8;
constexpr std::uint8_t kNeutral = 128;

Render::BlendMode Blend(std::uint16_t page) {
  return static_cast<Render::BlendMode>((page >> kBlendShift) & kBlendMask);
}

Render::NativeColor Gray(std::uint8_t brightness) {
  return {brightness, brightness, brightness};
}

Render::NativeVertex Vertex(ScreenPoint point, TexelPoint uv,
                            Render::NativeColor tint) {
  return {static_cast<float>(point.x), static_cast<float>(point.y),
          static_cast<float>(uv.u), static_cast<float>(uv.v), tint};
}

std::size_t Index(int buffer) {
  if (buffer != 0 && buffer != 1) {
    throw std::invalid_argument("ending: invalid display buffer");
  }
  return static_cast<std::size_t>(buffer);
}
}  // namespace

EndingScene::EndingScene(Render::NativeRenderer& renderer) : scene_(renderer) {}

void EndingScene::Configure(const DisplayLayout& layout) {
  if (layout.width <= 0 || layout.viewport_height <= 0 || layout.screen.y < 0 ||
      layout.screen.y + layout.viewport_height > kDisplayHeight ||
      targets_.front() != Render::NativeTargetHandle::kNone) {
    throw std::invalid_argument("ending: invalid or repeated display setup");
  }
  const auto width = static_cast<std::uint32_t>(layout.width);
  const auto height = static_cast<std::uint32_t>(layout.viewport_height);
  viewport_ = {0, static_cast<std::uint32_t>(layout.screen.y), width, height};
  for (auto& target : targets_) {
    target = scene_.Target({{width, kDisplayHeight}, {width, height}});
  }
  for (auto& env : environments_) {
    env.clear_background = true;
    env.background = layout.background;
  }
}

void EndingScene::Environment(int buffer, const DrawEnvironment& environment) {
  environments_.at(Index(buffer)) = environment;
}

void EndingScene::Show(int buffer) {
  drawing_ = Index(buffer);
  scene_.Present(targets_.at(1 - drawing_), visible_);
}

void EndingScene::SetVisible(bool visible) {
  visible_ = visible;
  if (targets_.front() != Render::NativeTargetHandle::kNone) {
    scene_.Present(targets_.at(1 - drawing_), visible_);
  }
}

void EndingScene::BindAtlas(const ImageBinding& binding,
                            const Content::NativeImage& image) {
  // All three result pages use the labels image's normal and flash palettes.
  const auto page = binding.page;
  if (page == 0) {
    atlas_ = {};
    palettes_.clear();
    if (!binding.supplies_atlas_palette) return;
    palettes_ = image.palettes;
    palettes_.at(0).at(0) = 0;
    palettes_.at(0).at(1) = 0;
  }
  if (palettes_.empty()) {
    Core::LogWarn("ending", "Results page {} has no labels palette", page);
    return;
  }
  auto& rows = atlas_.at(page);
  auto sheet = image;
  sheet.palettes = palettes_;
  sheet.height = Content::kResultsPageRows;
  sheet.indices.resize(std::size_t{sheet.width} * sheet.height);
  for (std::size_t i = 0; i < rows.size(); ++i) {
    rows.at(i) = scene_.Texture(sheet, static_cast<std::uint32_t>(i));
  }
}

void EndingScene::Bind(const ImageBinding& binding,
                       const Content::NativeImage& image) {
  if (binding.role == ImageRole::kRank) {
    rank_ = scene_.Texture(image);
    return;
  }
  if (binding.role == ImageRole::kAtlas) {
    BindAtlas(binding, image);
    return;
  }
  const auto* art = Content::EndingArtById(binding.id);
  if (!art || !art->origin.clut) {
    throw std::invalid_argument("unregistered staff roll artwork");
  }
  const auto& palette = *art->origin.clut;
  const auto& rect = art->origin.image;
  const auto scale = static_cast<int>(Content::PixelsPerHalfword(image.depth));
  for (int row = 0; row < palette.height; ++row) {
    const auto texture = scene_.Texture(image, static_cast<std::uint32_t>(row));
    artwork_[PaletteBits(palette.x, palette.y + row)] = {texture, rect.x,
                                                         rect.y, scale};
  }
}

void EndingScene::Begin(int buffer) {
  if (Index(buffer) != drawing_) {
    throw std::logic_error("ending: display and frame indices disagree");
  }
  items_.clear();
}

EndingScene::Item& EndingScene::Add(int depth, bool translucent) {
  const auto sequence = -static_cast<std::int64_t>(items_.size());
  auto& item = items_.emplace_back();
  item.order = {.depth = depth, .sequence = sequence};
  item.material.translucent = translucent;
  return item;
}

void EndingScene::Resolve(Item& item, std::uint16_t page) {
  item.needs_binding = false;
  item.material.blend = Blend(page);
  if (!item.textured) return;
  const int x = static_cast<int>(page & kColumnMask) * kPageWidth;
  const int y = (page & kBottomBand) != 0 ? kPageHeight : 0;
  Artwork art;
  if (item.palette == 0) {
    art = {rank_, 0, kPageHeight, 1};
  } else {
    const auto found = artwork_.find(item.palette);
    if (found == artwork_.end()) {
      Core::LogWarn("ending", "Missing illustration or glyph palette {}",
                    item.palette);
      return;
    }
    art = found->second;
  }
  item.material.texture = art.texture;
  for (auto& vertex : item.vertices) {
    vertex.u += static_cast<float>((x - art.left) * art.pixels_per_word);
    vertex.v += static_cast<float>(y - art.top);
  }
}

void EndingScene::Submit(const SpriteDraw& sprite) {
  if (sprite.width <= 0 || sprite.height <= 0) return;
  auto& item = Add(sprite.ordering_slot, sprite.semi_transparent);
  item.vertices = Render::SpriteVertices(
      {sprite.texel.u, sprite.texel.v, static_cast<std::uint32_t>(sprite.width),
       static_cast<std::uint32_t>(sprite.height)},
      sprite.position.x, sprite.position.y, sprite.brightness);
  item.textured = true;
  item.needs_binding = true;
  item.palette = sprite.palette;
}

void EndingScene::Submit(const GlyphDraw& glyph) {
  Submit(SpriteDraw{.ordering_slot = glyph.ordering_slot,
                    .position = glyph.position,
                    .texel = glyph.texel,
                    .width = kSmallGlyph,
                    .height = kSmallGlyph,
                    .palette = glyph.palette,
                    .brightness = kNeutral});
  items_.back().material.raw_texture = true;
}

void EndingScene::Submit(const TexturedQuadDraw& quad) {
  auto& item = Add(quad.ordering_slot, quad.semi_transparent);
  for (std::size_t i = 0; i < kQuadCorners; ++i) {
    item.vertices.at(i) =
        Vertex(quad.corners.at(i), quad.texels.at(i), Gray(quad.brightness));
  }
  item.textured = true;
  item.palette = quad.palette;
  // The staff background enables dithering on subsequent polygons, not
  // sprites. The results stage starts a new environment without that pass.
  item.material.dither = quad.palette != 0 || environments_.at(drawing_).dither;
  Resolve(item, quad.texture_page);
}

void EndingScene::Submit(const GradientQuadDraw& quad) {
  auto& item = Add(quad.ordering_slot, quad.semi_transparent);
  item.material.shading = Render::NativeShading::kGouraud;
  item.material.dither = true;
  item.needs_binding = true;
  for (std::size_t i = 0; i < kQuadCorners; ++i) {
    item.vertices.at(i) =
        Vertex(quad.corners.at(i), {}, Gray(quad.brightness.at(i)));
  }
}

void EndingScene::Submit(const TileDraw& tile) {
  if (tile.width <= 0 || tile.height <= 0) return;
  auto& item = Add(tile.ordering_slot, tile.semi_transparent);
  item.needs_binding = true;
  item.vertices =
      Render::SpriteVertices({0, 0, static_cast<std::uint32_t>(tile.width),
                              static_cast<std::uint32_t>(tile.height)},
                             tile.position.x, tile.position.y, tile.brightness);
}

void EndingScene::Submit(const Render::RegionQuad& quad) {
  const auto page =
      static_cast<int>(quad.texture_page & kColumnMask) - kFirstAtlasColumn;
  const int row = quad.clut - kFirstPalette;
  if (page < 0 || static_cast<std::size_t>(page) >= atlas_.size() || row < 0 ||
      static_cast<std::size_t>(row) >= atlas_.front().size()) {
    throw std::invalid_argument("ending: unknown results atlas region");
  }
  auto& item = Add(kRegionDepth, true);
  item.textured = true;
  item.material.texture = atlas_.at(static_cast<std::size_t>(page))
                              .at(static_cast<std::size_t>(row));
  item.material.blend = Blend(quad.texture_page);
  item.material.shading = Render::NativeShading::kGouraud;
  item.material.dither = environments_.at(drawing_).dither;
  const Render::NativeColor left{quad.left_color.r, quad.left_color.g,
                                 quad.left_color.b};
  const Render::NativeColor right{quad.right_color.r, quad.right_color.g,
                                  quad.right_color.b};
  item.vertices = {
      {Vertex({quad.left, quad.top}, {quad.u_left, quad.v_top}, left),
       Vertex({quad.right, quad.top}, {quad.u_right, quad.v_top}, right),
       Vertex({quad.left, quad.bottom}, {quad.u_left, quad.v_bottom}, left),
       Vertex({quad.right, quad.bottom}, {quad.u_right, quad.v_bottom},
              right)}};
}

void EndingScene::Select(const TexturePageChange& change) {
  // The core closes a sprite run with its texture selection. Resolve only
  // that run: two halves of one illustration have different texel origins.
  for (auto it = items_.rbegin(); it != items_.rend(); ++it) {
    if (it->order.depth != change.ordering_slot) break;
    if (it->needs_binding) Resolve(*it, change.texture_page);
  }
}

void EndingScene::Finish(int deepest) {
  const auto& env = environments_.at(drawing_);
  for (auto& item : items_) {
    if (item.order.depth > deepest) continue;
    if (item.needs_binding) Resolve(item, env.texture_page);
    auto& m = item.material;
    if (item.textured && m.texture == Render::NativeTextureHandle::kNone) {
      continue;
    }
    const MaterialKey key{m.texture,     m.blend,       m.shading,
                          m.translucent, m.raw_texture, m.dither};
    auto [it, added] = materials_.try_emplace(key);
    if (added) it->second = scene_.Material(m);
    item.handle = it->second;
  }
  Render::NativeFrameOptions options{.viewport = viewport_, .clip = viewport_};
  if (!env.clear_background) {
    options.clear.reset();
  } else {
    options.clear = Render::NativeColor{
        env.background.red, env.background.green, env.background.blue};
  }
  scene_.Begin(targets_.at(drawing_), options);
  for (const auto& item : items_) {
    if (item.handle != Render::NativeMaterialHandle::kNone) {
      scene_.Draw(item.handle, item.vertices, item.order);
    }
  }
  scene_.Finish();
}
}  // namespace VS::Ending
