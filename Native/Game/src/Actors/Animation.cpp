// The battle program's shared sequence and weapon animation tables
// (Animation.hpp).
#include "Actors/Animation.hpp"

namespace VS::Actors {

// Contents: module image (ModuleData.cpp) for every table down to
// animationEventPoints.
std::uint8_t sharedSequenceBankIndex;
char forcedModelOverrides;
ByteTable<kDrawnAnimationBasesBytes> drawnWeaponAnimationBases;
ByteTable<kSheathedAnimationBasesBytes> sheathedWeaponAnimationBases;
SecondarySlotTimelines secondarySlotSequences;
ByteTable<kAnimationEventLengthsBytes> animationEventLengths;
ByteTable<kDrawnWeaponSoundIdsBytes> drawnWeaponSoundIds;
AnimationEventPoints animationEventPoints;

ByteTable<kTexturePagesOneBasedBytes> sequenceTexturePagesOneBased;
ByteTable<kBankTexturePagesBytes> sharedSequenceBankTexturePages;
void* sequenceWorkBuffer;
void* primarySequenceBuffer;
char lastResolvedSequenceIndex;

}  // namespace VS::Actors
