#include "Actors/WeaponGeometry.hpp"

#include <algorithm>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

#include "Actors/ActorTexture.hpp"
#include "Actors/AppearanceTransition.hpp"
#include "Content/ActorAssets.hpp"
#include "Content/WepFile.hpp"
#include "Render/ModelMesh.hpp"

namespace VS::Actors {

WeaponGeometryInstance::WeaponGeometryInstance(
    std::shared_ptr<const WeaponGeometryResource> definition)
    : resource(std::move(definition)) {
  if (!resource || !resource->texture) {
    throw std::invalid_argument("weapon instance requires a geometry resource");
  }
  texture = std::make_shared<Render::TextureInstance>(*resource->texture);
  pose.resize(std::max<std::size_t>(resource->bones.size(), 1));
  matrices.resize(pose.size());
  screens.resize(resource->mesh.vertices.size());
  depths.resize(screens.size());
  details.resize(screens.size());
}

std::expected<std::shared_ptr<const WeaponGeometryResource>, std::string>
BuildWeaponGeometry(
    std::shared_ptr<const Content::WepModelDocument> definition) {
  if (!definition) return std::unexpected("weapon geometry: no definition");
  const auto& wep = definition->wep;
  if (auto valid = Content::ValidateWep(wep); !valid) {
    return std::unexpected(
        std::format("{}: {}", definition->id, valid.error()));
  }
  auto mesh = Render::BuildModelMesh(wep);
  if (!mesh) {
    return std::unexpected(std::format("{}: {}", definition->id, mesh.error()));
  }
  auto resource = std::make_shared<WeaponGeometryResource>();
  resource->definition = std::move(definition);
  resource->mesh = *std::move(mesh);
  for (std::size_t index = 0; index < wep.bones.size(); ++index) {
    const auto& bone = wep.bones[index];
    if (index != 0 && bone.parent >= index) {
      return std::unexpected(std::format("{}: bone {} parent must precede it",
                                         resource->definition->id, index));
    }
    const auto& rotation = wep.rotations[index];
    resource->bones.push_back(
        {.parent = bone.parent,
         .length = bone.length,
         .rotation = {rotation.x, rotation.y, rotation.z}});
  }
  const auto image = std::make_shared<const Content::NativeImage>(
      Content::WepTextureImage(wep.texture));
  for (const auto& part : resource->mesh.parts) {
    for (const auto& polygon : part) {
      for (std::size_t corner = 0; corner < polygon.corners; ++corner) {
        const unsigned uv = polygon.uvs.at(corner);
        if ((uv & UINT8_MAX) >= image->width ||
            (uv >> CHAR_BIT) >= image->height) {
          return std::unexpected(std::format("{}: weapon UV outside image",
                                             resource->definition->id));
        }
      }
    }
  }
  auto texture = Render::TextureInstance::Create(image);
  if (!texture) return std::unexpected(texture.error());
  if (auto reset = texture->ResetPalettes(2); !reset) {
    return std::unexpected(reset.error());
  }
  auto footprint = std::make_shared<const Render::TextureFootprint>(
      Render::ModelTextureFootprint(resource->mesh, image->width,
                                    image->height));
  if (auto set = texture->RestrictToFootprint(std::move(footprint)); !set) {
    return std::unexpected(set.error());
  }
  resource->texture =
      std::make_shared<const Render::TextureInstance>(*std::move(texture));
  return resource;
}

std::expected<void, std::string> RefreshWeaponPalettes(
    WeaponGeometryInstance& instance, std::uint8_t palette_slot) {
  if (palette_slot >= Content::kWeaponTextureSlots) {
    return std::unexpected("invalid weapon palette slot");
  }
  const auto first = kActorPaletteColors +
                     (palette_slot & 1U) * Content::kWepSinglePaletteWords;
  const auto count = instance.resource->definition->wep.texture.palette_words;
  for (const auto role :
       {ActorTexturePalette::kNormal, ActorTexturePalette::kPulsed}) {
    const auto view = LiveActorPalette({palette_slot / 2, role});
    if (!view) return std::unexpected(view.error());
    if (first + count > view->colors.size()) {
      return std::unexpected("weapon palette exceeds its owner's colors");
    }
    // Some sheets sample past the material's own colors. Only an explicit
    // publication in the same owner row supplies those indices, never padding.
    const auto colors = view->colors.subspan(first);
    const auto supplied = view->supplied >> first;
    const auto row = role == ActorTexturePalette::kNormal ? 0U : 1U;
    if (auto updated = instance.texture->RefreshPalette(row, colors, supplied);
        !updated) {
      return updated;
    }
  }
  return {};
}

}  // namespace VS::Actors
