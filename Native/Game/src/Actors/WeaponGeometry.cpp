#include "Actors/WeaponGeometry.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

#include "Content/ActorAssets.hpp"
#include "Content/WepFile.hpp"
#include "Render/ModelMesh.hpp"

namespace VS::Actors {

WeaponGeometryInstance::WeaponGeometryInstance(
    std::shared_ptr<const WeaponGeometryResource> definition)
    : resource(std::move(definition)) {
  if (!resource) {
    throw std::invalid_argument("weapon instance requires a geometry resource");
  }
  pose.resize(std::max<std::size_t>(resource->bones.size(), 1));
  matrices.resize(pose.size());
  screens.resize(resource->mesh.vertices.size());
  depths.resize(screens.size());
}

std::expected<std::shared_ptr<const WeaponGeometryResource>, std::string>
BuildWeaponGeometry(std::shared_ptr<const Content::WepModelDocument> definition,
                    std::uint8_t texture_slot) {
  if (!definition) return std::unexpected("weapon geometry: no definition");
  if (texture_slot >= Content::kWeaponTextureSlots) {
    return std::unexpected("weapon geometry: invalid texture lease");
  }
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
  constexpr unsigned kHalfPageWidth = 64;
  constexpr unsigned kTextureY = 224;
  constexpr unsigned kByteMask = 255;
  constexpr unsigned kUvByteBits = 8;
  for (auto& part : resource->mesh.parts) {
    for (auto& polygon : part) {
      for (std::size_t corner = 0; corner < polygon.corners; ++corner) {
        auto& uv = polygon.uvs[corner];
        const unsigned u =
            (uv + (texture_slot & 1U) * kHalfPageWidth) & kByteMask;
        const unsigned v = ((uv >> kUvByteBits) + kTextureY) & kByteMask;
        uv = static_cast<std::uint16_t>(u | (v << kUvByteBits));
      }
    }
  }
  return resource;
}

}  // namespace VS::Actors
