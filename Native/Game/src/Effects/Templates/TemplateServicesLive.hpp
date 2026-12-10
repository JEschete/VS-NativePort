#pragma once
// The Live services the ring and surface template hosts share (RingsLive.cpp,
// SurfacesLive.cpp): the current package's particle definitions and curves,
// the emitter scratch, explicit projection, texture animation and frame's scene
// ordering table. The particle-set host (ParticlesLive.cpp) and the Analyze
// grid host (AnalyzeGridLive.cpp) reuse the definition, range and
// scratch helpers.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include "Core/Math/Interpolation.hpp"
#include "Core/Math/InterpolationLive.hpp"
#include "Core/Math/Projection.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Effects/Templates/RingCore.hpp"
#include "Effects/Templates/SurfaceCore.hpp"

namespace VS::Effects {
struct LiveEffectInstance;
struct LiveParticleDefinition;
struct LiveParticleTextureAnimation;
}  // namespace VS::Effects

namespace VS::Effects::Templates {
// True on the 1st, 2nd, 4th, 8th... occurrence, to keep repeated
// diagnostics readable.
[[nodiscard]] bool ShouldReport(std::uint64_t& count);

// The current package's definition `index`, or null when its recorded
// definition block does not hold it.
[[nodiscard]] const LiveParticleDefinition* PackageDefinition(
    std::size_t index);

[[nodiscard]] RingVectorRange VectorRange(
    std::span<const std::int16_t, Core::Math::kVectorRangeHalfwords> ranges);
[[nodiscard]] std::array<Core::Math::ScalarSpan, 2> PlaneRange(
    std::span<const std::int16_t, Core::Math::kPlaneRangeHalfwords> ranges);

// The fields of `definition` the ring and surface templates read.
[[nodiscard]] SurfaceDefinition SurfaceDefinitionOf(
    const LiveParticleDefinition& definition);

// Stores the values a tick sampled into the emitter scratch; a field the
// template left unset keeps the scratch's value.
void PublishSurfaceScratch(const SurfaceScratch& values);

// The services one template host uses during a command. BeginTick binds the
// current instance and the definition the projection and the actor transform
// read. `name` labels diagnostics.
class LiveTemplateServices {
 public:
  explicit LiveTemplateServices(std::string_view name) : name_(name) {}

  // The definition a create reads, or nothing with a diagnostic.
  [[nodiscard]] std::optional<SurfaceDefinition> CreateDefinition(
      std::uint8_t definition_index) const;
  [[nodiscard]] std::span<const std::uint8_t> FactorCurve(
      std::uint8_t curve) const;
  [[nodiscard]] std::optional<SurfaceTickInputs> BeginTick(
      std::uint8_t definition_index);
  [[nodiscard]] std::int32_t SampleCurve(std::int32_t curve,
                                         std::int32_t distance) const;
  // Capture this host's selected view and projection for subsequent points.
  void BeginProjection(bool effect_view);
  [[nodiscard]] RingProjection Project(RingPoint point) const;
  [[nodiscard]] std::optional<RingTexture> AdvanceTexture(
      LiveParticleTextureAnimation& animation) const;
  // Links `words` into the scene ordering table at `depth`: the first word
  // carries the length above an empty link filled in here.
  void Submit(std::span<const std::uint32_t> words, std::int32_t depth) const;
  [[nodiscard]] Core::Math::Vec3 TransformByActor(RingPoint point) const;
  void EmitParticleEvent(std::uint8_t event, Core::Math::Vec3 position) const;
  // A state record of `bytes`, or null with a diagnostic.
  [[nodiscard]] void* AllocateState(std::size_t bytes) const;
  void StartAnimation(LiveParticleTextureAnimation& animation,
                      SurfaceAnimation source) const;

 private:
  std::string_view name_;
  const LiveParticleDefinition* definition_ = nullptr;
  LiveEffectInstance* instance_ = nullptr;
  Core::Math::Transform3 transform_{};
  Core::Math::PerspectiveProjection projection_{};
};
}  // namespace VS::Effects::Templates
