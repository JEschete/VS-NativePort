#pragma once

#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "Actors/ModelRendering.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/WepModelFiles.hpp"
#include "Core/Math/Records.hpp"
#include "Render/ModelGeometry.hpp"

namespace VS::Actors {

struct WeaponModel;

struct WeaponGeometryResource {
  std::shared_ptr<const Content::WepModelDocument> definition;
  Render::ModelMesh mesh;
  std::vector<WeaponBone> bones;
};

struct WeaponGeometryInstance {
  std::shared_ptr<const WeaponGeometryResource> resource;
  // Two hands can share the mesh and use different material variants.
  std::optional<Content::EquipmentAppearance> appearance;
  std::vector<Core::Math::Transform3> pose;
  std::vector<Core::Math::MATRIX> matrices;
  std::vector<std::int32_t> screens;
  std::vector<std::int32_t> depths;
  bool projected = false;

  explicit WeaponGeometryInstance(
      std::shared_ptr<const WeaponGeometryResource> definition);
};

[[nodiscard]]
std::expected<std::shared_ptr<const WeaponGeometryResource>, std::string>
BuildWeaponGeometry(std::shared_ptr<const Content::WepModelDocument> definition,
                    std::uint8_t texture_slot);

// Only the binding for this exact live record can supply its mutable state.
[[nodiscard]] WeaponGeometryInstance* LiveWeaponGeometry(
    const WeaponModel& record);

}  // namespace VS::Actors
