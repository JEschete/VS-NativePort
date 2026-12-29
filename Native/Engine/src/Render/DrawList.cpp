#include "Render/DrawList.hpp"

#include <algorithm>
#include <format>
#include <functional>
#include <memory>
#include <string>
#include <unordered_set>
#include <utility>

#include "Core/Log.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/FieldGeometry.hpp"
#include "Render/FieldText.hpp"
#include "Render/Render.hpp"
#include "Render/RoomDraw.hpp"

namespace VS::Render {

void FrameDrawList::Reset() {
  table_ = {};
  target_ = {};
  items_.clear();
  newest_by_anchor_.clear();
  live_ = 0;
  refused_ = 0;
  open_ = false;
}

bool FrameDrawList::OpenField(std::span<std::uint32_t> scene_table) {
  if (auto* field = LiveFieldText()) field->Begin();
  return Open(scene_table,
              {.surface = &GamePages(), .geometry = VisitFieldPolygon});
}

bool FrameDrawList::Open(std::span<std::uint32_t> scene_table,
                         const DrawTarget& target) {
  if (open_) {
    VS::Core::LogWarn("render",
                      "draw list reopened with {} items of an unclosed frame",
                      live_);
  }
  Reset();
  if (scene_table.empty() || target.surface == nullptr) {
    VS::Core::LogError(
        "render", "draw list refused: {}",
        scene_table.empty() ? "no scene table" : "no target surface");
    return false;
  }
  table_ = scene_table;
  target_ = target;
  trace_base_ += kCapacity;
  items_.reserve(kCapacity);
  open_ = true;
  return true;
}

std::size_t FrameDrawList::Close() {
  std::size_t undrawn = 0;
  for (const Item& item : items_) {
    if (item.live && !item.drawn) ++undrawn;
  }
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
  const std::size_t discarded = live_;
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

std::optional<std::size_t> FrameDrawList::SlotOf(
    const std::uint32_t* entry) const {
  if (!open_ || entry == nullptr) return std::nullopt;
  const std::less<const std::uint32_t*> before;
  const std::uint32_t* first = table_.data();
  if (before(entry, first) || !before(entry, first + table_.size())) {
    return std::nullopt;
  }
  return static_cast<std::size_t>(entry - first);
}

std::optional<std::size_t> FrameDrawList::Submit(const DrawPolygon& polygon,
                                                 std::size_t slot) {
  return Append(polygon, slot, false);
}

namespace {
bool ValidPicture(const DrawMaterial& style) {
  return style.textured && style.gouraud && !style.native_texture &&
         !style.solid_blend && !style.raw_texture && style.dither == false;
}
}  // namespace

std::optional<std::size_t> FrameDrawList::Append(const DrawPolygon& polygon,
                                                 std::size_t slot, bool field) {
  if (!open_) {
    Refuse("no frame is open", slot);
    return std::nullopt;
  }
  if (slot >= table_.size()) {
    Refuse("slot outside the scene table", slot);
    return std::nullopt;
  }
  if (!polygon.HasValidCornerCount() && !(field && IsFieldLine(polygon))) {
    Refuse("invalid corner count", slot);
    return std::nullopt;
  }
  const auto& style = polygon.material;
  if (!ValidFieldBlend(style) ||
      (!field && style.native_texture &&
       style.native_texture->blend == BlendMode::kCrossfade)) {
    Refuse("unsupported blend for this draw", slot);
    return std::nullopt;
  }
  if (style.picture && (!field || !ValidPicture(style))) {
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
  const std::uint32_t* entry = &table_[slot];
  // The link the entry holds now; later packets go in front of its node.
  const std::uint32_t anchor = *entry & kLinkMask;
  const auto index = static_cast<std::uint32_t>(items_.size());
  auto [head, added] = newest_by_anchor_.try_emplace(anchor, index);
  items_.push_back(Item{.polygon = polygon,
                        .entry = entry,
                        .slot = slot,
                        .older = added ? kNoItem : head->second,
                        .field = field});
  head->second = index;
  ++live_;
  return index;
}

std::optional<std::size_t> FrameDrawList::SubmitField(
    const DrawPolygon& polygon, std::size_t slot) {
  return Append(polygon, slot, true);
}

PageSpace::Rect FieldDrawArea(const DrawPolygon& polygon,
                              const PageSpace& view) {
  const auto area = view.DrawArea();
  if (!polygon.clip) return area;
  const auto& clip = *polygon.clip;
  const int x = view.DrawOffsetX() + clip.x;
  const int y = view.DrawOffsetY() + clip.y;
  const int left = std::max(x, area.x);
  const int top = std::max(y, area.y);
  return {left, top,
          std::max(0, std::min(x + clip.width, area.x + area.w) - left),
          std::max(0, std::min(y + clip.height, area.y + area.h) - top)};
}

namespace {
void TraceFieldPrimitive(const DrawPolygon& draw, std::uint64_t id,
                         const PageSpace& view) {
  const auto& style = draw.material;
  if (!style.semi_transparent || !view.IsEffectPathTraceEnabled() ||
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
        x, y, x + view.DrawOffsetX(), y + view.DrawOffsetY(), corner.u,
        corner.v, tint.red, tint.green, tint.blue);
  }
  const auto area = FieldDrawArea(draw, view);
  const auto& image = style.native_texture;
  const auto blend =
      image ? image->blend : style.solid_blend.value_or(BlendMode::kAverage);
  const bool dither = FieldDither(style, view.DitherEnabled());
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
      id, style.textured, style.raw_texture, static_cast<int>(blend), dither,
      view.DrawOffsetX(), view.DrawOffsetY(), area.x, area.y,
      area.x + area.w - 1, area.y + area.h - 1, texture, points);
}
}  // namespace

void FrameDrawList::DrawBefore(std::uint32_t link,
                               const std::unordered_set<const void*>& walked) {
  VisitBefore(link, walked, [this](Item& item) {
    if (item.field && target_.geometry) {
      TraceFieldPrimitive(
          item.polygon,
          TraceId(static_cast<std::size_t>(&item - items_.data())),
          *target_.surface);
      target_.geometry(item.polygon);
    } else {
      static_cast<void>(target_.surface->Draw(item.polygon, target_.area));
    }
    item.drawn = true;
  });
}

std::size_t FrameDrawList::DiscardEntries(const std::uint32_t* first,
                                          std::size_t count) {
  if (live_ == 0 || first == nullptr || count == 0) return 0;
  const std::less<const std::uint32_t*> before;
  const std::uint32_t* end = first + count;
  std::size_t discarded = 0;
  for (Item& item : items_) {
    if (item.live && !before(item.entry, first) && before(item.entry, end)) {
      item.live = false;
      ++discarded;
    }
  }
  live_ -= discarded;
  return discarded;
}

FrameDrawList& GameFrameDrawList() {
  static FrameDrawList list;
  return list;
}

namespace {
// Only the mixed scheduler knows where a native draw meets an unmigrated
// layer. Account for its former capacity until every producer has moved.
std::optional<std::size_t> SceneOrigin() {
  return GameFrameDrawList().SlotOf(
      static_cast<const std::uint32_t*>(FrameScratchpad().ordering_table));
}
std::optional<std::size_t> FieldSlot(std::int64_t depth) {
  const auto origin = SceneOrigin();
  if (!origin) return std::nullopt;
  if (!std::in_range<std::int32_t>(depth) ||
      depth < -static_cast<std::int64_t>(*origin)) {
    VS::Core::LogWarn("render", "field draw refused at depth {}", depth);
    return std::nullopt;
  }
  return static_cast<std::size_t>(static_cast<std::int64_t>(*origin) + depth);
}
}  // namespace

bool FieldDrawsReady() {
  return SceneOrigin().has_value() && ReserveLivePrimitiveWords(0) != nullptr;
}

bool FieldTraceEnabled() { return GamePages().IsEffectPathTraceEnabled(); }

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
  const auto& style = polygon.material;
  std::size_t mode_words = 0;
  if (style.solid_blend) {
    mode_words = style.gouraud ? 1U : 2U;
  } else if ((style.native_texture || style.picture) && style.dither == false) {
    // The two template state changes, plus three unused words on flat grids.
    constexpr std::size_t kGridPadding = 3;
    mode_words = 2 + (style.gouraud ? 0 : kGridPadding);
  }
  const auto words = RoomPacketEquivalentWords(polygon) + mode_words;
  auto* storage = ReserveLivePrimitiveWords(words);
  if (!storage || !GameFrameDrawList().SubmitField(polygon, *slot)) {
    return false;
  }
  FrameScratchpad().primitive_cursor = storage + words;
  return true;
}

bool SubmitFieldSprites(std::span<const DrawPolygon> sprites,
                        std::int32_t depth) {
  auto& list = GameFrameDrawList();
  const auto slot = FieldSlot(depth);
  if (!slot || sprites.size() > FrameDrawList::kCapacity - list.ItemCount()) {
    return false;
  }
  // Until the last mixed producer retires, charge the two state changes once
  // for the whole run, and reserve all its space before adding a single draw.
  constexpr std::size_t kRunOverhead = 6;
  std::size_t words = kRunOverhead;
  for (const auto& sprite : sprites) {
    const auto& material = sprite.material;
    if (sprite.corner_count != kDrawQuadCorners || !material.textured ||
        !material.native_texture || !material.native_texture->Validate() ||
        !ValidFieldBlend(material)) {
      return false;
    }
    words += RoomPacketEquivalentWords(sprite);
  }
  auto* storage = ReserveLivePrimitiveWords(words);
  if (!storage) return false;
  for (const auto& sprite : sprites) {
    if (!list.SubmitField(sprite, *slot)) return false;
  }
  FrameScratchpad().primitive_cursor = storage + words;
  return true;
}

namespace {
bool SubmitOverlayAt(std::size_t slot, std::span<const DrawPolygon> polygons) {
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
    if (!list.SubmitField(polygon, slot)) return false;
  }
  return true;
}
}  // namespace

bool SubmitFieldOverlay(OverlayLayer layer,
                        std::span<const DrawPolygon> polygons) {
  return SubmitOverlayAt(std::to_underlying(layer), polygons);
}

std::optional<OverlayLayer> SceneOverlayLayer(std::int32_t depth) {
  const auto slot = FieldSlot(depth);
  if (!slot) return std::nullopt;
  return static_cast<OverlayLayer>(*slot);
}

bool SubmitSceneOverlay(std::int32_t depth,
                        std::span<const DrawPolygon> polygons) {
  const auto slot = FieldSlot(depth);
  return slot && SubmitOverlayAt(*slot, polygons);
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
  entry_ = nullptr;
  exit_link_ = 0;
  items_.clear();
  refused_ = 0;
}

void FrameTextureCopies::Refuse(const std::string& reason) {
  if (refused_++ == 0) {
    VS::Core::LogWarn("render", "frame texture copy refused: {}", reason);
  }
}

bool FrameTextureCopies::Open(const std::uint32_t* entry,
                              std::uint32_t exit_link) {
  if (entry_ != nullptr && !items_.empty()) {
    VS::Core::LogWarn("render", "texture copies reopened with {} queued items",
                      items_.size());
  }
  Reset();
  if (entry == nullptr) {
    Refuse("no ordering-table entry");
    return false;
  }
  entry_ = entry;
  exit_link_ = exit_link & kLinkMask;
  return true;
}

bool FrameTextureCopies::Submit(const TextureCopy& copy) {
  if (entry_ == nullptr) {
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

void FrameTextureCopies::CopyBefore(
    std::uint32_t link, const std::unordered_set<const void*>& walked) {
  if (entry_ == nullptr || (link & kLinkMask) != exit_link_ ||
      !walked.contains(entry_)) {
    return;
  }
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

std::size_t FrameTextureCopies::DiscardEntries(const std::uint32_t* first,
                                               std::size_t count) {
  if (first == nullptr) return 0;
  return DiscardMemory(std::as_bytes(std::span(first, count)));
}

std::size_t FrameTextureCopies::DiscardMemory(
    std::span<const std::byte> memory) {
  if (entry_ == nullptr || memory.empty()) return 0;
  const std::less<const void*> before;
  if (before(entry_, memory.data()) ||
      !before(entry_, memory.data() + memory.size())) {
    return 0;
  }
  return Abandon();
}

FrameTextureCopies& GameFrameTextureCopies() {
  static FrameTextureCopies copies;
  return copies;
}

}  // namespace VS::Render
