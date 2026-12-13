#include "Render/TextureInstance.hpp"

#include <algorithm>
#include <cstddef>
#include <format>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "Render/DrawPolygon.hpp"

namespace VS::Render {
namespace {

bool Fits(const Content::NativeImage& image, std::uint32_t x, std::uint32_t y,
          const TexturePatch& patch) {
  return x <= image.width && y <= image.height &&
         patch.width <= image.width - x && patch.height <= image.height - y;
}

std::expected<void, std::string> ValidatePatch(
    const Content::NativeImage& target, const TexturePatch& patch) {
  if (!patch.source) return std::unexpected("patch has no source image");
  const auto& source = *patch.source;
  if (const auto valid = Content::ValidateImage(source); !valid) {
    return std::unexpected("patch source: " + valid.error());
  }
  if (source.depth != target.depth) {
    return std::unexpected("patch depth differs from the base texture");
  }
  if (patch.width == 0 || patch.height == 0) {
    return std::unexpected("patch rectangle must contain pixels");
  }
  if (!Fits(source, patch.source_x, patch.source_y, patch)) {
    return std::unexpected("patch rectangle exceeds the source image");
  }
  if (!Fits(target, patch.target_x, patch.target_y, patch)) {
    return std::unexpected("patch rectangle exceeds the target image");
  }
  if (Content::IsIndexed(source.depth)) {
    for (std::uint32_t row = 0; row < patch.height; ++row) {
      const auto first =
          (std::size_t{patch.source_y} + row) * source.width + patch.source_x;
      const auto indices =
          std::span(source.indices).subspan(first, patch.width);
      if (std::ranges::any_of(indices, [&](std::uint8_t index) {
            return index >= target.PaletteEntries();
          })) {
        return std::unexpected("patch index has no entry in the base palette");
      }
    }
  }
  return {};
}

void CopyPatch(Content::NativeImage& target, const TexturePatch& patch) {
  const auto& source = *patch.source;
  for (std::uint32_t row = 0; row < patch.height; ++row) {
    const auto from =
        (std::size_t{patch.source_y} + row) * source.width + patch.source_x;
    const auto to =
        (std::size_t{patch.target_y} + row) * target.width + patch.target_x;
    if (Content::IsIndexed(source.depth)) {
      std::copy_n(source.indices.data() + from, patch.width,
                  target.indices.data() + to);
    } else {
      std::copy_n(source.texels.data() + from, patch.width,
                  target.texels.data() + to);
    }
  }
}

}  // namespace

TextureInstance::TextureInstance(
    std::shared_ptr<const Content::NativeImage> base)
    : base_(std::move(base)), image_(*base_) {
  RefreshUsedIndices();
}

void TextureInstance::RefreshUsedIndices() {
  used_indices_.reset();
  if (!footprint_) {
    for (const auto index : image_.indices) used_indices_.set(index);
    return;
  }
  for (std::size_t texel = 0; texel < image_.indices.size(); ++texel) {
    if (footprint_->sampled[texel] != 0) {
      used_indices_.set(image_.indices[texel]);
    }
  }
}

std::expected<void, std::string> TextureInstance::RestrictToFootprint(
    std::shared_ptr<const TextureFootprint> footprint) {
  if (!footprint || footprint->width != image_.width ||
      footprint->height != image_.height ||
      footprint->sampled.size() != image_.indices.size()) {
    return std::unexpected("texture footprint does not match the image");
  }
  footprint_ = std::move(footprint);
  RefreshUsedIndices();
  return {};
}

std::expected<TextureInstance, std::string> TextureInstance::Create(
    std::shared_ptr<const Content::NativeImage> base) {
  if (!base) return std::unexpected("texture instance has no base image");
  if (const auto valid = Content::ValidateImage(*base); !valid) {
    return std::unexpected("texture instance base: " + valid.error());
  }
  return TextureInstance(std::move(base));
}

std::expected<void, std::string> TextureInstance::ReplacePatches(
    std::span<const TexturePatch> patches) {
  for (std::size_t index = 0; index < patches.size(); ++index) {
    if (const auto valid = ValidatePatch(*base_, patches[index]); !valid) {
      return std::unexpected(
          std::format("texture patch {}: {}", index, valid.error()));
    }
  }
  auto replacement = *base_;
  replacement.palettes = image_.palettes;
  for (const auto& patch : patches) CopyPatch(replacement, patch);
  image_ = std::move(replacement);
  RefreshUsedIndices();
  return {};
}

std::expected<void, std::string> TextureInstance::ReplacePalettes(
    std::span<const std::vector<std::uint16_t>> palettes) {
  if (!Content::IsIndexed(image_.depth)) {
    return std::unexpected("a direct texture cannot replace palette rows");
  }
  if (palettes.empty()) {
    return std::unexpected("texture palettes require at least one row");
  }
  const auto entries = base_->PaletteEntries();
  for (std::size_t row = 0; row < palettes.size(); ++row) {
    if (palettes[row].size() != entries) {
      return std::unexpected(
          std::format("texture palette {} has {} entries; expected {}", row,
                      palettes[row].size(), entries));
    }
  }
  std::vector<std::vector<std::uint16_t>> replacement(palettes.begin(),
                                                      palettes.end());
  image_.palettes = std::move(replacement);
  palette_bindings_.clear();
  return {};
}

std::expected<void, std::string> TextureInstance::ValidateCopy(
    const TexturePatch& patch) const {
  return ValidatePatch(image_, patch);
}

std::expected<void, std::string> TextureInstance::CopyPixels(
    const TexturePatch& patch) {
  if (const auto valid = ValidateCopy(patch); !valid) {
    return valid;
  }
  auto replacement = image_;
  CopyPatch(replacement, patch);
  image_ = std::move(replacement);
  RefreshUsedIndices();
  return {};
}

std::expected<void, std::string> TextureInstance::ResetPalettes(
    std::size_t rows) {
  if (!Content::IsIndexed(image_.depth) || rows == 0) {
    return std::unexpected("unbound palettes need an indexed image and rows");
  }
  std::vector palettes(rows,
                       std::vector<std::uint16_t>(base_->PaletteEntries()));
  std::vector<IndexMask> bindings(rows);
  image_.palettes = std::move(palettes);
  palette_bindings_ = std::move(bindings);
  return {};
}

std::expected<void, std::string> TextureInstance::UpdatePalette(
    std::size_t row, std::size_t first, std::span<const std::uint16_t> colors) {
  if (row >= image_.palettes.size()) {
    return std::unexpected("texture palette update names no row");
  }
  const auto entries = image_.PaletteEntries();
  if (colors.empty() || first > entries || colors.size() > entries - first) {
    return std::unexpected("texture palette update is empty or out of bounds");
  }
  auto replacement = image_.palettes[row];
  std::ranges::copy(colors, std::span(replacement).subspan(first).begin());
  image_.palettes[row] = std::move(replacement);
  if (!palette_bindings_.empty()) {
    for (std::size_t index = first; index < first + colors.size(); ++index) {
      palette_bindings_[row].set(index);
    }
  }
  return {};
}

std::expected<void, std::string> TextureInstance::ValidatePalette(
    std::size_t row) const {
  if (row >= image_.palettes.size()) {
    return std::unexpected("texture palette binding names no row");
  }
  if (palette_bindings_.empty()) return {};
  const auto missing = used_indices_ & ~palette_bindings_[row];
  if (missing.none()) return {};
  for (std::size_t index = 0; index < missing.size(); ++index) {
    if (missing.test(index)) {
      return std::unexpected(std::format(
          "texture palette {} has no binding for index {}", row, index));
    }
  }
  return {};
}

std::expected<void, std::string> TextureInstance::MergePalette(
    std::size_t row, const TextureInstance& source, std::size_t source_row) {
  if (row >= image_.palettes.size() ||
      source_row >= source.image_.palettes.size()) {
    return std::unexpected("texture palette merge names no row");
  }
  auto replacement = image_.palettes[row];
  IndexMask copied;
  const auto& colors = source.image_.palettes[source_row];
  const auto count = std::min(replacement.size(), colors.size());
  for (std::size_t index = 0; index < count; ++index) {
    if (source.palette_bindings_.empty() ||
        source.palette_bindings_[source_row].test(index)) {
      replacement[index] = colors[index];
      copied.set(index);
    }
  }
  image_.palettes[row] = std::move(replacement);
  if (!palette_bindings_.empty()) palette_bindings_[row] |= copied;
  return {};
}

void TextureInstance::Restore() {
  image_.indices = base_->indices;
  image_.texels = base_->texels;
  RefreshUsedIndices();
}

std::expected<void, std::string> TextureInstance::RefreshPalette(
    std::size_t row, std::span<const std::uint16_t> colors,
    const IndexMask& supplied) {
  if (row >= image_.palettes.size()) {
    return std::unexpected("texture palette refresh names no row");
  }
  auto replacement = image_.palettes[row];
  if (colors.size() < replacement.size()) {
    return std::unexpected("texture palette refresh has incomplete colors");
  }
  auto bindings = supplied;
  if (palette_bindings_.empty()) {
    bindings.set();
  } else {
    bindings |= palette_bindings_[row];
  }
  for (std::size_t index = 0; index < replacement.size(); ++index) {
    if (bindings.test(index)) replacement[index] = colors[index];
  }
  image_.palettes[row] = std::move(replacement);
  if (!palette_bindings_.empty()) palette_bindings_[row] = bindings;
  return {};
}

std::expected<void, std::string> NativeTextureMaterial::Validate() const {
  if (!texture) return std::unexpected("native material has no texture");
  const auto& image = texture->Image();
  if (Content::IsIndexed(image.depth)) {
    if (palette_row >= image.palettes.size()) {
      return std::unexpected(std::format(
          "native material palette row {} exceeds its {} palette rows",
          palette_row, image.palettes.size()));
    }
    if (auto valid = texture->ValidatePalette(palette_row); !valid) {
      return valid;
    }
  } else if (palette_row != 0) {
    return std::unexpected("a direct native texture has no palette rows");
  }
  if (blend > BlendMode::kAddQuarter) {
    return std::unexpected("native material has an invalid blend mode");
  }
  return {};
}

}  // namespace VS::Render
