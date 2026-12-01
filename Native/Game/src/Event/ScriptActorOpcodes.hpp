#pragma once
// Hand-maintained (tools/port/owned.csv).
// The event VM opcode slots of the typed actor commands
// (Event/ScriptActorCommands.hpp). The typed opcode tables
// (ScriptOpcodeTables.cpp) hold these adapters; each hands its instruction,
// sized by the opcode's length, to the typed command with the live actor,
// script, item and battle state (ScriptActorCommandsLive.cpp).

#include "Event/ScriptVm.hpp"

namespace VS::Event {
ScriptFlow ScriptResetActorGroupStateOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm);
ScriptFlow ScriptStoreActorTileOpcode(const ScriptInstruction& instruction,
                                      ScriptVmHost& vm);
ScriptFlow ScriptSpawnActorOpcode(const ScriptInstruction& instruction,
                                  ScriptVmHost& vm);
ScriptFlow ScriptNavigateActorToTileOpcode(const ScriptInstruction& instruction,
                                           ScriptVmHost& vm);
ScriptFlow ScriptPlayActorAnimationOpcode(const ScriptInstruction& instruction,
                                          ScriptVmHost& vm);
ScriptFlow ScriptSetActorGroupFlagsOpcode(const ScriptInstruction& instruction,
                                          ScriptVmHost& vm);
ScriptFlow ScriptSetActorSoundMixOpcode(const ScriptInstruction& instruction,
                                        ScriptVmHost& vm);
ScriptFlow ScriptWalkActorToTileOpcode(const ScriptInstruction& instruction,
                                       ScriptVmHost& vm);
ScriptFlow ScriptWalkActorToWorldPosOpcode(const ScriptInstruction& instruction,
                                           ScriptVmHost& vm);
ScriptFlow ScriptSlideActorToTileOpcode(const ScriptInstruction& instruction,
                                        ScriptVmHost& vm);
ScriptFlow ScriptSlideActorToWorldPosOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm);
ScriptFlow ScriptSetActorAttachmentOpcode(const ScriptInstruction& instruction,
                                          ScriptVmHost& vm);
ScriptFlow ScriptNavigateActorToWorldPosOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm);
ScriptFlow ScriptTurnActorToFacingOpcode(const ScriptInstruction& instruction,
                                         ScriptVmHost& vm);
ScriptFlow ScriptFaceOtherActorOpcode(const ScriptInstruction& instruction,
                                      ScriptVmHost& vm);
ScriptFlow ScriptFaceTileOpcode(const ScriptInstruction& instruction,
                                ScriptVmHost& vm);
ScriptFlow ScriptScaleActorOpcode(const ScriptInstruction& instruction,
                                  ScriptVmHost& vm);
ScriptFlow ScriptRemoveActorGroupOpcode(const ScriptInstruction& instruction,
                                        ScriptVmHost& vm);
ScriptFlow ScriptWaitForActorFlagsOpcode(const ScriptInstruction& instruction,
                                         ScriptVmHost& vm);
ScriptFlow ScriptSetActorColorOverrideOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm);
ScriptFlow ScriptQueueActorAnimationOpcode(const ScriptInstruction& instruction,
                                           ScriptVmHost& vm);
ScriptFlow ScriptRotateActorAxesOpcode(const ScriptInstruction& instruction,
                                       ScriptVmHost& vm);
ScriptFlow ScriptSetActorHeadAnglesOpcode(const ScriptInstruction& instruction,
                                          ScriptVmHost& vm);
ScriptFlow ScriptPlayActorAnimationAtFrameOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm);
ScriptFlow ScriptQueueActorAnimationAtFrameOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm);
ScriptFlow ScriptSetActorIdleAnimationOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm);
ScriptFlow ScriptLookAtActorOpcode(const ScriptInstruction& instruction,
                                   ScriptVmHost& vm);
ScriptFlow ScriptLookAtWorldPosOpcode(const ScriptInstruction& instruction,
                                      ScriptVmHost& vm);
ScriptFlow ScriptLoadObjectModelOpcode(const ScriptInstruction& instruction,
                                       ScriptVmHost& vm);
ScriptFlow ScriptWaitForObjectLoadOpcode(const ScriptInstruction& instruction,
                                         ScriptVmHost& vm);
ScriptFlow ScriptReleaseObjectModelOpcode(const ScriptInstruction& instruction,
                                          ScriptVmHost& vm);
ScriptFlow ScriptSelectObjectTextureBankOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm);
ScriptFlow ScriptSetActorOverlayPassOpcode(const ScriptInstruction& instruction,
                                           ScriptVmHost& vm);
ScriptFlow ScriptSetActorWeaponDrawnOpcode(const ScriptInstruction& instruction,
                                           ScriptVmHost& vm);
ScriptFlow ScriptPlayActorAnimationSoundOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm);
ScriptFlow ScriptSetNpcUpdatesEnabledOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm);
ScriptFlow ScriptRestoreActorVitalsOpcode(const ScriptInstruction& instruction,
                                          ScriptVmHost& vm);
ScriptFlow ScriptSetActorEquipmentModelsOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm);
ScriptFlow ScriptSetActorYawOscillationOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm);
ScriptFlow ScriptClearAshleyStatusEffectsOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm);
ScriptFlow ScriptSetActorRenderModeOpcode(const ScriptInstruction& instruction,
                                          ScriptVmHost& vm);
ScriptFlow CommandSetEnteredDoorOpcode(const ScriptInstruction& instruction,
                                       ScriptVmHost& vm);
ScriptFlow CommandStoreActorRangeBearingOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm);
ScriptFlow CommandSetActorActivityOpcode(const ScriptInstruction& instruction,
                                         ScriptVmHost& vm);
ScriptFlow CommandAwardMiscLootOpcode(const ScriptInstruction& instruction,
                                      ScriptVmHost& vm);
ScriptFlow CommandConsumeMiscItemOpcode(const ScriptInstruction& instruction,
                                        ScriptVmHost& vm);
ScriptFlow CommandStoreActorDistanceOpcode(const ScriptInstruction& instruction,
                                           ScriptVmHost& vm);
}  // namespace VS::Event
