#include "Render/FieldTextLive.hpp"

#include <SDL3/SDL_log.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <limits>
#include <map>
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
#include "Input/Pad.hpp"
#include "Platform/LogicalTicks.hpp"
#include "Render/DrawList.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/FieldGeometry.hpp"
#include "Render/FrameCapture.hpp"
#include "Render/FrameProjection.hpp"
#include "Render/GameFont.hpp"
#include "Render/ImmediateDisplay.hpp"
#include "Render/InterfaceArt.hpp"
#include "Render/ModelGeometryLive.hpp"
#include "Render/NativeRenderer.hpp"
#include "Render/NativeTextLayout.hpp"
#include "Render/RoomDraw.hpp"
#include "Render/ScreenOverlay.hpp"
#include "Render/Text/VariableFont.hpp"
#include "Render/TextBoxText.hpp"

namespace VS::Render {
namespace {
constexpr int kWidth = 320;
constexpr int kHeight = 224;
constexpr int kMargin = 8;
constexpr unsigned kSceneFeather = 16;
constexpr std::size_t kPalettes = 4;
constexpr std::size_t kPaletteStart = 8;
constexpr std::uint32_t kOpaqueBlack = 0xFF000000U;
constexpr NativeExtent kLogical{kWidth, kHeight};
constexpr NativeExtent kTarget{kWidth, kHeight + 2 * kMargin};

template <class T>
T Checked(std::expected<T, std::string> result) {
  if (!result) throw std::runtime_error(result.error());
  return *std::move(result);
}

void Checked(std::expected<void, std::string> result) {
  if (!result) throw std::runtime_error(result.error());
}

unsigned TargetScale(const NativeRenderer& gpu, NativeTargetHandle target) {
  return Checked(gpu.Describe(target)).pixels.height / kTarget.height;
}

NativeRect FieldView(unsigned side) {
  return {0, kMargin, kWidth + 2 * side, kHeight};
}

NativeRect ViewOf(const NativeRenderer& gpu, NativeTargetHandle target) {
  const auto description = Checked(gpu.Describe(target));
  const auto scale = description.pixels.height / kTarget.height;
  return {0, kMargin * scale, description.pixels.width, kHeight * scale};
}

NativeRect Physical(NativeRect rect, unsigned scale) {
  return {rect.x * scale, rect.y * scale, rect.width * scale,
          rect.height * scale};
}

NativeRect InterfaceClip(NativeRect clip, NativeRect view, unsigned width) {
  if (!width) throw std::invalid_argument("empty field for interface clip");
  const auto left = clip.x * view.width / width;
  const auto top = (clip.y - kMargin) * view.height / kHeight;
  const auto right = ((clip.x + clip.width) * view.width + width - 1) / width;
  const auto bottom =
      ((clip.y - kMargin + clip.height) * view.height + kHeight - 1) / kHeight;
  return {view.x + left, view.y + top, right - left, bottom - top};
}

NativeQuad CaptureUVs(NativeQuad vertices, unsigned scale, unsigned side = 0) {
  for (auto& vertex : vertices) {
    vertex.u =
        (vertex.u + static_cast<float>(side)) * static_cast<float>(scale);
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
    material.texture = textures.emplace_back(
        Checked(gpu.Capture(source, ViewOf(gpu, source))));
    const auto binding = Material(material);
    const auto view = ViewOf(gpu, target);
    Checked(gpu.BeginFrame(target, {.clear = std::nullopt,
                                    .viewport = view,
                                    .clip = view,
                                    .dither_origin_x = dither_origin_x}));
    return binding;
  }
  NativeRenderer& gpu;
  unsigned dither_origin_x = 0;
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

using PromptLabels = std::array<std::string_view, Input::kActionCount>;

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

std::uint32_t Opaque(std::uint16_t word) {
  const auto color = Content::ColorOfWord(word);
  return kOpaqueBlack | static_cast<std::uint32_t>(color.red) |
         (static_cast<std::uint32_t>(color.green)
          << Content::kEditorChannelBits) |
         (static_cast<std::uint32_t>(color.blue)
          << (2 * Content::kEditorChannelBits));
}

struct LoadingPicture {
  NativeScene scene;
  NativeTargetHandle target;
  ScreenRect area;
  std::vector<std::uint16_t> source;
  unsigned side;
  bool black;

  LoadingPicture(NativeRenderer& gpu, ScreenRect rect,
                 std::span<const std::uint16_t> pixels, unsigned margin,
                 bool blank = false)
      : scene(gpu),
        target(scene.Target({{FieldView(margin).width, kTarget.height},
                             {FieldView(margin).width, kHeight}})),
        area(rect),
        source(pixels.begin(), pixels.end()),
        side(margin),
        black(blank) {
    if (black) {
      scene.Begin(target, {});
      scene.Finish();
      return;
    }
    const NativeExtent size{static_cast<unsigned>(area.width),
                            static_cast<unsigned>(area.height)};
    std::vector<std::uint32_t> rgba(pixels.size());
    std::ranges::transform(pixels, rgba.begin(), Opaque);
    const auto texture = scene.Texture({size, rgba, {}});
    const auto material =
        scene.Material({.texture = texture, .raw_texture = true});
    const auto vertices = SpriteVertices({0, 0, size.width, size.height},
                                         area.x + static_cast<int>(side),
                                         area.y, TextModulation::kNeutral);
    scene.Begin(target, {.viewport = FieldView(side), .clip = FieldView(side)});
    scene.Draw(material, vertices, {});
    scene.Finish();
  }
};

// A pending frame can still reference the old pair when the player changes
// aspect. Keep it alive until that frame is no longer being displayed.
struct WideTargets {
  NativeScene owner;
  unsigned side;
  std::array<NativeTargetHandle, 2> targets;
  NativeTargetHandle intermediate = NativeTargetHandle::kNone;

  WideTargets(NativeRenderer& gpu, unsigned margin, bool interpolate)
      : owner(gpu), side(margin) {
    const auto width = FieldView(side).width;
    const NativeTargetDescription shape{{width, kTarget.height},
                                        {width, kHeight}};
    for (auto& target : targets) target = owner.Target(shape);
    if (interpolate) intermediate = owner.Target(shape);
  }
};

struct MotionPosition {
  float x, y, depth;
  friend bool operator==(const MotionPosition&,
                         const MotionPosition&) = default;
};

struct ActorAnchor {
  std::uint32_t generation;
  Core::Math::Position3 position;
};

struct RoomMotion {
  RoomCamera camera;
  Core::Math::PerspectiveProjection projection;
  std::vector<RoomGroupState> groups;
  std::vector<ActorAnchor> anchors;

  Core::Math::PerspectiveVertex ProjectAnchor(
      Core::Math::Position3 position) const {
    return Core::Math::ProjectVertex(
        {camera.view.rotation, camera.view.translation}, projection, position);
  }

  // Reproject a corner that left the next draw list through culling or
  // subdivision, so it follows its neighbours instead of stretching the face.
  std::optional<MotionPosition> Project(std::size_t group, RoomPosition p,
                                        int side, bool stable) const {
    const auto view = RoomGroupView(groups.at(group - 1), camera);
    const auto vertex = Core::Math::ProjectVertex(
        {view.rotation, view.translation}, projection, {p.x, p.y, p.z});
    if (!vertex.projectable) return std::nullopt;
    const auto detail = stable ? ProjectedDetail(vertex) : ProjectionDetail{};
    return MotionPosition{
        static_cast<float>(vertex.screen_x + side) + detail.dx,
        static_cast<float>(vertex.screen_y) + detail.dy, detail.depth};
  }
};

struct MotionScene {
  int zone, room, mode, fields;
  Camera camera;
  RoomMotion geometry;

  bool FollowsAnchor(const MotionScene& before, std::uint64_t key, float dx,
                     float dy, float limit) const {
    constexpr auto kVertexBits = std::numeric_limits<std::uint32_t>::digits;
    const auto id = static_cast<std::uint32_t>(key >> kVertexBits);
    const auto old = std::ranges::find(before.geometry.anchors, id,
                                       &ActorAnchor::generation);
    const auto current =
        std::ranges::find(geometry.anchors, id, &ActorAnchor::generation);
    if (old == before.geometry.anchors.end() ||
        current == geometry.anchors.end() ||
        old->position != current->position) {
      return false;
    }
    const auto a = before.geometry.ProjectAnchor(old->position);
    const auto b = geometry.ProjectAnchor(current->position);
    return a.projectable && b.projectable &&
           std::abs(dx - static_cast<float>(b.screen_x - a.screen_x)) <=
               limit &&
           std::abs(dy - static_cast<float>(b.screen_y - a.screen_y)) <= limit;
  }

  bool TurningFrom(const MotionScene& before) const {
    return (camera.angles.vy != before.camera.angles.vy ||
            camera.angles.vx != before.camera.angles.vx) &&
           geometry.camera.view.rotation !=
               before.geometry.camera.view.rotation &&
           geometry.projection == before.geometry.projection;
  }

  bool Continues(const MotionScene& before) const {
    constexpr int kCutDistance = 512;
    constexpr int kCameraUnit = 4096;
    constexpr int kCutRoll = 512;
    const auto near = [](const auto& a, const auto& b) {
      constexpr int kLimit = kCutDistance * kCameraUnit;
      return std::abs(std::int64_t{a.vx} - b.vx) < kLimit &&
             std::abs(std::int64_t{a.vy} - b.vy) < kLimit &&
             std::abs(std::int64_t{a.vz} - b.vz) < kLimit;
    };
    return zone == before.zone && room == before.room && mode == before.mode &&
           fields == before.fields &&
           near(camera.position, before.camera.position) &&
           near(camera.look_at, before.camera.look_at) &&
           std::abs(std::int64_t{camera.angles.vz} - before.camera.angles.vz) <
               kCutRoll &&
           std::abs(std::int64_t{camera.far_clip} - before.camera.far_clip) <
               kCutDistance;
  }
};

struct Geometry {
  NativeMaterialHandle material;
  NativeQuad vertices;
  std::size_t count;
  NativeRect clip;
  OverlaySpace space = OverlaySpace::kScene;
  std::optional<Picture> picture = std::nullopt;
  bool average_picture = false;
  NativeSurface surface = NativeSurface::kArtwork;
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
                 unsigned scale, unsigned side) {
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
    // Continue the outer strips along the same transformed horizontal axis.
    // Their original sample positions and all interior seams stay fixed.
    if (side && (i == 0 || i == frame.strips.size() - 1)) {
      const bool left = i == 0;
      const float extent = static_cast<float>(side);
      const float factor = extent / kStrip;
      for (const auto row : {0U, 2U}) {
        auto& edge = vertices.at(row + (left ? 0 : 1));
        const auto& inner = vertices.at(row + (left ? 1 : 0));
        edge.x += (edge.x - inner.x) * factor;
        edge.y += (edge.y - inner.y) * factor;
        edge.u += left ? -extent : extent;
      }
    }
    for (auto& vertex : vertices) vertex.x += static_cast<float>(side);
    Checked(gpu.Submit(material, CaptureUVs(vertices, scale, side), key));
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
                  NativeSortKey key, unsigned side) {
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
    DrawHistory(gpu, material, *feedback.history, key, scale, side);
  } else if (!feedback.rows.empty()) {
    // Panel dimming must sample the same pixels that it darkens. The
    // snapshot starts at the active field, not at the target's top border.
    const auto logical = FieldView(side);
    const auto field = Physical(logical, scale);
    const auto ui = gpu.InterfaceViewport(field);
    if (ui != field) Checked(gpu.SetDrawViewport(ui));
    for (auto it = feedback.rows.rbegin(); it != feedback.rows.rend(); ++it) {
      auto row = *it;
      for (auto& vertex : row) {
        vertex.x += static_cast<float>(side);
        vertex.u = static_cast<float>(ui.x - field.x) +
                   (vertex.u + static_cast<float>(side)) *
                       static_cast<float>(ui.width) /
                       static_cast<float>(logical.width);
        vertex.v = static_cast<float>(ui.y - field.y) +
                   vertex.v * static_cast<float>(ui.height) / kHeight;
      }
      Checked(gpu.Submit(material, row, key));
    }
    if (ui != field) Checked(gpu.SetDrawViewport(field));
  } else {
    const auto x = feedback.x == 0 ? 0 : feedback.x + side;
    const auto end = feedback.x + feedback.width;
    const auto right = end == kWidth ? FieldView(side).width : end + side;
    auto vertices = SpriteVertices({x, 0, right - x, kHeight},
                                   static_cast<int>(x), 0, feedback.left);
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

// Shade only the outer bands of the completed picture. The same mask belongs
// to its interpolated samples, not to the next frame being built.
void Feather(Resources& assets, NativeTargetHandle target, unsigned side,
             unsigned inset, unsigned feather, NativeSortKey key) {
  if (!inset) return;
  const auto width = FieldView(side).width;
  const auto scale = TargetScale(assets.gpu, target);
  const auto fade =
      assets.Snapshot(target, target, {.shading = NativeShading::kGouraud});
  const auto band = [&](unsigned x, unsigned size, std::uint8_t left,
                        std::uint8_t right) {
    if (!size) return;
    auto rect =
        SpriteVertices({x, 0, size, kHeight}, static_cast<int>(x), 0, left);
    rect[1].color = rect.back().color = {right, right, right};
    Checked(assets.gpu.Submit(fade, CaptureUVs(rect, scale), key));
    ++key.sequence;
  };
  const auto solid = inset > feather ? inset - feather : 0U;
  const auto soft = inset - solid;
  band(0, solid, 0, 0);
  band(solid, soft, 0, TextModulation::kNeutral);
  band(width - inset, soft, TextModulation::kNeutral, 0);
  band(width - solid, solid, 0, 0);
}

class Layers {
 public:
  struct Point {
    std::uint64_t key;
    std::size_t draw, corner;
  };

  struct Step {
    Point point;
    float x, y, depth, next_x, next_y, next_depth;
  };

  bool PairWith(const Layers& next, const MotionScene& from,
                const MotionScene& to) {
    // Visibility and ordering can change. Only join the same projected
    // vertex of the same room group or model generation across both plans.
    std::unordered_map<std::uint64_t, MotionPosition> positions;
    positions.reserve(next.points_.size());
    for (const auto& point : next.points_) {
      const auto& v = std::get<Geometry>(next.draws_.at(point.draw))
                          .vertices.at(point.corner);
      const MotionPosition position{v.x, v.y, v.view_depth};
      const auto [it, inserted] = positions.try_emplace(point.key, position);
      if (!inserted && it->second != position) return false;
    }
    constexpr float kTeleportPixels = 32;
    const bool turning = to.TurningFrom(from);
    for (const auto& point : points_) {
      const auto& v =
          std::get<Geometry>(draws_.at(point.draw)).vertices.at(point.corner);
      // Stationary room geometry can be reprojected even after culling.
      const auto group = turning ? RoomMotionGroup(point.key) : 0;
      const bool scenery =
          group != 0 && group <= from.geometry.groups.size() &&
          group <= to.geometry.groups.size() &&
          from.geometry.groups[group - 1] == to.geometry.groups[group - 1];
      auto match = positions.find(point.key);
      if (match == positions.end()) {
        if (!scenery) continue;
        const auto projected =
            to.geometry.Project(group, RoomMotionPosition(point.key),
                                static_cast<int>(side_), v.view_depth != 0);
        if (!projected) continue;
        match = positions.emplace(point.key, *projected).first;
      }
      const auto [x, y, depth] = match->second;
      if (!scenery && (depth == 0) != (v.view_depth == 0)) return false;
      const float dx = x - v.x, dy = y - v.y;
      // During a turn, measure a stationary actor's residual motion relative
      // to its projected root. Shadows can move far even outside the view.
      if (!scenery &&
          (std::abs(dx) > kTeleportPixels || std::abs(dy) > kTeleportPixels) &&
          !(turning &&
            to.FollowsAnchor(from, point.key, dx, dy, kTeleportPixels))) {
        return false;
      }
      if (x != v.x || y != v.y || depth != v.view_depth) {
        steps_.push_back(
            {point, v.x, v.y, v.view_depth, x, y,
             depth == 0 || v.view_depth == 0 ? v.view_depth : depth});
      }
    }
    return !steps_.empty();
  }

  void Pose(float progress) {
    for (const auto& step : steps_) {
      const auto& point = step.point;
      auto& v =
          std::get<Geometry>(draws_.at(point.draw)).vertices.at(point.corner);
      v.x = std::lerp(step.x, step.next_x, progress);
      v.y = std::lerp(step.y, step.next_y, progress);
      v.view_depth = std::lerp(step.depth, step.next_depth, progress);
    }
  }

  explicit Layers(unsigned side = 0, bool isolated = false)
      : side_(side), isolated_(isolated) {}

  void Add(Run run) {
    run.x += static_cast<int>(side_);
    run.ClipFade(0, kHeight);
    for (auto& glyph : run.layout.glyphs) {
      const int x = run.x + static_cast<int>(glyph.x);
      const int y = run.y + static_cast<int>(glyph.y);
      const int x0 = std::max(0, x);
      const int y0 = std::max(0, y);
      const int x1 = std::min(static_cast<int>(FieldView(side_).width),
                              x + glyph.source.width);
      const int y1 = std::min(kHeight, y + glyph.source.height);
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
    }
    std::erase_if(run.layout.glyphs,
                  [](const auto& g) { return g.width == 0; });
    if (run.layout.glyphs.empty()) return;
    std::ranges::reverse(run.layout.glyphs);
    draws_.emplace_back(std::move(run));
  }

  void Add(FadingText text) {
    for (auto& glyph : text.glyphs) {
      glyph.position.x =
          static_cast<std::int16_t>(glyph.position.x + static_cast<int>(side_));
    }
    draws_.emplace_back(std::move(text));
  }

  void Add(Feedback feedback) { draws_.emplace_back(std::move(feedback)); }
  void SetInset(unsigned step, unsigned feather) {
    feather_ = feather;
    inset_ = (side_ + feather) * step / kSweepSteps;
  }

  static constexpr unsigned kSweepSteps = 12;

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

  void Add(const DrawPolygon& polygon, FieldGeometry& assets, Dithering mode,
           OverlaySpace space) {
    if (polygon.material.picture &&
        polygon.material.picture->source == Picture::kShadeRow) {
      AddShadeRow(polygon);
      return;
    }
    const auto area = FieldDrawArea(polygon);
    if (area.width <= 0 || area.height <= 0) return;
    if (polygon.underlay) Shade(*polygon.underlay);
    const bool dither = FieldDither(polygon.material, mode == Dithering::kOn);
    Append(
        polygon, assets, dither,
        {static_cast<unsigned>(area.x + static_cast<int>(side_)),
         static_cast<unsigned>(area.y + kMargin),
         static_cast<unsigned>(area.width), static_cast<unsigned>(area.height)},
        space);
  }

  void Immediate(const DrawPolygon& polygon, FieldGeometry& assets) {
    if (polygon.material.picture &&
        polygon.material.picture->source == Picture::kShadeRow) {
      AddShadeRow(polygon);
      return;
    }
    Append(polygon, assets, FieldDither(polygon.material, false),
           FieldView(side_), OverlaySpace::kInterface);
  }

  void Append(const DrawPolygon& polygon, FieldGeometry& assets, bool dither,
              NativeRect clip, OverlaySpace space) {
    const auto& source = polygon.material;
    Geometry draw{.material = source.picture ? NativeMaterialHandle::kNone
                                             : assets.Bind(source, dither),
                  .vertices = {},
                  .count = polygon.corner_count,
                  .clip = clip,
                  .space = source.picture ? OverlaySpace::kScene : space,
                  .average_picture = source.semi_transparent};
    if (space == OverlaySpace::kScene && source.textured && !source.picture &&
        polygon.motion.front() != 0) {
      draw.surface = RoomMotionGroup(polygon.motion.front()) != 0
                         ? NativeSurface::kRoom
                         : NativeSurface::kModel;
    }
    if (source.picture) draw.picture = source.picture->source;
    const int origin = source.picture ? source.picture->origin_x : 0;
    // A resized atlas cell names exclusive right/bottom edges, as in GlyphQuad.
    constexpr float kHalfTexel = 0.5f;
    const float bias = polygon.fitted_sprite ? kHalfTexel : 0.0f;
    for (std::size_t i = 0; i < draw.count; ++i) {
      const auto& v = polygon.corners.at(i);
      auto detail = polygon.projection.at(i);
      // Compact interface text has fractional placement but no camera depth.
      if (detail.depth != 0 && !assets.stable_textures) detail = {};
      draw.vertices.at(i) = {
          static_cast<float>(ScreenCoordinate(v.x) + static_cast<int>(side_)) +
              detail.dx,
          static_cast<float>(ScreenCoordinate(v.y)) + detail.dy,
          static_cast<float>(v.u + origin) - bias,
          static_cast<float>(v.v) - bias,
          {v.red, v.green, v.blue},
          detail.depth};
    }
    const auto vertices = std::span(draw.vertices);
    const bool line = IsFieldLine(polygon);
    const bool first = WithinProjectionRange(
        vertices.first(line ? kFieldLineEndpoints : kDrawTriangleCorners));
    const bool second =
        draw.count == kDrawQuadCorners &&
        WithinProjectionRange(vertices.last<kDrawTriangleCorners>());
    if (!first && !second) return;
    if (!first) {
      if (!source.gouraud) draw.vertices[1].color = draw.vertices[0].color;
      std::shift_left(draw.vertices.begin(), draw.vertices.end(), 1);
    }
    if (!line && !(first && second)) draw.count = kDrawTriangleCorners;
    if (assets.Tracking() && space == OverlaySpace::kScene && !source.picture) {
      for (std::size_t i = 0; i < draw.count; ++i) {
        const auto key = polygon.motion.at(first ? i : i + 1);
        if (key != 0) points_.push_back({key, draws_.size(), i});
      }
    }
    draws_.emplace_back(draw);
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
    auto history = NativeTextureHandle::kNone;
    for (const auto& draw : draws_) {
      if (const auto* text = std::get_if<FadingText>(&draw)) {
        if (!font) throw std::logic_error("text fade has no bound coverage");
        result.overlays.push_back(
            assets.Material({.texture = font->coverage,
                             .blend_coverage = NativeBlendCoverage::kAll,
                             .translucent = true,
                             .raw_texture = true,
                             .opacity = text->alpha,
                             .variable_glyph = true}));
      } else if (const auto* item = std::get_if<Geometry>(&draw);
                 item && item->picture == Picture::kDisplayed) {
        auto& material =
            item->average_picture ? result.averaged : result.displayed;
        if (material != NativeMaterialHandle::kNone) continue;
        if (history == NativeTextureHandle::kNone) {
          result.displayed_scale = TargetScale(gpu, previous);
          history = assets.textures.emplace_back(
              Checked(gpu.Capture(previous, ViewOf(gpu, previous))));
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
    Resources assets(gpu, 2, draws_.size());
    const auto materials = PrepareMaterials(assets, previous, font);
    const auto scale = TargetScale(gpu, target);
    const auto logical = FieldView(side_);
    const auto view = Physical(logical, scale);
    const auto interface_view = gpu.InterfaceViewport(view);
    assets.dither_origin_x = side_ * scale;
    Checked(
        gpu.BeginFrame(target, {.viewport = view,
                                .clip = view,
                                .transparent_clear = isolated_,
                                .dither_origin_x = assets.dither_origin_x}));
    struct FrameGuard {
      NativeRenderer& renderer;
      ~FrameGuard() {
        if (renderer.FrameOpen()) renderer.AbortFrame();
      }
    } guard{gpu};
    std::size_t next = 0;
    NativeSortKey key;
    auto active_view = view;
    bool scene_pending = false;
    for (const auto& draw : draws_) {
      const auto* geometry = std::get_if<Geometry>(&draw);
      const bool ui = geometry ? geometry->space == OverlaySpace::kInterface
                               : !std::holds_alternative<Feedback>(draw);
      if (ui && scene_pending && gpu.Antialiasing()) {
        Checked(gpu.EndFrame());
        Checked(gpu.BeginFrame(target,
                               {.clear = std::nullopt,
                                .viewport = view,
                                .clip = view,
                                .dither_origin_x = assets.dither_origin_x}));
        active_view = view;
        scene_pending = false;
      }
      const auto next_view = ui ? interface_view : view;
      if (next_view != active_view) {
        Checked(gpu.SetDrawViewport(next_view));
        active_view = next_view;
      }
      if (const auto* text = std::get_if<FadingText>(&draw)) {
        DrawFadingText(gpu, materials.overlays.at(next++), *text, key);
      } else if (const auto* feedback = std::get_if<Feedback>(&draw)) {
        DrawFeedback(assets, target, previous, *feedback, key, side_);
      } else if (const auto* item = geometry) {
        const auto clip =
            ui ? InterfaceClip(item->clip, interface_view, logical.width)
               : Physical(item->clip, scale);
        if (item->picture == Picture::kActive) {
          const auto material =
              assets.Snapshot(target, target,
                              {.blend = BlendMode::kAverage,
                               .blend_coverage = NativeBlendCoverage::kAll,
                               .shading = NativeShading::kGouraud,
                               .translucent = item->average_picture});
          const auto vertices = CaptureUVs(item->vertices, scale, side_);
          Checked(gpu.Submit(material, std::span(vertices).first(item->count),
                             key, clip));
        } else if (item->picture == Picture::kDisplayed) {
          const auto vertices =
              CaptureUVs(item->vertices, materials.displayed_scale, side_);
          Checked(gpu.Submit(
              item->average_picture ? materials.averaged : materials.displayed,
              std::span(vertices).first(item->count), key, clip));
        } else {
          Checked(gpu.Submit(item->material,
                             std::span(item->vertices).first(item->count), key,
                             clip, item->surface));
          scene_pending |= item->surface != NativeSurface::kArtwork;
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
    Feather(assets, target, side_, inset_, feather_, key);
    Checked(gpu.EndFrame());
  }

  void Composite(NativeRenderer& gpu, Layers& source,
                 NativeTargetHandle previous, const Font* font,
                 std::span<const CaptureComposite> composites) {
    NativeScene temporary(gpu);
    const auto view = FieldView(side_);
    const auto target =
        temporary.Target({{view.width, kTarget.height}, {view.width, kHeight}});
    source.Draw(gpu, target, previous, font);
    auto& resources =
        captures_.emplace_back(std::make_unique<NativeScene>(gpu));
    const auto scale = TargetScale(gpu, target);
    const auto texture = resources->Capture(target, Physical(view, scale));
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
          material,
          CaptureUVs(SpriteVertices(sample, rect.x + static_cast<int>(side_),
                                    rect.y, item.brightness),
                     scale, side_),
          kSceneQuadCorners, view});
    }
  }

 private:
  std::vector<Point> points_;
  std::vector<Step> steps_;
  std::vector<std::variant<Run, Geometry, Feedback, FadingText>> draws_;
  std::vector<std::unique_ptr<NativeScene>> captures_;
  unsigned side_ = 0;
  unsigned inset_ = 0;
  unsigned feather_ = 0;
  bool isolated_ = false;
};

FieldText::Impl* session = nullptr;
}  // namespace

struct FieldText::Impl {
  Impl(FieldText& owner, NativeRenderer& renderer)
      : field(owner), gpu(renderer) {}
  struct WaitingBuffer {
    std::size_t index;
    std::unique_ptr<Layers> layers;
    std::shared_ptr<Font> font;
    std::optional<MotionScene> scene{};
    std::shared_ptr<WideTargets> wide{};
  };
  using Operation = std::variant<Run, Feedback, CaptureBoundary>;
  FieldText& field;
  NativeRenderer& gpu;
  std::unique_ptr<LoadingPicture> loading;
  std::unique_ptr<Layers> layers;
  std::unique_ptr<Layers> outer;
  NativeTargetHandle displayed_target = NativeTargetHandle::kNone;
  std::shared_ptr<Font> font;
  std::array<NativeTargetHandle, 2> targets{};
  std::shared_ptr<WideTargets> requested, at_begin, frame, active;
  bool authored = false;
  bool sharp_edges = false;
  bool black_room_loading = false;
  std::optional<unsigned> sweep;
  unsigned Side() const { return frame ? frame->side : 0; }
  auto& Targets() { return active ? active->targets : targets; }
  NativeTargetHandle Intermediate() const {
    return active ? active->intermediate : intermediate;
  }
  std::map<std::size_t, std::vector<Operation>, std::greater<>> pending;
  FieldGeometry geometry{gpu};
  std::vector<DrawPolygon> overlay;
  std::optional<WaitingBuffer> waiting;
  std::optional<WaitingBuffer> displayed;
  std::optional<MotionScene> scene;
  RoomMotion room_motion;
  NativeTargetHandle intermediate = NativeTargetHandle::kNone;
  std::uint32_t swap_tick = 0;
  std::uint64_t epoch = 0;
  NativeRect interface_view{};
  InterfaceArt art;
  std::optional<InterfaceArt> original_art;
  std::shared_ptr<Font> original_font;
  PromptLabels labels{};
  std::optional<Content::NativeImage> glyph_sheet;
  void RefreshPrompts();
  NativeExtent pixels = kTarget;
  bool visible = true;
  bool standalone = false;
  bool reported_missing_history = false;
  bool building = false;
  std::optional<Dithering> composing;
  std::array<bool, 2> painted{};

  void Queue(std::size_t boundary, Run run) {
    if (run.layout.glyphs.empty()) return;
    if (!building || !font) {
      throw std::runtime_error("field UI text without a frame, font or layer");
    }
    pending[boundary].push_back(std::move(run));
  }

  void QueueFeedback(std::size_t boundary, Feedback feedback) {
    if (!building) {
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
      feedback->dither =
          composing == Dithering::kOn && feedback->history &&
          feedback->history->layout == FramebufferEffectLayout::kTransformed;
      layers->Add(std::move(*feedback));
    } else if (const auto& boundary = std::get<CaptureBoundary>(op);
               boundary.start) {
      if (outer || !composing) {
        throw std::logic_error("nested field capture");
      }
      auto next = std::make_unique<Layers>(Side(), true);
      outer = std::move(layers);
      layers = std::move(next);
    } else {
      if (!outer) throw std::logic_error("field capture end without start");
      outer->Composite(gpu, *layers, displayed_target, font.get(),
                       boundary.composites);
      layers = std::move(outer);
    }
  }

  void ClearFrame() {
    authored = false;
    at_begin.reset();
    frame.reset();
    scene.reset();
    room_motion.groups.clear();
    room_motion.anchors.clear();
    pending.clear();
    overlay.clear();
    composing.reset();
    displayed_target = NativeTargetHandle::kNone;
    reported_missing_history = false;
    layers.reset();
    outer.reset();
    building = false;
  }

  void ReleaseTargets() {
    displayed.reset();
    const auto selected = gpu.Presentation();
    if (selected && std::ranges::contains(Targets(), selected->target)) {
      gpu.ClearPresentation();
    }
    active.reset();
    standalone = false;
    painted = {};
    if (waiting) {
      waiting.reset();
    }
    geometry.Reset();
    for (auto& target : targets) {
      if (target != NativeTargetHandle::kNone) {
        ReportRelease(gpu.DestroyTarget(target));
        target = NativeTargetHandle::kNone;
      }
    }
  }

  // The next update may paint immediate UI on the waiting picture until swap.
  void SealDisplayed(std::size_t drawing) {
    displayed.reset();
    if (!waiting) return;
    auto buffer = std::move(*waiting);
    waiting.reset();
    if (buffer.index == drawing) return;
    if (active != buffer.wide) {
      active = buffer.wide;
      painted = {};
    }
    auto& target = Targets().at(buffer.index);
    if (target == NativeTargetHandle::kNone) {
      target = Checked(gpu.CreateTarget({pixels, kLogical}));
    }
    buffer.layers->Draw(gpu, target, Targets().at(1 - buffer.index),
                        buffer.font.get());
    painted.at(buffer.index) = true;
    if (visible && frame == active && scene && buffer.scene &&
        scene->Continues(*buffer.scene)) {
      displayed.emplace(std::move(buffer));
    }
  }

  void Finish(std::size_t index) {
    if (outer || !pending.empty()) {
      throw std::runtime_error("field UI draw order was not visited");
    }
    // Empty room-transition frames swap without repainting either buffer.
    // A previously drawn target remains visible until replaced or reset.
    if (painted.at(1 - index)) {
      Checked(gpu.SelectPresentation(Targets().at(1 - index), visible));
    }
    if (displayed) {
      if (layers && scene && displayed->scene &&
          displayed->layers->PairWith(*layers, *displayed->scene, *scene)) {
        swap_tick = Platform::ElapsedTicks();
        epoch = Checked(gpu.HistoryEpoch(Intermediate()));
        interface_view = gpu.InterfaceViewport(FieldView(Side()));
      } else {
        displayed.reset();
      }
    }
    if (layers) {
      const auto goal = authored ? Layers::kSweepSteps : 0U;
      if (!frame) {
        sweep.reset();
      } else {
        if (!sweep) sweep = goal;
        if (*sweep < goal) {
          ++*sweep;
        } else if (*sweep > goal) {
          --*sweep;
        }
        layers->SetInset(*sweep, sharp_edges ? 0U : kSceneFeather);
      }
      waiting.emplace(index, std::move(layers), font, std::move(scene), frame);
    }
  }
};

FieldText::FieldText(NativeRenderer& renderer)
    : impl_(std::make_unique<Impl>(*this, renderer)) {
  if (session) throw std::logic_error("field UI already bound");
  session = impl_.get();
}
FieldText::~FieldText() {
  session = nullptr;
  if (impl_->intermediate != NativeTargetHandle::kNone) {
    ReportRelease(impl_->gpu.DestroyTarget(impl_->intermediate));
  }
  try {
    Reset();
  } catch (const std::bad_alloc& error) {
    SDL_LogError(SDL_LOG_CATEGORY_GPU, "Field UI cleanup: %s", error.what());
  }
}
void FieldText::Reset() {
  impl_->ClearFrame();
  impl_->ReleaseTargets();
  impl_->loading.reset();
  impl_->sweep.reset();
}

void ResetRoomPictures() {
  if (!session) return;
  session->ClearFrame();
  session->ReleaseTargets();
  if (auto& art = session->loading; art && !session->gpu.Presentation()) {
    const auto side = session->requested ? session->requested->side : 0U;
    if (art->side != side || art->black != session->black_room_loading) {
      art =
          std::make_unique<LoadingPicture>(session->gpu, art->area, art->source,
                                           side, session->black_room_loading);
    }
    art->scene.Present(art->target, session->visible);
  }
}

void BindLoadingPicture(ScreenRect area,
                        std::span<const std::uint16_t> pixels) {
  if (!session || session->building || session->gpu.FrameOpen()) {
    throw std::logic_error("loading art requires an idle field renderer");
  }
  if (area.width <= 0 || area.height <= 0 || area.x < 0 || area.y < 0 ||
      area.x + area.width > kWidth || area.y + area.height > kHeight ||
      pixels.size() != static_cast<std::size_t>(area.width) * area.height) {
    throw std::invalid_argument("loading art outside the field picture");
  }
  auto art = std::make_unique<LoadingPicture>(
      session->gpu, area, pixels,
      session->requested ? session->requested->side : 0U);
  art->scene.Present(art->target, session->visible);
  session->loading = std::move(art);
}
void FieldText::SetTextureStability(bool enabled) {
  impl_->geometry.stable_textures = enabled;
  DiscardMotion();
}

void FieldText::SetSharpSceneEdges(bool enabled) {
  impl_->sharp_edges = enabled;
}

void FieldText::SetBlackRoomLoading(bool enabled) {
  impl_->black_room_loading = enabled;
}

std::expected<void, std::string> FieldText::SetInterpolation(bool enabled) {
  auto& output = impl_->intermediate;
  if (enabled == (output != NativeTargetHandle::kNone)) return {};
  std::shared_ptr<WideTargets> next;
  if (impl_->requested) {
    try {
      next = std::make_shared<WideTargets>(impl_->gpu, impl_->requested->side,
                                           enabled);
    } catch (const std::runtime_error& error) {
      return std::unexpected(error.what());
    }
  }
  if (enabled) {
    auto target = impl_->gpu.CreateTarget({kTarget, kLogical});
    if (!target) return std::unexpected(target.error());
    output = *target;
  } else {
    if (auto removed = impl_->gpu.DestroyTarget(output); !removed) {
      return removed;
    }
    output = NativeTargetHandle::kNone;
  }
  impl_->requested = std::move(next);
  DiscardMotion();
  return {};
}

void FieldText::DiscardMotion() {
  impl_->scene.reset();
  impl_->displayed.reset();
  if (impl_->waiting) impl_->waiting->scene.reset();
}

void TrackActorMotion(std::uint32_t generation,
                      Core::Math::Position3 position) {
  if (generation && session && session->building &&
      session->intermediate != NativeTargetHandle::kNone) {
    session->room_motion.anchors.push_back({generation, position});
  }
}

void TrackRoomMotion(const RoomCamera& camera,
                     std::span<const RoomGroupState> groups) {
  if (!session || !session->building ||
      session->intermediate == NativeTargetHandle::kNone) {
    return;
  }
  auto& motion = session->room_motion;
  motion.camera = camera;
  motion.projection = LiveFrameProjection();
  motion.groups.assign(groups.begin(), groups.end());
}

void FieldText::TrackScene(int zone, int room, int mode, int fields) {
  constexpr int kMaxFields = 4;
  if (impl_->intermediate != NativeTargetHandle::kNone && impl_->building &&
      impl_->frame == impl_->requested && fields > 0 && fields <= kMaxFields &&
      impl_->pixels == kTarget) {
    impl_->scene.emplace(zone, room, mode, fields, FrameScratchpad().camera,
                         std::move(impl_->room_motion));
  }
}

NativeTargetHandle FieldText::Sample(NativeTargetHandle displayed,
                                     float fraction) {
  auto& state = *impl_;
  if (!state.displayed) return displayed;
  const auto& buffer = *state.displayed;
  if (!buffer.scene) return displayed;
  const auto elapsed = Platform::ElapsedTicks() - state.swap_tick;
  const auto output = state.Intermediate();
  const auto view = FieldView(state.active ? state.active->side : 0);
  if (state.Targets().at(buffer.index) != displayed ||
      elapsed >= static_cast<unsigned>(buffer.scene->fields) ||
      state.epoch != Checked(state.gpu.HistoryEpoch(output)) ||
      state.interface_view != state.gpu.InterfaceViewport(view)) {
    DiscardMotion();
    return displayed;
  }
  const float progress = (static_cast<float>(elapsed) + fraction) /
                         static_cast<float>(buffer.scene->fields);
  if (progress <= 0) return displayed;
  // Re-render only the displayed plan. Neither native buffer, its feedback
  // history, nor the game's choice of presentation target is changed.
  buffer.layers->Pose(progress);
  buffer.layers->Draw(state.gpu, output, state.Targets().at(1 - buffer.index),
                      buffer.font.get());
  return output;
}

void FieldText::SetVisible(bool enabled) {
  if (!enabled) DiscardMotion();
  impl_->visible = enabled;
  const auto selected = impl_->gpu.Presentation();
  if (selected &&
      ((impl_->loading && impl_->loading->target == selected->target) ||
       std::ranges::contains(impl_->Targets(), selected->target))) {
    Checked(impl_->gpu.SelectPresentation(selected->target, enabled));
  }
}
void FieldText::Begin() {
  if (impl_->standalone) impl_->ReleaseTargets();
  impl_->ClearFrame();
  // A logical tick can start while the game fiber is between opening the
  // draw list and swapping it. Never change the projection under that list.
  impl_->at_begin = impl_->requested;
  impl_->RefreshPrompts();
  if (impl_->original_art) {
    impl_->geometry.variable_font =
        impl_->art
            .Material(InterfaceSheet::kVariable, InterfacePalette::kDigits)
            .texture;
  }
  impl_->building = true;
}

int LiveFieldSide() noexcept {
  return session ? static_cast<int>(session->Side()) : 0;
}

bool LiveTextureStability() noexcept {
  return session && session->geometry.stable_textures;
}

int FieldText::DisplayedSide() const noexcept {
  const auto selected = impl_->gpu.Presentation();
  if (!selected) return 0;
  if (impl_->loading && selected->target == impl_->loading->target) {
    return static_cast<int>(impl_->loading->side);
  }
  return impl_->active &&
                 std::ranges::contains(impl_->active->targets, selected->target)
             ? static_cast<int>(impl_->active->side)
             : 0;
}

FieldWindow FieldText::DisplayedWindow() const noexcept {
  const int side = DisplayedSide();
  const auto width = FieldView(static_cast<unsigned>(side)).width;
  if (side == static_cast<int>(FieldAspect::kFill16x9)) {
    // 398 is the nearest even 16:9 width for the 224 active lines.
    constexpr float kWide = 16.0f / 9.0f;
    return {width, kHeight, kMargin, kWide};
  }
  return {width, kTarget.height, 0,
          static_cast<float>(width) / static_cast<float>(kTarget.height)};
}

void FieldText::FrameScene(bool expandable, bool authored) {
  if (!impl_->building || impl_->composing) {
    throw std::logic_error("select framing before composing the field");
  }
  impl_->frame = expandable ? impl_->at_begin : nullptr;
  impl_->authored = authored;
}

void FieldText::FrameFixedArt() {
  FrameScene(true, true);
  // A preloaded still can replace the wide scene in one picture. Its
  // surround must already be black when the first layer becomes active.
  if (impl_->frame) impl_->sweep = Layers::kSweepSteps;
}

std::expected<void, std::string> FieldText::SetAspect(FieldAspect aspect) {
  if (impl_->gpu.FrameOpen() || impl_->composing) {
    return std::unexpected("aspect change requires an idle renderer");
  }
  const auto side = static_cast<unsigned>(aspect);
  if (side == (impl_->requested ? impl_->requested->side : 0)) return {};
  if (aspect == FieldAspect::kOriginal) {
    impl_->requested.reset();
  } else {
    if (aspect != FieldAspect::k16x9 && aspect != FieldAspect::k16x10 &&
        aspect != FieldAspect::k21x9 && aspect != FieldAspect::kFill16x9) {
      return std::unexpected("unsupported field aspect");
    }
    try {
      impl_->requested = std::make_shared<WideTargets>(
          impl_->gpu, side, impl_->intermediate != NativeTargetHandle::kNone);
    } catch (const std::runtime_error& error) {
      return std::unexpected(error.what());
    }
  }
  DiscardMotion();
  return {};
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
          (session->waiting->wide != session->active ||
           !session->painted.at(1 - session->waiting->index))) {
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
  if (impl_->active || impl_->requested) {
    return std::unexpected("explicit field resize requires original aspect");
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
  DiscardMotion();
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
  impl_->original_art = impl_->art;
  impl_->labels = {};
}

const InterfaceArt& FieldText::Art() const { return impl_->art; }

namespace {
std::shared_ptr<Font> MakeFieldFont(NativeRenderer& gpu,
                                    Content::NativeImage atlas) {
  auto next = std::make_shared<Font>(gpu);
  // Only index zero leaves the destination untouched. A nonzero index
  // whose expansion is black still covers the previous picture.
  std::vector<std::uint16_t> coverage(kGlyphPixelExpansion.begin(),
                                      kGlyphPixelExpansion.end());
  coverage.front() = 0;
  constexpr std::uint16_t kCoveredBlack = 0x8000;
  std::replace(coverage.begin() + 1, coverage.end(), std::uint16_t{0},
               kCoveredBlack);
  for (std::size_t slot = 0; slot < kPalettes; ++slot) {
    const auto texture =
        next->assets.textures.emplace_back(Checked(gpu.CreateTexture(
            atlas, static_cast<std::uint32_t>(kPaletteStart + slot))));
    next->rows.at(slot) =
        next->assets.Material({.texture = texture,
                               .blend = BlendMode::kAdd,
                               .shading = NativeShading::kGouraud,
                               .translucent = true,
                               .variable_glyph = true});
    next->help.at(slot) =
        next->assets.Material({.texture = texture, .variable_glyph = true});
  }
  atlas.palettes.clear();
  atlas.palettes.push_back(std::move(coverage));
  next->pending_coverage = std::move(atlas);
  return next;
}
}  // namespace

void FieldText::BindFont(const Content::NativeImage& glyphs,
                         const Content::NativeImage& colors) {
  if (impl_->building) throw std::logic_error("field font changed mid-frame");
  Checked(Content::ValidateImage(glyphs));
  Checked(Content::ValidateImage(colors));
  auto atlas = glyphs;
  atlas.palettes = colors.palettes;
  auto next = MakeFieldFont(impl_->gpu, atlas);
  impl_->glyph_sheet = std::move(atlas);
  impl_->font = impl_->original_font = std::move(next);
  impl_->labels = {};
  if (impl_->original_art) impl_->art = *impl_->original_art;
}

void FieldText::Impl::RefreshPrompts() {
  if (!original_art || !glyph_sheet) return;
  PromptLabels active{};
  if (Input::DevicePromptsEnabled()) {
    std::ranges::transform(Input::kActions, active.begin(), Input::PromptName);
  }
  if (active == labels) return;
  auto revised = *original_art;
  auto next = original_font;
  if (Input::DevicePromptsEnabled()) {
    auto atlas = *glyph_sheet;
    revised.ApplyDevicePrompts(atlas);
    next = MakeFieldFont(gpu, std::move(atlas));
  }
  art = std::move(revised);
  font = std::move(next);
  labels = active;
}
void QueueRowGlyphs(std::size_t boundary, const TextLayout& text, int x, int y,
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
void QueueInformationGlyphs(std::size_t boundary, const TextLayout& text, int x,
                            int y, const FontStyle& style) {
  if (!session || style.table_select != 0 ||
      style.palette_offset / kPalettes != 1 ||
      style.color > std::numeric_limits<std::uint8_t>::max()) {
    throw std::runtime_error("invalid field information font binding");
  }
  const auto level = static_cast<std::uint8_t>(style.color);
  session->Queue(boundary, {text, x, y, false, {level, level}});
}
void QueueFieldShade(std::size_t boundary, std::uint8_t brightness) {
  QueueFieldGradient(boundary, 0, kWidth, brightness, brightness);
}

void QueueFieldGradient(std::size_t boundary, std::uint32_t x,
                        std::uint32_t width, std::uint8_t left,
                        std::uint8_t right) {
  if (!session) throw std::logic_error("field shading without a session");
  if (!width || x >= kWidth || width > kWidth - x) {
    throw std::invalid_argument("field gradient outside the target");
  }
  session->QueueFeedback(
      boundary, {.x = x, .width = width, .left = left, .right = right});
}

void QueueFieldHistory(std::size_t boundary,
                       const FramebufferEffectFrame& frame) {
  if (!session) throw std::logic_error("field history without a session");
  session->QueueFeedback(boundary, {.history = frame, .blend = frame.blend});
}

void QueueFieldCapture(std::size_t start, std::size_t end,
                       std::span<const CaptureComposite> composites) {
  if (!session || !session->building || start < end) {
    throw std::logic_error("field capture without its draw boundaries");
  }
  session->pending[end].push_back(
      CaptureBoundary{false, {composites.begin(), composites.end()}});
  session->pending[start].push_back(CaptureBoundary{true});
}

void VisitFieldLayersAbove(std::optional<std::size_t> layer) {
  if (!session || !session->layers) return;
  auto& pending = session->pending;
  while (!pending.empty()) {
    const auto next = pending.begin();
    if (layer && next->first <= *layer) break;
    auto& operations = next->second;
    while (!operations.empty()) {
      session->Visit(operations.back());
      operations.pop_back();
    }
    pending.erase(next);
  }
}

namespace {
void VisitPolygon(const DrawPolygon& polygon, OverlaySpace space) {
  if (!session || !session->composing ||
      (!polygon.HasValidCornerCount() && !IsFieldLine(polygon))) {
    throw std::logic_error("invalid geometry or missing field target");
  }
  if (!session->layers) {
    session->layers = std::make_unique<Layers>(session->Side());
  }
  if (polygon.material.picture &&
      polygon.material.picture->source == Picture::kDisplayed &&
      !session->CanSampleDisplayed()) {
    return;
  }
  session->layers->Add(polygon, session->geometry, *session->composing, space);
}

void VisitInterfacePolygon(const DrawPolygon& polygon) {
  VisitPolygon(polygon, OverlaySpace::kInterface);
}
}  // namespace

void VisitFieldPolygon(const DrawPolygon& polygon) {
  VisitPolygon(polygon, OverlaySpace::kScene);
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

void ComposeFieldText(int drawing, Dithering dither) {
  ComposeFieldText(
      drawing,
      [] {
        GameFrameTextureCopies().Apply();
        GameFrameDrawList().Draw(VisitFieldPolygon, VisitInterfacePolygon);
      },
      dither);
}

void ComposeFieldText(int drawing, const std::function<void()>& emit,
                      Dithering dither) {
  if (!session || !session->building) {
    throw std::logic_error("field presentation requires an open frame");
  }
  struct FrameGuard {
    ~FrameGuard() { session->ClearFrame(); }
  } guard;
  const auto index = static_cast<std::size_t>(drawing);
  session->SealDisplayed(index);
  if (session->frame == session->active && session->painted.at(1 - index)) {
    session->displayed_target = session->Targets().at(1 - index);
  }
  session->geometry.Begin(session->scene.has_value());
  session->composing = dither;
  if (!session->pending.empty()) {
    session->layers = std::make_unique<Layers>(session->Side());
  }
  emit();
  for (const auto& glyph : session->overlay) VisitInterfacePolygon(glyph);
  session->Finish(index);
}
}  // namespace VS::Render
