#include "Render/ModelMesh.hpp"

#include <cstddef>
#include <cstdint>
#include <format>
#include <string>

#include "Content/ShpModelFiles.hpp"

namespace VS::Render {

static_assert(Content::kShpPartCount == kModelPolygonParts);
static_assert(Content::kShpBodyPartCount == kModelLimbGroups);
static_assert(Content::kShpMaxCorners == kModelPolygonCorners);

std::expected<ModelMesh, std::string> BuildModelMesh(
    const Content::ShpModel& model) {
  if (auto valid = Content::ValidateShpModel(model); !valid) {
    return std::unexpected(valid.error());
  }
  ModelMesh mesh;
  mesh.colored = model.colored;
  mesh.vertices.reserve(model.vertices.size());
  for (const Content::ShpVertex& vertex : model.vertices) {
    mesh.vertices.push_back({vertex.x, vertex.y, vertex.z});
  }
  mesh.groups.reserve(model.groups.size());
  for (const Content::ShpGroup& group : model.groups) {
    mesh.groups.push_back({group.bone, group.end});
  }
  for (std::size_t part = 0; part < kModelPolygonParts; ++part) {
    std::uint64_t total = 0;
    for (std::size_t limb = 0; limb < kModelLimbGroups; ++limb) {
      const auto count = model.limb_ranges.at(part * kModelLimbGroups + limb);
      mesh.limb_ranges.at(part).at(limb) = count;
      total += count;
    }
    if (total > model.parts.at(part).size()) {
      return std::unexpected(
          std::format("part {} limb ranges exceed its polygon count", part));
    }
    auto& faces = mesh.parts.at(part);
    faces.reserve(model.parts.at(part).size());
    for (const Content::ShpPolygon& polygon : model.parts.at(part)) {
      ModelPolygon face{.corners = polygon.corners, .flags = polygon.flags};
      for (std::size_t corner = 0; corner < polygon.corners; ++corner) {
        face.vertices.at(corner) = polygon.vertices.at(corner);
        face.uvs.at(corner) =
            polygon.uvs.at(Content::ShpUvSlot(polygon.corners, corner));
        face.colors.at(corner) = polygon.colors.at(corner);
      }
      faces.push_back(face);
    }
  }
  return mesh;
}

}  // namespace VS::Render
