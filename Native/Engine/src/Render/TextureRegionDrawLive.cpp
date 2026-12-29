// Hand-maintained (tools/port/owned.csv).
#include "Render/TextureRegionDrawLive.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include "Core/Log.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/TextureRegionDraw.hpp"
#include "Render/UiTexturedQuads.hpp"

namespace VS::Render {
namespace {
using Core::Math::CVECTOR;
const RegionImageSource* liveImages = nullptr;
std::uint64_t refusals = 0;

void Refuse(const char* reason) {
  if (std::has_single_bit(++refusals)) {
    Core::LogWarn("render", "Results region refused: {} ({} refusals)", reason,
                  refusals);
  }
}

DrawCorner Corner(std::int16_t x, std::int16_t y, std::uint8_t u,
                  std::uint8_t v, QuadColor color) {
  return {x, y, color.r, color.g, color.b, u, v};
}

class LiveRegionTarget final : public RegionQuadTarget {
 public:
  explicit LiveRegionTarget(TextureRegion region) : region_(region) {}

  void Draw(const RegionQuad& quad) override {
    region_.clut = quad.clut;
    region_.texture_page = quad.texture_page;
    const auto material =
        liveImages ? liveImages->Material(region_) : std::nullopt;
    if (!material) {
      valid_ = false;
      return;
    }
    draws_.push_back({.material = {.gouraud = true,
                                   .textured = true,
                                   .semi_transparent = true,
                                   .native_texture = *material,
                                   .dither = true},
                      .corner_count = kDrawQuadCorners,
                      .corners = {Corner(quad.left, quad.top, quad.u_left,
                                         quad.v_top, quad.left_color),
                                  Corner(quad.right, quad.top, quad.u_right,
                                         quad.v_top, quad.right_color),
                                  Corner(quad.left, quad.bottom, quad.u_left,
                                         quad.v_bottom, quad.left_color),
                                  Corner(quad.right, quad.bottom, quad.u_right,
                                         quad.v_bottom, quad.right_color)}});
  }
  void Submit() const {
    if (!valid_) {
      Refuse("no image or palette for the selected region");
    } else if (!draws_.empty() && !SubmitSceneOverlay(kResultLayer, draws_)) {
      Refuse("field layer unavailable or full");
    }
  }

 private:
  TextureRegion region_;
  std::vector<DrawPolygon> draws_;
  bool valid_ = true;
};

template <typename Draw>
void DrawRegion(std::span<const TextureRegion> atlas, int region_id,
                std::span<const CVECTOR> colors, Draw draw) {
  if (region_id < 0 || static_cast<std::size_t>(region_id) >= atlas.size() ||
      colors.size() < 2) {
    Refuse("index outside atlas or missing colors");
    return;
  }
  const auto color = [](const CVECTOR& v) {
    return RegionColor{v.r, v.g, v.b, v.cd};
  };
  const auto& region = atlas[static_cast<std::size_t>(region_id)];
  LiveRegionTarget target(region);
  draw(region, std::array{color(colors.front()), color(colors[1])}, target);
  target.Submit();
}
}  // namespace

ScopedRegionImages::ScopedRegionImages(const RegionImageSource& source) noexcept
    : previous_(std::exchange(liveImages, &source)) {}
ScopedRegionImages::~ScopedRegionImages() { liveImages = previous_; }

bool SubmitRegion(const UiTexturedQuad& quad) {
  const auto& region = quad.texture;
  const auto material =
      liveImages ? liveImages->Material(region) : std::nullopt;
  if (!material) return false;
  const auto tint = quad.tint.value_or(QuadColor{});
  const auto u = static_cast<std::uint8_t>(region.u + region.width);
  const auto v = static_cast<std::uint8_t>(region.v + region.height);
  const auto& a = quad.top_left;
  const auto& b = quad.bottom_right;
  const DrawPolygon draw{.material = {.textured = true,
                                      .semi_transparent = quad.translucent,
                                      .raw_texture = quad.raw_texture,
                                      .native_texture = *material,
                                      .dither = true},
                         .corner_count = kDrawQuadCorners,
                         .corners = {Corner(a.x, a.y, region.u, region.v, tint),
                                     Corner(b.x, a.y, u, region.v, tint),
                                     Corner(a.x, b.y, region.u, v, tint),
                                     Corner(b.x, b.y, u, v, tint)}};
  return SubmitSceneOverlay(kResultLayer, std::span(&draw, 1));
}

void DrawLiveTextureTintFade(std::span<const TextureRegion> atlas, int x, int y,
                             int region_id, std::span<const CVECTOR> colors) {
  DrawRegion(atlas, region_id, colors,
             [=](const auto& region, const auto& pair, auto& target) {
               DrawTextureTintFade(region, x, y, pair, target);
             });
}

void DrawLiveTextureFlashFade(std::span<const TextureRegion> atlas, int x,
                              int y, int region_id,
                              std::span<const CVECTOR> colors) {
  DrawRegion(atlas, region_id, colors,
             [=](const auto& region, const auto& pair, auto& target) {
               DrawTextureFlashFade(region, x, y, pair, target);
             });
}

void DrawLiveTextureWipe(std::span<const TextureRegion> atlas, int x, int y,
                         int region_id, std::span<const CVECTOR> colors,
                         int wipe_edge_x) {
  DrawRegion(atlas, region_id, colors,
             [=](const auto& region, const auto& pair, auto& target) {
               DrawTextureWipe(region, x, y, pair, wipe_edge_x, target);
             });
}
}  // namespace VS::Render
