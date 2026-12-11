#pragma once
// Hand-maintained (tools/port/owned.csv).

#include "Legacy/Psx.hpp"

// The ABI-compatible entries of the target sphere's drawing (SphereDraw.hpp)
// over the live target sphere, its working copies (SphereWorkspace), the
// frame view and projection, the frame's primitive buffer and ordering table
// and the room's collision map. The center depth and the position cursor
// project from explicit copies of the view and projection; the sphere draw
// still loads the view into the GTE for the rest of the frame. Null or
// out-of-range inputs and a missing frame buffer are refused with a throttled
// diagnostic instead of being dereferenced.
namespace VS::Battle {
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
