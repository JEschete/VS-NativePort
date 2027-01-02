// Hand-maintained (tools/port/owned.csv).
#include "Battle/TargetingDrawLive.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <span>

#include "Battle/BattleTypes.hpp"
#include "Battle/Sphere.hpp"
#include "Battle/SphereDraw.hpp"
#include "Battle/SphereDrawLive.hpp"
#include "Battle/SphereGeometryLive.hpp"
#include "Battle/TargetVolume.hpp"
#include "Battle/TargetingDraw.hpp"
#include "Core/Log.hpp"
#include "Core/Math/MatrixLive.hpp"
#include "Core/Math/Projection.hpp"
#include "Core/Math/Records.hpp"
#include "Render/FrameProjection.hpp"
#include "Render/NativeRenderer.hpp"
#include "Render/Render.hpp"

using VS::Battle::ShapeVertex;
using VS::Battle::TargetVolume;

namespace VS::Battle {
namespace {
namespace math = Core::Math;

static_assert(std::size(VS::Battle::TargetSphereRecord{}.wire_vertices) ==
              kTargetWireVertices);

class LiveWireCanvas final : public TargetWireCanvas {
 public:
  explicit LiveWireCanvas(std::uint32_t generation)
      : first_corner_(std::uint64_t{generation}
                      << std::numeric_limits<std::uint32_t>::digits) {}

  math::Mat3 VolumeTransform(const TargetVolumeExtents& extents,
                             std::int16_t angle) override {
    std::array<std::uint8_t, kTargetVolumeExtents> scale{};
    std::copy(extents.begin(), extents.end(), scale.begin());
    return math::MatrixOf(
        *BuildSphereVolumeTransformEntry(scale.data(), angle));
  }

  void BeginProjection() override {
    const auto* gpu = Render::LiveNativeRenderer();
    scaled_ = gpu && gpu->ResolutionScale() > 1;
    joint_ = {};
    transform_ = math::TransformOf(Render::FrameScratchpad().view_matrix);
    projection_ = VS::Render::LiveFrameProjection();
  }

  TargetWirePoint Project(const TargetWorldPoint& world) override {
    // Count source vertices, not visible segments: a collapsed or clipped
    // line must not shift the identities of the remaining strip corners.
    if (first_corner_) first_corner_ += Render::kDrawQuadCorners;
    const auto point = math::ProjectVertex(transform_, projection_,
                                           {world[0], world[1], world[2]});
    return {.x = point.screen_x,
            .y = point.screen_y,
            .depth = static_cast<std::int16_t>(point.QuarterDepth())};
  }

  void DrawLine(const TargetWirePoint& start, const TargetWirePoint& end,
                TargetWireColor color, int intensity) override {
    SubmitSphereWireLine(start, end, color, intensity,
                         scaled_ ? &joint_ : nullptr, first_corner_);
  }

 private:
  std::uint64_t first_corner_;
  bool scaled_ = false;
  SphereWireJoint joint_;
  math::Transform3 transform_{};
  math::PerspectiveProjection projection_{};
};
}  // namespace

// decomp: BATTLE.PRG func_800C0B50 (src/BATTLE/BATTLE.PRG/57B1C.c:294).
void DrawLiveSphereVolumeWireframe(TargetVolume* shape, int color,
                                   std::uint32_t generation) {
  const auto* sphere = reinterpret_cast<VS::Battle::TargetSphereRecord*>(
      VS::Battle::targetSphere);
  if (sphere == nullptr || shape == nullptr || sphere->vertex_count < 2) return;
  const auto count = static_cast<std::size_t>(sphere->vertex_count);
  if (count > kTargetWireVertices) {
    VS::Core::LogError("targeting", "Invalid wireframe vertex count {}",
                       sphere->vertex_count);
    std::abort();
  }
  std::array<TargetWireVertex, kTargetWireVertices> vertices{};
  for (std::size_t index = 0; index < count; ++index) {
    const ShapeVertex& source = sphere->wire_vertices[index];
    vertices[index] = {
        .position = {source.xyz[0], source.xyz[1], source.xyz[2]},
        .segment = source.segment};
  }
  const TargetWireState wire{.phase_a = sphere->wire_phase_a,
                             .phase_b = sphere->wire_phase_b,
                             .phase_c = sphere->wire_phase_c,
                             .pulse = sphere->wire_shape,
                             .depth = sphere->depth,
                             .vertices = std::span(vertices).first(count)};
  const TargetWireVolume volume{
      .extents = {shape->scale.extents[0], shape->scale.extents[1],
                  shape->scale.extents[2], shape->scale.extents[3]},
      .angle = shape->angle,
      .position = {shape->position[0], shape->position[1], shape->position[2]}};
  LiveWireCanvas canvas(generation);
  DrawSphereVolumeWireframe(wire, volume, static_cast<std::uint32_t>(color),
                            canvas);
}
}  // namespace VS::Battle
