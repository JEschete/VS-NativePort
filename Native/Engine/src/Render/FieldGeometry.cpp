#include "Render/FieldGeometry.hpp"

#include <algorithm>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

#include "Render/FieldDraws.hpp"
#include "Render/TextureInstance.hpp"

namespace VS::Render {
namespace {
NativeTextureHandle UploadIndices(NativeScene& scene,
                                  const Content::NativeImage& image) {
  if (auto valid = Content::ValidateImage(image); !valid) {
    throw std::invalid_argument(valid.error());
  }
  constexpr std::uint32_t kOpaque = 0xFF000000U;
  std::vector<std::uint32_t> indices(image.indices.size());
  std::ranges::transform(image.indices, indices.begin(),
                         [](std::uint8_t index) { return kOpaque | index; });
  return scene.Texture({{image.width, image.height}, indices, {}});
}
}  // namespace

bool ValidFieldBlend(const DrawMaterial& material) {
  const auto blend = material.native_texture
                         ? material.native_texture->blend
                         : material.solid_blend.value_or(BlendMode::kAverage);
  return blend <= BlendMode::kAddQuarter ||
         (blend == BlendMode::kCrossfade && material.semi_transparent &&
          !material.raw_texture && !FieldDither(material, true));
}

void FieldGeometry::Begin(bool retain_displayed) {
  displayed_.clear();
  retain_ = retain_displayed;
  std::erase_if(images_, [](const auto& pair) { return !pair.second.used; });
  for (auto& [key, image] : images_) image.used = false;
}

void FieldGeometry::Reset() {
  displayed_.clear();
  images_.clear();
  retain_ = false;
}

void FieldGeometry::BindIndexed(Image& entry, const Content::NativeImage& image,
                                const std::vector<std::uint16_t>& colors) {
  auto palette = std::make_shared<NativePalette>();
  if (colors.size() > palette->size()) {
    throw std::invalid_argument("field palette exceeds byte index range");
  }
  std::ranges::copy(colors, palette->begin());
  if (!entry.index_texture || entry.indices != image.indices) {
    auto data = std::make_unique<NativeScene>(renderer_);
    const auto texture = UploadIndices(*data, image);
    entry.indices = image.indices;
    if (retain_ && entry.index_texture) {
      displayed_.push_back(std::move(entry.index_texture));
    }
    entry.index_texture = std::move(data);
    entry.texture = texture;
  }
  entry.palette = std::move(palette);
}

NativeMaterialHandle FieldGeometry::Bind(const DrawMaterial& source,
                                         bool dither) {
  if (source.textured != source.native_texture.has_value()) {
    throw std::invalid_argument("field geometry requires an owned image");
  }
  const auto material = source.native_texture.value_or(NativeTextureMaterial{
      .blend = source.solid_blend.value_or(BlendMode::kAverage)});
  auto& entry = images_[{material.texture, material.palette_row}];
  if (!entry.used) {
    if (source.textured) {
      if (auto valid = material.Validate(); !valid) {
        throw std::invalid_argument(valid.error());
      }
      const auto& image = material.texture->Image();
      const auto& colors = Content::IsIndexed(image.depth)
                               ? image.palettes.at(material.palette_row)
                               : image.texels;
      if (!entry.resources || entry.indices != image.indices ||
          entry.colors != colors) {
        auto resources = std::make_unique<NativeScene>(renderer_);
        if (Content::IsIndexed(image.depth)) {
          BindIndexed(entry, image, colors);
        } else {
          entry.texture = resources->Texture(image, material.palette_row);
        }
        entry.colors = colors;
        if (retain_ && entry.resources) {
          displayed_.push_back(std::move(entry.resources));
        }
        entry.resources = std::move(resources);
        entry.materials.clear();
      }
    } else if (!entry.resources) {
      entry.resources = std::make_unique<NativeScene>(renderer_);
    }
    entry.used = true;
  }
  const auto shading =
      source.gouraud ? NativeShading::kGouraud : NativeShading::kFlat;
  const Style style{material.blend, shading, source.semi_transparent,
                    source.raw_texture, dither};
  if (auto it = entry.materials.find(style); it != entry.materials.end()) {
    return it->second;
  }
  const auto handle =
      entry.resources->Material({.texture = entry.texture,
                                 .blend = material.blend,
                                 .shading = shading,
                                 .translucent = source.semi_transparent,
                                 .raw_texture = source.raw_texture,
                                 .dither = dither,
                                 .palette = entry.palette});
  entry.materials.emplace(style, handle);
  return handle;
}
}  // namespace VS::Render
