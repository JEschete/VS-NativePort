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
#include "Render/GameFont.hpp"
#include "Render/NativeRenderer.hpp"
#include "Render/NativeTextLayout.hpp"
#include "Render/PageSpace.hpp"

namespace VS::Render {
namespace {
constexpr int kWidth = 320;
constexpr int kHeight = 224;
constexpr int kMargin = 8;
constexpr std::size_t kPixels = std::size_t{kWidth} * kHeight;
constexpr std::size_t kPalettes = 4;
constexpr std::size_t kPaletteStart = 8;
constexpr std::size_t kMaxSheetHeight = 16384;
constexpr std::size_t kQuadCorners = 4;
constexpr float kHalfTexel = 0.5f;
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
  NativeRenderer& gpu;
  std::vector<NativeMaterialHandle> materials;
  std::vector<NativeTextureHandle> textures;
};

using Palettes = std::array<NativeMaterialHandle, kPalettes>;
struct Font {
  explicit Font(NativeRenderer& gpu) : assets(gpu, kPalettes, 2 * kPalettes) {}
  Resources assets;
  Palettes rows{};
  Palettes help{};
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

struct Plane {
  std::size_t start;
  std::optional<BlendMode> blend;
};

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

std::array<NativeVertex, kQuadCorners> SheetQuad(std::size_t start) {
  const float v = static_cast<float>(start) / kWidth - kHalfTexel;
  const float right = kWidth - kHalfTexel;
  const float bottom = kHeight - kHalfTexel;
  return {{{-kHalfTexel, -kHalfTexel, -kHalfTexel, v, {}},
           {right, -kHalfTexel, right, v, {}},
           {-kHalfTexel, bottom, -kHalfTexel, v + kHeight, {}},
           {right, bottom, right, v + kHeight, {}}}};
}

// Software drawing is input only. Save the underlay once where a native
// glyph can land. Later overlapping fragments must blend with the glyph,
// not with the software background, even when their RGB did not change.
class Layers final : public PageSpace::FragmentObserver {
 public:
  explicit Layers(PageSpace::Rect area) : area_(area), sheet_(kPixels) {
    if (area.w != kWidth || area.h != kHeight) {
      throw std::runtime_error("field UI requires the base field extent");
    }
    draws_.emplace_back(Plane{0, {}});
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
          if (!under) under = Opaque(pages.At(area_.x + px, area_.y + py));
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

  void Observe(int x, int y, std::uint16_t source,
               std::optional<BlendMode> blend) override {
    x -= area_.x;
    y -= area_.y;
    if (x < 0 || y < 0 || x >= kWidth || y >= kHeight) return;
    const auto at = PixelIndex(x, y);
    if (!sheet_[at]) return;
    auto* plane = std::get_if<Plane>(&draws_.back());
    if (!plane || plane->blend != blend ||
        (blend && sheet_[plane->start + at])) {
      if (sheet_.size() + kPixels > kWidth * kMaxSheetHeight) {
        throw std::runtime_error("field UI exceeds the ordered layer extent");
      }
      draws_.emplace_back(Plane{sheet_.size(), blend});
      plane = &std::get<Plane>(draws_.back());
      sheet_.resize(sheet_.size() + kPixels);
    }
    sheet_[plane->start + at] = Opaque(source);
  }

  void Draw(NativeRenderer& gpu, NativeTargetHandle target, const Font& font) {
    for (int y = 0; y < kHeight; ++y) {
      for (int x = 0; x < kWidth; ++x) {
        auto& pixel = sheet_[PixelIndex(x, y)];
        if (!pixel) pixel = Opaque(GamePages().At(area_.x + x, area_.y + y));
      }
    }
    Resources assets(gpu, 1, draws_.size());
    const NativeExtent size{kWidth,
                            static_cast<std::uint32_t>(sheet_.size() / kWidth)};
    const auto texture = assets.textures.emplace_back(
        Checked(gpu.CreateTexture({size, sheet_, {}})));
    std::vector<NativeMaterialHandle> planes;
    for (const auto& draw : draws_) {
      if (const auto* layer = std::get_if<Plane>(&draw)) {
        planes.push_back(assets.Material(
            {.texture = texture,
             .blend = layer->blend.value_or(BlendMode::kAverage),
             .blend_coverage = NativeBlendCoverage::kAll,
             .translucent = layer->blend.has_value(),
             .raw_texture = true}));
      }
    }
    Checked(gpu.BeginFrame(target, {.viewport = kView, .clip = kView}));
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
        Checked(gpu.Submit(planes.at(next++), SheetQuad(layer->start), key));
      } else {
        const auto& run = std::get<Run>(draw);
        Checked(gpu.SubmitText(run.layout, run.x, run.y,
                               run.row ? font.rows : font.help, key,
                               run.modulation));
      }
      ++key.sequence;
    }
    Checked(gpu.EndFrame());
  }

 private:
  PageSpace::Rect area_;
  std::vector<std::uint32_t> sheet_;
  std::vector<std::variant<Run, Plane>> draws_;
};

FieldText::Impl* session = nullptr;
}  // namespace

struct FieldText::Impl {
  Impl(FieldText& owner, NativeRenderer& renderer)
      : field(owner), gpu(renderer) {}
  FieldText& field;
  NativeRenderer& gpu;
  std::shared_ptr<Font> font;
  std::array<NativeTargetHandle, 2> targets{};
  struct WaitingBuffer {
    std::size_t index;
    std::unique_ptr<Layers> layers;
    std::shared_ptr<const Font> font;
  };
  std::optional<WaitingBuffer> waiting;
  std::unordered_map<const void*, std::vector<Run>> pending;
  std::unique_ptr<Layers> layers;
  bool building = false;

  void Queue(const void* boundary, Run run) {
    if (run.layout.glyphs.empty()) return;
    if (!building || !font || !boundary) {
      throw std::runtime_error("field UI text without a frame, font or layer");
    }
    pending[boundary].push_back(std::move(run));
  }

  void ClearFrame() {
    if (layers) GamePages().ObserveFragments(nullptr);
    pending.clear();
    layers.reset();
    building = false;
  }

  void ReleaseTargets() {
    if (waiting) {
      GamePages().ObserveFragments(nullptr);
      waiting.reset();
    }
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
  bool SealDisplayed(std::size_t drawing) {
    if (!waiting) return false;
    GamePages().ObserveFragments(nullptr);
    auto buffer = std::move(*waiting);
    waiting.reset();
    if (buffer.index == drawing) return false;
    auto& target = targets.at(buffer.index);
    if (target == NativeTargetHandle::kNone) {
      target = Checked(gpu.CreateTarget({kTarget, kLogical}));
    }
    buffer.layers->Draw(gpu, target, *buffer.font);
    return true;
  }

  void Finish(std::size_t index, bool displayed) {
    if (!pending.empty()) {
      throw std::runtime_error("field UI draw order was not visited");
    }
    if (displayed) {
      Checked(gpu.SelectPresentation(targets.at(1 - index),
                                     GamePages().DisplayState().enabled));
    } else if (!layers) {
      ReleaseTargets();
    } else if (const auto previous = gpu.Presentation();
               previous && previous->target == targets.at(index)) {
      gpu.ClearPresentation();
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
void FieldText::Begin() {
  impl_->ClearFrame();
  impl_->building = true;
}
FieldText* LiveFieldText() noexcept {
  return session ? &session->field : nullptr;
}

void FieldText::BindFont(const Content::NativeImage& glyphs,
                         const Content::NativeImage& colors) {
  if (impl_->building) throw std::logic_error("field font changed mid-frame");
  Checked(Content::ValidateImage(glyphs));
  Checked(Content::ValidateImage(colors));
  auto next = std::make_shared<Font>(impl_->gpu);
  auto atlas = glyphs;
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
void VisitFieldTextBoundary(const void* next) {
  if (!session || !session->layers || session->pending.empty()) return;
  auto& pending = session->pending;
  const auto found = pending.find(next);
  if (found == pending.end()) return;
  auto& runs = found->second;
  while (!runs.empty()) {
    session->layers->Add(std::move(runs.back()));
    runs.pop_back();
  }
  pending.erase(found);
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
  const bool displayed = session->SealDisplayed(index);
  if (!session->pending.empty()) {
    session->layers = std::make_unique<Layers>(
        PageSpace::Rect{area.x, area.y, area.width, area.height});
  }
  draw(ordering);
  session->Finish(index, displayed);
}
}  // namespace VS::Render
