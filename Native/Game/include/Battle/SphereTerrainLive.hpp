#pragma once

#include "Core/Math/Records.hpp"

namespace VS::Battle {
// Applies DrawSphereTerrainIntersection to the active target sphere, projecting
// through the frame view matrix and the shared projection captured on entry and
// submitting additive field lines. Throws std::runtime_error without an
// active sphere or field session.
void DrawLiveSphereTerrainIntersection(const VS::Core::Math::SVECTOR& position,
                                       const VS::Core::Math::MATRIX& shape,
                                       int scale);
}  // namespace VS::Battle
