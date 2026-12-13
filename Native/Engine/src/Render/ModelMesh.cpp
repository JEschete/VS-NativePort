#include "Render/ModelMesh.hpp"

#include <algorithm>
#include <array>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <vector>

#include "Content/ShpModelFiles.hpp"

namespace VS::Render {
namespace {

// UVs are whole texels, so a hull's corners clipped to a texel have
// denominators below 256: where it reaches the half-open texel, it also
// reaches the texel shrunk by 1/kTexelScale at its far edges.
constexpr std::int64_t kTexelScale = 1024;
constexpr std::uint16_t kUvByteMask = 0xFFU;

struct ScaledPoint {
  std::int64_t u = 0;
  std::int64_t v = 0;
};

using UvTriangle = std::array<ScaledPoint, kModelTriangleCorners>;

ScaledPoint ScaledUv(std::uint16_t uv) {
  return {.u = std::int64_t{uv & kUvByteMask} * kTexelScale,
          .v = std::int64_t{uv >> CHAR_BIT} * kTexelScale};
}

using TriangleEdge = std::array<std::size_t, kModelTriangleCorners>;

// The texel's axes overlap by construction; a triangle edge's normal is the
// remaining separating axis.
bool ReachesTexel(const UvTriangle& corners, std::int64_t x, std::int64_t y) {
  // Each edge lists its (from, to) corners, then the triangle's remaining one.
  static constexpr std::array<TriangleEdge, kModelTriangleCorners> kEdges{
      {{0, 1, 2}, {1, 2, 0}, {2, 0, 1}}};
  const std::int64_t left = x * kTexelScale;
  const std::int64_t top = y * kTexelScale;
  const std::int64_t right = left + kTexelScale - 1;
  const std::int64_t bottom = top + kTexelScale - 1;
  const std::array<ScaledPoint, 4> texel{{{.u = left, .v = top},
                                          {.u = right, .v = top},
                                          {.u = left, .v = bottom},
                                          {.u = right, .v = bottom}}};
  for (const auto& [from_index, to_index, other_index] : kEdges) {
    const auto& from = corners[from_index];
    const auto& to = corners[to_index];
    const auto& other = corners[other_index];
    const ScaledPoint normal{.u = from.v - to.v, .v = to.u - from.u};
    const auto project = [&normal](const ScaledPoint& point) {
      return point.u * normal.u + point.v * normal.v;
    };
    const auto [low, high] = std::minmax({project(from), project(other)});
    std::int64_t texel_low = project(texel[0]);
    std::int64_t texel_high = texel_low;
    for (const auto& point : texel) {
      texel_low = std::min(texel_low, project(point));
      texel_high = std::max(texel_high, project(point));
    }
    if (texel_high < low || texel_low > high) return false;
  }
  return true;
}

void MarkTriangle(TextureFootprint& footprint, const UvTriangle& corners) {
  if (footprint.width == 0 || footprint.height == 0) return;
  const auto [u_low, u_high] =
      std::minmax({corners[0].u, corners[1].u, corners[2].u});
  const auto [v_low, v_high] =
      std::minmax({corners[0].v, corners[1].v, corners[2].v});
  const std::int64_t last_x = std::min<std::int64_t>(
      u_high / kTexelScale, std::int64_t{footprint.width} - 1);
  const std::int64_t last_y = std::min<std::int64_t>(
      v_high / kTexelScale, std::int64_t{footprint.height} - 1);
  for (std::int64_t y = v_low / kTexelScale; y <= last_y; ++y) {
    for (std::int64_t x = u_low / kTexelScale; x <= last_x; ++x) {
      if (ReachesTexel(corners, x, y)) {
        footprint.sampled[static_cast<std::size_t>(y) * footprint.width +
                          static_cast<std::size_t>(x)] = 1;
      }
    }
  }
}

}  // namespace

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

TextureFootprint ModelTextureFootprint(const ModelMesh& mesh,
                                       std::uint32_t width,
                                       std::uint32_t height) {
  TextureFootprint footprint{
      .width = width,
      .height = height,
      .sampled = std::vector<std::uint8_t>(std::size_t{width} * height)};
  // A quad's hull is the union of every corner triple, which covers either
  // diagonal's split.
  constexpr std::array<std::array<std::size_t, kModelTriangleCorners>, 4>
      kTriples{{{0, 1, 2}, {0, 1, 3}, {0, 2, 3}, {1, 2, 3}}};
  for (const auto& faces : mesh.parts) {
    for (const auto& face : faces) {
      for (const auto& triple : kTriples) {
        if (triple.back() >= face.corners) continue;
        MarkTriangle(footprint, {ScaledUv(face.uvs.at(triple[0])),
                                 ScaledUv(face.uvs.at(triple[1])),
                                 ScaledUv(face.uvs.at(triple[2]))});
      }
    }
  }
  return footprint;
}

}  // namespace VS::Render
