#include "Actors/ActorGeometry.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <format>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

#include "Actors/ActorRecord.hpp"
#include "Actors/SequencePlayback.hpp"
#include "Actors/ShpModel.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Render/ModelMesh.hpp"

namespace VS::Actors {

ActorGeometryInstance::ActorGeometryInstance(
    std::shared_ptr<const ActorGeometryResource> definition)
    : resource(std::move(definition)) {
  if (!resource || !resource->definition) {
    throw std::invalid_argument("actor instance requires a geometry resource");
  }
  vertices = resource->mesh.vertices;
  screens.resize(vertices.size());
  depths.resize(vertices.size());
  pose_lock_slots.reserve(resource->definition->shp.bones.size());
  for (const auto& bone : resource->definition->shp.bones) {
    pose_lock_slots.push_back(bone.pose_lock_slot);
  }
}

std::expected<std::shared_ptr<const ActorGeometryResource>, std::string>
BuildActorGeometry(std::shared_ptr<const Content::ShpModelDocument> definition,
                   std::uint8_t texture_v) {
  if (!definition) return std::unexpected("actor geometry: no definition");
  const auto& bones = definition->shp.bones;
  if (bones.size() > kMaxPoseBones) {
    return std::unexpected(std::format(
        "{}: actor skeleton exceeds pose capacity", definition->id));
  }
  constexpr unsigned kLastPoseLockSlot = 2;
  for (std::size_t bone = 1; bone < bones.size(); ++bone) {
    if (bones[bone].parent >= bone ||
        bones[bone].pose_lock_slot > kLastPoseLockSlot) {
      return std::unexpected(
          std::format("{}: bone {} has an invalid parent or pose-lock slot",
                      definition->id, bone));
    }
  }
  auto mesh = Render::BuildModelMesh(definition->shp);
  if (!mesh) {
    return std::unexpected(std::format("{}: {}", definition->id, mesh.error()));
  }
  constexpr unsigned kByteMask = 255;
  constexpr unsigned kUvByteBits = 8;
  for (auto& part : mesh->parts) {
    for (auto& polygon : part) {
      for (std::size_t corner = 0; corner < polygon.corners; ++corner) {
        auto& uv = polygon.uvs[corner];
        const unsigned v = ((uv >> kUvByteBits) + texture_v) & kByteMask;
        uv = static_cast<std::uint16_t>((uv & kByteMask) | (v << kUvByteBits));
      }
    }
  }
  auto resource = std::make_shared<ActorGeometryResource>();
  resource->definition = std::move(definition);
  resource->mesh = *std::move(mesh);
  resource->texture_v = texture_v;
  return resource;
}

bool MoveActorGeometryVertex(ActorGeometryInstance& instance,
                             std::size_t vertex,
                             const Render::ModelVertex& delta) {
  if (vertex >= instance.vertices.size()) return false;
  auto& position = instance.vertices[vertex];
  const auto add = [](std::int16_t value, std::int16_t move) {
    return Core::Math::WrapSigned16(static_cast<std::uint32_t>(value) +
                                    static_cast<std::uint32_t>(move));
  };
  position = {add(position.x, delta.x), add(position.y, delta.y),
              add(position.z, delta.z)};
  instance.projected = false;
  return true;
}

bool HasLiveActorModel(const ActorRecord& actor) {
  return LiveActorGeometry(actor) != nullptr || actor.instance.model != nullptr;
}

std::optional<Content::ShpBone> ReadLiveActorBone(const ActorRecord& actor,
                                                  std::size_t index) {
  if (index >= actor.instance.bone_count) return std::nullopt;
  if (const auto* native = LiveActorGeometry(actor)) {
    const auto& bones = native->resource->definition->shp.bones;
    if (index >= bones.size() || index >= native->pose_lock_slots.size()) {
      return std::nullopt;
    }
    auto bone = bones[index];
    bone.pose_lock_slot = native->pose_lock_slots[index];
    return bone;
  }
  const std::size_t offset = sizeof(ShpModel) + index * sizeof(ShpBone);
  if (actor.instance.model == nullptr ||
      actor.model_data_size < offset + sizeof(ShpBone)) {
    return std::nullopt;
  }
  ShpBone bone;
  std::memcpy(&bone,
              reinterpret_cast<const std::byte*>(actor.instance.model) + offset,
              sizeof bone);
  return Content::ShpBone{
      .length = bone.length,
      .parent = bone.parent_index,
      .reserved5 = bone.reserved5,
      .tag = bone.tag,
      .limb_ids = bone.limb_ids,
      .auxiliary_tag = bone.auxiliary_tag,
      .reserved9 = bone.reserved9,
      .joint_init = bone.joint_init_value,
      .pose_lock_slot = bone.pose_lock_slot,
      .reserved13 = {bone.reserved0d, bone.reserved0e, bone.reserved0f}};
}

bool SetLiveActorBonePoseLock(ActorRecord& actor, int bone, int lock_slot) {
  constexpr int kLastPoseLockSlot = 2;
  if (bone < 0 || lock_slot < 0 || lock_slot > kLastPoseLockSlot ||
      !ReadLiveActorBone(actor, static_cast<std::size_t>(bone))) {
    Core::Warnf("actors", "Bone pose lock refused bone %d slot %d", bone,
                lock_slot);
    return false;
  }
  if (auto* native = LiveActorGeometry(actor)) {
    native->pose_lock_slots[static_cast<std::size_t>(bone)] =
        static_cast<std::uint8_t>(lock_slot);
  } else {
    actor.instance.model->bones[bone].pose_lock_slot =
        static_cast<std::uint8_t>(lock_slot);
  }
  return true;
}

}  // namespace VS::Actors
