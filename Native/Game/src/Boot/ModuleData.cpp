// Copied from the decomp by tools/port/copy_to_native.py; see each item's
// decomp line.
#include <algorithm>
#include <array>

#include "Actors/Animation.hpp"
#include "Actors/Movement.hpp"
#include "Actors/Spawning.hpp"
#include "Actors/TextureAnimationRecords.hpp"
#include "Actors/Textures.hpp"
#include "Audio/Driver/SoundDriver.hpp"
#include "Audio/Mixer/VoiceMixer.hpp"
#include "Audio/Seq/Channel.hpp"
#include "Audio/Seq/Sequencer.hpp"
#include "Audio/SurfaceSounds.hpp"
#include "Battle/AbilityState.hpp"
#include "Battle/Action.hpp"
#include "Battle/ActionAnimation.hpp"
#include "Battle/ActionMenu.hpp"
#include "Battle/ActionResolution.hpp"
#include "Battle/Ai/ActionPlanning.hpp"
#include "Battle/Ai/ActorState.hpp"
#include "Battle/Ai/Navigation.hpp"
#include "Battle/Ai/OrbitingBoss.hpp"
#include "Battle/Ai/Perception.hpp"
#include "Battle/Damage.hpp"
#include "Battle/Feedback.hpp"
#include "Battle/Hud.hpp"
#include "Battle/Sphere.hpp"
#include "Battle/StatusEffects.hpp"
#include "Battle/TargetingState.hpp"
#include "Content/ActorAssetsLive.hpp"
#include "Core/Math/FixedPoint.hpp"
#include "Core/RandomLive.hpp"
#include "Effects/BoneTrailLiveState.hpp"
#include "Effects/Particles.hpp"
#include "Effects/Plugins/Plg045.hpp"
#include "Effects/Plugins/Plg049.hpp"
#include "Effects/Plugins/Plg050.hpp"
#include "Effects/Plugins/Plg057.hpp"
#include "Effects/Plugins/Plg065.hpp"
#include "Effects/Plugins/Plg069.hpp"
#include "Effects/Plugins/Plg073.hpp"
#include "Effects/Plugins/Plg082.hpp"
#include "Effects/Plugins/Plg086.hpp"
#include "Effects/Plugins/Plg087.hpp"
#include "Effects/Plugins/Plg114.hpp"
#include "Effects/Plugins/Plg128.hpp"
#include "Effects/Plugins/Plg134.hpp"
#include "Effects/Plugins/Plg135.hpp"
#include "Effects/Plugins/Plg137.hpp"
#include "Effects/Plugins/Plg141.hpp"
#include "Effects/Plugins/Plg146.hpp"
#include "Effects/Plugins/Plg147.hpp"
#include "Effects/Plugins/Plg148.hpp"
#include "Effects/Plugins/Plg153.hpp"
#include "Effects/Plugins/Plg156.hpp"
#include "Effects/Plugins/Plg161.hpp"
#include "Effects/Plugins/Plg165.hpp"
#include "Effects/Plugins/Plg167.hpp"
#include "Effects/Plugins/Plg168.hpp"
#include "Effects/Plugins/Plg169.hpp"
#include "Effects/Plugins/Plg224.hpp"
#include "Effects/Plugins/Plg232.hpp"
#include "Effects/Plugins/Plg242.hpp"
#include "Effects/Plugins/Plg255.hpp"
#include "Effects/Plugins/Plg263.hpp"
#include "Effects/Plugins/Plg265.hpp"
#include "Effects/Plugins/Plg266.hpp"
#include "Effects/Plugins/Plg291.hpp"
#include "Effects/Plugins/Plg300.hpp"
#include "Effects/Plugins/Plg301.hpp"
#include "Effects/Runtime.hpp"
#include "Event/Actors.hpp"
#include "Event/ScriptCamera.hpp"
#include "Event/ScriptVmLiveState.hpp"
#include "Field/Collision.hpp"
#include "Field/Doors.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/Locations.hpp"
#include "Field/TriggerMarkers.hpp"
#include "Items/Categories.hpp"
#include "Items/Materials.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Container/ItemView.hpp"
#include "Menu/FilesLiveState.hpp"
#include "Menu/Framework/Menus.hpp"
#include "Menu/Framework/TextBoxes.hpp"
#include "Menu/Inventory/Inventory.hpp"
#include "Menu/Magic.hpp"
#include "Menu/Score/Records.hpp"
#include "Menu/Score/ScoreScreen.hpp"
#include "Menu/Status/ActorStatus.hpp"
#include "Menu/TextBox.hpp"
#include "Render/FramebufferEffects.hpp"
#include "Render/Images.hpp"
#include "Render/Text/VariableFont.hpp"
#include "Render/UiPrimitives.hpp"

// Globals whose contents are in the module images (DATA_LEDGER segment
// data/rodata/asset, no pointers).
#include "Battle/Ai/GroundNavigationLive.hpp"
#include "Content/ModuleData.hpp"
#include "Effects/TrailEmitterLive.hpp"

// decomp: EFFECT/PLG074.BIN PLG074 src/EFFECT/trailEffect.h origin cursor;
// original image matches PLG073 but mutable state remains overlay-local
int VS::Content::plg074TrailEmissionCounter[1];
// decomp: BATTLE/BATTLE.PRG src/BATTLE/BATTLE.PRG/4B16C.s:1153 eighteen packed
// signed16 X/Z vertices; imported source data only
unsigned int
    VS::Content::battleShadowVertices[VS::Content::kBattleShadowVertexWords];
// decomp: BATTLE/BATTLE.PRG src/BATTLE/BATTLE.PRG/4B16C.s:1153 twenty-four
// triangles with byte offsets into projected shadow vertices
unsigned int
    VS::Content::battleShadowFaces[VS::Content::kBattleShadowFaceWords];
// decomp: BATTLE/BATTLE.PRG 7B5DC.s:func_800E4180 indexed hesitation lengths;
// native module-owned data
unsigned int VS::Content::battleAiHesitationLengths[1];
// decomp: BATTLE/BATTLE.PRG src/BATTLE/BATTLE.PRG/5BF94.c:2934 D_800EBA78 main
// menu help text; bytes 316..319 open the gradient window
// The menu catalog owns the message; the gradient no longer borrows it.
// decomp: BATTLE/BATTLE.PRG src/BATTLE/BATTLE.PRG/58578.c INCLUDE_RODATA
// D_80069860; strings end at jtbl_800698F8
unsigned int
    VS::Content::battleLimbNameBytes[VS::Content::kBattleLimbNameWords];
// decomp: BATTLE/BATTLE.PRG src/BATTLE/BATTLE.PRG/30DB0.c:_loadGimmick; three
// 16-byte headers plus modelDataSize payloads
unsigned int VS::Content::battleGimmickTemplateBytes
    [VS::Content::kBattleGimmickTemplateWords];
// decomp: BATTLE/BATTLE.PRG src/BATTLE/BATTLE.PRG/5BF94.c:textbox frame
// vertices; nine styles precede D_800EB588
unsigned int
    VS::Content::battleTextboxFrameBytes[VS::Content::kBattleTextboxFrameWords];
// decomp: BATTLE/BATTLE.PRG src/BATTLE/BATTLE.PRG/146C.c:func_8008E19C complete
// one-group/one-quad marker definition; G00039-G00041 are interior aliases
unsigned int VS::Content::battleTriggerMarkerBytes
    [VS::Content::kBattleTriggerMarkerWords];
// decomp: BATTLE/BATTLE.PRG src/BATTLE/BATTLE.PRG/146C.c:17537 D_80068C1C sky
// dome: 34 twelve-byte vertices (colour word 2) and 64 four-byte faces;
// SetRoomBackgroundColors patches the vertex colours
unsigned int VS::Content::battleSkyDome[VS::Content::kBattleSkyDomeWords];
// decomp: SLUS_010.40 src/SLUS_010.40/25AC.c:LFO selectors include source-code
// bytes as sample/control data; original PS-X EXE payload, never host code
std::int16_t
    VS::Content::residentLfoSamples[VS::Content::kResidentLfoSampleCount];

const VS::Content::ModuleDataEntry VS::Content::kModuleData[] = {
    {"BATTLE/BATTLE.PRG", 0x13BC, sizeof VS::Battle::Ai::kTimedStatusFlags,
     &VS::Battle::Ai::kTimedStatusFlags,
     sizeof VS::Battle::Ai::kTimedStatusFlags},  // G00013 D_80069BBC
    {"BATTLE/BATTLE.PRG", 0x1418, sizeof VS::Battle::Ai::kTerrainRejectMasks,
     &VS::Battle::Ai::kTerrainRejectMasks,
     sizeof VS::Battle::Ai::kTerrainRejectMasks},  // G00014 D_80069C18
    {"BATTLE/BATTLE.PRG", 0x141C,
     sizeof VS::Battle::Ai::kPerceptionRangesSquared,
     &VS::Battle::Ai::kPerceptionRangesSquared,
     sizeof VS::Battle::Ai::kPerceptionRangesSquared},  // G00015 D_80069C1C
    {"BATTLE/BATTLE.PRG", 0x143C, sizeof VS::Battle::Ai::kWanderTimingPresets,
     &VS::Battle::Ai::kWanderTimingPresets,
     sizeof VS::Battle::Ai::kWanderTimingPresets},  // G00016 D_80069C3C
    {"BATTLE/BATTLE.PRG", 0x7F9E4, sizeof VS::Items::weaponCategoryUpperIds,
     &VS::Items::weaponCategoryUpperIds,
     sizeof VS::Items::weaponCategoryUpperIds},  // G00024 _wepIdCategories
    {"BATTLE/BATTLE.PRG", 0x7FA00, sizeof VS::Battle::limbInjuryStatusIds,
     &VS::Battle::limbInjuryStatusIds,
     sizeof VS::Battle::limbInjuryStatusIds},  // G00025 D_800E8200
    {"BATTLE/BATTLE.PRG", 0x7FA04, sizeof VS::Battle::limbStatusFlags,
     &VS::Battle::limbStatusFlags,
     sizeof VS::Battle::limbStatusFlags},  // G00026 D_800E8204
    {"BATTLE/BATTLE.PRG", 0x7FAF4, sizeof VS::Battle::bladePpDamageBonuses,
     &VS::Battle::bladePpDamageBonuses,
     sizeof VS::Battle::bladePpDamageBonuses},  // G00030 D_800E82F4
    {"BATTLE/BATTLE.PRG", 0x7FC9C, sizeof VS::Field::lockedDoorIndexRanges,
     &VS::Field::lockedDoorIndexRanges,
     sizeof VS::Field::lockedDoorIndexRanges},  // G00036 D_800E849C
    {"BATTLE/BATTLE.PRG", 0x7FCAC, sizeof VS::Field::lockedDoorRoomPairs,
     &VS::Field::lockedDoorRoomPairs,
     sizeof VS::Field::lockedDoorRoomPairs},  // G00037 D_800E84AC
    {"BATTLE/BATTLE.PRG", 0x7FDA0, sizeof VS::Field::triggerMarkerRecordTail,
     &VS::Field::triggerMarkerRecordTail,
     sizeof VS::Field::triggerMarkerRecordTail},  // G00041 D_800E85A0
    {"BATTLE/BATTLE.PRG", 0x7FDBC, sizeof VS::Field::triggerMarkerTextureSource,
     &VS::Field::triggerMarkerTextureSource,
     sizeof VS::Field::triggerMarkerTextureSource},  // G00042 D_800E85BC
    {"BATTLE/BATTLE.PRG", 0x7FDC4, sizeof VS::Field::triggerMarkerPaletteSource,
     &VS::Field::triggerMarkerPaletteSource,
     sizeof VS::Field::triggerMarkerPaletteSource},  // G00043 D_800E85C4
    {"BATTLE/BATTLE.PRG", 0x7FE1C, sizeof VS::Battle::valueCaptionRects,
     &VS::Battle::valueCaptionRects,
     sizeof VS::Battle::valueCaptionRects},  // G00046 D_800E861C
    {"BATTLE/BATTLE.PRG", 0x7FE34, sizeof VS::Battle::lockedLabelHalfHeights,
     &VS::Battle::lockedLabelHalfHeights,
     sizeof VS::Battle::lockedLabelHalfHeights},  // G00047 D_800E8634
    {"BATTLE/BATTLE.PRG", 0x7FE40, sizeof VS::Battle::lockedLabelPieces,
     &VS::Battle::lockedLabelPieces,
     sizeof VS::Battle::lockedLabelPieces},  // G00048 D_800E8640
    {"BATTLE/BATTLE.PRG", 0x7FE60, sizeof VS::Content::legacyShpDiscOffsets,
     &VS::Content::legacyShpDiscOffsets,
     sizeof VS::Content::legacyShpDiscOffsets},  // G00049 _shpLbaOffsets
    {"BATTLE/BATTLE.PRG", 0x80060, sizeof VS::Content::legacyShpSectorCounts,
     &VS::Content::legacyShpSectorCounts,
     sizeof VS::Content::legacyShpSectorCounts},  // G00050 _shpFileSectorSizes
    {"BATTLE/BATTLE.PRG", 0x80500, sizeof VS::Content::legacyWepDiscOffsets,
     &VS::Content::legacyWepDiscOffsets,
     sizeof VS::Content::legacyWepDiscOffsets},  // G00056 D_800E8D00
    {"BATTLE/BATTLE.PRG", 0x80600, sizeof VS::Content::legacyWepSectorCounts,
     &VS::Content::legacyWepSectorCounts,
     sizeof VS::Content::legacyWepSectorCounts},  // G00057
                                                  // _wepFileSectorOffsets
    {"BATTLE/BATTLE.PRG", 0x80680,
     sizeof VS::Battle::chainAbilityAnimationGroups,
     &VS::Battle::chainAbilityAnimationGroups,
     sizeof VS::Battle::chainAbilityAnimationGroups},  // G00058 D_800E8E80
    {"BATTLE/BATTLE.PRG", 0x8068E,
     sizeof VS::Content::legacyMaterialSequenceDiscOffsets,
     &VS::Content::legacyMaterialSequenceDiscOffsets,
     sizeof VS::Content::legacyMaterialSequenceDiscOffsets},  // G00059
                                                              // D_800E8E8E
    {"BATTLE/BATTLE.PRG", 0x806A3,
     sizeof VS::Content::legacyMaterialSequenceSectorCounts,
     &VS::Content::legacyMaterialSequenceSectorCounts,
     sizeof VS::Content::legacyMaterialSequenceSectorCounts},  // G00060
                                                               // D_800E8EA3
    {"BATTLE/BATTLE.PRG", 0x806A8,
     sizeof VS::Content::legacyMaterialModelSequenceDiscOffsets,
     &VS::Content::legacyMaterialModelSequenceDiscOffsets,
     sizeof VS::Content::legacyMaterialModelSequenceDiscOffsets},  // G00061
                                                                   // D_800E8EA8
    {"BATTLE/BATTLE.PRG", 0x806FC,
     sizeof VS::Content::legacyMaterialModelSequenceSectorCounts,
     &VS::Content::legacyMaterialModelSequenceSectorCounts,
     sizeof VS::Content::
         legacyMaterialModelSequenceSectorCounts},  // G00062
                                                    // D_800E8EFC
    {"BATTLE/BATTLE.PRG", 0x80730, sizeof VS::Actors::textureSlotOrigins,
     VS::Actors::textureSlotOrigins.data(),
     sizeof VS::Actors::textureSlotOrigins},  // G00069 D_800E8F30
    {"BATTLE/BATTLE.PRG", 0x80790, sizeof VS::Actors::textureSlotRowOffsets,
     VS::Actors::textureSlotRowOffsets.data(),
     sizeof VS::Actors::textureSlotRowOffsets},  // G00070 D_800E8F90
    {"BATTLE/BATTLE.PRG", 0x807A8, sizeof VS::Field::gimmickPaletteParameters,
     &VS::Field::gimmickPaletteParameters,
     sizeof VS::Field::gimmickPaletteParameters},  // G00071 D_800E8FA8
    {"BATTLE/BATTLE.PRG", 0x807C8,
     sizeof VS::Items::weaponMaterialPaletteIndices,
     &VS::Items::weaponMaterialPaletteIndices,
     sizeof VS::Items::
         weaponMaterialPaletteIndices},  // G00075 _weaponMaterialPaletteMap
    {"BATTLE/BATTLE.PRG", 0x807D0, sizeof VS::Field::kGimmickRollOrientations,
     &VS::Field::kGimmickRollOrientations,
     sizeof VS::Field::kGimmickRollOrientations},  // G00076 D_800E8FD0
    {"BATTLE/BATTLE.PRG", 0x80830,
     sizeof VS::Field::kGimmickOrientationRotations,
     &VS::Field::kGimmickOrientationRotations,
     sizeof VS::Field::kGimmickOrientationRotations},  // G00077 D_800E9030
    {"BATTLE/BATTLE.PRG", 0x80890, sizeof VS::Actors::drawnWeaponAnimationBases,
     &VS::Actors::drawnWeaponAnimationBases,
     sizeof VS::Actors::drawnWeaponAnimationBases},  // G00078 D_800E9090
    {"BATTLE/BATTLE.PRG", 0x8089C,
     sizeof VS::Actors::sheathedWeaponAnimationBases,
     &VS::Actors::sheathedWeaponAnimationBases,
     sizeof VS::Actors::sheathedWeaponAnimationBases},  // G00079 D_800E909C
    {"BATTLE/BATTLE.PRG", 0x808AC, sizeof VS::Actors::jumpHangFrames,
     &VS::Actors::jumpHangFrames,
     sizeof VS::Actors::jumpHangFrames},  // G00081 D_800E90AC
    {"BATTLE/BATTLE.PRG", 0x808B4, sizeof VS::Actors::jumpHeightAdjustments,
     &VS::Actors::jumpHeightAdjustments,
     sizeof VS::Actors::jumpHeightAdjustments},  // G00082 D_800E90B4
    {"BATTLE/BATTLE.PRG", 0x808C3, sizeof VS::Actors::motionResultAnimations,
     &VS::Actors::motionResultAnimations,
     sizeof VS::Actors::motionResultAnimations},  // G00084 D_800E90C3
    {"BATTLE/BATTLE.PRG", 0x808C4,
     sizeof VS::Actors::motionResultOneAnimationId,
     &VS::Actors::motionResultOneAnimationId,
     sizeof VS::Actors::motionResultOneAnimationId},  // G00085 D_800E90C4
    {"BATTLE/BATTLE.PRG", 0x808C6, sizeof VS::Actors::hangMotionAnimationId,
     &VS::Actors::hangMotionAnimationId,
     sizeof VS::Actors::hangMotionAnimationId},  // G00086 D_800E90C6
    {"BATTLE/BATTLE.PRG", 0x808CC,
     sizeof VS::Actors::slowQuadrantMoveAnimations,
     &VS::Actors::slowQuadrantMoveAnimations,
     sizeof VS::Actors::slowQuadrantMoveAnimations},  // G00087 D_800E90CC
    {"BATTLE/BATTLE.PRG", 0x808D0,
     sizeof VS::Actors::fastQuadrantMoveAnimations,
     &VS::Actors::fastQuadrantMoveAnimations,
     sizeof VS::Actors::fastQuadrantMoveAnimations},  // G00088 D_800E90D0
    {"BATTLE/BATTLE.PRG", 0x8096C, sizeof VS::Actors::secondarySlotSequences,
     &VS::Actors::secondarySlotSequences,
     sizeof VS::Actors::secondarySlotSequences},  // G00089 D_800E916C
    {"BATTLE/BATTLE.PRG", 0x8099C, sizeof VS::Field::gimmickTemplateIndices,
     &VS::Field::gimmickTemplateIndices,
     sizeof VS::Field::gimmickTemplateIndices},  // G00090 D_800E919C
    {"BATTLE/BATTLE.PRG", 0x809A4, sizeof VS::Audio::objectSurfaceSoundIds,
     &VS::Audio::objectSurfaceSoundIds,
     sizeof VS::Audio::objectSurfaceSoundIds},  // G00091 D_800E91A4
    {"BATTLE/BATTLE.PRG", 0x809AC, sizeof VS::Field::kGimmickSpinHeightSteps,
     &VS::Field::kGimmickSpinHeightSteps,
     sizeof VS::Field::kGimmickSpinHeightSteps},  // G00092 D_800E91AC
    {"BATTLE/BATTLE.PRG", 0x809BC, sizeof VS::Field::kGimmickSpinPitchSteps,
     &VS::Field::kGimmickSpinPitchSteps,
     sizeof VS::Field::kGimmickSpinPitchSteps},  // G00093 D_800E91BC
    {"BATTLE/BATTLE.PRG", 0x809CC, sizeof VS::Field::kGimmickSpinYawSteps,
     &VS::Field::kGimmickSpinYawSteps,
     sizeof VS::Field::kGimmickSpinYawSteps},  // G00094 D_800E91CC
    {"BATTLE/BATTLE.PRG", 0x809DC, sizeof VS::Field::kGimmickSpinRollSteps,
     &VS::Field::kGimmickSpinRollSteps,
     sizeof VS::Field::kGimmickSpinRollSteps},  // G00095 D_800E91DC
    {"BATTLE/BATTLE.PRG", 0x809EC, sizeof VS::Field::kGimmickBounceHeightSteps,
     &VS::Field::kGimmickBounceHeightSteps,
     sizeof VS::Field::kGimmickBounceHeightSteps},  // G00096 D_800E91EC
    {"BATTLE/BATTLE.PRG", 0x809F0, sizeof VS::Field::kGimmickTiltDepthSteps,
     &VS::Field::kGimmickTiltDepthSteps,
     sizeof VS::Field::kGimmickTiltDepthSteps},  // G00097 D_800E91F0
    {"BATTLE/BATTLE.PRG", 0x809FC, sizeof VS::Field::kGimmickTiltAngleSteps,
     &VS::Field::kGimmickTiltAngleSteps,
     sizeof VS::Field::kGimmickTiltAngleSteps},  // G00098 D_800E91FC
    {"BATTLE/BATTLE.PRG", 0x80A08, sizeof VS::Field::kGimmickRollHeightSteps,
     &VS::Field::kGimmickRollHeightSteps,
     sizeof VS::Field::kGimmickRollHeightSteps},  // G00099 D_800E9208
    {"BATTLE/BATTLE.PRG", 0x80A18,
     sizeof VS::Field::kGimmickRollDisplacementSteps,
     &VS::Field::kGimmickRollDisplacementSteps,
     sizeof VS::Field::kGimmickRollDisplacementSteps},  // G00100 D_800E9218
    {"BATTLE/BATTLE.PRG", 0x80A28, sizeof VS::Field::kGimmickRollAngleSteps,
     &VS::Field::kGimmickRollAngleSteps,
     sizeof VS::Field::kGimmickRollAngleSteps},  // G00101 D_800E9228
    {"BATTLE/BATTLE.PRG", 0x80A38, sizeof VS::Field::kGimmickSquashHeightSteps,
     &VS::Field::kGimmickSquashHeightSteps,
     sizeof VS::Field::kGimmickSquashHeightSteps},  // G00102 D_800E9238
    {"BATTLE/BATTLE.PRG", 0x80A48, sizeof VS::Field::kGimmickSquashScaleX,
     &VS::Field::kGimmickSquashScaleX,
     sizeof VS::Field::kGimmickSquashScaleX},  // G00103 D_800E9248
    {"BATTLE/BATTLE.PRG", 0x80A58, sizeof VS::Field::kGimmickSquashScaleY,
     &VS::Field::kGimmickSquashScaleY,
     sizeof VS::Field::kGimmickSquashScaleY},  // G00104 D_800E9258
    {"BATTLE/BATTLE.PRG", 0x80A68, sizeof VS::Field::kGimmickSquashScaleZ,
     &VS::Field::kGimmickSquashScaleZ,
     sizeof VS::Field::kGimmickSquashScaleZ},  // G00105 D_800E9268
    {"BATTLE/BATTLE.PRG", 0x80A78, sizeof VS::Field::tileSurfaceIds,
     &VS::Field::tileSurfaceIds,
     sizeof VS::Field::tileSurfaceIds},  // G00106 D_800E9278
    {"BATTLE/BATTLE.PRG", 0x80ADC, sizeof VS::Actors::drawnWeaponSoundIds,
     &VS::Actors::drawnWeaponSoundIds,
     sizeof VS::Actors::drawnWeaponSoundIds},  // G00108 D_800E92DC
    {"BATTLE/BATTLE.PRG", 0x80AE8, sizeof VS::Actors::airTimerEndAnimations,
     &VS::Actors::airTimerEndAnimations,
     sizeof VS::Actors::airTimerEndAnimations},  // G00109 D_800E92E8
    {"BATTLE/BATTLE.PRG", 0x80AF0, sizeof VS::Actors::softLandingAnimations,
     &VS::Actors::softLandingAnimations,
     sizeof VS::Actors::softLandingAnimations},  // G00110 D_800E92F0
    {"BATTLE/BATTLE.PRG", 0x80AF8, sizeof VS::Actors::hardLandingAnimations,
     &VS::Actors::hardLandingAnimations,
     sizeof VS::Actors::hardLandingAnimations},  // G00111 D_800E92F8
    {"BATTLE/BATTLE.PRG", 0x80B00, sizeof VS::Actors::landingRecoveryAnimations,
     &VS::Actors::landingRecoveryAnimations,
     sizeof VS::Actors::landingRecoveryAnimations},  // G00112 D_800E9300
    {"BATTLE/BATTLE.PRG", 0x81228, sizeof VS::Actors::animationEventPoints,
     &VS::Actors::animationEventPoints,
     sizeof VS::Actors::animationEventPoints},  // G00114 D_800E9A28
    {"BATTLE/BATTLE.PRG", 0x8134C, sizeof VS::Event::weaponDrawStates,
     &VS::Event::weaponDrawStates,
     sizeof VS::Event::weaponDrawStates},  // G00116 D_800E9B4C
    {"BATTLE/BATTLE.PRG", 0x81358, sizeof VS::Event::animationBankBases,
     &VS::Event::animationBankBases,
     sizeof VS::Event::animationBankBases},  // G00117 D_800E9B58
    {"BATTLE/BATTLE.PRG", 0x81A34, sizeof VS::Battle::sphereArcBases,
     &VS::Battle::sphereArcBases,
     sizeof VS::Battle::sphereArcBases},  // G00134 D_800EA234
    {"BATTLE/BATTLE.PRG", 0x81AC4, sizeof VS::Battle::sphereMirroredVertices,
     &VS::Battle::sphereMirroredVertices,
     sizeof VS::Battle::sphereMirroredVertices},  // G00135 D_800EA2C4
    {"BATTLE/BATTLE.PRG", 0x81C38, sizeof VS::Battle::sphereShapeCommandStarts,
     &VS::Battle::sphereShapeCommandStarts,
     sizeof VS::Battle::sphereShapeCommandStarts},  // G00136 D_800EA438
    {"BATTLE/BATTLE.PRG", 0x81C6C, sizeof VS::Battle::sphereWireframeCommands,
     &VS::Battle::sphereWireframeCommands,
     sizeof VS::Battle::sphereWireframeCommands},  // G00137 D_800EA46C
    {"BATTLE/BATTLE.PRG", 0x81E70,
     sizeof VS::Battle::positionCursorSpriteOffsets,
     &VS::Battle::positionCursorSpriteOffsets,
     sizeof VS::Battle::positionCursorSpriteOffsets},  // G00139 D_800EA670
    {"BATTLE/BATTLE.PRG", 0x81E84, sizeof VS::Battle::positionCursorSpriteSizes,
     &VS::Battle::positionCursorSpriteSizes,
     sizeof VS::Battle::positionCursorSpriteSizes},  // G00140 D_800EA684
    {"BATTLE/BATTLE.PRG", 0x81E98,
     sizeof VS::Battle::positionCursorSpriteTexCoords,
     &VS::Battle::positionCursorSpriteTexCoords,
     sizeof VS::Battle::positionCursorSpriteTexCoords},  // G00141 D_800EA698
    {"BATTLE/BATTLE.PRG", 0x8318C, sizeof VS::Render::kGlyphPixelExpansion,
     &VS::Render::kGlyphPixelExpansion,
     sizeof VS::Render::kGlyphPixelExpansion},  // G00153 D_800EB98C
    {"BATTLE/BATTLE.PRG", 0x833B8,
     sizeof VS::Menu::Framework::gradientTopColors,
     &VS::Menu::Framework::gradientTopColors,
     sizeof VS::Menu::Framework::gradientTopColors},  // G00173 D_800EBBB8
    {"BATTLE/BATTLE.PRG", 0x833C0,
     sizeof VS::Menu::Framework::gradientBottomColors,
     &VS::Menu::Framework::gradientBottomColors,
     sizeof VS::Menu::Framework::gradientBottomColors},  // G00174 D_800EBBC0
    {"BATTLE/BATTLE.PRG", 0x833C8,
     sizeof VS::Menu::Framework::rowAnimationSteps,
     &VS::Menu::Framework::rowAnimationSteps,
     sizeof VS::Menu::Framework::
         rowAnimationSteps},  // G00175 vs_battle_rowAnimationSteps
    {"BATTLE/BATTLE.PRG", 0x833DC, sizeof VS::Battle::hudGaugePositions,
     &VS::Battle::hudGaugePositions,
     sizeof VS::Battle::hudGaugePositions},  // G00176 D_800EBBDC
    {"BATTLE/BATTLE.PRG", 0x833EC, sizeof VS::Battle::hudGaugeLabelPositions,
     &VS::Battle::hudGaugeLabelPositions,
     sizeof VS::Battle::hudGaugeLabelPositions},  // G00177 D_800EBBEC
    {"BATTLE/BATTLE.PRG", 0x833FC, sizeof VS::Battle::hudGaugeLabelWidths,
     &VS::Battle::hudGaugeLabelWidths,
     sizeof VS::Battle::hudGaugeLabelWidths},  // G00178 D_800EBBFC
    {"BATTLE/BATTLE.PRG", 0x83400, sizeof VS::Battle::hudGaugeLabelTexU,
     &VS::Battle::hudGaugeLabelTexU,
     sizeof VS::Battle::hudGaugeLabelTexU},  // G00179 D_800EBC00
    {"BATTLE/BATTLE.PRG", 0x83404, sizeof VS::Render::kStatGaugeColors,
     &VS::Render::kStatGaugeColors,
     sizeof VS::Render::kStatGaugeColors},  // G00180 D_800EBC04
    {"BATTLE/BATTLE.PRG", 0x83414, sizeof VS::Battle::statusIconTexOffsets,
     &VS::Battle::statusIconTexOffsets,
     sizeof VS::Battle::
         statusIconTexOffsets},  // G00181
                                 // vs_battle_statusIconTexOffsets
    {"BATTLE/BATTLE.PRG", 0x83454, sizeof VS::Battle::limbStatusColors,
     &VS::Battle::limbStatusColors,
     sizeof VS::Battle::limbStatusColors},  // G00182 D_800EBC54
    {"BATTLE/BATTLE.PRG", 0x83468, sizeof VS::Battle::upperStatusIconFlags,
     &VS::Battle::upperStatusIconFlags,
     sizeof VS::Battle::upperStatusIconFlags},  // G00183 D_800EBC68
    {"BATTLE/BATTLE.PRG", 0x8347C, sizeof VS::Menu::Framework::animationIndices,
     &VS::Menu::Framework::animationIndices,
     sizeof VS::Menu::Framework::
         animationIndices},  // G00185 vs_battle_animationIndices
    {"BATTLE/BATTLE.PRG", 0x83488, sizeof VS::Battle::firstShortcutDigitOffsets,
     &VS::Battle::firstShortcutDigitOffsets,
     sizeof VS::Battle::firstShortcutDigitOffsets},  // G00186 D_800EBC88
    {"BATTLE/BATTLE.PRG", 0x83498,
     sizeof VS::Battle::secondShortcutMarkerPositions,
     &VS::Battle::secondShortcutMarkerPositions,
     sizeof VS::Battle::secondShortcutMarkerPositions},  // G00187 D_800EBC98
    {"BATTLE/BATTLE.PRG", 0x834A0,
     sizeof VS::Battle::secondShortcutIconPositions,
     &VS::Battle::secondShortcutIconPositions,
     sizeof VS::Battle::secondShortcutIconPositions},  // G00188 D_800EBCA0
    {"BATTLE/BATTLE.PRG", 0x834A8, sizeof VS::Battle::secondShortcutIconSizes,
     &VS::Battle::secondShortcutIconSizes,
     sizeof VS::Battle::secondShortcutIconSizes},  // G00189 D_800EBCA8
    {"BATTLE/BATTLE.PRG", 0x834B8,
     sizeof VS::Battle::secondShortcutIconTexCoords,
     &VS::Battle::secondShortcutIconTexCoords,
     sizeof VS::Battle::secondShortcutIconTexCoords},  // G00190 D_800EBCB8
    {"BATTLE/BATTLE.PRG", 0x834C0,
     sizeof VS::Battle::firstShortcutMarkerPositions,
     &VS::Battle::firstShortcutMarkerPositions,
     sizeof VS::Battle::firstShortcutMarkerPositions},  // G00191 D_800EBCC0
    {"BATTLE/BATTLE.PRG", 0x834C8,
     sizeof VS::Battle::firstShortcutIconPositions,
     &VS::Battle::firstShortcutIconPositions,
     sizeof VS::Battle::firstShortcutIconPositions},  // G00192 D_800EBCC8
    {"BATTLE/BATTLE.PRG", 0x834D0, sizeof VS::Battle::firstShortcutIconSizes,
     &VS::Battle::firstShortcutIconSizes,
     sizeof VS::Battle::firstShortcutIconSizes},  // G00193 D_800EBCD0
    {"BATTLE/BATTLE.PRG", 0x834E0,
     sizeof VS::Battle::firstShortcutIconTexCoords,
     &VS::Battle::firstShortcutIconTexCoords,
     sizeof VS::Battle::firstShortcutIconTexCoords},  // G00194 D_800EBCE0
    {"BATTLE/BATTLE.PRG", 0x834EC, sizeof VS::Battle::limbDisplaySpriteOffsets,
     &VS::Battle::limbDisplaySpriteOffsets,
     sizeof VS::Battle::limbDisplaySpriteOffsets},  // G00196 D_800EBCEC
    {"BATTLE/BATTLE.PRG", 0x83514, sizeof VS::Battle::limbDisplaySpriteSizes,
     &VS::Battle::limbDisplaySpriteSizes,
     sizeof VS::Battle::limbDisplaySpriteSizes},  // G00197 D_800EBD14
    {"BATTLE/BATTLE.PRG", 0x8353C,
     sizeof VS::Battle::limbDisplaySpriteTexCoords,
     &VS::Battle::limbDisplaySpriteTexCoords,
     sizeof VS::Battle::limbDisplaySpriteTexCoords},  // G00198 D_800EBD3C
    {"BATTLE/BATTLE.PRG", 0x83568,
     sizeof VS::Menu::Framework::abilityGroupActionRanges,
     &VS::Menu::Framework::abilityGroupActionRanges,
     sizeof VS::Menu::Framework::abilityGroupActionRanges},  // G00200
                                                             // D_800EBD68
    {"BATTLE/BATTLE.PRG", 0x83570, sizeof VS::Menu::Magic::warlockSpellIds,
     &VS::Menu::Magic::warlockSpellIds,
     sizeof VS::Menu::Magic::warlockSpellIds},  // G00201
                                                // vs_battle_warlockSpellIds
    {"BATTLE/BATTLE.PRG", 0x83584, sizeof VS::Menu::Magic::shamanSpellIds,
     &VS::Menu::Magic::shamanSpellIds,
     sizeof VS::Menu::Magic::shamanSpellIds},  // G00202
                                               // vs_battle_shamanSpellIds
    {"BATTLE/BATTLE.PRG", 0x8358C, sizeof VS::Menu::Magic::sorcererSpellIds,
     &VS::Menu::Magic::sorcererSpellIds,
     sizeof VS::Menu::Magic::sorcererSpellIds},  // G00203
                                                 // vs_battle_sorcererSpellIds
    {"BATTLE/BATTLE.PRG", 0x835A0, sizeof VS::Menu::Magic::enchanterSpellIds,
     &VS::Menu::Magic::enchanterSpellIds,
     sizeof VS::Menu::Magic::enchanterSpellIds},  // G00204
                                                  // vs_battle_enchanterSpellIds
    {"BATTLE/BATTLE.PRG", 0x835A8, sizeof VS::Battle::spellClassCounts,
     &VS::Battle::spellClassCounts,
     sizeof VS::Battle::spellClassCounts},  // G00205 _spellClassCounts
    {"BATTLE/BATTLE.PRG", 0x835BC, sizeof VS::Battle::chainAbilityActionIds,
     &VS::Battle::chainAbilityActionIds,
     sizeof VS::Battle::
         chainAbilityActionIds},  // G00207
                                  // vs_battle_chainAbilityOffsets
    {"BATTLE/BATTLE.PRG", 0x835CC, sizeof VS::Battle::defenseAbilityActionIds,
     &VS::Battle::defenseAbilityActionIds,
     sizeof VS::Battle::
         defenseAbilityActionIds},  // G00208
                                    // vs_battle_defenseAbilityOffsets
    {"BATTLE/BATTLE.PRG", 0x83A70,
     sizeof VS::Menu::Framework::cursorBrightnessAnimation,
     &VS::Menu::Framework::cursorBrightnessAnimation,
     sizeof VS::Menu::Framework::
         cursorBrightnessAnimation},  // G00214
                                      // vs_battle_cursorBrightnessAnimation
    {"BATTLE/BATTLE.PRG", 0x83A84, sizeof VS::Menu::textBoxAnchors,
     &VS::Menu::textBoxAnchors,
     sizeof VS::Menu::textBoxAnchors},  // G00216 D_800EC284
    {"BATTLE/BATTLE.PRG", 0x83ACC, sizeof VS::Menu::informationHeaderPositions,
     &VS::Menu::informationHeaderPositions,
     sizeof VS::Menu::informationHeaderPositions},  // G00217 D_800EC2CC
    {"BATTLE/BATTLE.PRG", 0x83AD8,
     sizeof VS::Menu::kInformationHeaderSpriteWords,
     &VS::Menu::kInformationHeaderSpriteWords,
     sizeof VS::Menu::kInformationHeaderSpriteWords},  // G00218 D_800EC2D8
    {"BATTLE/BATTLE.PRG", 0x83AE8, sizeof VS::Effects::trailAdditiveColors,
     &VS::Effects::trailAdditiveColors,
     sizeof VS::Effects::trailAdditiveColors},  // G00220 D_800EC2E8
    {"BATTLE/BATTLE.PRG", 0x83B08, sizeof VS::Effects::trailColors,
     &VS::Effects::trailColors,
     sizeof VS::Effects::trailColors},  // G00221 D_800EC308
    {"BATTLE/BATTLE.PRG", 0x83B2C, sizeof VS::Effects::actionVariantValues,
     &VS::Effects::actionVariantValues,
     sizeof VS::Effects::actionVariantValues},  // G00224 D_800EC32C
    {"BATTLE/BATTLE.PRG", 0x83B30,
     sizeof VS::Effects::pairedParticleColorPresets,
     &VS::Effects::pairedParticleColorPresets,
     sizeof VS::Effects::pairedParticleColorPresets},  // G00225 D_800EC330
    {"BATTLE/BATTLE.PRG", 0x83B68, sizeof VS::Effects::particleColorPresetTable,
     &VS::Effects::particleColorPresetTable,
     sizeof VS::Effects::particleColorPresetTable},  // G00226 D_800EC368
    {"BATTLE/BATTLE.PRG", 0x88EEC, sizeof VS::Battle::Ai::directionDeltas,
     &VS::Battle::Ai::directionDeltas,
     sizeof VS::Battle::Ai::directionDeltas},  // G00230 D_800F16EC
    {"BATTLE/BATTLE.PRG", 0x88F5C, sizeof VS::Battle::Ai::routeStepDirections,
     &VS::Battle::Ai::routeStepDirections,
     sizeof VS::Battle::Ai::routeStepDirections},  // G00232 D_800F175C
    {"BATTLE/BATTLE.PRG", 0x88FB8, sizeof VS::Battle::Ai::viewAngles,
     &VS::Battle::Ai::viewAngles,
     sizeof VS::Battle::Ai::viewAngles},  // G00234 D_800F17B8
    {"BATTLE/BATTLE.PRG", 0x88FC8, sizeof VS::Battle::Ai::stepHeights,
     &VS::Battle::Ai::stepHeights,
     sizeof VS::Battle::Ai::stepHeights},  // G00235 D_800F17C8
    {"BATTLE/BATTLE.PRG", 0x88FD8, sizeof VS::Battle::Ai::facingDelayScales,
     &VS::Battle::Ai::facingDelayScales,
     sizeof VS::Battle::Ai::facingDelayScales},  // G00236 D_800F17D8
    {"BATTLE/BATTLE.PRG", 0x88FDC, sizeof VS::Battle::Ai::radialRetreatPath,
     &VS::Battle::Ai::radialRetreatPath,
     sizeof VS::Battle::Ai::radialRetreatPath},  // G00237 D_800F17DC
    {"SLUS_010.40", 0x1FDA0, sizeof VS::Audio::Seq::kOpcodeLengths,
     &VS::Audio::Seq::kOpcodeLengths,
     sizeof VS::Audio::Seq::kOpcodeLengths},  // G01831 D_8002F5A0
    {"SLUS_010.40", 0x1FE00, sizeof VS::Audio::Seq::kExtendedOpcodeLengths,
     &VS::Audio::Seq::kExtendedOpcodeLengths,
     sizeof VS::Audio::Seq::kExtendedOpcodeLengths},  // G01832 D_8002F600
    {"SLUS_010.40", 0x1FE20, sizeof VS::Audio::Seq::kNoteLengths,
     &VS::Audio::Seq::kNoteLengths,
     sizeof VS::Audio::Seq::kNoteLengths},  // G01833 D_8002F620
    {"SLUS_010.40", 0x1FE38, sizeof VS::Audio::Seq::kIdleProgram,
     &VS::Audio::Seq::kIdleProgram,
     sizeof VS::Audio::Seq::kIdleProgram},  // G01834 g_Sound_ProgramCounter
    {"SLUS_010.40", 0x1FE3C, sizeof VS::Audio::Seq::kSemitonePitches,
     &VS::Audio::Seq::kSemitonePitches,
     sizeof VS::Audio::Seq::kSemitonePitches},  // G01835 D_8002F63C
    {"SLUS_010.40", 0x1FE6C, sizeof VS::Audio::Seq::kNoteRemapTables,
     &VS::Audio::Seq::kNoteRemapTables,
     sizeof VS::Audio::Seq::kNoteRemapTables},  // G01836 D_8002F66C
    {"SLUS_010.40", 0x1FE9C, sizeof VS::Audio::Seq::kRandomPitchOffsets,
     &VS::Audio::Seq::kRandomPitchOffsets,
     sizeof VS::Audio::Seq::kRandomPitchOffsets},  // G01837 D_8002F69C
    {"SLUS_010.40", 0x1FF9C, sizeof VS::Audio::Mixer::kPanGains,
     &VS::Audio::Mixer::kPanGains,
     sizeof VS::Audio::Mixer::kPanGains},  // G01838
                                           // g_Sound_StereoPanGainTableQ15
    {"SLUS_010.40", 0x31214, sizeof VS::Core::Math::kArcTangentTable,
     &VS::Core::Math::kArcTangentTable,
     sizeof VS::Core::Math::kArcTangentTable},  // G01903 D_80040A14
    {"SLUS_010.40", 0x404CC, sizeof VS::Field::zoneMusicIds,
     &VS::Field::zoneMusicIds,
     sizeof VS::Field::zoneMusicIds},  // G01914 vs_main_zndMusicMap
                                       // (D_8004FCCC)
    {"SLUS_010.40", 0x405D0, sizeof VS::Actors::placeholderActorName,
     VS::Actors::placeholderActorName.data(),
     sizeof VS::Actors::placeholderActorName},  // G01915 D_8004FDD0
    {"SLUS_010.40", 0x40688, sizeof VS::Actors::usesSecondaryBodyModel,
     VS::Actors::usesSecondaryBodyModel.data(),
     sizeof VS::Actors::usesSecondaryBodyModel},  // G01918 D_8004FE88
    {"BATTLE/BATTLE.PRG", 0x81268, 72u, VS::Content::battleShadowVertices,
     sizeof VS::Content::battleShadowVertices},
    {"BATTLE/BATTLE.PRG", 0x812D4, 96u, VS::Content::battleShadowFaces,
     sizeof VS::Content::battleShadowFaces},
    {"BATTLE/BATTLE.PRG", 0x88F58, 4u, VS::Content::battleAiHesitationLengths,
     sizeof VS::Content::battleAiHesitationLengths},
    {"BATTLE/BATTLE.PRG", 0x1060, 152u, VS::Content::battleLimbNameBytes,
     sizeof VS::Content::battleLimbNameBytes},
    {"BATTLE/BATTLE.PRG", 0x80B0C, 1820u,
     VS::Content::battleGimmickTemplateBytes,
     sizeof VS::Content::battleGimmickTemplateBytes},
    {"BATTLE/BATTLE.PRG", 0x823AC, 2524u, VS::Content::battleTextboxFrameBytes,
     sizeof VS::Content::battleTextboxFrameBytes},
    {"BATTLE/BATTLE.PRG", 0x7FD48, 116u, VS::Content::battleTriggerMarkerBytes,
     sizeof VS::Content::battleTriggerMarkerBytes},
    {"BATTLE/BATTLE.PRG", 0x41C, 664u, VS::Content::battleSkyDome,
     sizeof VS::Content::battleSkyDome},
    {"SLUS_010.40", 0x800, 335872u, VS::Content::residentLfoSamples,
     sizeof VS::Content::residentLfoSamples},
};
const unsigned VS::Content::kModuleDataCount =
    sizeof VS::Content::kModuleData / sizeof VS::Content::kModuleData[0];

void VS::Content::ResetModuleDefaults() {
  VS::Battle::vitalsTickCounter = 0;
  VS::Battle::regeneratingLimb = 0;
  VS::Battle::targetingRiskTimer = 0;
  VS::Content::objectDataLoadStep = 0;
  VS::Content::legacyModelLoadPhase = 0;
  VS::Actors::sharedSequenceBankIndex = 0;
  VS::Content::legacyEtmLoadPhase = 0;
  VS::Actors::forcedModelOverrides = 0;
  VS::Field::interactingGimmickId = -1;
  VS::Battle::positionCursorBlinkFrame = 0;
  VS::Battle::targetSelectionStep = 0;
  VS::Battle::reuseSphereVolumes = 0;
  VS::Battle::hudStatusIconsHidden = 0;
  VS::Battle::hudHidden = 0;
  VS::Battle::hudSlideOffset = 0;
  VS::Battle::hudBattleMode = 0;
  VS::Battle::battleModeIndicatorStep = 0;
  VS::Battle::shortcutHudRequested = 0;
  VS::Battle::shortcutHudAnimationStep = 10;
  VS::Battle::battleModeIndicatorWobble = 0;
  VS::Core::interfaceRandomState = 1;
  VS::Effects::effectBufferIndex = 1;
  VS::Effects::emissionCounter = 0;
  VS::Effects::lastReactionSoundVariant = 0;
  VS::Battle::Ai::frameTickBudget = 490;

  VS::Audio::Driver::recentTickCostTotal = 0;
  VS::Audio::Seq::tickCounter = 0;
  std::ranges::fill(VS::Audio::Driver::recentTickCosts, 0);

  constexpr std::array cursors{
      &VS::Effects::Plg045::particleEmissionCounter,
      &VS::Effects::Plg049::trailEmissionCounter,
      &VS::Effects::Plg050::trailEmissionCounter,
      &VS::Effects::Plg057::particleEmissionCounter,
      &VS::Effects::Plg057::trailEmissionCounter,
      &VS::Effects::Plg057::trailEmissionCounter2,
      &VS::Effects::Plg065::particleEmissionCounter,
      &VS::Effects::Plg069::trailEmissionCounter,
      &VS::Effects::Plg073::trailEmissionCounter,
      &VS::Effects::Plg082::particleEmissionCounter,
      &VS::Effects::Plg086::trailEmissionCounter,
      &VS::Effects::Plg087::trailEmissionCounter,
      &VS::Effects::Plg087::particleEmissionCounter,
      &VS::Effects::Plg114::particleEmissionCounter,
      &VS::Effects::Plg114::particleEmissionCounter2,
      &VS::Effects::Plg128::trailEmissionCounter,
      &VS::Effects::Plg134::trailEmissionCounter,
      &VS::Effects::Plg135::trailEmissionCounter,
      &VS::Effects::Plg137::trailEmissionCounter,
      &VS::Effects::Plg141::trailEmissionCounter,
      &VS::Effects::Plg146::particleEmissionCounter,
      &VS::Effects::Plg146::trailEmissionCounter,
      &VS::Effects::Plg147::particleEmissionCounter,
      &VS::Effects::Plg148::trailEmissionCounter,
      &VS::Effects::Plg153::particleEmissionCounter,
      &VS::Effects::Plg156::particleEmissionCounter,
      &VS::Effects::Plg161::trailEmissionCounter,
      &VS::Effects::Plg165::trailEmissionCounter,
      &VS::Effects::Plg167::trailEmissionCounter,
      &VS::Effects::Plg168::trailEmissionCounter,
      &VS::Effects::Plg168::particleEmissionCounter,
      &VS::Effects::Plg169::trailEmissionCounter,
      &VS::Effects::Plg224::particleEmissionCounter,
      &VS::Effects::Plg232::trailEmissionCounter,
      &VS::Effects::Plg242::trailEmissionCounter,
      &VS::Effects::Plg255::trailEmissionCounter,
      &VS::Effects::Plg255::particleEmissionCounter,
      &VS::Effects::Plg263::particleEmissionCounter,
      &VS::Effects::Plg265::particleEmissionCounter,
      &VS::Effects::Plg265::trailEmissionCounter,
      &VS::Effects::Plg265::particleEmissionCounter2,
      &VS::Effects::Plg266::particleEmissionCounter,
      &VS::Effects::Plg266::particleEmissionCounter2,
      &VS::Effects::Plg266::trailEmissionCounter,
      &VS::Effects::Plg291::trailEmissionCounter,
      &VS::Effects::Plg300::particleEmissionCounter,
      &VS::Effects::Plg301::particleEmissionCounter,
      &VS::Content::plg074TrailEmissionCounter[0],
  };
  for (auto* cursor : cursors) {
    *cursor = 0;
  }
}
