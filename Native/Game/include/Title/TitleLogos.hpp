#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <string>

#include "Render/NativeRenderer.hpp"
#include "Title/TitleArt.hpp"

namespace VS::Title {

// Owns one complete logo run. The renderer outlives the run, including fiber
// cancellation; destroying the run releases its targets, materials and images.
class TitleLogos {
 public:
  explicit TitleLogos(Render::NativeRenderer& renderer);
  ~TitleLogos();
  TitleLogos(const TitleLogos&) = delete;
  TitleLogos& operator=(const TitleLogos&) = delete;

  std::expected<void, std::string> Load(const TitleImageLoader& loader);
  std::expected<void, std::string> Draw(Logo logo, std::uint8_t brightness);
  std::expected<void, std::string> Present(std::size_t buffer);
  std::expected<void, std::string> SetVisible(bool visible);

 private:
  void Release();
  Render::NativeRenderer& renderer_;
  std::array<Render::NativeTextureHandle, 2> textures_{};
  std::array<Render::NativeMaterialHandle, 2> materials_{};
  std::array<Render::NativeTargetHandle, 2> targets_{};
  std::size_t drawing_ = 0;
  std::size_t shown_ = 1;
  bool visible_ = false;
};

}  // namespace VS::Title
