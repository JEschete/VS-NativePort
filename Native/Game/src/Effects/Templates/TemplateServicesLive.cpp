#include "Effects/Templates/TemplateServicesLive.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

#include "Core/Gte.hpp"
#include "Core/Log.hpp"
#include "Core/Math/InterpolationLive.hpp"
#include "Core/Math/MatrixLive.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Effects/CurvesLive.hpp"
#include "Effects/EffectInstances.hpp"
#include "Effects/Instance.hpp"
#include "Effects/Package.hpp"
#include "Effects/PackageExtents.hpp"
#include "Effects/ParticleEmitterLive.hpp"
#include "Effects/ParticleTextureAnimationLive.hpp"
#include "Effects/Particles.hpp"
#include "Effects/Runtime.hpp"
#include "Effects/TextureBindings.hpp"
#include "Effects/TransformsLiveState.hpp"
#include "Legacy/Psx.hpp"
#include "Render/Camera.hpp"
#include "Render/Render.hpp"
#include "Render/SpritesLive.hpp"
#include "Render/UiPacketsLive.hpp"

using VS::Core::Gte::LoadV0;
using VS::Core::Gte::MATRIX;
using VS::Core::Gte::Rtps;
using VS::Core::Gte::Rtv0Tr;
using VS::Core::Gte::SetRotMatrix;
using VS::Core::Gte::SetTransMatrix;
using VS::Core::Gte::StoreLvnl;
using VS::Core::Gte::StoreSxy2;
using VS::Core::Gte::StoreSz3Otz;
using VS::Core::Gte::SVECTOR;
using VS::Core::Gte::VECTOR;

using VS::Legacy::GpuHandle;

namespace VS::Effects::Templates {
namespace {
namespace math = Core::Math;
using math::Vec3;

constexpr std::uint32_t kOrderingHighMask = ~kRingLinkMask;
// vectorRanges[] and pairRanges[] rows of a particle definition the
// templates read.
constexpr std::size_t kDirectionRange = 0;
constexpr std::size_t kDirectionJitterRange = 1;
constexpr std::size_t kForceMinRange = 2;
constexpr std::size_t kForceMaxRange = 3;
constexpr std::size_t kAccelerationMinRange = 4;
constexpr std::size_t kAccelerationMaxRange = 5;
constexpr std::size_t kAttractionJitterRange = 7;
constexpr std::size_t kMassRange = 0;
constexpr std::size_t kGravityRange = 1;
constexpr std::size_t kSpeedRange = 2;
constexpr std::size_t kGridOriginRange = 3;
// The halfwords of a pair range holding the first and the second value's
// start.
constexpr std::size_t kFirstStart = 0;
constexpr std::size_t kSecondStart = 2;
// The second colour's curve ids: the minimum force range's start halfwords.
constexpr std::size_t kSecondColorBlue = 4;

static_assert(sizeof(LiveParticleDefinition) == kParticleDefinitionBytes);

std::uint64_t refusedCurves = 0;
std::uint64_t refusedTextures = 0;
std::uint64_t droppedPrimitives = 0;

[[nodiscard]] Vec3 Wide(const VECTOR& value) {
  return {static_cast<std::int32_t>(value.vx),
          static_cast<std::int32_t>(value.vy),
          static_cast<std::int32_t>(value.vz)};
}

[[nodiscard]] SurfaceCurves TypedCurves(
    const LiveParticleDefinition& definition) {
  const std::span<const std::int16_t, math::kVectorRangeHalfwords> second =
      definition.vector_ranges[kForceMinRange];
  return {.position = definition.position_curve,
          .extent = definition.extent_curve,
          .inner_extent = definition.inner_extent_curve,
          .direction = definition.direction_curve,
          .direction_jitter = definition.direction_jitter_curve,
          .speed = definition.speed_curve,
          .force = definition.force_curve,
          .acceleration = definition.acceleration_curve,
          .attraction_jitter = definition.attraction_jitter_curve,
          .mass = definition.mass_curve,
          .gravity = definition.gravity_scale_curve,
          .color = {definition.r_curve, definition.g_curve, definition.b_curve},
          .second_color = {second[kFirstStart], second[kSecondStart],
                           second[kSecondColorBlue]}};
}
}  // namespace

bool ShouldReport(std::uint64_t& count) { return std::has_single_bit(++count); }

const LiveParticleDefinition* PackageDefinition(std::size_t index) {
  if (VS::Effects::package == nullptr ||
      VS::Effects::package->particle_definitions == nullptr ||
      index >= LiveParticleDefinitionCount()) {
    return nullptr;
  }
  return &VS::Effects::package->particle_definitions->Definitions()[index];
}

RingVectorRange VectorRange(
    std::span<const std::int16_t, math::kVectorRangeHalfwords> ranges) {
  return {math::RangePair(ranges, 0), math::RangePair(ranges, 1),
          math::RangePair(ranges, 2)};
}

std::array<math::ScalarSpan, 2> PlaneRange(
    std::span<const std::int16_t, math::kPlaneRangeHalfwords> ranges) {
  return {math::RangePair(ranges, 0), math::RangePair(ranges, 1)};
}

SurfaceDefinition SurfaceDefinitionOf(
    const LiveParticleDefinition& definition) {
  const auto& vectors = definition.vector_ranges;
  const auto& pairs = definition.pair_ranges;
  const std::span<const std::int16_t, math::kPlaneRangeHalfwords> mass =
      pairs[kMassRange];
  const std::span<const std::int16_t, math::kPlaneRangeHalfwords> origin =
      pairs[kGridOriginRange];
  return {.flags = definition.flags,
          .tick_event = definition.tick_event,
          .texture_index = definition.texture_index,
          .animation_id = definition.animation_id,
          .transparency_curve =
              static_cast<std::uint8_t>(definition.transparency_curve),
          .ring_segments = definition.ring_segments,
          .ring_positions = definition.ring_positions,
          .curves = TypedCurves(definition),
          .position = VectorRange(definition.position_range),
          .extent = VectorRange(definition.extent_range),
          .inner_extent = math::RangePair(definition.inner_extent_range, 0),
          .direction = VectorRange(vectors[kDirectionRange]),
          .direction_jitter = VectorRange(vectors[kDirectionJitterRange]),
          .force_min = VectorRange(vectors[kForceMinRange]),
          .force_max = VectorRange(vectors[kForceMaxRange]),
          .acceleration_min = VectorRange(vectors[kAccelerationMinRange]),
          .acceleration_max = VectorRange(vectors[kAccelerationMaxRange]),
          .attraction_jitter = VectorRange(vectors[kAttractionJitterRange]),
          .speed = PlaneRange(pairs[kSpeedRange]),
          .mass = PlaneRange(mass),
          .gravity = PlaneRange(pairs[kGravityRange]),
          // The texture origin is the low byte of each halfword.
          .grid_u = static_cast<std::uint8_t>(origin[kFirstStart]),
          .grid_v = static_cast<std::uint8_t>(origin[kSecondStart]),
          .grid_width = mass[kFirstStart],
          .grid_height = mass[kSecondStart]};
}

RingProjection ProjectPoint(RingPoint point) {
  const SVECTOR vertex{point.x, point.y, point.z, 0};
  LoadV0(&vertex);
  Rtps();
  VS::Core::Gte::Word screen = 0;
  VS::Core::Gte::Word depth = 0;
  StoreSxy2(&screen);
  StoreSz3Otz(&depth);
  return {.screen = static_cast<std::uint32_t>(screen),
          .depth = static_cast<std::int32_t>(depth)};
}

void PublishSurfaceScratch(const SurfaceScratch& values) {
  LiveParticleEmitterScratch& scratch = EmitterWorkspace();
  scratch.flags = values.flags;
  math::StoreVector(scratch.position, values.position);
  math::StoreVector(scratch.extent, values.extent);
  if (values.forces.has_value()) {
    math::StoreVector(scratch.force_min, values.forces->force_min);
    math::StoreVector(scratch.force_max, values.forces->force_max);
    math::StoreVector(scratch.acceleration_min,
                      values.forces->acceleration_min);
    math::StoreVector(scratch.acceleration_max,
                      values.forces->acceleration_max);
  }
  if (values.base_direction.has_value()) {
    math::StoreVector(scratch.base_direction, *values.base_direction);
  }
  if (values.direction_jitter.has_value()) {
    math::StoreVector(scratch.direction_jitter, *values.direction_jitter);
  }
  if (values.speed.has_value()) {
    scratch.speed_range[0] = values.speed->x;
    scratch.speed_range[1] = values.speed->y;
  }
  if (values.mass.has_value()) {
    scratch.mass_range[0] = values.mass->x;
    scratch.mass_range[1] = values.mass->y;
  }
  if (values.gravity.has_value()) {
    scratch.gravity_scale_range[0] = values.gravity->x;
    scratch.gravity_scale_range[1] = values.gravity->y;
  }
  if (values.attraction_jitter.has_value()) {
    math::StoreVector(scratch.attraction_jitter, *values.attraction_jitter);
  }
  if (values.aim_angles.has_value()) {
    scratch.vector.vx = values.aim_angles->x;
    scratch.vector.vy = values.aim_angles->y;
    scratch.vector.vz = values.aim_angles->z;
  }
  if (values.aim.has_value()) {
    math::StoreTransform(scratch.aim_matrix, *values.aim);
  }
}

std::optional<SurfaceDefinition> LiveTemplateServices::CreateDefinition(
    std::uint8_t definition_index) const {
  const LiveParticleDefinition* definition =
      PackageDefinition(definition_index);
  if (definition == nullptr) {
    VS::Core::LogWarn(
        "effects",
        "{}: definition {} is outside the package's {} definitions; "
        "{} refused",
        name_, definition_index, LiveParticleDefinitionCount(), name_);
    return std::nullopt;
  }
  return SurfaceDefinitionOf(*definition);
}

// decomp: src/EFFECT/surfaces.h:69-90, mirroredSurfaces.h:69-90 and
// src/EFFECT/rotatingSurfaces.h:78-99 (the row intensities). The original read
// the transparency curve unchecked, from index 0 rather than the sampler's 1;
// a curve the package lacks, or one without entries, leaves every row at
// full intensity here.
std::span<const std::uint8_t> LiveTemplateServices::FactorCurve(
    std::uint8_t curve) const {
  const std::size_t bound = LiveEffectCurveCount();
  if (curve >= bound || VS::Effects::package->curves[curve] == nullptr ||
      VS::Effects::package->curve_block->Size(curve) == 0) {
    VS::Core::LogWarn(
        "effects",
        "{}: transparency curve {} is outside the package's {} bound "
        "curves or empty; rows drawn at full intensity",
        name_, curve, bound);
    return {};
  }
  return {VS::Effects::package->curves[curve],
          VS::Effects::package->curve_block->Size(curve)};
}

std::optional<SurfaceTickInputs> LiveTemplateServices::BeginTick(
    std::uint8_t definition_index) {
  instance_ = currentInstance;
  if (instance_ == nullptr) {
    VS::Core::LogWarn("effects", "{}: no current effect instance; {} stopped",
                      name_, name_);
    return std::nullopt;
  }
  definition_ = PackageDefinition(definition_index);
  if (definition_ == nullptr) {
    VS::Core::LogWarn(
        "effects",
        "{}: the current package no longer holds definition {}; {} "
        "stopped",
        name_, definition_index, name_);
    return std::nullopt;
  }
  if (definition_->transform_index >= kEffectInstanceTransforms) {
    VS::Core::LogWarn("effects",
                      "{}: definition {} names transform {} of {}; {} stopped",
                      name_, definition_index, definition_->transform_index,
                      kEffectInstanceTransforms, name_);
    return std::nullopt;
  }
  // The original stored the flags before sampling anything.
  EmitterWorkspace().flags = definition_->flags;
  const MATRIX& world =
      instance_->transforms[definition_->transform_index].world;
  // The effect origin (D_800F5310): the action request's focus point.
  const SVECTOR& origin = actionRequest.position;
  return SurfaceTickInputs{
      .definition = SurfaceDefinitionOf(*definition_),
      .effect_origin = {origin.vx, origin.vy, origin.vz},
      .actor_translation = {static_cast<std::int32_t>(world.t[0]),
                            static_cast<std::int32_t>(world.t[1]),
                            static_cast<std::int32_t>(world.t[2])},
      .near_clip = VS::Render::nearClip};
}

// Curve 0 samples 0 without reading the package, as the original's sampler
// does. A curve the package's recorded curve block lacks, one without
// entries (the sampler's modulo divisor) or a negative id (the mesh's second
// colour reads its ids from halfwords) samples 0 with a diagnostic.
std::int32_t LiveTemplateServices::SampleCurve(std::int32_t curve,
                                               std::int32_t distance) const {
  if (curve == 0) {
    return 0;
  }
  const std::size_t bound = LiveEffectCurveCount();
  if (curve < 0 || std::cmp_greater(curve, bound) ||
      VS::Effects::package->curve_block->Size(curve - 1) == 0) {
    if (ShouldReport(refusedCurves)) {
      VS::Core::LogWarn(
          "effects",
          "{}: curve {} is outside the package's {} bound curves or "
          "empty; sampled as 0 ({} refusals)",
          name_, curve, bound, refusedCurves);
    }
    return 0;
  }
  // The promoted curve sampler (#276 row 38) through its Live entry.
  return VS::Effects::LiveSampleEffectCurve(curve, distance);
}

void LiveTemplateServices::BeginProjection(bool effect_view) const {
  if (!effect_view) {
    Render::LoadLiveFrameViewMatrix();
    return;
  }
  const MATRIX& view = instance_->transforms[definition_->transform_index].view;
  SetRotMatrix(&view);
  SetTransMatrix(&view);
}

// The original stepped the animation and indexed the frame's texture
// unchecked; a texture table the package lacks, or a frame without texture
// info, leaves this tick undrawn here.
std::optional<RingTexture> LiveTemplateServices::AdvanceTexture(
    LiveParticleTextureAnimation& animation) const {
  const std::size_t table = animation.texture_index;
  const bool bound =
      VS::Effects::package->textures != nullptr &&
      table < kTextureTableCapacity &&
      std::cmp_less(table, VS::Effects::package->texture_table_count) &&
      VS::Effects::package->texture_tables[table] != nullptr;
  if (bound) {
    LiveAdvanceParticleTextureAnimation(&animation);
  }
  if (!bound || animation.texture_info == nullptr) {
    if (ShouldReport(refusedTextures)) {
      VS::Core::LogWarn(
          "effects",
          "{}: texture table {} of {} has no frame; drawn without "
          "primitives ({} refusals)",
          name_, table, VS::Effects::package->texture_table_count,
          refusedTextures);
    }
    return std::nullopt;
  }
  const LivePackageTexture& texture =
      VS::Effects::package->textures[animation.texture_info->first_texture];
  return RingTexture{.clut = texture.clut,
                     .tpage = texture.tpage,
                     .u = texture.u,
                     .v = texture.v,
                     .w = texture.w,
                     .h = texture.h};
}

// decomp: src/EFFECT/grids.h:237-257, src/EFFECT/meshes10.h:208-233,
// src/EFFECT/surfaces.h:200-247, mirroredSurfaces.h:220-268 and
// src/EFFECT/rotatingSurfaces.h:236-286 (addPrim at the primitive's depth). The
// original wrote past the primitive buffer when it was full; a primitive
// without room or outside the scene table is dropped here.
void LiveTemplateServices::Submit(std::span<const std::uint32_t> words,
                                  std::int32_t depth) const {
  std::uint32_t* const entry =
      Render::LiveFrameOrderingEntry(Render::LiveOrderingBase::kScene, depth);
  std::uint32_t* const packet =
      entry != nullptr ? Render::ReserveLivePrimitiveWords(words.size())
                       : nullptr;
  if (packet == nullptr) {
    if (ShouldReport(droppedPrimitives)) {
      VS::Core::LogWarn(
          "effects",
          "{}: primitive at depth {} has no ordering entry or buffer "
          "room; dropped ({} drops)",
          name_, depth, droppedPrimitives);
    }
    return;
  }
  std::ranges::copy(words, packet);
  packet[0] |= *entry & kRingLinkMask;
  *entry = (*entry & kOrderingHighMask) | (GpuHandle(packet) & kRingLinkMask);
  VS::Render::FrameScratchpad().primitive_cursor = packet + words.size();
}

// decomp: src/EFFECT/meshes10.h:236-248 (the tick event through the transform's
// world matrix, by way of the scratch vector and aim point).
Vec3 LiveTemplateServices::TransformByActor(RingPoint point) const {
  const MATRIX& world =
      instance_->transforms[definition_->transform_index].world;
  SetRotMatrix(&world);
  SetTransMatrix(&world);
  LiveParticleEmitterScratch& scratch = EmitterWorkspace();
  scratch.vector.vx = point.x;
  scratch.vector.vy = point.y;
  scratch.vector.vz = point.z;
  LoadV0(&scratch.vector);
  Rtv0Tr();
  StoreLvnl(&scratch.aim_point);
  return Wide(scratch.aim_point);
}

void LiveTemplateServices::EmitParticleEvent(std::uint8_t event,
                                             Vec3 position) const {
  const std::size_t bound = LiveParticleDefinitionCount();
  if (event >= bound) {
    VS::Core::LogWarn(
        "effects",
        "{}: tick event {} is outside the package's {} definitions; "
        "event skipped",
        name_, event, bound);
    return;
  }
  // The original left the context's other fields as stack contents; they
  // start cleared here.
  LiveParticle context{};
  math::StoreVector(context.motion.position, position);
  // Cross-slice calls: retarget when those rows are promoted.
  EmitLiveParticleEvent(instance_, event, 0, 0, &context);
}

void* LiveTemplateServices::AllocateState(std::size_t bytes) const {
  void* state = Core::Memory::AllocateLiveFromHighEnd(bytes);
  if (state == nullptr) {
    VS::Core::LogError("effects", "{}: heap exhausted for state", name_);
  }
  return state;
}

// decomp: src/EFFECT/meshes10.h:52-256, src/EFFECT/surfaces.h:91-93,
// mirroredSurfaces.h:91-93 and src/EFFECT/rotatingSurfaces.h:100-102 (the
// animation a create starts).
void LiveTemplateServices::StartAnimation(
    LiveParticleTextureAnimation& animation, SurfaceAnimation source) const {
  const int tables = VS::Effects::package->texture_table_count;
  if (source.table >= tables ||
      std::cmp_greater_equal(source.table, kTextureTableCapacity) ||
      VS::Effects::package->texture_tables[source.table] == nullptr) {
    VS::Core::LogDebug("effects",
                       "{}: create names unbound texture table {} of {}", name_,
                       source.table, tables);
  }
  // Clearing the record also cleared the texture animation, as
  // func_800D6CCC did.
  LiveInitializeParticleTextureAnimation(&animation, source.table,
                                         source.program);
}
}  // namespace VS::Effects::Templates
