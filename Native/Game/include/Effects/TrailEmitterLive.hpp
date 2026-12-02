#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstdint>
#include <string_view>

#include "Effects/Templates/TrailCore.hpp"
#include "Effects/TrailEmitter.hpp"

namespace VS::Effects {
struct LiveEffectInstance;
struct LiveRendererSlot;
}  // namespace VS::Effects

namespace VS::Content {
// PLG074's emission cursor in the overlay module image (ModuleData.cpp).
extern int plg074TrailEmissionCounter[1];
}  // namespace VS::Content

namespace VS::Effects {
struct LiveParticleDefinition;
struct LiveParticleEmitterScratch;

// Live binding for the five- and nine-sample trail emitters (TrailEmitter.cpp):
// the current effect package and instance, the emitter scratch block, the GTE,
// the BIOS generator, the high-end heap and the overlay's trail stages
// (TrailsLive.hpp). Definitions, curves and transforms are read only within
// the current package's recorded extents (PackageExtents.hpp); an emitter
// whose data the package lacks is refused with a diagnostic instead of
// indexing past it, and a missing instance, transform, slot or heap stops or
// ignores the call with a diagnostic (#271).
// One overlay's emitter: its name in diagnostics, its emission cursor
// (VS_TRAIL_CORNER_STATE) and its target, control, init, update and render
// instances.
template <typename Stages>
struct BasicLiveTrailOverlay {
  std::string_view name;
  std::int32_t* corner = nullptr;
  const Stages* stages = nullptr;
};
using LiveTrailOverlay = BasicLiveTrailOverlay<Templates::TrailStages>;
using LiveTrailNineOverlay = BasicLiveTrailOverlay<Templates::TrailNineStages>;

// trails5.h:27 VS_TRAIL_ORIGIN_FUNCTION: places the first spline point of
// each trail, advancing the overlay's emission cursor.
void GenerateLiveTrailOrigins(const LiveParticleDefinition& definition,
                              LiveParticleEmitterScratch& scratch,
                              LiveEffectInstance& instance,
                              LiveTrailState& state,
                              const LiveTrailOverlay& overlay);
// trails5.h:677 VS_TRAIL_DISPATCH_FUNCTION: one lifecycle command for the
// overlay's renderer slot; returns whether the emitter stays attached.
[[nodiscard]] bool RunTrailBehavior(LiveRendererSlot& slot,
                                    TrailEmitterCommand command,
                                    std::int32_t packed,
                                    const LiveTrailOverlay& overlay);

// trails9.h:27 VS_TRAIL_ORIGIN_FUNCTION over a nine-sample emitter.
void GenerateLiveTrailNineOrigins(const LiveParticleDefinition& definition,
                                  LiveParticleEmitterScratch& scratch,
                                  LiveEffectInstance& instance,
                                  LiveTrailNineState& state,
                                  const LiveTrailNineOverlay& overlay);
// trails9.h:685 VS_TRAIL_DISPATCH_FUNCTION: the lifecycle of a nine-sample
// emitter, which holds at most eight trails and nine transparency samples.
[[nodiscard]] bool RunTrailNineBehavior(LiveRendererSlot& slot,
                                        TrailEmitterCommand command,
                                        std::int32_t packed,
                                        const LiveTrailNineOverlay& overlay);

// PLG074 reuses PLG073's byte-identical stage instances (F01989-F01993 are
// duplicates of F01978-F01982) with its own emission cursor; its behavior
// (PLG074.Trail, EFFPURGE.BIN entry 89) runs them.
extern const Templates::TrailStages kPlg074TrailStages;
// PLG074 func_800FB414: places the first spline point of each trail.
void GenerateLivePlg074TrailOrigins(const LiveParticleDefinition& definition,
                                    LiveParticleEmitterScratch& scratch,
                                    LiveEffectInstance& instance,
                                    LiveTrailState& state);
}  // namespace VS::Effects
