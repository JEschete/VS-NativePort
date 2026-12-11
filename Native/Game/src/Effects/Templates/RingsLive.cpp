// Hand-maintained (tools/port/owned.csv).
#include "Effects/Templates/RingsLive.hpp"

#include <cstdint>
#include <optional>
#include <span>

#include "Core/Log.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Core/RandomLive.hpp"
#include "Effects/EffectInstances.hpp"
#include "Effects/Package.hpp"
#include "Effects/Runtime.hpp"
#include "Effects/Templates/RingCore.hpp"
#include "Effects/Templates/SurfaceCore.hpp"
#include "Effects/Templates/TemplateLiveState.hpp"
#include "Effects/Templates/TemplateServicesLive.hpp"

namespace VS::Effects::Templates {
namespace {
using Core::Math::Vec3;

// The fields of `definition` the ring templates read.
[[nodiscard]] RingDefinition RingDefinitionOf(
    const SurfaceDefinition& definition) {
  const SurfaceCurves& curves = definition.curves;
  return {.flags = definition.flags,
          // The palette byte offset is (byte 7 & 0x1C): the transparency
          // field's low three bits.
          .palette_index = definition.transparency_curve,
          .tick_event = definition.tick_event,
          .curves = {.position = curves.position,
                     .extent = curves.extent,
                     .inner_extent = curves.inner_extent,
                     .direction = curves.direction,
                     .direction_jitter = curves.direction_jitter,
                     .speed = curves.speed,
                     .force = curves.force,
                     .acceleration = curves.acceleration,
                     .color = curves.color},
          .position = definition.position,
          .extent = definition.extent,
          .inner_extent = definition.inner_extent,
          .direction = definition.direction,
          .direction_jitter = definition.direction_jitter,
          .force_min = definition.force_min,
          .force_max = definition.force_max,
          .acceleration_min = definition.acceleration_min,
          .acceleration_max = definition.acceleration_max,
          .speed = definition.speed};
}

// The ring templates' host over the slot's LiveRingState; every service but
// the state record is LiveTemplateServices'.
class LiveRingHost final : public RingHost {
 public:
  explicit LiveRingHost(LiveRendererSlot& slot) : slot_(slot) {}

  void Create(const RingState& state, RingTextureSource source) override;

  [[nodiscard]] std::optional<RingState> State() const override {
    const LiveRingState* live = LiveState();
    if (live == nullptr) {
      return std::nullopt;
    }
    return RingState{.lifetime = live->lifetime,
                     .definition_index = live->effect,
                     .radius = live->radius,
                     .radius_speed = live->radius_speed,
                     .height = live->height,
                     .height_speed = live->height_speed,
                     .angle = live->angle,
                     .age = live->age};
  }

  void StoreState(const RingState& state) override {
    LiveRingState* live = LiveState();
    if (live == nullptr) {
      return;
    }
    live->lifetime = state.lifetime;
    live->effect = state.definition_index;
    live->radius = state.radius;
    live->radius_speed = state.radius_speed;
    live->height = state.height;
    live->height_speed = state.height_speed;
    live->angle = state.angle;
    live->age = state.age;
  }

  [[nodiscard]] std::optional<RingTickInputs> BeginTick(
      std::uint8_t definition_index) override {
    const std::optional<SurfaceTickInputs> inputs =
        services_.BeginTick(definition_index);
    if (!inputs.has_value()) {
      return std::nullopt;
    }
    return RingTickInputs{.definition = RingDefinitionOf(inputs->definition),
                          .effect_origin = inputs->effect_origin,
                          .actor_translation = inputs->actor_translation,
                          .near_clip = inputs->near_clip};
  }

  // Curve 0 samples 0 without reading the package; a curve the package's
  // recorded curve block lacks, or one without entries, samples 0 with a
  // diagnostic.
  [[nodiscard]] std::int32_t SampleCurve(std::uint8_t curve,
                                         std::int32_t distance) override {
    return services_.SampleCurve(curve, distance);
  }

  [[nodiscard]] std::int32_t Rand() override {
    return VS::Core::NextBiosRand();
  }

  // The rings sample every scratch field but the attraction, mass and
  // gravity ones and the aim.
  void PublishScratch(const RingScratch& values) override {
    PublishSurfaceScratch(
        {.flags = values.flags,
         .position = values.position,
         .extent = values.extent,
         .forces = SurfaceForces{.force_min = values.force_min,
                                 .force_max = values.force_max,
                                 .acceleration_min = values.acceleration_min,
                                 .acceleration_max = values.acceleration_max},
         .base_direction = values.base_direction,
         .direction_jitter = values.direction_jitter,
         .speed = values.speed});
  }

  void BeginProjection(bool effect_view) override {
    services_.BeginProjection(effect_view);
  }

  [[nodiscard]] RingProjection Project(RingPoint point) override {
    return services_.Project(point);
  }

  [[nodiscard]] std::optional<RingTexture> AdvanceTexture() override {
    LiveRingState* live = LiveState();
    if (live == nullptr) {
      return std::nullopt;
    }
    return services_.AdvanceTexture(live->texture);
  }

  // decomp: src/EFFECT/rings.h:274-280 (addPrim at the quad's depth). The
  // original wrote past the primitive buffer when it was full; a quad without
  // room or outside the scene table is dropped here.
  void Submit(const RingQuad& quad, std::int32_t depth) override {
    services_.Submit(EncodeRingPacket(quad, 0), depth);
  }

  // decomp: src/EFFECT/rings.h:283-293 (the tick event through the transform's
  // world matrix, by way of the scratch vector and aim point).
  [[nodiscard]] Vec3 TransformByActor(RingPoint point) override {
    return services_.TransformByActor(point);
  }

  void EmitParticleEvent(std::uint8_t event, Vec3 position) override {
    services_.EmitParticleEvent(event, position);
  }

 private:
  [[nodiscard]] LiveRingState* LiveState() const {
    return slot_.state.As<LiveRingState>();
  }

  LiveRendererSlot& slot_;
  LiveTemplateServices services_{"ring"};
};

// decomp: src/EFFECT/rings.h:41-55, src/EFFECT/closedRings.h:63-75 and
// tiledRings.h:57-69 (the create command). The original indexed the definition
// and allocated the state unchecked and left reserved_2 as the heap held it.
void LiveRingHost::Create(const RingState& state, RingTextureSource source) {
  const std::optional<SurfaceDefinition> definition =
      services_.CreateDefinition(state.definition_index);
  if (!definition.has_value()) {
    return;
  }
  auto* live = static_cast<LiveRingState*>(
      services_.AllocateState(sizeof(LiveRingState)));
  if (live == nullptr) {
    return;
  }
  *live = LiveRingState{};
  slot_.state.Adopt(live);
  StoreState(state);
  const bool segments = source == RingTextureSource::kSegmentsAndPositions;
  const std::uint8_t table =
      segments ? definition->ring_segments : definition->texture_index;
  const std::uint8_t program =
      segments ? definition->ring_positions : definition->animation_id;
  // The native closed ring's "effects.texture" diagnostics, for every ring.
  const bool primary = VS::Effects::package == &actionPackage;
  const unsigned request_effect =
      primary ? actionRequest.effect_id : secondaryRequest.effect_id;
  VS::Core::LogDebug("effects",
                     "ring: init definition={} lifetime={} table={} program={} "
                     "context={} request_effect={} tables={}",
                     state.definition_index, state.lifetime, table, program,
                     primary ? "primary" : "secondary", request_effect,
                     VS::Effects::package->texture_table_count);
  services_.StartAnimation(live->texture, {.table = table, .program = program});
}
}  // namespace

bool RunRingBehavior(LiveRendererSlot& slot, RingCommand command,
                     std::int32_t packed,
                     std::span<const RingPaletteEntry> palette,
                     RingInstance instance) {
  LiveRingHost host(slot);
  return instance(command, packed, palette, host);
}
}  // namespace VS::Effects::Templates
