#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstdint>

#include "Battle/TargetingDraw.hpp"
#include "Core/Math/Records.hpp"

// The ABI-compatible entries of the target sphere's drawing (SphereDraw.hpp)
// over the live target sphere, its working copies (SphereWorkspace), the
// field scene and the room's collision map.
namespace VS::Battle {
struct SphereWireJoint;
void SubmitSphereWireLine(const TargetWirePoint& start,
                          const TargetWirePoint& end, TargetWireColor color,
                          int intensity, SphereWireJoint* joint = nullptr,
                          std::uint64_t first_corner = 0);
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
void LiveDrawSphereWireLine(VS::Core::Math::SVECTOR* start,
                            VS::Core::Math::SVECTOR* end, std::uint32_t color,
                            int intensity);
void LiveDrawSphere();
// Returns the yaw basis rows (SphereWorkspace::camera_basis).
void* LiveBuildSphereCameraBasis();
void LiveDrawSpherePositionCursor(VS::Core::Math::SVECTOR* position,
                                  int lock_pitch);
void LiveCacheSphereTerrainRow(VS::Core::Math::SVECTOR* position,
                               std::uint32_t row);
}  // namespace VS::Battle
