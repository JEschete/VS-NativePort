#include "Actors/ActorGeometry.hpp"

#include <algorithm>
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

bool ApplyActorModelLayout(ActorRecord& actor,
                           const Content::ShpLayout& layout) {
  const auto valid = Content::ValidateShpLayout(layout);
  if (!valid) {
    Core::Warnf("actors", "Actor layout refused: %s", valid.error().c_str());
    return false;
  }
  for (std::size_t i = 0; i < layout.texture_overlays.size(); ++i) {
    const auto& source = layout.texture_overlays[i];
    actor.texture_overlays[i] = {source.x, source.y, source.width,
                                 source.height};
  }
  for (std::size_t i = 0; i < layout.texture_cell_origins.size(); ++i) {
    const auto& source = layout.texture_cell_origins[i];
    actor.texture_cell_origins[i] = {source.x, source.y, source.columns,
                                     source.reserved3};
  }
  for (std::size_t i = 0; i < layout.texture_scroll_bounds.size(); ++i) {
    const auto& source = layout.texture_scroll_bounds[i];
    actor.texture_scroll_bounds[i] = {source.x,
                                      source.y,
                                      source.width,
                                      source.height,
                                      source.initial_step_x,
                                      source.initial_step_y,
                                      static_cast<std::uint8_t>(source.bounces),
                                      source.reserved_bits1,
                                      source.interval};
  }
  actor.collision_radius = layout.collision_radius;
  actor.collision_height = layout.collision_height;
  actor.occupancy_radius = layout.occupancy_radius;
  actor.occupancy_height = layout.occupancy_height;
  actor.reserved644 = layout.reserved644;
  actor.target_point_height = layout.target_point_height;
  actor.reserved648 = layout.reserved648;
  actor.floor_lit = layout.floor_lit;
  actor.reserved648_bits17 = layout.reserved648_bits17;
  actor.shadow_radius = layout.shadow_radius;
  actor.shadow_radius_expand_rate = layout.shadow_radius_expand_rate;
  actor.shadow_radius_shrink_rate = layout.shadow_radius_shrink_rate;
  actor.reserved652 = layout.reserved652;
  actor.reserved654 = layout.reserved654;
  actor.menu_camera_distance = layout.menu_camera_distance;
  actor.reserved658 = layout.reserved658;
  actor.anchor_height = layout.anchor_height;
  actor.reserved65c = layout.reserved65c;
  actor.reserved660 = layout.reserved660;
  std::ranges::copy(layout.reserved6bc, actor.reserved6bc);
  std::ranges::copy(layout.reserved6d4, actor.reserved6d4);
  std::ranges::fill(actor.battle_sequence_lbas, 0);
  std::ranges::fill(actor.battle_sequence_sizes, 0);
  std::ranges::fill(actor.special_sequence_lbas, 0);
  std::ranges::fill(actor.special_sequence_sizes, 0);
  return true;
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
