#pragma once
// The typed opcode adapters of the camera, screen and scene-transition
// families, held by the opcode tables in ScriptOpcodeTables.cpp.
#include "Event/ScriptVm.hpp"

namespace VS::Event {
ScriptFlow CommandCameraMotionOpcode(const ScriptInstruction& instruction,
                                     ScriptVmHost& vm);
ScriptFlow CommandStopCameraMotionOpcode(const ScriptInstruction& instruction,
                                         ScriptVmHost& vm);
ScriptFlow CommandSetCameraFollowingOpcode(const ScriptInstruction& instruction,
                                           ScriptVmHost& vm);
ScriptFlow CommandRestoreFieldCameraOpcode(const ScriptInstruction& instruction,
                                           ScriptVmHost& vm);
ScriptFlow CommandWaitCameraTracksOpcode(const ScriptInstruction& instruction,
                                         ScriptVmHost& vm);
ScriptFlow CommandCameraLensOrShakeOpcode(const ScriptInstruction& instruction,
                                          ScriptVmHost& vm);
ScriptFlow CommandSetCameraOriginActorOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm);
ScriptFlow CommandSetScreenCaptureOpcode(const ScriptInstruction& instruction,
                                         ScriptVmHost& vm);
ScriptFlow CommandTweenCameraRollOpcode(const ScriptInstruction& instruction,
                                        ScriptVmHost& vm);
ScriptFlow CommandScreenTransformOpcode(const ScriptInstruction& instruction,
                                        ScriptVmHost& vm);
ScriptFlow ScriptClearRoomActorCacheOpcode(const ScriptInstruction& instruction,
                                           ScriptVmHost& vm);
ScriptFlow ScriptSetHudVisibleOpcode(const ScriptInstruction& instruction,
                                     ScriptVmHost& vm);
ScriptFlow ScriptRunMenuTransitionOpcode(const ScriptInstruction& instruction,
                                         ScriptVmHost& vm);
ScriptFlow ScriptChangeRoomOpcode(const ScriptInstruction& instruction,
                                  ScriptVmHost& vm);
}  // namespace VS::Event
