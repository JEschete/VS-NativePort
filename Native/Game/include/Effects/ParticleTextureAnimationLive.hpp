#pragma once
// Hand-maintained (tools/port/owned.csv).

// Live binding for texture animations (ParticleTextureAnimation.hpp): the
// LiveParticleTextureAnimation records of particles and of the ring,
// surface and trail states, and the current package's sprite channels
// (texture tables) and sprite programs. The entries keep the original
// signatures for the renderers and plugins. A missing animation is refused
// with a diagnostic, as are a program index the package lacks and a program
// the original would have looped on or read past. A frame of an unbound
// texture table, or one past its table's frames, is reported and leaves the
// frame as it was.
namespace VS::Effects {
struct LiveParticleTextureAnimation;

// func_800D6CCC (5BF94.c:8501): clears the whole record, pointers included.
void LiveClearParticleTextureState(LiveParticleTextureAnimation* animation);
// func_800D6CF0 (5BF94.c:8513): a program index outside the package's
// sprite programs leaves the animation without a program.
void LiveInitializeParticleTextureAnimation(
    LiveParticleTextureAnimation* animation, int texture_index,
    int program_index);
// func_800D6D24 (5BF94.c:8521).
void LiveAdvanceParticleTextureAnimation(
    LiveParticleTextureAnimation* animation);
}  // namespace VS::Effects
