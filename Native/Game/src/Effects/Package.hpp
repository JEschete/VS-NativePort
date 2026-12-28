#pragma once
// The bound effect package as the live consumers read it: the converted
// package's typed definitions (Content/EffectPackage.hpp) and the owned
// runtime records built from them when the package is bound
// (EffectResourcesLive.cpp): particle definitions, sprite descriptors,
// transform definitions and the sound bank. A block the package lacks keeps
// the one bound before it, as the original's block walk did.

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "Content/EffectPackage.hpp"
#include "Effects/EffectResources.hpp"
#include "Effects/ParticleRender.hpp"
#include "Effects/Particles.hpp"
#include "Effects/SpawnRequest.hpp"
#include "Effects/Transforms.hpp"

namespace VS::Audio {
class SoundEffectBank;
}  // namespace VS::Audio

namespace VS::Effects {
// The curves a package binds (Content's kEffectCurveBudget); the curve
// samples hold one more, entry 0 for none.
inline constexpr std::size_t kEffectCurveCapacity = Content::kEffectCurveBudget;
// The sprite channels (texture tables) a package binds.
inline constexpr auto kTextureTables = Content::kEffectSpriteChannelBudget;
// Effect 84 binds one channel and draws channel 1 from it.
inline constexpr int kGravityEffectId = 84;
// One runtime particle definition's bytes (LiveParticleDefinition).
inline constexpr std::size_t kParticleDefinitionBytes = 0xCC;
// One sprite's runtime texture record (LivePackageTexture).
inline constexpr std::size_t kPackageTextureBytes = 0x18;

// The package's curves, each its samples.
using LiveEffectCurves = std::vector<std::vector<std::uint8_t>>;

// One corner of a texture's sprite quad, from the sprite's centre.
struct LivePackageTextureCorner {
  std::int16_t x;
  std::int16_t y;
};

// decomp: vs_PFileTexture (src/BATTLE/BATTLE.PRG/battleEffect.h:203): one
// sprite as the renderer draws it: its CLUT, texture page and rectangle, and
// the corners of the quad a particle draws it on (x0, y0) to (x3, y3). Built
// from the package's typed sprites when it is bound.
struct LivePackageTexture {
  std::uint16_t clut;
  std::uint16_t tpage;
  std::uint8_t u;
  std::uint8_t v;
  std::uint8_t w;
  std::uint8_t h;
  std::array<LivePackageTextureCorner, kParticleQuadCorners> corners;
};

struct LiveActionEffectRequest;

// decomp: D_800F569C_t (src/BATTLE/BATTLE.PRG/battleEffect.h:220): the
// bound effect package. The typed views point into the converted package,
// which the effect package store keeps for the process; the runtime records
// are owned by the slot's binding (EffectResourcesLive.cpp).
struct LiveEffectPackage {
  // The converted package last bound into the slot; null before any.
  const Content::EffectPackage* source;
  // The runtime particle definitions; script colour commands rewrite their
  // colour curves.
  std::span<LiveParticleDefinition> particle_definitions;
  // The package's curves; null when no package bound a curve block.
  const LiveEffectCurves* curves;
  // The effect script; a spawn's script index is into it.
  const LiveEffectScript* script;
  // How many of texture_tables the package bound.
  std::int32_t texture_table_count;
  // Each sprite channel's frames.
  std::array<std::span<const Content::EffectSpriteFrame>, kTextureTables>
      texture_tables;
  std::span<const LivePackageTexture> textures;
  std::span<const EffectMaterial> materials;
  std::span<const Content::EffectSpriteProgram> sprite_programs;
  const Content::EffectParameters* parameters;
  // The transforms the package animates: its own definitions' count, or
  // block 9's count of the definitions still bound.
  std::size_t transform_count;
  std::span<const TransformDefinition> transform_definitions;
  std::span<const Content::EffectTimeline> timelines;
  // The vibration patterns, also the segmented shake curves.
  std::span<const Content::EffectVibrationPattern> vibrations;
  const Audio::SoundEffectBank* sound_bank;
  // The bound audio stream's identity; null when none is bound.
  const void* auxiliary_sound;
  // Returned when the auxiliary sound bank is bound; its sound keys play only
  // while it is set.
  std::int32_t auxiliary_sound_handle;
  // The action effect request being presented.
  LiveActionEffectRequest* request;
};

// The bound package's particle definitions and curves.
[[nodiscard]] std::size_t LiveParticleDefinitionCount();
[[nodiscard]] std::size_t LiveEffectCurveCount();

namespace layout {
static_assert(sizeof(LivePackageTexture) == kPackageTextureBytes);
static_assert(sizeof(LiveParticleDefinition) == kParticleDefinitionBytes);
}  // namespace layout
}  // namespace VS::Effects
