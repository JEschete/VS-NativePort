#pragma once

#include <bitset>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "Content/NativeImage.hpp"

namespace VS::Render {

struct TexturePatch {
  std::shared_ptr<const Content::NativeImage> source{};
  std::uint32_t source_x = 0;
  std::uint32_t source_y = 0;
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  std::uint32_t target_x = 0;
  std::uint32_t target_y = 0;
};

// The texels the faces drawing a texture can sample, row-major. A texel
// outside it never reaches the screen, so its index needs no palette binding.
struct TextureFootprint {
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  std::vector<std::uint8_t> sampled;  // nonzero where a face can sample
};

class TextureInstance {
 public:
  using IndexMask =
      std::bitset<Content::PaletteCapacity(Content::ImageDepth::kIndexed8)>;

  [[nodiscard]] static std::expected<TextureInstance, std::string> Create(
      std::shared_ptr<const Content::NativeImage> base);

  [[nodiscard]] const Content::NativeImage& Image() const noexcept {
    return image_;
  }

  // Replaces owned palette rows without changing pixels or entry capacity.
  // Indexed images require at least one complete row; failure changes nothing.
  [[nodiscard]] std::expected<void, std::string> ReplacePalettes(
      std::span<const std::vector<std::uint16_t>> palettes);

  // Starts rows with no bound colors. Materials refuse used, unbound entries;
  // partial source uploads can bind them without inventing missing colors.
  [[nodiscard]] std::expected<void, std::string> ResetPalettes(
      std::size_t rows);
  [[nodiscard]] std::expected<void, std::string> UpdatePalette(
      std::size_t row, std::size_t first,
      std::span<const std::uint16_t> colors);
  // Copies only bound entries in the common index range, never preview padding.
  [[nodiscard]] std::expected<void, std::string> MergePalette(
      std::size_t row, const TextureInstance& source, std::size_t source_row);
  // Refreshes existing bindings from the authoritative colors, authorizing
  // only entries explicitly supplied since the previous presentation.
  [[nodiscard]] std::expected<void, std::string> RefreshPalette(
      std::size_t row, std::span<const std::uint16_t> colors,
      const IndexMask& supplied = {});
  [[nodiscard]] std::expected<void, std::string> ValidatePalette(
      std::size_t row) const;
  // Counts only footprint texels as used, including after copies and patches.
  // The footprint must match the image size; failure changes nothing.
  [[nodiscard]] std::expected<void, std::string> RestrictToFootprint(
      std::shared_ptr<const TextureFootprint> footprint);

  // Rectangles use pixels, not packed words. Patches replace pixels/indices,
  // retaining current palettes. Later patches win where rectangles overlap.
  // A complete replacement restores old footprints; failure changes nothing.
  [[nodiscard]] std::expected<void, std::string> ReplacePatches(
      std::span<const TexturePatch> patches);
  // Copies onto current pixels, preserving other rectangles and palettes.
  // An overlapping source observes the image before this copy.
  [[nodiscard]] std::expected<void, std::string> ValidateCopy(
      const TexturePatch& patch) const;
  [[nodiscard]] std::expected<void, std::string> CopyPixels(
      const TexturePatch& patch);
  // Restores base pixels while retaining current palette animation.
  void Restore();

 private:
  explicit TextureInstance(std::shared_ptr<const Content::NativeImage> base);
  void RefreshUsedIndices();

  std::shared_ptr<const Content::NativeImage> base_;
  Content::NativeImage image_;
  IndexMask used_indices_{};
  // Null means every texel can be sampled.
  std::shared_ptr<const TextureFootprint> footprint_;
  // Empty means every entry was supplied by a complete image/palette source.
  std::vector<IndexMask> palette_bindings_;
};

}  // namespace VS::Render
