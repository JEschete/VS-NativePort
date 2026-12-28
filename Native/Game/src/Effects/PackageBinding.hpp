#pragma once
// The runtime records a converted effect package is bound as (#216), built
// from its typed definitions (Content/EffectPackage.hpp) without the
// original's bytes: the particle definitions the emitters read, the sprite
// draw records and the palette check those records must pass.
// EffectResourcesLive.cpp binds them into the battle's packages.

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/EffectPackage.hpp"
#include "Effects/EffectResources.hpp"
#include "Effects/Package.hpp"
#include "Effects/Particles.hpp"

namespace VS::Effects {
// `particle` as the runtime definition: each curve reference stored plus one
// (0 none), the ranges as their (start, end) halfwords and the modes packed
// into the flag word where the package's 0xCC-byte record holds them.
[[nodiscard]] LiveParticleDefinition ParticleDefinitionOf(
    const Content::EffectParticle& particle) noexcept;

// Resolve the sprite's sheet, palette slice and blend once, with its geometry.
[[nodiscard]] std::expected<LivePackageTexture, std::string> PackageTextureOf(
    const Content::EffectSprite& sprite,
    const Content::EffectTextureBinding& binding);

// The draw records of `sprites`; fails when a sprite's image is not bound or
// a channel's frame draws sprites past the last.
[[nodiscard]] std::expected<std::vector<LivePackageTexture>, std::string>
PackageTexturesOf(const Content::EffectSprites& sprites,
                  const Content::EffectTextureBinding& binding);

// Why a sprite's palette reference was refused.
enum class PaletteFault : std::uint8_t {
  kNone,
  // Its 16 or 256 palette entries lie outside the effect CLUT's x 768-1023.
  kColumn,
  // It names a row outside the effect CLUT rows 240-244.
  kRow,
  // It names an effect CLUT row nothing loaded for its effect fills.
  kUnbound,
};

// Indexed sprites must fit entirely in one bound palette row.
[[nodiscard]] PaletteFault PaletteFaultOf(
    const LivePackageTexture& texture, EffectPaletteRows bound_rows) noexcept;

// The first texture of `textures` whose palette reference is refused.
struct PaletteCheck {
  PaletteFault fault = PaletteFault::kNone;
  std::size_t texture = 0;
  friend bool operator==(const PaletteCheck&, const PaletteCheck&) = default;
};
[[nodiscard]] PaletteCheck CheckPaletteReferences(
    std::span<const LivePackageTexture> textures,
    EffectPaletteRows bound_rows) noexcept;

// What a palette fault means, for diagnostics.
[[nodiscard]] std::string_view DescribePaletteFault(
    PaletteFault fault) noexcept;

}  // namespace VS::Effects
