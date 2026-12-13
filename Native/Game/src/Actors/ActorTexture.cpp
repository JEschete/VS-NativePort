#include "Actors/ActorTexture.hpp"

#include <format>
#include <memory>
#include <string>
#include <utility>

#include "Content/ShpFile.hpp"

namespace VS::Actors {
namespace {
std::expected<std::size_t, std::string> PaletteRow(
    ActorTexturePalette palette) {
  switch (palette) {
    case ActorTexturePalette::kNormal:
      return 0;
    case ActorTexturePalette::kPulsed:
      return 1;
  }
  return std::unexpected("unknown actor texture palette");
}
}  // namespace

std::expected<std::shared_ptr<const ActorTextureResource>, std::string>
BuildActorTexture(std::shared_ptr<const Content::ShpModelDocument> definition) {
  if (!definition || !definition->shp.texture) {
    return std::unexpected("actor texture needs a resolved texture definition");
  }
  if (auto valid = Content::ValidateShp(definition->shp); !valid) {
    return std::unexpected(valid.error());
  }
  auto image = Content::ShpTextureImage(*definition->shp.texture);
  if (auto valid = Content::ValidateImage(image); !valid) {
    return std::unexpected(valid.error());
  }
  for (auto& palette : image.palettes) {
    palette.resize(Content::PaletteCapacity(image.depth));
  }
  return std::make_shared<const ActorTextureResource>(
      std::move(definition),
      std::make_shared<const Content::NativeImage>(std::move(image)));
}

std::expected<ActorTextureInstance, std::string> ActorTextureInstance::Create(
    std::shared_ptr<const ActorTextureResource> resource,
    std::shared_ptr<const Render::TextureFootprint> footprint) {
  if (!resource || !resource->definition || !resource->image) {
    return std::unexpected("actor texture needs an owned texture resource");
  }
  if (!Content::IsIndexed(resource->image->depth)) {
    return std::unexpected("actor texture needs an indexed image");
  }
  auto texture = Render::TextureInstance::Create(resource->image);
  if (!texture) return std::unexpected(texture.error());
  if (auto reset = texture->ResetPalettes(2); !reset) {
    return std::unexpected(reset.error());
  }
  if (footprint) {
    if (auto restricted = texture->RestrictToFootprint(std::move(footprint));
        !restricted) {
      return std::unexpected(restricted.error());
    }
  }
  return ActorTextureInstance(std::move(resource), std::move(*texture));
}

ActorTextureInstance::ActorTextureInstance(
    std::shared_ptr<const ActorTextureResource> resource,
    Render::TextureInstance texture)
    : resource_(std::move(resource)), texture_(std::move(texture)) {}

std::expected<std::shared_ptr<Render::TextureInstance>, std::string>
ActorTextureInstance::BindUpdateTarget(
    const std::shared_ptr<ActorTextureInstance>& instance) {
  if (!instance) {
    return std::unexpected("actor texture update needs an owned instance");
  }
  return std::shared_ptr<Render::TextureInstance>(instance,
                                                  &instance->texture_);
}

std::expected<void, std::string> ActorTextureInstance::UpdatePalette(
    ActorTexturePalette palette, std::size_t first,
    std::span<const std::uint16_t> colors) {
  const auto row = PaletteRow(palette);
  if (!row) return std::unexpected(row.error());
  return texture_.UpdatePalette(*row, first, colors);
}

std::expected<void, std::string> ActorTextureInstance::ValidatePalette(
    ActorTexturePalette palette) const {
  const auto row = PaletteRow(palette);
  if (!row) return std::unexpected(row.error());
  if (auto valid = texture_.ValidatePalette(*row); !valid) {
    return std::unexpected(
        std::format("actor {}: {}", resource_->definition->id, valid.error()));
  }
  return {};
}

std::expected<void, std::string> ActorTextureInstance::MergePalette(
    ActorTexturePalette palette, const ActorTextureInstance& source,
    ActorTexturePalette source_palette) {
  const auto row = PaletteRow(palette);
  const auto from = PaletteRow(source_palette);
  if (!row) return std::unexpected(row.error());
  if (!from) return std::unexpected(from.error());
  return texture_.MergePalette(*row, source.texture_, *from);
}

std::expected<void, std::string> ActorTextureInstance::ReplacePatches(
    std::span<const Render::TexturePatch> patches) {
  return texture_.ReplacePatches(patches);
}

std::expected<void, std::string> ActorTextureInstance::RefreshPalette(
    ActorTexturePalette palette, const ActorPaletteView& source) {
  const auto row = PaletteRow(palette);
  if (!row) return std::unexpected(row.error());
  return texture_.RefreshPalette(*row, source.colors, source.supplied);
}

void ActorTextureInstance::Restore() { texture_.Restore(); }

std::expected<Render::NativeModelSurface, std::string> BindActorTextureSurface(
    const std::shared_ptr<const ActorTextureInstance>& instance,
    bool uses_pulsed_palette, Render::BlendMode blend) {
  if (!instance) {
    return std::unexpected("actor texture surface needs an owned instance");
  }
  for (const auto palette :
       {ActorTexturePalette::kNormal, ActorTexturePalette::kPulsed}) {
    if (palette == ActorTexturePalette::kPulsed && !uses_pulsed_palette) break;
    if (auto valid = instance->ValidatePalette(palette); !valid) {
      return std::unexpected(valid.error());
    }
  }
  Render::NativeModelSurface surface{
      .texture = {.texture = {instance, &instance->Texture()},
                  .palette_row = 0,
                  .blend = blend},
      .pulsed_palette_row = 1};
  if (auto valid = surface.texture.Validate(); !valid) {
    return std::unexpected(valid.error());
  }
  return surface;
}

}  // namespace VS::Actors
