#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include "Render/NativeScene.hpp"
#include "Title/TitleArt.hpp"

namespace VS::Title {
class MenuScene {
 public:
  MenuScene(Render::NativeRenderer& renderer, const TitleImageLoader& load,
            bool enhanced = false);
  void Present(bool visible);
  void Read(MenuPlane plane, std::span<std::uint16_t> pixels) const;
  void Update(MenuPlane plane, std::span<const std::uint16_t> pixels);
  void SetPalette(std::size_t slot, const MenuPalette& colors);
  void Submit(const MenuSprite& sprite);
  void FinishField();
  void Darken(MenuFade fade);

 private:
  struct Label {
    Render::NativeExtent size{};
    std::vector<std::uint8_t> indices;
    Render::NativeTextureHandle texture{};
    Render::NativeMaterialHandle opaque{};
    Render::NativeMaterialHandle additive{};
  };
  void Recolor(Label& label, const MenuPalette& colors);

  Render::NativeScene scene_;
  Render::NativeTargetHandle target_{};
  Render::NativeMaterialHandle darken_{};
  Render::NativeMaterialHandle strip_material_{};
  Render::NativeTextureHandle strip_texture_{};
  Render::NativeMaterialHandle copyright_material_{};
  Render::NativeTextureHandle copyright_texture_{};
  std::array<Label, kMenuItemCount> text_;
  std::array<Label, kMenuItemCount> outlines_;
  std::array<MenuPalette, kMenuItemCount + 1> palettes_{};
  std::vector<std::uint16_t> backdrop_;
  std::vector<std::uint16_t> strip_;
  std::int64_t sequence_ = 0;
};
}  // namespace VS::Title
