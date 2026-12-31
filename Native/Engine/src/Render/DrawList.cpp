#include "Render/DrawList.hpp"

#include <algorithm>
#include <format>
#include <functional>
#include <memory>
#include <numeric>
#include <stdexcept>
#include <string>
#include <utility>

#include "Core/Log.hpp"
#include "Render/EffectPathTrace.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/FieldGeometry.hpp"
#include "Render/FieldTextLive.hpp"
namespace VS::Render {

void FrameDrawList::Reset() {
  items_.clear();
  order_.clear();
  refused_ = 0;
  open_ = false;
  drawn_ = false;
}

bool FrameDrawList::OpenField(std::size_t origin, std::size_t layers) {
  if (open_) {
    Core::LogWarn("render", "unclosed field frame discarded ({} items)",
                  items_.size());
  }
  Reset();
  if (origin >= layers) {
    Core::LogError("render", "field origin {} outside {} layers", origin,
                   layers);
    return false;
  }
  if (auto* field = LiveFieldText()) field->Begin();
  origin_ = origin;
  layers_ = layers;
  trace_base_ += kCapacity;
  items_.reserve(kCapacity);
  order_.reserve(kCapacity);
  open_ = true;
  return true;
}

std::size_t FrameDrawList::Close() {
  const auto undrawn = drawn_ ? 0U : items_.size();
  if (refused_ != 0) {
    VS::Core::LogWarn("render", "draw list refused {} submissions this frame",
                      refused_);
  }
  if (undrawn != 0) {
    VS::Core::LogWarn("render", "draw list closed with {} items never drawn",
                      undrawn);
  }
  Reset();
  return undrawn;
}

std::size_t FrameDrawList::Abandon() {
  const std::size_t discarded = items_.size();
  if (discarded != 0) {
    VS::Core::LogDebug("render", "draw list abandoned {} items", discarded);
  }
  Reset();
  return discarded;
}

void FrameDrawList::Refuse(const char* reason, std::size_t slot) {
  // The first refusal of a frame says why; Close reports the count.
  if (refused_++ == 0) {
    VS::Core::LogWarn("render", "draw list refused an item for slot {}: {}",
                      slot, reason);
  }
}

namespace {
bool ValidPicture(const DrawMaterial& style) {
  return style.textured && style.gouraud && !style.native_texture &&
         !style.solid_blend && !style.raw_texture && style.dither == false;
}
}  // namespace

std::optional<std::size_t> FrameDrawList::SubmitField(
    const DrawPolygon& polygon, std::size_t slot, OverlaySpace space) {
  if (!open_ || drawn_) {
    Refuse("no writable frame", slot);
    return std::nullopt;
  }
  if (slot >= layers_) {
    Refuse("layer outside the field", slot);
    return std::nullopt;
  }
  if (!polygon.HasValidCornerCount() && !IsFieldLine(polygon)) {
    Refuse("invalid corner count", slot);
    return std::nullopt;
  }
  const auto& style = polygon.material;
  if (!ValidFieldBlend(style)) {
    Refuse("unsupported blend for this draw", slot);
    return std::nullopt;
  }
  if (style.picture && !ValidPicture(style)) {
    Refuse("invalid picture material", slot);
    return std::nullopt;
  }
  if (polygon.material.textured && polygon.material.native_texture) {
    if (const auto valid = polygon.material.native_texture->Validate();
        !valid) {
      Refuse(valid.error().c_str(), slot);
      return std::nullopt;
    }
  }
  if (items_.size() >= kCapacity) {
    Refuse("list full", slot);
    return std::nullopt;
  }
  const auto index = items_.size();
  items_.push_back({polygon, slot, space});
  return index;
}

ScreenRect FieldDrawArea(const DrawPolygon& polygon) {
  constexpr int kWidth = 320, kHeight = 224;
  const int side = LiveFieldSide();
  if (!polygon.clip) {
    return {static_cast<std::int16_t>(-side), 0,
            static_cast<std::int16_t>(kWidth + 2 * side), kHeight};
  }
  const auto& rect = *polygon.clip;
  const auto left = std::clamp<int>(rect.x, -side, kWidth + side);
  const auto top = std::clamp<int>(rect.y, 0, kHeight);
  const auto right = std::clamp<int>(rect.x + rect.width, left, kWidth + side);
  const auto bottom = std::clamp<int>(rect.y + rect.height, top, kHeight);
  return {static_cast<std::int16_t>(left), static_cast<std::int16_t>(top),
          static_cast<std::int16_t>(right - left),
          static_cast<std::int16_t>(bottom - top)};
}

namespace {
void TraceFieldPrimitive(const DrawPolygon& draw, std::uint64_t id) {
  const auto& style = draw.material;
  if (!style.semi_transparent || !FieldTraceEnabled() ||
      !Core::IsLogEnabled(Core::LogLevel::Trace, "effect-path")) {
    return;
  }
  std::string points;
  for (const auto& corner : std::span(draw.corners).first(draw.corner_count)) {
    const auto& tint = style.gouraud ? corner : draw.corners.front();
    const int x = ScreenCoordinate(corner.x);
    const int y = ScreenCoordinate(corner.y);
    if (!points.empty()) points += ',';
    points += std::format(
        "{{\"screen\":[{},{}],\"raster\":[{},{}],\"uv\":[{},{}],\"rgb\":[{},{},"
        "{}]}}",
        x, y, x, y, corner.u, corner.v, tint.red, tint.green, tint.blue);
  }
  const auto area = FieldDrawArea(draw);
  const auto& image = style.native_texture;
  const auto blend =
      image ? image->blend : style.solid_blend.value_or(BlendMode::kAverage);
  const bool dither = FieldDither(style, true);
  std::string texture;
  if (image && image->texture) {
    const auto& pixels = image->texture->Image();
    texture = std::format(
        "\"native_texture\":true,\"dimensions\":[{},{}],\"palette_row\":{},"
        "\"texture_depth_bits\":{},",
        pixels.width, pixels.height, image->palette_row,
        Content::BitsPerPixel(pixels.depth));
  }
  Core::LogTrace(
      "effect-path",
      "{{\"kind\":\"primitive\",\"command_address\":{},\"native\":true,"
      "\"textured\":{},\"raw\":{},\"blend\":{},\"dither\":{},"
      "\"draw_offset\":[{},{}],\"draw_area\":[{},{},{},{}],"
      "{}\"vertices\":[{}]}}",
      id, style.textured, style.raw_texture, static_cast<int>(blend), dither, 0,
      0, area.x, area.y, area.x + area.width - 1, area.y + area.height - 1,
      texture, points);
}
}  // namespace

void FrameDrawList::Draw(const Emit& emit, const Emit& emit_interface) {
  if (!open_ || drawn_ || !emit) {
    throw std::logic_error("invalid field submission");
  }
  order_.resize(items_.size());
  std::iota(order_.begin(), order_.end(), std::size_t{0});
  std::ranges::sort(order_, [this](std::size_t a, std::size_t b) {
    const auto left = items_[a].slot;
    const auto right = items_[b].slot;
    return left == right ? a > b : left > right;
  });
  for (const auto index : order_) {
    const auto& item = items_[index];
    VisitFieldLayersAbove(item.slot);
    TraceFieldPrimitive(item.polygon, TraceId(index));
    const auto& draw = item.space == OverlaySpace::kInterface && emit_interface
                           ? emit_interface
                           : emit;
    draw(item.polygon);
  }
  VisitFieldLayersAbove(std::nullopt);
  drawn_ = true;
}

FrameDrawList& GameFrameDrawList() {
  static FrameDrawList list;
  return list;
}

namespace {
std::optional<std::size_t> FieldSlot(std::int64_t depth) {
  const auto& list = GameFrameDrawList();
  if (!list.IsOpen() || !std::in_range<std::int32_t>(depth)) {
    return std::nullopt;
  }
  const auto slot = static_cast<std::int64_t>(list.Origin()) + depth;
  if (slot < 0 || !list.Contains(static_cast<std::size_t>(slot))) {
    return std::nullopt;
  }
  return static_cast<std::size_t>(slot);
}
}  // namespace

bool FieldDrawsReady() { return GameFrameDrawList().IsOpen(); }

bool FieldTraceEnabled() {
  return FieldEffectTrace().IsEffectPathTraceEnabled();
}

std::uint64_t FieldTraceId(std::size_t index) {
  return GameFrameDrawList().TraceId(index);
}

std::size_t FieldDrawCount() { return GameFrameDrawList().ItemCount(); }

std::size_t RemainingFieldDraws() {
  const auto& list = GameFrameDrawList();
  return list.IsOpen() ? FrameDrawList::kCapacity - list.ItemCount() : 0;
}

bool SubmitFieldTextureCopy(const TextureCopy& copy) {
  return GameFrameTextureCopies().Submit(copy);
}

bool SubmitFieldDraw(const DrawPolygon& polygon, std::int64_t depth) {
  const auto slot = FieldSlot(depth);
  if (!slot) return false;
  return GameFrameDrawList().SubmitField(polygon, *slot).has_value();
}

bool SubmitFieldSprites(std::span<const DrawPolygon> sprites,
                        std::int32_t depth) {
  auto& list = GameFrameDrawList();
  const auto slot = FieldSlot(depth);
  if (!slot || sprites.size() > FrameDrawList::kCapacity - list.ItemCount()) {
    return false;
  }
  for (const auto& sprite : sprites) {
    const auto& material = sprite.material;
    if (sprite.corner_count != kDrawQuadCorners || !material.textured ||
        !material.native_texture || !material.native_texture->Validate() ||
        !ValidFieldBlend(material)) {
      return false;
    }
  }
  for (const auto& sprite : sprites) {
    if (!list.SubmitField(sprite, *slot)) return false;
  }
  return true;
}

namespace {
bool SubmitOverlayAt(std::size_t slot, std::span<const DrawPolygon> polygons,
                     OverlaySpace space) {
  auto& list = GameFrameDrawList();
  if (polygons.empty() || polygons.size() > RemainingFieldDraws()) {
    return false;
  }
  for (const auto& polygon : polygons) {
    const auto& style = polygon.material;
    if (style.picture) {
      if (!polygon.HasValidCornerCount() || !ValidPicture(style)) return false;
      continue;
    }
    if (!ValidFieldBlend(style) ||
        (!polygon.HasValidCornerCount() && !IsFieldLine(polygon)) ||
        style.textured != style.native_texture.has_value() ||
        style.textured == style.solid_blend.has_value() ||
        (style.native_texture && !style.native_texture->Validate())) {
      return false;
    }
  }
  for (const auto& polygon : polygons) {
    if (!list.SubmitField(polygon, slot, space)) return false;
  }
  return true;
}
}  // namespace

bool SubmitFieldOverlay(OverlayLayer layer,
                        std::span<const DrawPolygon> polygons,
                        OverlaySpace space) {
  return SubmitOverlayAt(std::to_underlying(layer), polygons, space);
}

std::optional<OverlayLayer> SceneOverlayLayer(std::int32_t depth) {
  const auto slot = FieldSlot(depth);
  if (!slot) return std::nullopt;
  return static_cast<OverlayLayer>(*slot);
}

bool SubmitSceneOverlay(std::int32_t depth,
                        std::span<const DrawPolygon> polygons,
                        OverlaySpace space) {
  const auto slot = FieldSlot(depth);
  return slot && SubmitOverlayAt(*slot, polygons, space);
}

bool ModifyFieldDraws(std::size_t first, std::size_t end,
                      const std::function<void(DrawPolygon&)>& modify) {
  auto& list = GameFrameDrawList();
  if (first == end) return true;
  if (!list.IsOpen() || first > end || end > list.ItemCount()) return false;
  list.ForEachItem(first, end, [&modify](DrawPolygon& polygon, std::size_t) {
    modify(polygon);
  });
  return true;
}

namespace {
std::expected<TexturePatch, std::string> ResolveCopy(const TextureCopy& copy) {
  if (!copy.target) return std::unexpected("no target texture");
  if (static_cast<bool>(copy.patch.source) ==
      static_cast<bool>(copy.source_instance)) {
    return std::unexpected("a texture copy needs exactly one source");
  }
  TexturePatch patch = copy.patch;
  if (copy.source_instance) {
    patch.source = std::shared_ptr<const Content::NativeImage>(
        copy.source_instance, &copy.source_instance->Image());
  }
  return patch;
}
}  // namespace

void FrameTextureCopies::Reset() {
  open_ = false;
  items_.clear();
  refused_ = 0;
}

void FrameTextureCopies::Refuse(const std::string& reason) {
  if (refused_++ == 0) {
    VS::Core::LogWarn("render", "frame texture copy refused: {}", reason);
  }
}

void FrameTextureCopies::Open() {
  if (open_ && !items_.empty()) {
    Core::LogWarn("render", "texture copies reopened with {} queued items",
                  items_.size());
  }
  Reset();
  open_ = true;
}

bool FrameTextureCopies::Submit(const TextureCopy& copy) {
  if (!open_) {
    Refuse("no frame is open");
    return false;
  }
  if (items_.size() >= kCapacity) {
    Refuse("list full");
    return false;
  }
  const auto patch = ResolveCopy(copy);
  if (!patch) {
    Refuse(patch.error());
    return false;
  }
  if (const auto valid = copy.target->ValidateCopy(*patch); !valid) {
    Refuse(valid.error());
    return false;
  }
  items_.push_back({.copy = copy});
  return true;
}

void FrameTextureCopies::Apply() {
  for (Item& item : items_) {
    const auto patch = ResolveCopy(item.copy);
    if (!patch) {
      Refuse(patch.error());
      continue;
    }
    if (const auto copied = item.copy.target->CopyPixels(*patch); !copied) {
      Refuse(copied.error());
      continue;
    }
    item.applied = true;
  }
}

std::size_t FrameTextureCopies::Close() {
  std::size_t unapplied = 0;
  for (const Item& item : items_) {
    if (!item.applied) ++unapplied;
  }
  if (unapplied != 0 || refused_ != 0) {
    VS::Core::LogWarn("render",
                      "texture copies closed with {} unapplied, {} refused",
                      unapplied, refused_);
  }
  Reset();
  return unapplied;
}

std::size_t FrameTextureCopies::Abandon() {
  const auto discarded = items_.size();
  Reset();
  return discarded;
}

FrameTextureCopies& GameFrameTextureCopies() {
  static FrameTextureCopies copies;
  return copies;
}

}  // namespace VS::Render
