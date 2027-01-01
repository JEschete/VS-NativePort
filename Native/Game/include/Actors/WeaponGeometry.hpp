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
#include "Render/TextureInstance.hpp"

namespace VS::Actors {

struct WeaponModel;

struct WeaponGeometryResource {
  std::shared_ptr<const Content::WepModelDocument> definition;
  std::shared_ptr<const Render::TextureInstance> texture;
  Render::ModelMesh mesh;
  std::vector<WeaponBone> bones;
};

struct WeaponGeometryInstance {
  std::shared_ptr<const WeaponGeometryResource> resource;
  // Two hands can share the mesh and use different material variants.
  std::optional<Content::EquipmentAppearance> appearance;
  std::shared_ptr<Render::TextureInstance> texture;
  std::vector<Core::Math::Transform3> pose;
  std::vector<Core::Math::MATRIX> matrices;
  std::vector<std::int32_t> screens;
  std::vector<std::int32_t> depths;
  std::vector<Render::ProjectionDetail> details;
  bool projected = false;
  std::uint32_t motion_id = Render::NewModelMotionId();

  explicit WeaponGeometryInstance(
      std::shared_ptr<const WeaponGeometryResource> definition);
};

[[nodiscard]]
std::expected<std::shared_ptr<const WeaponGeometryResource>, std::string>
BuildWeaponGeometry(
    std::shared_ptr<const Content::WepModelDocument> definition);

[[nodiscard]] std::expected<void, std::string> RefreshWeaponPalettes(
    WeaponGeometryInstance& instance, std::uint8_t palette_slot);

// Only the binding for this exact live record can supply its mutable state.
[[nodiscard]] WeaponGeometryInstance* LiveWeaponGeometry(
    const WeaponModel& record);

}  // namespace VS::Actors
