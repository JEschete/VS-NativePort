#pragma once
// The runtime records a converted effect package is bound as (#216), built
// from its typed definitions (Content/EffectPackage.hpp) without the
// original's bytes: the particle definitions the emitters read, the sprite
// draw records, the palette check those records must pass and the sound bank
// effects. EffectResourcesLive.cpp binds them into the battle's packages.

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Audio/SoundEffectBank.hpp"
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

// `sprite` as the renderer draws it: an image page is VRAM page 24 + its
// bound slot and an image palette sits at x 768 + entry on row 240 + the
// palette's slot + row. Fails when the sprite names a page or palette image
// `binding` does not bind.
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

// Whether `texture` samples its palette inside the effect CLUT, on one of
// `bound_rows` (bit n: row 240 + n). A CLUT word holds the palette's x / 16
// in bits 0-5 and its row in bits 6-14; the page's bits 7-8 select 4-bit (16
// entries), 8-bit (256) or direct colour, which samples no palette.
[[nodiscard]] PaletteFault PaletteFaultOf(
    const LivePackageTexture& texture, EffectPaletteRows bound_rows) noexcept;

// The first texture of `textures` whose palette reference is refused.
struct PaletteCheck {
  PaletteFault fault = PaletteFault::kNone;
  std::size_t texture = 0;
  std::uint16_t clut = 0;
  friend bool operator==(const PaletteCheck&, const PaletteCheck&) = default;
};
[[nodiscard]] PaletteCheck CheckPaletteReferences(
    std::span<const LivePackageTexture> textures,
    EffectPaletteRows bound_rows) noexcept;

// What a palette fault means, for diagnostics.
[[nodiscard]] std::string_view DescribePaletteFault(
    PaletteFault fault) noexcept;

// The sound bank effects of block 12's programs, numbered from 1: entry 0
// must be unset and every later entry an AKAO program (its 16-byte header,
// then the programs). The effects view `programs`, which must outlive them.
[[nodiscard]] std::expected<std::vector<Audio::SoundBankEffect>, std::string>
SoundBankEffectsOf(std::span<const Content::EffectSoundProgram> programs);
}  // namespace VS::Effects
