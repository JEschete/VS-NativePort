#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstdint>

#include "Effects/Templates/Grid.hpp"
#include "Effects/Templates/Mesh10.hpp"
#include "Effects/Templates/SurfaceCore.hpp"

namespace VS::Effects {
struct LiveRendererSlot;
}  // namespace VS::Effects

// Live binding for the grid, ten-vertex mesh, surface, mirrored surface and
// rotating surface template instances (Grid.cpp, Mesh10.cpp, Surface.cpp,
// MirrorSurface.cpp, RotatingSurface.cpp). Each runner runs one command of an
// instance with its overlay's profile or model (the behavior catalog,
// Behaviors.hpp, binds each overlay) and binds the slot state, the current
// effect package and instance, the emitter scratch block, the GTE, the BIOS
// generator, the high-end heap and the frame's ordering table and primitive
// buffer to SurfaceHost. Definitions, curves, transforms and particle events
// are read only within the current package's recorded extents
// (PackageExtents.hpp); a surface whose data the package lacks is refused with
// a diagnostic instead of indexing past it. Each returns false once the
// surface has finished.
namespace VS::Effects::Templates {
using GridInstance = bool (*)(SurfaceCommand, std::int32_t, GridHost&);
// A Surface or MirrorSurface instance, given its overlay's profile.
using SheetInstance = bool (*)(SurfaceCommand, std::int32_t, SurfaceProfile,
                               SheetHost&);
using RotatingSurfaceInstance = bool (*)(SurfaceCommand, std::int32_t,
                                         SheetHost&);
using Mesh10Instance = bool (*)(SurfaceCommand, std::int32_t, Mesh10Model,
                                Mesh10Host&);

[[nodiscard]] bool RunGridBehavior(LiveRendererSlot& slot,
                                   SurfaceCommand command, std::int32_t packed,
                                   GridInstance instance);
[[nodiscard]] bool RunSurfaceBehavior(LiveRendererSlot& slot,
                                      SurfaceCommand command,
                                      std::int32_t packed,
                                      SurfaceProfile profile,
                                      SheetInstance instance);
[[nodiscard]] bool RunMirrorSurfaceBehavior(LiveRendererSlot& slot,
                                            SurfaceCommand command,
                                            std::int32_t packed,
                                            SurfaceProfile profile,
                                            SheetInstance instance);
[[nodiscard]] bool RunRotatingSurfaceBehavior(LiveRendererSlot& slot,
                                              SurfaceCommand command,
                                              std::int32_t packed,
                                              RotatingSurfaceInstance instance);
[[nodiscard]] bool RunMesh10Behavior(LiveRendererSlot& slot,
                                     SurfaceCommand command,
                                     std::int32_t packed, Mesh10Model model,
                                     Mesh10Instance instance);
}  // namespace VS::Effects::Templates
