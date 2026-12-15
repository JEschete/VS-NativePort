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

#include "Audio/SoundEffectBank.hpp"
#include "Audio/SoundEffectPrograms.hpp"
#include "Audio/SoundPlayback.hpp"
#include "Content/EffectPackage.hpp"
#include "Effects/EffectResources.hpp"
#include "Effects/Package.hpp"
#include "Effects/Particles.hpp"

namespace VS::Effects {
namespace {
// A CLUT word: the palette's x / 16 in bits 0-5 and its row in bits 6-14.
constexpr std::uint32_t kClutColumnPixels = 16;
constexpr std::uint32_t kClutColumnMask = 0x3F;
constexpr unsigned kClutRowShift = 6;
constexpr std::uint32_t kClutRowMask = 0x1FF;
// Bit 15 marks a semi-transparent particle (BuildParticleQuad).
constexpr std::uint32_t kClutSemiTransparent = 0x8000;
// A texture page word: the page's column, row, blend and depth.
constexpr std::uint32_t kPagesPerRow = 16;
constexpr unsigned kPageRowShift = 4;
constexpr unsigned kPageBlendShift = 5;
constexpr unsigned kPageDepthShift = 7;
constexpr std::uint32_t kPageDepthMask = 3;
constexpr std::uint32_t kIndexed8Depth = 1;
constexpr std::uint32_t kIndexed4Entries = 16;
constexpr std::uint32_t kIndexed8Entries = 256;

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

constexpr std::size_t kWordBytes = sizeof(std::uint32_t);
constexpr unsigned kByteBits = 8;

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

[[nodiscard]] std::uint32_t WordAt(std::span<const std::byte> bytes,
                                   std::size_t at) noexcept {
  std::uint32_t word = 0;
  for (std::size_t i = 0; i < kWordBytes; ++i) {
    word |= std::to_integer<std::uint32_t>(bytes[at + i]) << (i * kByteBits);
  }
  return word;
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
  std::uint32_t page = 0;
  if (const auto* image = std::get_if<Content::EffectImagePage>(&sprite.page)) {
    const auto bound = std::ranges::find(binding.pages, image->image,
                                         &Content::EffectTexturePage::image);
    if (bound == binding.pages.end()) {
      return std::unexpected(
          std::format("page image '{}' is not bound", image->image));
    }
    page = Content::kEffectFirstTexturePage + bound->slot;
  } else {
    page = std::get<Content::EffectVramPage>(sprite.page).vram_page;
  }
  std::uint32_t x = 0;
  std::uint32_t y = 0;
  if (const auto* image =
          std::get_if<Content::EffectImagePalette>(&sprite.palette)) {
    if (!binding.palette || binding.palette->image != image->image) {
      return std::unexpected(
          std::format("palette image '{}' is not bound", image->image));
    }
    x = Content::kEffectPaletteX + image->entry;
    y = Content::kEffectPaletteFirstRow + binding.palette->slot + image->row;
  } else {
    const auto& vram = std::get<Content::EffectVramPalette>(sprite.palette);
    x = vram.vram_x;
    y = vram.vram_y;
  }
  LivePackageTexture texture{};
  texture.clut = static_cast<std::uint16_t>(
      ((x / kClutColumnPixels) & kClutColumnMask) |
      ((y & kClutRowMask) << kClutRowShift) |
      (sprite.semi_transparent ? kClutSemiTransparent : 0U));
  texture.tpage = static_cast<std::uint16_t>(
      (page % kPagesPerRow) | (((page / kPagesPerRow) & 1U) << kPageRowShift) |
      Field(sprite.blend, kPageBlendShift) |
      Field(sprite.depth, kPageDepthShift));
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
  const std::uint32_t depth =
      (std::uint32_t{texture.tpage} >> kPageDepthShift) & kPageDepthMask;
  if (depth > kIndexed8Depth) return PaletteFault::kNone;
  const std::uint32_t entries =
      depth == kIndexed8Depth ? kIndexed8Entries : kIndexed4Entries;
  const std::uint32_t first =
      (std::uint32_t{texture.clut} & kClutColumnMask) * kClutColumnPixels;
  const auto area_x = static_cast<std::uint32_t>(kEffectClutX);
  const auto area_end = area_x + static_cast<std::uint32_t>(kEffectClutWidth);
  if (first < area_x || first + entries > area_end) {
    return PaletteFault::kColumn;
  }
  const std::uint32_t row =
      (std::uint32_t{texture.clut} >> kClutRowShift) & kClutRowMask;
  const auto first_row = static_cast<std::uint32_t>(kEffectClutFirstRow);
  if (row < first_row ||
      row - first_row >= static_cast<std::uint32_t>(kEffectClutRows)) {
    return PaletteFault::kRow;
  }
  if (((std::uint32_t{bound_rows} >> (row - first_row)) & 1U) == 0) {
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
      return {.fault = fault, .texture = index, .clut = textures[index].clut};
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

std::expected<std::vector<Audio::SoundBankEffect>, std::string>
SoundBankEffectsOf(std::span<const Content::EffectSoundProgram> programs) {
  if (programs.empty() || programs.front()) {
    return std::unexpected(
        std::string("sound program 0 must be the bank's unset start"));
  }
  constexpr std::size_t kHeaderBytes = Audio::SoundEffects::kBlobOffsetsStart;
  constexpr std::size_t kMagicWord = 0;
  constexpr std::size_t kReservedWord = 3;
  std::vector<Audio::SoundBankEffect> effects;
  effects.reserve(programs.size() - 1);
  for (std::size_t index = 1; index < programs.size(); ++index) {
    const auto& program = programs[index];
    if (!program || program->size() < kHeaderBytes) {
      return std::unexpected(std::format(
          "sound program {} has no AKAO header; the bank numbers every entry",
          index));
    }
    const std::span<const std::byte> blob = *program;
    if (WordAt(blob, kMagicWord * kWordBytes) != Audio::Playback::kAkaoMagic ||
        WordAt(blob, kReservedWord * kWordBytes) != 0) {
      return std::unexpected(std::format(
          "sound program {} does not begin with an AKAO header", index));
    }
    effects.push_back(
        {.sample_bank =
             WordAt(blob, Audio::SoundEffects::kBlobSelectorWord * kWordBytes),
         .entries =
             WordAt(blob, Audio::SoundEffects::kBlobCountWord * kWordBytes),
         .programs = blob.subspan(kHeaderBytes)});
  }
  return effects;
}
}  // namespace VS::Effects
