#include "Battle/SphereTerrainLive.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <stdexcept>

#include "Battle/Sphere.hpp"
#include "Battle/SphereDraw.hpp"
#include "Battle/SphereTerrain.hpp"
#include "Battle/TargetVolume.hpp"
#include "Core/Log.hpp"
#include "Core/Math/MatrixLive.hpp"
#include "Core/Math/Projection.hpp"
#include "Core/Math/Records.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/FieldText.hpp"
#include "Render/FrameProjection.hpp"
#include "Render/Render.hpp"

using VS::Core::Math::MATRIX;
using VS::Core::Math::SVECTOR;

namespace {
namespace math = VS::Core::Math;

std::uint64_t refusals = 0;

void Refuse(const char* what) {
  if (std::has_single_bit(++refusals)) {
    VS::Core::LogWarn("battle.sphere",
                      "Sphere drawing refused: {} ({} refusals)", what,
                      refusals);
  }
}

// Every line of a slice uses the same captured view and projection.
class LiveCanvas final : public VS::Battle::SphereTerrainCanvas {
 public:
  [[nodiscard]] VS::Battle::SphereScreenPoint Project(int x, int y,
                                                      int z) override {
    const math::PerspectiveVertex point = math::ProjectVertex(
        transform_, projection_,
        {static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
         static_cast<std::int16_t>(z)});
    return {point.screen_x, point.screen_y, point.QuarterDepth()};
  }

  void DrawLine(int y, int begin, int end, int depth) override {
    constexpr int kGreenShift = 8;
    const auto row = static_cast<std::int16_t>(y);
    const auto line =
        VS::Battle::SphereLine({static_cast<std::int16_t>(begin), row},
                               {static_cast<std::int16_t>(end), row},
                               static_cast<unsigned>(y / 2) << kGreenShift,
                               VS::Render::BlendMode::kAdd);
    if (!VS::Render::SubmitSceneOverlay(depth, std::span(&line, 1),
                                        VS::Render::OverlaySpace::kScene)) {
      Refuse("terrain line outside field capacity");
    }
  }

 private:
  math::Transform3 transform_ =
      math::TransformOf(VS::Render::FrameScratchpad().view_matrix);
  math::PerspectiveProjection projection_ = VS::Render::LiveFrameProjection();
};
}  // namespace

namespace VS::Battle {
void DrawLiveSphereTerrainIntersection(const SVECTOR& position,
                                       const MATRIX& shape, int scale) {
  if (!VS::Battle::targetSphere || !VS::Render::LiveFieldText()) {
    constexpr const char* kMessage =
        "sphere terrain drawing requires initialized targeting state";
    VS::Core::LogError("sphere", "{}", kMessage);
    throw std::runtime_error(kMessage);
  }
  static_assert(offsetof(VS::Battle::TargetSphereRecord, wire_edges) ==
                offsetof(VS::Battle::TargetSphereSetupView, wire_edges));
  const auto& sphere = *reinterpret_cast<const VS::Battle::TargetSphereRecord*>(
      VS::Battle::targetSphere);
  static_assert(sizeof sphere.wire_edges >=
                kSphereWireEdges * sizeof(std::uint16_t));
  std::array<std::uint16_t, kSphereWireEdges> wire_edges{};
  std::memcpy(wire_edges.data(), sphere.wire_edges, sizeof wire_edges);
  const SphereTerrainTables tables{
      std::span<const int, kSphereTerrainCells>(sphere.terrain_heights),
      wire_edges,
      std::span<const std::uint8_t, kSphereTerrainCells>(
          sphere.terrain_row_flags),
      sphere.camera_yaw};
  LiveCanvas canvas;
  DrawSphereTerrainIntersection(
      {position.vx, position.vy, position.vz},
      {shape.m[0][0], shape.m[2][0], shape.m[0][2], shape.m[2][2]}, scale,
      tables, canvas);
}
}  // namespace VS::Battle
