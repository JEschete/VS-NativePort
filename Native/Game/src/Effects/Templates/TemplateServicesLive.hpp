#pragma once
// The Live services the ring and surface template hosts share (RingsLive.cpp,
// SurfacesLive.cpp): the current package's particle definitions and curves,
// the emitter scratch, explicit projection, texture animation and field scene.
// The particle-set host (ParticlesLive.cpp) and the Analyze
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
void SubmitEffectDraw(std::string_view name, Render::DrawPolygon draw,
                      const EffectMaterial& material, std::int32_t depth);

template <typename Face>
[[nodiscard]] Render::DrawPolygon EffectFace(const Face& face, bool gouraud) {
  constexpr unsigned kHalfwordBits = 16;
  Render::DrawPolygon draw{
      .material = {.gouraud = gouraud,
                   .textured = true,
                   .semi_transparent = true,
                   .dither = false},
      .corner_count = static_cast<std::uint8_t>(face.screens.size())};
  for (std::size_t index = 0; index < face.screens.size(); ++index) {
    const auto color = [&] {
      if constexpr (requires { face.colors; }) {
        return face.colors.at(index);
      } else {
        return face.color;
      }
    }();
    const auto screen = face.screens.at(index);
    const auto uv = face.uvs.at(index);
    draw.corners.at(index) = {Core::Math::WrapSigned16(screen),
                              Core::Math::WrapSigned16(screen >> kHalfwordBits),
                              color.r,
                              color.g,
                              color.b,
                              uv.u,
                              uv.v};
  }
  return draw;
}

template <typename Face>
void SubmitEffectFace(std::string_view name, const Face& face,
                      std::int32_t depth, bool gouraud) {
  SubmitEffectDraw(name, EffectFace(face, gouraud), face.material, depth);
}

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
  template <typename Face>
  void Submit(const Face& face, std::int32_t depth, bool gouraud = true) const {
    SubmitEffectFace(name_, face, depth, gouraud);
  }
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
