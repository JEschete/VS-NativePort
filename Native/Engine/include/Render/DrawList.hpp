#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "Render/DrawPolygon.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/TextureInstance.hpp"

namespace VS::Render {
class ScreenPointWarp;
[[nodiscard]] ScreenRect FieldDrawArea(const DrawPolygon& polygon);

// Prefix layers contain menus and overlays. Within a layer, the last
// submission draws first. Mutable geometry keeps its original index until
// presentation so post-passes and traces refer to the same item.
class FrameDrawList {
 public:
  static constexpr std::size_t kCapacity = 8192;
  static constexpr std::size_t kSceneOrigin = 18;
  static constexpr std::size_t kSceneDepths = 2048;
  bool OpenField(std::size_t origin = kSceneOrigin,
                 std::size_t layers = kSceneOrigin + kSceneDepths);
  [[nodiscard]] std::size_t Origin() const noexcept { return origin_; }
  [[nodiscard]] bool Contains(std::size_t layer) const noexcept {
    return open_ && layer < layers_;
  }
  using Emit = std::function<void(const DrawPolygon&)>;
  void Draw(const Emit& emit, const Emit& emit_interface = {});
  void WarpFieldItems(const ScreenPointWarp& warp);
  // Ends the frame. Returns the number of live items never drawn (logged),
  // after logging any refused submissions.
  std::size_t Close();
  // Cancels the frame and returns the number of retained items discarded.
  std::size_t Abandon();

  [[nodiscard]] bool IsOpen() const noexcept { return open_; }
  [[nodiscard]] std::size_t ItemCount() const noexcept { return items_.size(); }
  [[nodiscard]] std::uint64_t TraceId(std::size_t index) const noexcept {
    return trace_base_ + index + 1;
  }
  [[nodiscard]] std::size_t RefusedCount() const noexcept { return refused_; }
  std::optional<std::size_t> SubmitField(
      const DrawPolygon& polygon, std::size_t slot,
      OverlaySpace space = OverlaySpace::kScene);

  // Post-passes visit [first, end) in submission order, before depth sorting.
  template <class Fn>
  void ForEachItem(std::size_t first, std::size_t end, Fn&& fn) {
    end = end < items_.size() ? end : items_.size();
    for (std::size_t i = first; i < end; ++i) {
      fn(items_[i].polygon, items_[i].slot);
    }
  }

 private:
  struct Item {
    DrawPolygon polygon;
    std::size_t slot;
    OverlaySpace space;
  };

  void Reset();
  void Refuse(const char* reason, std::size_t slot);
  std::size_t origin_ = 0;
  std::size_t layers_ = 0;
  std::vector<Item> items_;
  std::vector<std::size_t> order_;
  bool drawn_ = false;
  std::uint64_t trace_base_ = 0;
  std::size_t refused_ = 0;
  bool open_ = false;
};

FrameDrawList& GameFrameDrawList();

// Texture copies run in submission order before the first draw binds an image.
// Abandoning the frame releases both owners without writing any pixels.
class FrameTextureCopies {
 public:
  static constexpr std::size_t kCapacity = 8192;

  void Open();
  bool Submit(const TextureCopy& copy);
  std::size_t Close();
  std::size_t Abandon();
  void Apply();

  [[nodiscard]] std::size_t Count() const noexcept { return items_.size(); }
  [[nodiscard]] std::size_t RefusedCount() const noexcept { return refused_; }

 private:
  struct Item {
    TextureCopy copy;
    bool applied = false;
  };

  void Refuse(const std::string& reason);
  void Reset();

  bool open_ = false;
  std::vector<Item> items_;
  std::size_t refused_ = 0;
};

FrameTextureCopies& GameFrameTextureCopies();

}  // namespace VS::Render
