#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "Content/ShpModelFiles.hpp"
#include "Render/ModelGeometry.hpp"

namespace VS::Actors {

struct ActorRecord;

struct ActorGeometryResource {
  std::shared_ptr<const Content::ShpModelDocument> definition;
  Render::ModelMesh mesh;
};

struct ActorGeometryInstance {
  std::shared_ptr<const ActorGeometryResource> resource;
  std::vector<Render::ModelVertex> vertices;
  std::vector<std::uint8_t> pose_lock_slots;
  std::vector<std::int32_t> screens;
  std::vector<std::int32_t> depths;
  std::vector<Render::ProjectionDetail> details;
  bool projected = false;
  std::uint32_t motion_id = Render::NewModelMotionId();
  std::uint32_t shadow_motion_id = Render::NewModelMotionId();

  explicit ActorGeometryInstance(
      std::shared_ptr<const ActorGeometryResource> definition);
};

// Compiles image-local geometry independently of texture leases.
[[nodiscard]]
std::expected<std::shared_ptr<const ActorGeometryResource>, std::string>
BuildActorGeometry(std::shared_ptr<const Content::ShpModelDocument> definition);

[[nodiscard]] bool MoveActorGeometryVertex(ActorGeometryInstance& instance,
                                           std::size_t vertex,
                                           const Render::ModelVertex& delta);

// The caller owns record/texture initialization; its skeleton count must match.
[[nodiscard]] bool BindLiveActorGeometry(
    int slot, std::shared_ptr<const Content::ShpModelDocument> definition);
[[nodiscard]] ActorGeometryInstance* LiveActorGeometry(
    const ActorRecord& actor);
[[nodiscard]] bool HasLiveActorModel(const ActorRecord& actor);
// Applies named layout values; source bank addresses remain in the definition.
[[nodiscard]] bool ApplyActorModelLayout(ActorRecord& actor,
                                         const Content::ShpLayout& layout);
[[nodiscard]] std::optional<Content::ShpBone> ReadLiveActorBone(
    const ActorRecord& actor, std::size_t index);
[[nodiscard]] bool SetLiveActorBonePoseLock(ActorRecord& actor, int bone,
                                            int lock_slot);

}  // namespace VS::Actors
