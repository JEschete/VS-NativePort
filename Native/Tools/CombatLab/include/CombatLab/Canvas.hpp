#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "Content/CompactFont.hpp"
#include "Render/Device.hpp"
#include "Render/NativeRenderer.hpp"

namespace VS::combat_lab {

enum class LabView { kLoading, kEditor, kHelp, kInspector, kNative, kClear };

struct LabPresentation {
  LabView view;
  Render::NativeTargetHandle target = Render::NativeTargetHandle::kNone;

  static LabPresentation Select(
      bool encounter, bool help,
      const std::optional<Render::NativePresentation>& native, bool inspecting);
  [[nodiscard]] Render::Presentation Present(Render::Device& gpu,
                                             const std::uint32_t* canvas) const;
};

struct CanvasImageRect {
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;
};

class Canvas {
 public:
  static constexpr int kWidth = 640;
  static constexpr int kHeight = 480;
  static constexpr std::uint32_t kTextColor = 0xFFE8E0CE;
  Canvas();
  explicit Canvas(Content::CompactFontAsset font);
  const Content::CompactFont& Metrics() const { return metrics_; }
  void Clear();
  void Rectangle(int x, int y, int width, int height, std::uint32_t color);
  void Text(int x, int y, std::string_view text,
            std::uint32_t color = kTextColor);
  void Image(std::span<const std::uint32_t> pixels, int source_width,
             int source_height, const CanvasImageRect& target);
  const std::uint32_t* Pixels() const { return pixels_.data(); }

 private:
  static constexpr int kFontPaletteColors = 16;
  std::vector<std::uint32_t> pixels_;
  std::vector<std::uint8_t> font_;
  Content::CompactFont metrics_;
  std::array<std::uint16_t, kFontPaletteColors> font_palette_{};
  int font_width_ = 0;
  int font_height_ = 0;
};

}  // namespace VS::combat_lab
