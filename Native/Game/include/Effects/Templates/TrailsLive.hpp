#pragma once
// Hand-maintained (tools/port/owned.csv).

#include "Effects/Templates/TrailCore.hpp"
#include "Effects/TrailEmitter.hpp"

namespace VS::Effects {
struct LiveEffectInstance;
struct LiveParticleDefinition;
struct LiveParticleEmitterScratch;
struct LiveRendererSlot;
}  // namespace VS::Effects

// Live bindings for the five- and nine-sample trail template instances
// (TrailTarget.cpp ... TrailRender.cpp). RunLiveTrailStage and
// RunLiveTrailNineStage load one emitter's definition ranges, emitter scratch
// and trail buffer into the typed records, run a stage over them with the
// host bound to the current effect package and instance, the GTE, the BIOS
// generator, the emitter's texture animation and transparency samples and the
// frame's ordering table and primitive buffer, and store the scratch and
// trails back. Curves and textures are read only within the current package's
// recorded extents (PackageExtents.hpp); a stage whose data the package lacks
// samples 0 or draws nothing, with a diagnostic, instead of indexing past it.
// The behavior catalog (Behaviors.hpp) runs each overlay's emitter lifecycle
// (TrailEmitterLive.hpp) with its own emission cursor and stage set.
namespace VS::Effects::Templates {
void RunLiveTrailStage(TrailStage stage,
                       const LiveParticleDefinition& definition,
                       LiveParticleEmitterScratch& scratch,
                       LiveEffectInstance& instance, LiveTrailState& state);
// RunLiveTrailStage over a nine-sample emitter (trails9.h).
void RunLiveTrailNineStage(TrailNineStage stage,
                           const LiveParticleDefinition& definition,
                           LiveParticleEmitterScratch& scratch,
                           LiveEffectInstance& instance,
                           LiveTrailNineState& state);

// The src/EFFECT/trails9.h overlays' stage instances are byte-identical
// (TrailTarget.cpp ... TrailRender.cpp carry each one's decomp provenance), so
// every nine-sample overlay runs these.
extern const TrailNineStages kTrailNineStages;
}  // namespace VS::Effects::Templates
