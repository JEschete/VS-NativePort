#pragma once

#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "Content/NativeImage.hpp"

namespace VS::Render {

struct TexturePatch {
  std::shared_ptr<const Content::NativeImage> source;
  std::uint32_t source_x = 0;
  std::uint32_t source_y = 0;
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  std::uint32_t target_x = 0;
  std::uint32_t target_y = 0;
};

class TextureInstance {
 public:
  [[nodiscard]] static std::expected<TextureInstance, std::string> Create(
      std::shared_ptr<const Content::NativeImage> base);

  [[nodiscard]] const Content::NativeImage& Image() const noexcept {
    return image_;
  }

  // Replaces owned palette rows without changing pixels or entry capacity.
  // Indexed images require at least one complete row; failure changes nothing.
  [[nodiscard]] std::expected<void, std::string> ReplacePalettes(
      std::span<const std::vector<std::uint16_t>> palettes);

  // Rectangles use pixels, not packed words. Patches replace pixels/indices,
  // retaining current palettes. Later patches win where rectangles overlap.
  // A complete replacement restores old footprints; failure changes nothing.
  [[nodiscard]] std::expected<void, std::string> ReplacePatches(
      std::span<const TexturePatch> patches);
  // Restores base pixels while retaining current palette animation.
  void Restore();

 private:
  explicit TextureInstance(std::shared_ptr<const Content::NativeImage> base);

  std::shared_ptr<const Content::NativeImage> base_;
  Content::NativeImage image_;
};

}  // namespace VS::Render
