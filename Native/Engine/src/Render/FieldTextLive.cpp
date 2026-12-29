#include "Render/FieldTextLive.hpp"

#include <SDL3/SDL_log.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#include "Content/NativeImage.hpp"
#include "Core/Log.hpp"
#include "Render/DrawList.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/FieldGeometry.hpp"
#include "Render/FrameCapture.hpp"
#include "Render/GameFont.hpp"
#include "Render/ImmediateDisplay.hpp"
#include "Render/InterfaceArt.hpp"
#include "Render/NativeRenderer.hpp"
#include "Render/NativeTextLayout.hpp"
#include "Render/PageSpace.hpp"
#include "Render/ScreenOverlay.hpp"
#include "Render/Text/VariableFont.hpp"
#include "Render/TextBoxText.hpp"

namespace VS::Render {
namespace {
constexpr int kWidth = 320;
constexpr int kHeight = 224;
constexpr int kMargin = 8;
constexpr std::size_t kPixels = std::size_t{kWidth} * kHeight;
constexpr std::size_t kPalettes = 4;
constexpr std::size_t kPaletteStart = 8;
constexpr std::size_t kMaxSheetHeight = 16384;
constexpr std::uint32_t kOpaqueBlack = 0xFF000000U;
constexpr NativeExtent kLogical{kWidth, kHeight};
constexpr NativeExtent kTarget{kWidth, kHeight + 2 * kMargin};
constexpr NativeRect kView{0, kMargin, kWidth, kHeight};

template <class T>
T Checked(std::expected<T, std::string> result) {
  if (!result) throw std::runtime_error(result.error());
  return *std::move(result);
}

void Checked(std::expected<void, std::string> result) {
  if (!result) throw std::runtime_error(result.error());
}

unsigned TargetScale(const NativeRenderer& gpu, NativeTargetHandle target) {
  return Checked(gpu.Describe(target)).pixels.width / kTarget.width;
}

NativeRect Physical(NativeRect rect, unsigned scale) {
  return {rect.x * scale, rect.y * scale, rect.width * scale,
          rect.height * scale};
}

NativeQuad CaptureUVs(NativeQuad vertices, unsigned scale) {
  for (auto& vertex : vertices) {
    vertex.u *= static_cast<float>(scale);
    vertex.v *= static_cast<float>(scale);
  }
  return vertices;
}

void ReportRelease(const std::expected<void, std::string>& result) {
  if (!result) {
    SDL_LogError(SDL_LOG_CATEGORY_GPU, "Field UI cleanup: %s",
                 result.error().c_str());
  }
}

struct Resources {
  Resources(NativeRenderer& renderer, std::size_t images, std::size_t bindings)
      : gpu(renderer) {
    textures.reserve(images);
    materials.reserve(bindings);
  }
  Resources(const Resources&) = delete;
  Resources& operator=(const Resources&) = delete;
  ~Resources() {
    try {
      for (auto material : materials) {
        ReportRelease(gpu.DestroyMaterial(material));
      }
      for (auto texture : textures) ReportRelease(gpu.DestroyTexture(texture));
    } catch (const std::bad_alloc& error) {
      SDL_LogError(SDL_LOG_CATEGORY_GPU, "Field UI cleanup: %s", error.what());
    }
  }
  NativeMaterialHandle Material(const NativeMaterial& material) {
    return materials.emplace_back(Checked(gpu.CreateMaterial(material)));
  }
  NativeMaterialHandle Snapshot(NativeTargetHandle target,
                                NativeTargetHandle source,
                                NativeMaterial material) {
    Checked(gpu.EndFrame());
    material.texture = textures.emplace_back(Checked(
        gpu.Capture(source, Physical(kView, TargetScale(gpu, source)))));
    const auto binding = Material(material);
    const auto view = Physical(kView, TargetScale(gpu, target));
    Checked(gpu.BeginFrame(
        target, {.clear = std::nullopt, .viewport = view, .clip = view}));
    return binding;
  }
  NativeRenderer& gpu;
  std::vector<NativeMaterialHandle> materials;
  std::vector<NativeTextureHandle> textures;
};

using Palettes = std::array<NativeMaterialHandle, kPalettes>;
struct Font {
  explicit Font(NativeRenderer& gpu)
      : assets(gpu, kPalettes + 1, 2 * kPalettes) {}
  Resources assets;
  std::optional<Content::NativeImage> pending_coverage;
  NativeTextureHandle coverage = NativeTextureHandle::kNone;
  Palettes rows{};
  Palettes help{};

  void PrepareCoverage() {
    if (!pending_coverage) return;
    coverage = assets.textures.emplace_back(
        Checked(assets.gpu.CreateTexture(*pending_coverage, 0)));
    pending_coverage.reset();
  }
};

struct Run {
  TextLayout layout;
  int x;
  int y;
  bool row;
  TextModulation modulation;

  void ClipFade(int top, int bottom) {
    if (modulation.top == modulation.bottom) return;
    // All glyphs of a menu row share one baseline and cell height.
    const int step =
        (modulation.bottom - modulation.top) / kVariableFontCellSize;
    const auto level = [&](int edge) {
      return static_cast<std::uint8_t>(
          modulation.top +
          step * std::clamp(edge - y, 0, kVariableFontCellSize));
    };
    modulation = {level(top), level(bottom)};
  }
};

struct Fragment {
  int x;
  int y;
  std::uint32_t color;
};

struct Plane {
  std::optional<BlendMode> blend{};
  int left = kWidth;
  int top = kHeight;
  int right = 0;
  int bottom = 0;
  NativeRect source{};
  std::vector<Fragment> fragments{};

  void Add(int x, int y, std::uint32_t color) {
    left = std::min(left, x);
    top = std::min(top, y);
    right = std::max(right, x + 1);
    bottom = std::max(bottom, y + 1);
    fragments.push_back({x, y, color});
  }
};

struct Geometry {
  NativeMaterialHandle material;
  NativeQuad vertices;
  std::size_t count;
  NativeRect clip;
  std::optional<Picture> picture = std::nullopt;
  bool average_picture = false;
};

struct Feedback {
  std::optional<FramebufferEffectFrame> history{};
  std::vector<NativeQuad> rows{};
  BlendMode blend{};
  std::uint32_t x = 0;
  std::uint32_t width = kWidth;
  std::uint8_t left = 0;
  std::uint8_t right = 0;
  bool dither = false;
  bool shade_rows = false;
};

struct CaptureBoundary {
  bool start;
  std::vector<CaptureComposite> composites{};
};

void DrawHistory(NativeRenderer& gpu, NativeMaterialHandle material,
                 const FramebufferEffectFrame& frame, NativeSortKey key,
                 unsigned scale) {
  constexpr auto kStrip = kFramebufferEffectStripWidth;
  for (std::size_t i = frame.strips.size(); i-- > 0;) {
    const auto& strip = frame.strips.at(i);
    const bool rotated = frame.layout == FramebufferEffectLayout::kTransformed;
    const auto width =
        static_cast<unsigned>(rotated ? strip.transformed_width : kStrip);
    auto vertices = SpriteVertices(
        {strip.source_x, 0, width, kFramebufferEffectStripHeight},
        ScreenCoordinate(strip.origin.x), ScreenCoordinate(strip.origin.y),
        frame.tint.red);
    for (std::size_t corner = 0; corner < vertices.size(); ++corner) {
      auto& vertex = vertices.at(corner);
      vertex.color = {frame.tint.red, frame.tint.green, frame.tint.blue};
      if (rotated) {
        const auto point = strip.corners.at(corner);
        vertex.x = static_cast<float>(ScreenCoordinate(point.x));
        vertex.y = static_cast<float>(ScreenCoordinate(point.y));
      }
    }
    Checked(gpu.Submit(material, CaptureUVs(vertices, scale), key));
  }
}

void DrawFadingText(NativeRenderer& gpu, NativeMaterialHandle material,
                    const FadingText& text, NativeSortKey key) {
  for (const auto& glyph : text.glyphs) {
    const NativeRect cell{
        (glyph.cell % kVariableFontGlyphsPerRow) * kVariableFontCellSize,
        (glyph.cell / kVariableFontGlyphsPerRow) * kVariableFontCellSize,
        kVariableFontCellSize, kVariableFontCellSize};
    const auto vertices = SpriteVertices(
        cell, glyph.position.x, glyph.position.y, TextModulation::kNeutral);
    Checked(gpu.Submit(material, vertices, key));
  }
}

void DrawFeedback(Resources& assets, NativeTargetHandle target,
                  NativeTargetHandle previous, const Feedback& feedback,
                  NativeSortKey key) {
  auto& gpu = assets.gpu;
  const auto source =
      feedback.history && !feedback.history->samples_drawing_buffer ? previous
                                                                    : target;
  const auto scale = TargetScale(gpu, source);
  const auto material =
      assets.Snapshot(target, source,
                      {.blend = feedback.blend,
                       .blend_coverage = NativeBlendCoverage::kAll,
                       .shading = NativeShading::kGouraud,
                       .translucent = feedback.history.has_value(),
                       .dither = feedback.dither});
  if (feedback.history) {
    DrawHistory(gpu, material, *feedback.history, key, scale);
  } else if (!feedback.rows.empty()) {
    for (auto it = feedback.rows.rbegin(); it != feedback.rows.rend(); ++it) {
      Checked(gpu.Submit(material, CaptureUVs(*it, scale), key));
    }
  } else {
    auto vertices =
        SpriteVertices({feedback.x, 0, feedback.width, kHeight},
                       static_cast<int>(feedback.x), 0, feedback.left);
    vertices[1].color = vertices.back().color = {feedback.right, feedback.right,
                                                 feedback.right};
    Checked(gpu.Submit(material, CaptureUVs(vertices, scale), key));
  }
}

bool WithinProjectionRange(std::span<const NativeVertex> vertices) {
  constexpr float kHorizontalLimit = 1024;
  constexpr float kVerticalLimit = 512;
  const auto [left, right] =
      std::ranges::minmax(vertices, {}, &NativeVertex::x);
  const auto [top, bottom] =
      std::ranges::minmax(vertices, {}, &NativeVertex::y);
  return right.x - left.x < kHorizontalLimit &&
         bottom.y - top.y < kVerticalLimit;
}

std::uint32_t Opaque(std::uint16_t word) {
  const auto color = Content::ColorOfWord(word);
  return kOpaqueBlack | static_cast<std::uint32_t>(color.red) |
         (static_cast<std::uint32_t>(color.green)
          << Content::kEditorChannelBits) |
         (static_cast<std::uint32_t>(color.blue)
          << (2 * Content::kEditorChannelBits));
}

std::size_t PixelIndex(int x, int y) {
  return static_cast<std::size_t>(y) * kWidth + x;
}

// Software drawing is input only. Save the underlay once where a native
// glyph can land. Later overlapping fragments must blend with the glyph,
// not with the software background, even when their RGB did not change.
class Layers final : public PageSpace::FragmentObserver {
 public:
  Layers() : area_{0, 0, kWidth, kHeight}, frozen_(true) {}
  explicit Layers(PageSpace::Rect area, bool isolated = false)
      : area_(area),
        sheet_(kPixels),
        last_plane_(kPixels),
        frozen_(isolated),
        isolated_(isolated) {
    if (area.w != kWidth || area.h != kHeight) {
      throw std::runtime_error("field UI requires the base field extent");
    }
    draws_.emplace_back(Plane{.left = 0,
                              .top = 0,
                              .right = kWidth,
                              .bottom = kHeight,
                              .source = {0, 0, kWidth, kHeight}});
  }

  void Add(Run run) {
    auto& pages = GamePages();
    run.x += pages.DrawOffsetX() - area_.x;
    run.y += pages.DrawOffsetY() - area_.y;
    const auto clip = pages.DrawArea();
    const int left = std::max(0, clip.x - area_.x);
    const int top = std::max(0, clip.y - area_.y);
    const int right = std::min(kWidth, clip.x + clip.w - area_.x);
    const int bottom = std::min(kHeight, clip.y + clip.h - area_.y);
    run.ClipFade(top, bottom);
    for (auto& glyph : run.layout.glyphs) {
      const int x = run.x + static_cast<int>(glyph.x);
      const int y = run.y + static_cast<int>(glyph.y);
      const int x0 = std::max(left, x);
      const int y0 = std::max(top, y);
      const int x1 = std::min(right, x + glyph.source.width);
      const int y1 = std::min(bottom, y + glyph.source.height);
      if (x0 >= x1 || y0 >= y1) {
        glyph.width = 0;
        continue;
      }
      glyph.source.x += x0 - x;
      glyph.source.y += y0 - y;
      glyph.x += x0 - x;
      glyph.y += y0 - y;
      glyph.width = glyph.source.width = x1 - x0;
      glyph.height = glyph.source.height = y1 - y0;
      for (int py = y0; py < y1; ++py) {
        for (int px = x0; px < x1; ++px) {
          auto& under = sheet_[PixelIndex(px, py)];
          if (!isolated_ && !under) {
            under = Opaque(pages.At(area_.x + px, area_.y + py));
          }
        }
      }
    }
    std::erase_if(run.layout.glyphs,
                  [](const auto& g) { return g.width == 0; });
    if (run.layout.glyphs.empty()) return;
    std::ranges::reverse(run.layout.glyphs);
    draws_.emplace_back(std::move(run));
    pages.ObserveFragments(this);
  }

  void Add(FadingText text) { draws_.emplace_back(std::move(text)); }

  void Add(Feedback feedback) {
    if (!frozen_) {
      FreezeUnderlay();
      GamePages().ObserveFragments(this);
    }
    feedback.dither =
        feedback.history &&
        feedback.history->layout == FramebufferEffectLayout::kTransformed &&
        GamePages().DitherEnabled();
    draws_.emplace_back(std::move(feedback));
  }

  void Shade(const UnderlayShade& shade) {
    if (!shade.rows) {
      Add(Feedback{.left = shade.brightness, .right = shade.brightness});
      return;
    }
    const auto& area = *shade.rows;
    const int left = std::max(0, static_cast<int>(area.x));
    const int top = std::max(0, static_cast<int>(area.y));
    const int right = std::min(kWidth, area.x + area.width);
    const int bottom = std::min(kHeight, area.y + area.height);
    if (left >= right || top >= bottom) return;
    Feedback feedback;
    for (int y = top; y < bottom; ++y) {
      const int level = shade.brightness + (y - area.y) * shade.row_step;
      const auto brightness =
          static_cast<std::uint8_t>(std::clamp<int>(level, 0, UINT8_MAX));
      for (int x = left; x < right;) {
        const int source = shade.wrap_x ? x % shade.wrap_x : x;
        const int width = shade.wrap_x
                              ? std::min(right - x, shade.wrap_x - source)
                              : right - x;
        feedback.rows.push_back(SpriteVertices(
            {static_cast<unsigned>(source), static_cast<unsigned>(y),
             static_cast<unsigned>(width), 1},
            x, y, brightness));
        x += width;
      }
    }
    Add(std::move(feedback));
  }

  void AddShadeRow(const DrawPolygon& polygon) {
    const auto& first = polygon.corners.front();
    const int x = first.x, y = first.y;
    const int width = polygon.corners.back().x - x;
    if (width <= 0 || x < 0 || x >= kWidth || width > kWidth - x) {
      throw std::invalid_argument("field row outside its target");
    }
    if (y < 0 || y >= kHeight) return;
    const auto row =
        SpriteVertices({static_cast<unsigned>(x), static_cast<unsigned>(y),
                        static_cast<unsigned>(width), 1},
                       x, y, first.red);
    auto* previous =
        draws_.empty() ? nullptr : std::get_if<Feedback>(&draws_.back());
    if (previous && previous->shade_rows &&
        std::ranges::none_of(previous->rows, [y](const auto& prior) {
          return prior.front().y == static_cast<float>(y);
        })) {
      previous->rows.push_back(row);
    } else {
      Feedback feedback{.rows = {row}};
      feedback.shade_rows = true;
      Add(std::move(feedback));
    }
  }

  void Add(const DrawPolygon& polygon, FieldGeometry& assets) {
    if (polygon.material.picture &&
        polygon.material.picture->source == Picture::kShadeRow) {
      AddShadeRow(polygon);
      return;
    }
    auto& pages = GamePages();
    const auto clip = FieldDrawArea(polygon, pages);
    const int left = std::max(0, clip.x - area_.x);
    const int top = std::max(0, clip.y - area_.y);
    const int right = std::min(kWidth, clip.x + clip.w - area_.x);
    const int bottom = std::min(kHeight, clip.y + clip.h - area_.y);
    if (left >= right || top >= bottom) return;
    if (polygon.underlay) Shade(*polygon.underlay);
    if (!frozen_) {
      FreezeUnderlay();
      pages.ObserveFragments(this);
    }
    const auto& source = polygon.material;
    const bool dither = FieldDither(source, pages.DitherEnabled());
    Append(polygon, assets, dither,
           {static_cast<unsigned>(left), static_cast<unsigned>(top + kMargin),
            static_cast<unsigned>(right - left),
            static_cast<unsigned>(bottom - top)},
           pages.DrawOffsetX() - area_.x, pages.DrawOffsetY() - area_.y);
  }

  void Immediate(const DrawPolygon& polygon, FieldGeometry& assets) {
    if (!frozen_) {
      FreezeUnderlay();
      GamePages().ObserveFragments(this);
    }
    if (polygon.material.picture &&
        polygon.material.picture->source == Picture::kShadeRow) {
      AddShadeRow(polygon);
      return;
    }
    Append(polygon, assets, FieldDither(polygon.material, false), kView, 0, 0);
  }

  void Append(const DrawPolygon& polygon, FieldGeometry& assets, bool dither,
              NativeRect clip, int offset_x, int offset_y) {
    const auto& source = polygon.material;
    Geometry draw{.material = source.picture ? NativeMaterialHandle::kNone
                                             : assets.Bind(source, dither),
                  .vertices = {},
                  .count = polygon.corner_count,
                  .clip = clip,
                  .average_picture = source.semi_transparent};
    if (source.picture) draw.picture = source.picture->source;
    const int origin = source.picture ? source.picture->origin_x : 0;
    for (std::size_t i = 0; i < draw.count; ++i) {
      const auto& v = polygon.corners.at(i);
      draw.vertices.at(i) = {
          static_cast<float>(ScreenCoordinate(v.x) + offset_x),
          static_cast<float>(ScreenCoordinate(v.y) + offset_y),
          static_cast<float>(v.u + origin),
          static_cast<float>(v.v),
          {v.red, v.green, v.blue}};
    }
    const auto vertices = std::span(draw.vertices);
    if (IsFieldLine(polygon)) {
      if (WithinProjectionRange(vertices.first<kFieldLineEndpoints>())) {
        draws_.emplace_back(draw);
      }
      return;
    }
    const bool first =
        WithinProjectionRange(vertices.first<kDrawTriangleCorners>());
    const bool second =
        draw.count == kDrawQuadCorners &&
        WithinProjectionRange(vertices.last<kDrawTriangleCorners>());
    if (!first && !second) return;
    if (!first) {
      if (!source.gouraud) draw.vertices[1].color = draw.vertices[0].color;
      std::shift_left(draw.vertices.begin(), draw.vertices.end(), 1);
    }
    draw.count = first && second ? kDrawQuadCorners : kDrawTriangleCorners;
    draws_.emplace_back(draw);
  }

  void Observe(int x, int y, std::uint16_t source,
               std::optional<BlendMode> blend) override {
    x -= area_.x;
    y -= area_.y;
    if (x < 0 || y < 0 || x >= kWidth || y >= kHeight) return;
    const auto at = PixelIndex(x, y);
    if (!isolated_ && !sheet_[at]) return;
    auto* plane = std::get_if<Plane>(&draws_.back());
    if (!plane || plane->blend != blend ||
        (blend && last_plane_[at] == draws_.size())) {
      draws_.emplace_back(Plane{.blend = blend});
      plane = &std::get<Plane>(draws_.back());
    }
    last_plane_[at] = draws_.size();
    plane->Add(x, y, Opaque(source));
  }

  // The underlay occupies the first rows. Most intervening software draws
  // touch only a few pixels, so pack their bounds instead of whole frames.
  void PackForeground() {
    if (sheet_.empty()) return;
    int x = 0;
    int y = kHeight;
    int end = y;
    for (auto& draw : draws_) {
      auto* plane = std::get_if<Plane>(&draw);
      if (!plane || plane->fragments.empty()) continue;
      const int width = plane->right - plane->left;
      const int height = plane->bottom - plane->top;
      if (x + width > kWidth) {
        x = 0;
        y = end;
      }
      end = std::max(end, y + height);
      if (static_cast<std::size_t>(end) > kMaxSheetHeight) {
        throw std::runtime_error(
            "field foreground exceeds the ordered layer extent");
      }
      sheet_.resize(static_cast<std::size_t>(end) * kWidth);
      plane->source = {static_cast<unsigned>(x), static_cast<unsigned>(y),
                       static_cast<unsigned>(width),
                       static_cast<unsigned>(height)};
      for (const auto& fragment : plane->fragments) {
        sheet_[PixelIndex(x + fragment.x - plane->left,
                          y + fragment.y - plane->top)] = fragment.color;
      }
      x += width;
    }
  }

  void FreezeUnderlay() {
    if (frozen_) return;
    for (int y = 0; y < kHeight; ++y) {
      for (int x = 0; x < kWidth; ++x) {
        auto& pixel = sheet_[PixelIndex(x, y)];
        if (!pixel) pixel = Opaque(GamePages().At(area_.x + x, area_.y + y));
      }
    }
    frozen_ = true;
  }

  struct LayerMaterials {
    std::vector<NativeMaterialHandle> overlays;
    NativeMaterialHandle displayed = NativeMaterialHandle::kNone;
    NativeMaterialHandle averaged = NativeMaterialHandle::kNone;
    unsigned displayed_scale = 1;
  };

  LayerMaterials PrepareMaterials(Resources& assets,
                                  NativeTargetHandle previous,
                                  const Font* font) const {
    auto& gpu = assets.gpu;
    LayerMaterials result;
    auto texture = NativeTextureHandle::kNone;
    if (!sheet_.empty()) {
      const NativeExtent size{
          kWidth, static_cast<std::uint32_t>(sheet_.size() / kWidth)};
      texture = assets.textures.emplace_back(
          Checked(gpu.CreateTexture({size, sheet_, {}})));
    }
    auto history = NativeTextureHandle::kNone;
    for (const auto& draw : draws_) {
      if (const auto* layer = std::get_if<Plane>(&draw)) {
        result.overlays.push_back(assets.Material(
            {.texture = texture,
             .blend = layer->blend.value_or(BlendMode::kAverage),
             .blend_coverage = NativeBlendCoverage::kAll,
             .translucent = layer->blend.has_value(),
             .raw_texture = true}));
      } else if (const auto* text = std::get_if<FadingText>(&draw)) {
        if (!font) throw std::logic_error("text fade has no bound coverage");
        result.overlays.push_back(
            assets.Material({.texture = font->coverage,
                             .blend_coverage = NativeBlendCoverage::kAll,
                             .translucent = true,
                             .raw_texture = true,
                             .opacity = text->alpha}));
      } else if (const auto* item = std::get_if<Geometry>(&draw);
                 item && item->picture == Picture::kDisplayed) {
        auto& material =
            item->average_picture ? result.averaged : result.displayed;
        if (material != NativeMaterialHandle::kNone) continue;
        if (history == NativeTextureHandle::kNone) {
          result.displayed_scale = TargetScale(gpu, previous);
          history = assets.textures.emplace_back(Checked(
              gpu.Capture(previous, Physical(kView, result.displayed_scale))));
        }
        material = assets.Material({.texture = history,
                                    .blend = BlendMode::kAverage,
                                    .blend_coverage = NativeBlendCoverage::kAll,
                                    .shading = NativeShading::kGouraud,
                                    .translucent = item->average_picture});
      }
    }
    return result;
  }

  void Draw(NativeRenderer& gpu, NativeTargetHandle target,
            NativeTargetHandle previous, const Font* font) {
    if (!frozen_) FreezeUnderlay();
    PackForeground();
    Resources assets(gpu, 2, draws_.size());
    const auto materials = PrepareMaterials(assets, previous, font);
    const auto scale = TargetScale(gpu, target);
    const auto view = Physical(kView, scale);
    Checked(gpu.BeginFrame(
        target,
        {.viewport = view, .clip = view, .transparent_clear = isolated_}));
    struct FrameGuard {
      NativeRenderer& renderer;
      ~FrameGuard() {
        if (renderer.FrameOpen()) renderer.AbortFrame();
      }
    } guard{gpu};
    std::size_t next = 0;
    NativeSortKey key;
    for (const auto& draw : draws_) {
      if (const auto* layer = std::get_if<Plane>(&draw)) {
        Checked(gpu.Submit(materials.overlays.at(next++),
                           SpriteVertices(layer->source, layer->left,
                                          layer->top, TextModulation::kNeutral),
                           key));
      } else if (const auto* text = std::get_if<FadingText>(&draw)) {
        DrawFadingText(gpu, materials.overlays.at(next++), *text, key);
      } else if (const auto* feedback = std::get_if<Feedback>(&draw)) {
        DrawFeedback(assets, target, previous, *feedback, key);
      } else if (const auto* item = std::get_if<Geometry>(&draw)) {
        const auto clip = Physical(item->clip, scale);
        if (item->picture == Picture::kActive) {
          const auto material =
              assets.Snapshot(target, target,
                              {.blend = BlendMode::kAverage,
                               .blend_coverage = NativeBlendCoverage::kAll,
                               .shading = NativeShading::kGouraud,
                               .translucent = item->average_picture});
          const auto vertices = CaptureUVs(item->vertices, scale);
          Checked(gpu.Submit(material, std::span(vertices).first(item->count),
                             key, clip));
        } else if (item->picture == Picture::kDisplayed) {
          const auto vertices =
              CaptureUVs(item->vertices, materials.displayed_scale);
          Checked(gpu.Submit(
              item->average_picture ? materials.averaged : materials.displayed,
              std::span(vertices).first(item->count), key, clip));
        } else {
          Checked(gpu.Submit(item->material,
                             std::span(item->vertices).first(item->count), key,
                             clip));
        }
      } else {
        if (!font) throw std::logic_error("field text has no bound font");
        const auto& run = std::get<Run>(draw);
        Checked(gpu.SubmitText(run.layout, run.x, run.y,
                               run.row ? font->rows : font->help, key,
                               run.modulation));
      }
      ++key.sequence;
    }
    Checked(gpu.EndFrame());
  }

  void Composite(NativeRenderer& gpu, Layers& source,
                 NativeTargetHandle previous, const Font* font,
                 std::span<const CaptureComposite> composites) {
    NativeScene temporary(gpu);
    const auto target = temporary.Target({kTarget, kLogical});
    source.Draw(gpu, target, previous, font);
    auto& resources =
        captures_.emplace_back(std::make_unique<NativeScene>(gpu));
    const auto texture = resources->Capture(target, kView);
    for (const auto& item : composites) {
      const auto& rect = item.destination;
      const NativeRect sample{static_cast<unsigned>(item.source_x),
                              static_cast<unsigned>(item.source_y),
                              static_cast<unsigned>(rect.width),
                              static_cast<unsigned>(rect.height)};
      if (!sample.width || !sample.height || sample.x >= kWidth ||
          sample.y >= kHeight || sample.width > kWidth - sample.x ||
          sample.height > kHeight - sample.y) {
        throw std::invalid_argument("field composite outside its source");
      }
      const auto material =
          resources->Material({.texture = texture,
                               .blend = static_cast<BlendMode>(item.blend),
                               .blend_coverage = NativeBlendCoverage::kAll,
                               .translucent = item.semi_transparent});
      draws_.emplace_back(Geometry{
          material, SpriteVertices(sample, rect.x, rect.y, item.brightness),
          kSceneQuadCorners, kView});
    }
  }

 private:
  PageSpace::Rect area_;
  std::vector<std::uint32_t> sheet_;
  std::vector<std::size_t> last_plane_;
  std::vector<std::variant<Run, Plane, Geometry, Feedback, FadingText>> draws_;
  std::vector<std::unique_ptr<NativeScene>> captures_;
  bool frozen_ = false;
  bool isolated_ = false;
};

FieldText::Impl* session = nullptr;
}  // namespace

struct FieldText::Impl {
  Impl(FieldText& owner, NativeRenderer& renderer)
      : field(owner), gpu(renderer) {}
  FieldText& field;
  NativeRenderer& gpu;
  FieldGeometry geometry{gpu};
  InterfaceArt art;
  std::optional<PageSpace::Rect> drawing_area;
  std::shared_ptr<Font> font;
  std::array<NativeTargetHandle, 2> targets{};
  std::array<bool, 2> painted{};
  NativeExtent pixels = kTarget;
  struct WaitingBuffer {
    std::size_t index;
    std::unique_ptr<Layers> layers;
    std::shared_ptr<Font> font;
  };
  std::optional<WaitingBuffer> waiting;
  bool standalone = false;
  using Operation = std::variant<Run, Feedback, CaptureBoundary>;
  std::unordered_map<const void*, std::vector<Operation>> pending;
  std::vector<DrawPolygon> overlay;
  std::unique_ptr<Layers> layers;
  std::unique_ptr<Layers> outer;
  NativeTargetHandle displayed_target = NativeTargetHandle::kNone;
  bool reported_missing_history = false;
  bool building = false;

  void Queue(const void* boundary, Run run) {
    if (run.layout.glyphs.empty()) return;
    if (!building || !font || !boundary) {
      throw std::runtime_error("field UI text without a frame, font or layer");
    }
    pending[boundary].push_back(std::move(run));
  }

  void QueueFeedback(const void* boundary, Feedback feedback) {
    if (!building || !boundary) {
      throw std::logic_error("field capture without a frame or layer");
    }
    pending[boundary].push_back(std::move(feedback));
  }

  bool CanSampleDisplayed() {
    if (displayed_target != NativeTargetHandle::kNone) return true;
    if (!reported_missing_history) {
      Core::LogWarn("render", "field history refused: no displayed picture");
      reported_missing_history = true;
    }
    return false;
  }

  void Visit(Operation& op) {
    if (auto* run = std::get_if<Run>(&op)) {
      layers->Add(std::move(*run));
    } else if (auto* feedback = std::get_if<Feedback>(&op)) {
      if (feedback->history && !feedback->history->samples_drawing_buffer &&
          !CanSampleDisplayed()) {
        return;
      }
      layers->Add(std::move(*feedback));
    } else if (const auto& boundary = std::get<CaptureBoundary>(op);
               boundary.start) {
      if (outer || !drawing_area) {
        throw std::logic_error("nested field capture");
      }
      layers->FreezeUnderlay();
      auto next = std::make_unique<Layers>(*drawing_area, true);
      outer = std::move(layers);
      layers = std::move(next);
      GamePages().ObserveFragments(layers.get());
    } else {
      if (!outer) throw std::logic_error("field capture end without start");
      outer->Composite(gpu, *layers, displayed_target, font.get(),
                       boundary.composites);
      layers = std::move(outer);
      GamePages().ObserveFragments(layers.get());
    }
  }

  void ClearFrame() {
    if (layers) GamePages().ObserveFragments(nullptr);
    pending.clear();
    overlay.clear();
    drawing_area.reset();
    displayed_target = NativeTargetHandle::kNone;
    reported_missing_history = false;
    layers.reset();
    outer.reset();
    building = false;
  }

  void ReleaseTargets() {
    standalone = false;
    painted = {};
    if (waiting) {
      GamePages().ObserveFragments(nullptr);
      waiting.reset();
    }
    geometry.Reset();
    const auto selected = gpu.Presentation();
    if (selected &&
        std::ranges::find(targets, selected->target) != targets.end()) {
      gpu.ClearPresentation();
    }
    for (auto& target : targets) {
      if (target != NativeTargetHandle::kNone) {
        ReportRelease(gpu.DestroyTarget(target));
        target = NativeTargetHandle::kNone;
      }
    }
  }

  // Immediate menus can still paint onto the last ordering table's draw
  // area during the next update. Seal it only when the buffers swap.
  void SealDisplayed(std::size_t drawing) {
    if (!waiting) return;
    GamePages().ObserveFragments(nullptr);
    auto buffer = std::move(*waiting);
    waiting.reset();
    if (buffer.index == drawing) return;
    auto& target = targets.at(buffer.index);
    if (target == NativeTargetHandle::kNone) {
      target = Checked(gpu.CreateTarget({pixels, kLogical}));
    }
    buffer.layers->Draw(gpu, target, targets.at(1 - buffer.index),
                        buffer.font.get());
    painted.at(buffer.index) = true;
  }

  void Finish(std::size_t index) {
    if (outer || !pending.empty()) {
      throw std::runtime_error("field UI draw order was not visited");
    }
    // Empty room-transition frames swap without repainting either buffer.
    // A previously drawn target remains visible until replaced or reset.
    if (painted.at(1 - index)) {
      Checked(gpu.SelectPresentation(targets.at(1 - index),
                                     GamePages().DisplayState().enabled));
    }
    if (layers) waiting.emplace(index, std::move(layers), font);
  }
};

FieldText::FieldText(NativeRenderer& renderer)
    : impl_(std::make_unique<Impl>(*this, renderer)) {
  if (session) throw std::logic_error("field UI already bound");
  session = impl_.get();
}
FieldText::~FieldText() {
  session = nullptr;
  try {
    Reset();
  } catch (const std::bad_alloc& error) {
    SDL_LogError(SDL_LOG_CATEGORY_GPU, "Field UI cleanup: %s", error.what());
  }
}
void FieldText::Reset() {
  impl_->ClearFrame();
  impl_->ReleaseTargets();
}
void FieldText::SetVisible(bool enabled) {
  const auto selected = impl_->gpu.Presentation();
  if (selected && std::ranges::find(impl_->targets, selected->target) !=
                      impl_->targets.end()) {
    Checked(impl_->gpu.SelectPresentation(selected->target, enabled));
  }
}
void FieldText::Begin() {
  if (impl_->standalone) impl_->ReleaseTargets();
  impl_->ClearFrame();
  impl_->building = true;
}

void BeginImmediateDisplay() {
  if (!session || session->building || session->gpu.FrameOpen()) {
    throw std::logic_error("immediate display requires an idle renderer");
  }
  session->field.Reset();
  session->standalone = true;
  session->waiting.emplace(0, std::make_unique<Layers>(), nullptr);
}

void SwapImmediateDisplay() {
  if (!session || !session->standalone || !session->waiting) {
    throw std::logic_error("immediate display is not open");
  }
  const auto visible = session->waiting->index;
  const auto drawing = 1 - visible;
  session->SealDisplayed(drawing);
  Checked(session->gpu.SelectPresentation(session->targets.at(visible), true));
  session->geometry.Begin();
  session->waiting.emplace(drawing, std::make_unique<Layers>(), nullptr);
}

void EndImmediateDisplay() {
  if (session && session->standalone) session->field.Reset();
}

bool DrawImmediate(std::span<const DrawPolygon> draws) {
  if (draws.empty()) return true;
  if (!session || !session->waiting) return false;
  for (const auto& draw : draws) {
    const auto& source = draw.material;
    if (!draw.HasValidCornerCount() || draw.clip || draw.underlay ||
        !ValidFieldBlend(source)) {
      return false;
    }
    if (source.picture) {
      if (!source.textured || source.native_texture || source.solid_blend ||
          source.raw_texture || !source.gouraud || source.dither != false) {
        return false;
      }
      if (source.picture->source == Picture::kDisplayed &&
          !session->painted.at(1 - session->waiting->index)) {
        return false;
      }
    } else if (source.textured != source.native_texture.has_value() ||
               source.textured == source.solid_blend.has_value() ||
               (source.native_texture && !source.native_texture->Validate())) {
      return false;
    }
  }
  for (const auto& draw : draws) {
    session->waiting->layers->Immediate(draw, session->geometry);
  }
  return true;
}

std::expected<void, std::string> FieldText::Reconfigure(NativeExtent pixels) {
  auto& gpu = impl_->gpu;
  if (impl_->building || gpu.FrameOpen()) {
    return std::unexpected("field target replacement requires a closed frame");
  }
  if (!pixels.width || pixels.width % kTarget.width ||
      pixels.height % kTarget.height ||
      pixels.width / kTarget.width != pixels.height / kTarget.height) {
    return std::unexpected("field target needs a whole, uniform scale");
  }
  const auto selected = gpu.Presentation();
  auto& targets = impl_->targets;
  if (!selected ||
      std::ranges::find(targets, selected->target) == targets.end()) {
    return std::unexpected(
        "field target replacement requires a displayed field");
  }
  if (impl_->pixels == pixels) return {};
  const std::size_t index = targets.front() == selected->target ? 0 : 1;
  const NativeTargetDescription description{pixels, kLogical};
  // The other buffer is drawn from its retained plan, not from old pixels.
  // Allocate it first so failure cannot strand a half-resized pair.
  auto next = gpu.CreateTarget(description);
  if (!next) return std::unexpected(next.error());
  if (auto result = gpu.Reconfigure(targets.at(index), description); !result) {
    ReportRelease(gpu.DestroyTarget(*next));
    return result;
  }
  const auto old = std::exchange(targets.at(1 - index), *next);
  impl_->painted.at(1 - index) = false;
  if (old != NativeTargetHandle::kNone) ReportRelease(gpu.DestroyTarget(old));
  impl_->pixels = pixels;
  return {};
}
FieldText* LiveFieldText() noexcept {
  return session ? &session->field : nullptr;
}

void FieldText::BindInterface(const Content::BattleImages& images) {
  if (impl_->building) throw std::logic_error("interface changed mid-frame");
  impl_->art = Checked(InterfaceArt::Create(images));
}

const InterfaceArt& FieldText::Art() const { return impl_->art; }

void FieldText::BindFont(const Content::NativeImage& glyphs,
                         const Content::NativeImage& colors) {
  if (impl_->building) throw std::logic_error("field font changed mid-frame");
  Checked(Content::ValidateImage(glyphs));
  Checked(Content::ValidateImage(colors));
  auto next = std::make_shared<Font>(impl_->gpu);
  auto atlas = glyphs;
  // Only index zero leaves the destination untouched. A nonzero index
  // whose expansion is black still covers the previous picture.
  std::vector<std::uint16_t> coverage(kGlyphPixelExpansion.begin(),
                                      kGlyphPixelExpansion.end());
  coverage.front() = 0;
  constexpr std::uint16_t kCoveredBlack = 0x8000;
  std::replace(coverage.begin() + 1, coverage.end(), std::uint16_t{0},
               kCoveredBlack);
  atlas.palettes = colors.palettes;
  for (std::size_t slot = 0; slot < kPalettes; ++slot) {
    const auto texture =
        next->assets.textures.emplace_back(Checked(impl_->gpu.CreateTexture(
            atlas, static_cast<std::uint32_t>(kPaletteStart + slot))));
    next->rows.at(slot) =
        next->assets.Material({.texture = texture,
                               .blend = BlendMode::kAdd,
                               .shading = NativeShading::kGouraud,
                               .translucent = true});
    next->help.at(slot) = next->assets.Material({.texture = texture});
  }
  atlas.palettes.clear();
  atlas.palettes.push_back(std::move(coverage));
  next->pending_coverage = std::move(atlas);
  impl_->font = std::move(next);
}
void QueueRowGlyphs(const void* boundary, const TextLayout& text, int x, int y,
                    RowFade fade) {
  if (!session) throw std::logic_error("field UI is not bound");
  // Interpolate at texel centres: 8,16,...,96, or the reverse.
  constexpr TextModulation kIn{4, 100};
  constexpr TextModulation kOut{100, 4};
  const auto tint = fade == RowFade::kIn    ? kIn
                    : fade == RowFade::kOut ? kOut
                                            : TextModulation{};
  session->Queue(boundary, {text, x, y, true, tint});
}
void ForEachPendingRow(
    const std::function<void(const TextLayout&, int, int)>& visit) {
  if (!session) throw std::logic_error("field UI is not bound");
  for (const auto& [boundary, operations] : session->pending) {
    for (const auto& operation : operations) {
      if (const auto* run = std::get_if<Run>(&operation); run && run->row) {
        visit(run->layout, run->x, run->y);
      }
    }
  }
}
void QueueInformationGlyphs(const void* boundary, const TextLayout& text, int x,
                            int y, const FontStyle& style) {
  if (!session || style.table_select != 0 ||
      style.palette_offset / kPalettes != 1 ||
      style.color > std::numeric_limits<std::uint8_t>::max()) {
    throw std::runtime_error("invalid field information font binding");
  }
  const auto level = static_cast<std::uint8_t>(style.color);
  session->Queue(boundary, {text, x, y, false, {level, level}});
}
void QueueFieldShade(const void* boundary, std::uint8_t brightness) {
  QueueFieldGradient(boundary, 0, kWidth, brightness, brightness);
}

void QueueFieldGradient(const void* boundary, std::uint32_t x,
                        std::uint32_t width, std::uint8_t left,
                        std::uint8_t right) {
  if (!session) throw std::logic_error("field shading without a session");
  if (!width || x >= kWidth || width > kWidth - x) {
    throw std::invalid_argument("field gradient outside the target");
  }
  session->QueueFeedback(
      boundary, {.x = x, .width = width, .left = left, .right = right});
}

void QueueFieldHistory(const void* boundary,
                       const FramebufferEffectFrame& frame) {
  if (!session) throw std::logic_error("field history without a session");
  session->QueueFeedback(boundary, {.history = frame, .blend = frame.blend});
}

void QueueFieldCapture(const void* start, const void* end,
                       std::span<const CaptureComposite> composites) {
  if (!session || !session->building || !start || !end) {
    throw std::logic_error("field capture without its draw boundaries");
  }
  session->pending[end].push_back(
      CaptureBoundary{false, {composites.begin(), composites.end()}});
  session->pending[start].push_back(CaptureBoundary{true});
}

void VisitFieldTextBoundary(const void* next) {
  if (!session || !session->layers || session->pending.empty()) return;
  auto& pending = session->pending;
  const auto found = pending.find(next);
  if (found == pending.end()) return;
  auto& runs = found->second;
  while (!runs.empty()) {
    session->Visit(runs.back());
    runs.pop_back();
  }
  pending.erase(found);
}

void VisitFieldPolygon(const DrawPolygon& polygon) {
  if (!session || !session->drawing_area ||
      (!polygon.HasValidCornerCount() && !IsFieldLine(polygon))) {
    throw std::logic_error("invalid geometry or missing field target");
  }
  if (!session->layers) {
    session->layers = std::make_unique<Layers>(*session->drawing_area);
  }
  if (polygon.material.picture &&
      polygon.material.picture->source == Picture::kDisplayed &&
      !session->CanSampleDisplayed()) {
    return;
  }
  session->layers->Add(polygon, session->geometry);
}

bool BlendWaitingText(FadingText text) {
  if (text.glyphs.empty() || !text.alpha) return true;
  if (!session || !session->waiting || !session->waiting->font) return false;
  session->waiting->font->PrepareCoverage();
  session->waiting->layers->Add(std::move(text));
  return true;
}

void ReplaceFieldTextOverlay(std::vector<DrawPolygon> draws) {
  if (!session || !session->building) {
    if (!draws.empty()) {
      throw std::logic_error("text overlay without an open field");
    }
    return;
  }
  session->overlay = std::move(draws);
}

void ComposeFieldText(int drawing, ScreenRect area,
                      void (*draw)(std::uint32_t*), std::uint32_t* ordering) {
  if (!session) {
    draw(ordering);
    return;
  }
  struct FrameGuard {
    ~FrameGuard() { session->ClearFrame(); }
  } guard;
  const auto index = static_cast<std::size_t>(drawing);
  session->SealDisplayed(index);
  if (session->painted.at(1 - index)) {
    session->displayed_target = session->targets.at(1 - index);
  }
  session->geometry.Begin();
  session->drawing_area =
      PageSpace::Rect{area.x, area.y, area.width, area.height};
  if (!session->pending.empty()) {
    session->layers = std::make_unique<Layers>(*session->drawing_area);
  }
  draw(ordering);
  for (const auto& glyph : session->overlay) VisitFieldPolygon(glyph);
  session->Finish(index);
}
}  // namespace VS::Render
