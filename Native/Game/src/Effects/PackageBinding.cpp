#include "Effects/PackageBinding.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "Content/EffectPackage.hpp"
#include "Effects/EffectResources.hpp"
#include "Effects/Package.hpp"
#include "Effects/Particles.hpp"

namespace VS::Effects {
namespace {
// The particle record's flag word (bits 0-25) and transparency mode (26-31).
constexpr unsigned kAnchorShift = 0;
constexpr unsigned kShapeShift = 3;
constexpr unsigned kAttractionShift = 6;
constexpr unsigned kDistributionShift = 11;
constexpr unsigned kDirectionShift = 13;
constexpr std::uint32_t kFollowVelocity = 1U << 16;
constexpr std::uint32_t kEffectView = 1U << 17;
constexpr std::uint32_t kRotateSpawnOffsets = 1U << 18;
constexpr std::uint32_t kCullBelow = 1U << 19;
constexpr std::uint32_t kParticleFlagMask = (1U << 26) - 1;
constexpr std::uint32_t kParticleModeMask = (1U << 6) - 1;

[[nodiscard]] std::uint8_t Stored(Content::EffectCurveRef ref) noexcept {
  return ref ? static_cast<std::uint8_t>(*ref + 1) : std::uint8_t{0};
}

[[nodiscard]] LiveParticleVectorRange Axes(
    const Content::EffectAxes& axes) noexcept {
  return {axes.x[0], axes.x[1], axes.y[0], axes.y[1], axes.z[0], axes.z[1]};
}

[[nodiscard]] LiveParticlePairRange Pair(
    const Content::EffectPairRange& pair) noexcept {
  return {pair.min[0], pair.min[1], pair.max[0], pair.max[1]};
}

template <typename Enum>
[[nodiscard]] std::uint32_t Field(Enum value, unsigned shift) noexcept {
  return static_cast<std::uint32_t>(std::to_underlying(value)) << shift;
}

[[nodiscard]] std::uint32_t ParticleFlags(
    const Content::EffectParticle& particle) noexcept {
  std::uint32_t flags = Field(particle.anchor, kAnchorShift) |
                        Field(particle.shape, kShapeShift) |
                        Field(particle.attraction_target, kAttractionShift) |
                        Field(particle.distribution, kDistributionShift) |
                        Field(particle.direction_mode, kDirectionShift);
  if (particle.follow_velocity) flags |= kFollowVelocity;
  if (particle.effect_view) flags |= kEffectView;
  if (particle.rotate_spawn_offsets) flags |= kRotateSpawnOffsets;
  if (particle.cull_below) flags |= kCullBelow;
  return flags & kParticleFlagMask;
}

}  // namespace

LiveParticleDefinition ParticleDefinitionOf(
    const Content::EffectParticle& particle) noexcept {
  LiveParticleDefinition definition{};
  definition.animation_id = particle.sprite_program;
  definition.texture_index = particle.sprite_channel;
  definition.end_event = Stored(particle.end_particle);
  definition.tick_event = Stored(particle.tick_particle);
  definition.flags = ParticleFlags(particle);
  definition.transparency_curve = particle.transparency & kParticleModeMask;
  definition.position_curve = Stored(particle.position.curve);
  definition.extent_curve = Stored(particle.extent.curve);
  definition.direction_curve = Stored(particle.direction.curve);
  definition.direction_jitter_curve = Stored(particle.direction_jitter.curve);
  definition.speed_curve = Stored(particle.speed.curve);
  definition.force_curve = Stored(particle.force.curve);
  definition.acceleration_curve = Stored(particle.acceleration.curve);
  definition.attraction_offset_curve = Stored(particle.attraction_offset.curve);
  definition.attraction_jitter_curve = Stored(particle.attraction_jitter.curve);
  definition.attraction_curve = Stored(particle.attraction.curve);
  definition.mass_curve = Stored(particle.mass.curve);
  definition.gravity_scale_curve = Stored(particle.gravity_scale.curve);
  definition.lifetime_curve = Stored(particle.lifetime.curve);
  definition.count_curve = Stored(particle.count.curve);
  definition.interval_curve = Stored(particle.interval.curve);
  definition.inner_extent_curve = Stored(particle.inner_extent.curve);
  definition.position_range = Axes(particle.position.axes);
  definition.extent_range = Axes(particle.extent.axes);
  definition.inner_extent_range = particle.inner_extent.value;
  definition.vector_ranges = {Axes(particle.direction.axes),
                              Axes(particle.direction_jitter.axes),
                              Axes(particle.force.min),
                              Axes(particle.force.max),
                              Axes(particle.acceleration.min),
                              Axes(particle.acceleration.max),
                              Axes(particle.attraction_offset.axes),
                              Axes(particle.attraction_jitter.axes)};
  definition.pair_ranges = {Pair(particle.mass), Pair(particle.gravity_scale),
                            Pair(particle.speed), Pair(particle.attraction),
                            Pair(particle.lifetime)};
  definition.count_range = particle.count.value;
  definition.interval_range = particle.interval.value;
  definition.r_curve = Stored(particle.red_curve);
  definition.g_curve = Stored(particle.green_curve);
  definition.b_curve = Stored(particle.blue_curve);
  definition.transform_index = particle.transform;
  definition.attraction_transform = particle.attraction_transform;
  definition.ring_segments = particle.ring_segments;
  definition.ring_positions = particle.ring_positions;
  return definition;
}

std::expected<LivePackageTexture, std::string> PackageTextureOf(
    const Content::EffectSprite& sprite,
    const Content::EffectTextureBinding& binding) {
  LivePackageTexture texture{};
  auto& material = texture.material;
  auto& surface = material.surface;
  if (const auto* image = std::get_if<Content::EffectImagePage>(&sprite.page)) {
    const auto bound = std::ranges::find(binding.pages, image->image,
                                         &Content::EffectTexturePage::image);
    if (bound == binding.pages.end()) {
      return std::unexpected(
          std::format("page image '{}' is not bound", image->image));
    }
    surface.sheet = bound->slot;
  } else {
    const auto page = std::get<Content::EffectVramPage>(sprite.page).vram_page;
    surface.sheet =
        static_cast<std::uint8_t>(page - Content::kEffectFirstTexturePage);
  }
  if (const auto* image =
          std::get_if<Content::EffectImagePalette>(&sprite.palette)) {
    if (!binding.palette || binding.palette->image != image->image) {
      return std::unexpected(
          std::format("palette image '{}' is not bound", image->image));
    }
    surface.first_color = image->entry;
    surface.row =
        static_cast<std::uint16_t>(binding.palette->slot + image->row);
  } else {
    const auto& vram = std::get<Content::EffectVramPalette>(sprite.palette);
    surface.first_color =
        static_cast<std::uint16_t>(vram.vram_x - Content::kEffectPaletteX);
    surface.row = static_cast<std::uint16_t>(vram.vram_y -
                                             Content::kEffectPaletteFirstRow);
  }
  surface.depth = sprite.depth == Content::EffectTextureDepth::kIndexed4
                      ? Content::ImageDepth::kIndexed4
                  : sprite.depth == Content::EffectTextureDepth::kIndexed8
                      ? Content::ImageDepth::kIndexed8
                      : Content::ImageDepth::kDirect16;
  material.blend = static_cast<Render::BlendMode>(sprite.blend);
  material.semi_transparent = sprite.semi_transparent;
  texture.u = sprite.u;
  texture.v = sprite.v;
  texture.w = sprite.width;
  texture.h = sprite.height;
  for (std::size_t corner = 0; corner < texture.corners.size(); ++corner) {
    texture.corners.at(corner) = {.x = sprite.corners.at(2 * corner),
                                  .y = sprite.corners.at((2 * corner) + 1)};
  }
  return texture;
}

std::expected<std::vector<LivePackageTexture>, std::string> PackageTexturesOf(
    const Content::EffectSprites& sprites,
    const Content::EffectTextureBinding& binding) {
  const std::size_t count = sprites.sprites.size();
  for (std::size_t channel = 0; channel < sprites.channels.size(); ++channel) {
    for (const Content::EffectSpriteFrame& frame :
         sprites.channels[channel].frames) {
      if (frame.first > count || frame.count > count - frame.first) {
        return std::unexpected(
            std::format("channel {} draws sprites {} to {} of {}", channel,
                        frame.first, frame.first + frame.count, count));
      }
    }
  }
  std::vector<LivePackageTexture> textures;
  textures.reserve(count);
  for (std::size_t index = 0; index < count; ++index) {
    auto texture = PackageTextureOf(sprites.sprites[index], binding);
    if (!texture) {
      return std::unexpected(
          std::format("sprite {}: {}", index, texture.error()));
    }
    textures.push_back(*texture);
  }
  return textures;
}

PaletteFault PaletteFaultOf(const LivePackageTexture& texture,
                            EffectPaletteRows bound_rows) noexcept {
  const auto& surface = texture.material.surface;
  if (!Content::IsIndexed(surface.depth)) return PaletteFault::kNone;
  if (surface.first_color + Content::PaletteCapacity(surface.depth) >
      kEffectClutWidth) {
    return PaletteFault::kColumn;
  }
  if (surface.row >= kEffectClutRows) return PaletteFault::kRow;
  if (((std::uint32_t{bound_rows} >> surface.row) & 1U) == 0) {
    return PaletteFault::kUnbound;
  }
  return PaletteFault::kNone;
}

PaletteCheck CheckPaletteReferences(
    std::span<const LivePackageTexture> textures,
    EffectPaletteRows bound_rows) noexcept {
  for (std::size_t index = 0; index < textures.size(); ++index) {
    const PaletteFault fault = PaletteFaultOf(textures[index], bound_rows);
    if (fault != PaletteFault::kNone) {
      return {.fault = fault, .texture = index};
    }
  }
  return {};
}

std::string_view DescribePaletteFault(PaletteFault fault) noexcept {
  switch (fault) {
    case PaletteFault::kColumn:
      return "samples palette entries outside the effect CLUT's x 768-1023";
    case PaletteFault::kRow:
      return "names a CLUT row outside the effect rows 240-244";
    case PaletteFault::kUnbound:
      return "names an effect CLUT row that neither its effect's palette nor "
             "the system palette fills";
    case PaletteFault::kNone:
      break;
  }
  return "samples a loaded effect palette";
}

}  // namespace VS::Effects
