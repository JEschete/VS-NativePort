#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <expected>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include "Actors/ActorRecord.hpp"
#include "Actors/Animation.hpp"
#include "Actors/SequencePlaybackLive.hpp"
#include "Audio/AudioDevice.hpp"
#include "Audio/Driver/SoundDriver.hpp"
#include "Audio/Mixer/VoiceMixer.hpp"
#include "Audio/Seq/Sequencer.hpp"
#include "Battle/Ai/ActionPlanning.hpp"
#include "Battle/Ai/Perception.hpp"
#include "Battle/Damage.hpp"
#include "Battle/Hud.hpp"
#include "Battle/Sphere.hpp"
#include "Battle/StatusEffects.hpp"
#include "Battle/TargetingState.hpp"
#include "Content/ActorAssetsLive.hpp"
#include "Content/DataAccess.hpp"
#include "Content/DataStore.hpp"
#include "Content/Disc.hpp"
#include "Content/EffectPackageLoading.hpp"
#include "Content/EffectStyles.hpp"
#include "Content/ModuleData.hpp"
#include "Content/MpdFile.hpp"
#include "Content/OverlayWorkspaceLive.hpp"
#include "Core/Log.hpp"
#include "Core/Math/FixedPoint.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Core/RandomLive.hpp"
#include "Effects/BoneTrailLiveState.hpp"
#include "Effects/EffectTransformDefinitions.hpp"
#include "Effects/Particles.hpp"
#include "Effects/Plugins/Plg045.hpp"
#include "Effects/Plugins/Plg049.hpp"
#include "Effects/Plugins/Plg050.hpp"
#include "Effects/Plugins/Plg057.hpp"
#include "Effects/Plugins/Plg065.hpp"
#include "Effects/Plugins/Plg069.hpp"
#include "Effects/Plugins/Plg073.hpp"
#include "Effects/Plugins/Plg082.hpp"
#include "Effects/Plugins/Plg085.hpp"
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
#include "Effects/Plugins/PluginData.hpp"
#include "Effects/Runtime.hpp"
#include "Effects/TrailEmitterLive.hpp"
#include "Effects/Transforms.hpp"
#include "Extract/EffectTemplateConversion.hpp"
#include "Field/Gimmicks.hpp"
#include "Legacy/Psx.hpp"
#include "Movie/MoviePlayer.hpp"
#include "Render/PageSpace.hpp"
#include "Render/Text/VariableFont.hpp"

using VS::u16;
using VS::u32;
using VS::u8;
using VS::usize;
namespace Content = VS::Content;
namespace Render = VS::Render;

int Tests_ActionDefinitionsLoaded(void);
int TestsRoomSfxBankBinding(void);
int TestsDiscReadSizeContract(void);
int CheckMenuDiscStringsLoaded(void);

namespace {
constexpr auto kOriginalDefaults = std::to_array<Content::ModuleDataEntry>({
    {"BATTLE/BATTLE.PRG", 0x7FC90, sizeof VS::Battle::vitalsTickCounter,
     &VS::Battle::vitalsTickCounter,
     sizeof VS::Battle::vitalsTickCounter},  // G00033 D_800E8490
    {"BATTLE/BATTLE.PRG", 0x7FC94, sizeof VS::Battle::regeneratingLimb,
     &VS::Battle::regeneratingLimb,
     sizeof VS::Battle::regeneratingLimb},  // G00034 D_800E8494
    {"BATTLE/BATTLE.PRG", 0x7FC98, sizeof VS::Battle::targetingRiskTimer,
     &VS::Battle::targetingRiskTimer,
     sizeof VS::Battle::targetingRiskTimer},  // G00035 D_800E8498
    {"BATTLE/BATTLE.PRG", 0x80728, sizeof VS::Content::objectDataLoadStep,
     &VS::Content::objectDataLoadStep,
     sizeof VS::Content::objectDataLoadStep},  // G00063
                                               // vs_battle_loadObjectDataState
    {"BATTLE/BATTLE.PRG", 0x8072A, sizeof VS::Content::legacyModelLoadPhase,
     &VS::Content::legacyModelLoadPhase,
     sizeof VS::Content::legacyModelLoadPhase},  // G00065 _loadShpState
    {"BATTLE/BATTLE.PRG", 0x8072C, sizeof VS::Actors::sharedSequenceBankIndex,
     &VS::Actors::sharedSequenceBankIndex,
     sizeof VS::Actors::sharedSequenceBankIndex},  // G00067 D_800E8F2C
    {"BATTLE/BATTLE.PRG", 0x8072D, sizeof VS::Content::legacyEtmLoadPhase,
     &VS::Content::legacyEtmLoadPhase,
     sizeof VS::Content::legacyEtmLoadPhase},  // G00068 _loadEtmState
    {"BATTLE/BATTLE.PRG", 0x807C0, sizeof VS::Actors::forcedModelOverrides,
     &VS::Actors::forcedModelOverrides,
     sizeof VS::Actors::forcedModelOverrides},  // G00073 D_800E8FC0
    {"BATTLE/BATTLE.PRG", 0x808A8, sizeof VS::Field::interactingGimmickId,
     &VS::Field::interactingGimmickId,
     sizeof VS::Field::interactingGimmickId},  // G00080 D_800E90A8
    {"BATTLE/BATTLE.PRG", 0x81EAC, sizeof VS::Battle::positionCursorBlinkFrame,
     &VS::Battle::positionCursorBlinkFrame,
     sizeof VS::Battle::positionCursorBlinkFrame},  // G00142 D_800EA6AC
    {"BATTLE/BATTLE.PRG", 0x823AA, sizeof VS::Battle::targetSelectionStep,
     &VS::Battle::targetSelectionStep,
     sizeof VS::Battle::targetSelectionStep},  // G00147 D_800EABAA
    {"BATTLE/BATTLE.PRG", 0x831AC, sizeof VS::Battle::reuseSphereVolumes,
     &VS::Battle::reuseSphereVolumes,
     sizeof VS::Battle::reuseSphereVolumes},  // G00154 D_800EB9AC
    {"BATTLE/BATTLE.PRG", 0x831AE, sizeof VS::Battle::hudStatusIconsHidden,
     &VS::Battle::hudStatusIconsHidden,
     sizeof VS::Battle::hudStatusIconsHidden},  // G00156 D_800EB9AE
    {"BATTLE/BATTLE.PRG", 0x831AF, sizeof VS::Battle::hudHidden,
     &VS::Battle::hudHidden,
     sizeof VS::Battle::hudHidden},  // G00157 D_800EB9AF
    {"BATTLE/BATTLE.PRG", 0x831B0, sizeof VS::Battle::hudSlideOffset,
     &VS::Battle::hudSlideOffset,
     sizeof VS::Battle::hudSlideOffset},  // G00158 D_800EB9B0
    {"BATTLE/BATTLE.PRG", 0x831CC, sizeof VS::Battle::hudBattleMode,
     &VS::Battle::hudBattleMode,
     sizeof VS::Battle::hudBattleMode},  // G00165 D_800EB9CC
    {"BATTLE/BATTLE.PRG", 0x831CD, sizeof VS::Battle::battleModeIndicatorStep,
     &VS::Battle::battleModeIndicatorStep,
     sizeof VS::Battle::battleModeIndicatorStep},  // G00166 D_800EB9CD
    {"BATTLE/BATTLE.PRG", 0x83478, sizeof VS::Battle::shortcutHudRequested,
     &VS::Battle::shortcutHudRequested,
     sizeof VS::Battle::shortcutHudRequested},  // G00184 D_800EBC78
    {"BATTLE/BATTLE.PRG", 0x834E8, sizeof VS::Battle::shortcutHudAnimationStep,
     &VS::Battle::shortcutHudAnimationStep,
     sizeof VS::Battle::shortcutHudAnimationStep},  // G00195 D_800EBCE8
    {"BATTLE/BATTLE.PRG", 0x83564, sizeof VS::Battle::battleModeIndicatorWobble,
     &VS::Battle::battleModeIndicatorWobble,
     sizeof VS::Battle::battleModeIndicatorWobble},  // G00199 D_800EBD64
    {"BATTLE/BATTLE.PRG", 0x83A6C, sizeof VS::Core::interfaceRandomState,
     &VS::Core::interfaceRandomState,
     sizeof VS::Core::interfaceRandomState},  // G00213 _keystreamState
    {"BATTLE/BATTLE.PRG", 0x83AE4, sizeof VS::Effects::effectBufferIndex,
     &VS::Effects::effectBufferIndex,
     sizeof VS::Effects::effectBufferIndex},  // G00219 D_800EC2E4
    {"BATTLE/BATTLE.PRG", 0x83B28, sizeof VS::Effects::emissionCounter,
     &VS::Effects::emissionCounter,
     sizeof VS::Effects::emissionCounter},  // G00223 D_800EC328
    {"BATTLE/BATTLE.PRG", 0x83CB8, sizeof VS::Effects::lastReactionSoundVariant,
     &VS::Effects::lastReactionSoundVariant,
     sizeof VS::Effects::lastReactionSoundVariant},  // G00228 D_800EC4B8
    {"BATTLE/BATTLE.PRG", 0x88EF4, sizeof VS::Battle::Ai::frameTickBudget,
     &VS::Battle::Ai::frameTickBudget,
     sizeof VS::Battle::Ai::frameTickBudget},  // G00231 D_800F16F4
    {"EFFECT/PLG045.BIN", 0x1DB4,
     sizeof VS::Effects::Plg045::particleEmissionCounter,
     &VS::Effects::Plg045::particleEmissionCounter,
     sizeof VS::Effects::Plg045::particleEmissionCounter},  // G00634 D_800FB5B4
    {"EFFECT/PLG049.BIN", 0x4BD4,
     sizeof VS::Effects::Plg049::trailEmissionCounter,
     &VS::Effects::Plg049::trailEmissionCounter,
     sizeof VS::Effects::Plg049::trailEmissionCounter},  // G00637 D_800FE3D4
    {"EFFECT/PLG050.BIN", 0x2E44,
     sizeof VS::Effects::Plg050::trailEmissionCounter,
     &VS::Effects::Plg050::trailEmissionCounter,
     sizeof VS::Effects::Plg050::trailEmissionCounter},  // G00641 D_800FC644
    {"EFFECT/PLG057.BIN", 0x61B4,
     sizeof VS::Effects::Plg057::particleEmissionCounter,
     &VS::Effects::Plg057::particleEmissionCounter,
     sizeof VS::Effects::Plg057::particleEmissionCounter},  // G00645 D_800FF9B4
    {"EFFECT/PLG057.BIN", 0x61B8,
     sizeof VS::Effects::Plg057::trailEmissionCounter,
     &VS::Effects::Plg057::trailEmissionCounter,
     sizeof VS::Effects::Plg057::trailEmissionCounter},  // G00646 D_800FF9B8
    {"EFFECT/PLG057.BIN", 0x61BC,
     sizeof VS::Effects::Plg057::trailEmissionCounter2,
     &VS::Effects::Plg057::trailEmissionCounter2,
     sizeof VS::Effects::Plg057::trailEmissionCounter2},  // G00647 D_800FF9BC
    {"EFFECT/PLG065.BIN", 0x4174,
     sizeof VS::Effects::Plg065::particleEmissionCounter,
     &VS::Effects::Plg065::particleEmissionCounter,
     sizeof VS::Effects::Plg065::particleEmissionCounter},  // G00653 D_800FD974
    {"EFFECT/PLG069.BIN", 0x3CD4,
     sizeof VS::Effects::Plg069::trailEmissionCounter,
     &VS::Effects::Plg069::trailEmissionCounter,
     sizeof VS::Effects::Plg069::trailEmissionCounter},  // G00656 D_800FD4D4
    {"EFFECT/PLG073.BIN", 0x577C,
     sizeof VS::Effects::Plg073::trailEmissionCounter,
     &VS::Effects::Plg073::trailEmissionCounter,
     sizeof VS::Effects::Plg073::trailEmissionCounter},  // G00660 D_800FEF7C
    {"EFFECT/PLG082.BIN", 0x3888,
     sizeof VS::Effects::Plg082::particleEmissionCounter,
     &VS::Effects::Plg082::particleEmissionCounter,
     sizeof VS::Effects::Plg082::particleEmissionCounter},  // G00668 D_800FD088
    {"EFFECT/PLG086.BIN", 0x4BB0,
     sizeof VS::Effects::Plg086::trailEmissionCounter,
     &VS::Effects::Plg086::trailEmissionCounter,
     sizeof VS::Effects::Plg086::trailEmissionCounter},  // G00672 D_800FE3B0
    {"EFFECT/PLG087.BIN", 0x61FC,
     sizeof VS::Effects::Plg087::trailEmissionCounter,
     &VS::Effects::Plg087::trailEmissionCounter,
     sizeof VS::Effects::Plg087::trailEmissionCounter},  // G00675 D_800FF9FC
    {"EFFECT/PLG087.BIN", 0x6200,
     sizeof VS::Effects::Plg087::particleEmissionCounter,
     &VS::Effects::Plg087::particleEmissionCounter,
     sizeof VS::Effects::Plg087::particleEmissionCounter},  // G00676 D_800FFA00
    {"EFFECT/PLG114.BIN", 0x34A0,
     sizeof VS::Effects::Plg114::particleEmissionCounter,
     &VS::Effects::Plg114::particleEmissionCounter,
     sizeof VS::Effects::Plg114::particleEmissionCounter},  // G00677 D_800FCCA0
    {"EFFECT/PLG114.BIN", 0x34A4,
     sizeof VS::Effects::Plg114::particleEmissionCounter2,
     &VS::Effects::Plg114::particleEmissionCounter2,
     sizeof VS::Effects::Plg114::particleEmissionCounter2},  // G00678
                                                             // D_800FCCA4
    {"EFFECT/PLG128.BIN", 0x7210,
     sizeof VS::Effects::Plg128::trailEmissionCounter,
     &VS::Effects::Plg128::trailEmissionCounter,
     sizeof VS::Effects::Plg128::trailEmissionCounter},  // G00682 D_80100A10
    {"EFFECT/PLG134.BIN", 0x316C,
     sizeof VS::Effects::Plg134::trailEmissionCounter,
     &VS::Effects::Plg134::trailEmissionCounter,
     sizeof VS::Effects::Plg134::trailEmissionCounter},  // G00688 D_800FC96C
    {"EFFECT/PLG135.BIN", 0x318C,
     sizeof VS::Effects::Plg135::trailEmissionCounter,
     &VS::Effects::Plg135::trailEmissionCounter,
     sizeof VS::Effects::Plg135::trailEmissionCounter},  // G00691 D_800FC98C
    {"EFFECT/PLG137.BIN", 0x483C,
     sizeof VS::Effects::Plg137::trailEmissionCounter,
     &VS::Effects::Plg137::trailEmissionCounter,
     sizeof VS::Effects::Plg137::trailEmissionCounter},  // G00694 D_800FE03C
    {"EFFECT/PLG141.BIN", 0x2200,
     sizeof VS::Effects::Plg141::trailEmissionCounter,
     &VS::Effects::Plg141::trailEmissionCounter,
     sizeof VS::Effects::Plg141::trailEmissionCounter},  // G00698 D_800FBA00
    {"EFFECT/PLG146.BIN", 0x631C,
     sizeof VS::Effects::Plg146::particleEmissionCounter,
     &VS::Effects::Plg146::particleEmissionCounter,
     sizeof VS::Effects::Plg146::particleEmissionCounter},  // G00705 D_800FFB1C
    {"EFFECT/PLG146.BIN", 0x6340,
     sizeof VS::Effects::Plg146::trailEmissionCounter,
     &VS::Effects::Plg146::trailEmissionCounter,
     sizeof VS::Effects::Plg146::trailEmissionCounter},  // G00707 D_800FFB40
    {"EFFECT/PLG147.BIN", 0x2330,
     sizeof VS::Effects::Plg147::particleEmissionCounter,
     &VS::Effects::Plg147::particleEmissionCounter,
     sizeof VS::Effects::Plg147::particleEmissionCounter},  // G00709 D_800FBB30
    {"EFFECT/PLG148.BIN", 0x30F8,
     sizeof VS::Effects::Plg148::trailEmissionCounter,
     &VS::Effects::Plg148::trailEmissionCounter,
     sizeof VS::Effects::Plg148::trailEmissionCounter},  // G00710 D_800FC8F8
    {"EFFECT/PLG153.BIN", 0x35D4,
     sizeof VS::Effects::Plg153::particleEmissionCounter,
     &VS::Effects::Plg153::particleEmissionCounter,
     sizeof VS::Effects::Plg153::particleEmissionCounter},  // G00719 D_800FCDD4
    {"EFFECT/PLG156.BIN", 0x291C,
     sizeof VS::Effects::Plg156::particleEmissionCounter,
     &VS::Effects::Plg156::particleEmissionCounter,
     sizeof VS::Effects::Plg156::particleEmissionCounter},  // G00723 D_800FC11C
    {"EFFECT/PLG161.BIN", 0x5488,
     sizeof VS::Effects::Plg161::trailEmissionCounter,
     &VS::Effects::Plg161::trailEmissionCounter,
     sizeof VS::Effects::Plg161::trailEmissionCounter},  // G00730 D_800FEC88
    {"EFFECT/PLG165.BIN", 0x4B8C,
     sizeof VS::Effects::Plg165::trailEmissionCounter,
     &VS::Effects::Plg165::trailEmissionCounter,
     sizeof VS::Effects::Plg165::trailEmissionCounter},  // G00735 D_800FE38C
    {"EFFECT/PLG167.BIN", 0x4044,
     sizeof VS::Effects::Plg167::trailEmissionCounter,
     &VS::Effects::Plg167::trailEmissionCounter,
     sizeof VS::Effects::Plg167::trailEmissionCounter},  // G00740 D_800FD844
    {"EFFECT/PLG168.BIN", 0x4454,
     sizeof VS::Effects::Plg168::trailEmissionCounter,
     &VS::Effects::Plg168::trailEmissionCounter,
     sizeof VS::Effects::Plg168::trailEmissionCounter},  // G00741 D_800FDC54
    {"EFFECT/PLG168.BIN", 0x4458,
     sizeof VS::Effects::Plg168::particleEmissionCounter,
     &VS::Effects::Plg168::particleEmissionCounter,
     sizeof VS::Effects::Plg168::particleEmissionCounter},  // G00742 D_800FDC58
    {"EFFECT/PLG169.BIN", 0x3D90,
     sizeof VS::Effects::Plg169::trailEmissionCounter,
     &VS::Effects::Plg169::trailEmissionCounter,
     sizeof VS::Effects::Plg169::trailEmissionCounter},  // G00743 D_800FD590
    {"EFFECT/PLG224.BIN", 0x16EC,
     sizeof VS::Effects::Plg224::particleEmissionCounter,
     &VS::Effects::Plg224::particleEmissionCounter,
     sizeof VS::Effects::Plg224::particleEmissionCounter},  // G00750 D_800FAEEC
    {"EFFECT/PLG232.BIN", 0x2200,
     sizeof VS::Effects::Plg232::trailEmissionCounter,
     &VS::Effects::Plg232::trailEmissionCounter,
     sizeof VS::Effects::Plg232::trailEmissionCounter},  // G00751 D_800FBA00
    {"EFFECT/PLG242.BIN", 0x3C80,
     sizeof VS::Effects::Plg242::trailEmissionCounter,
     &VS::Effects::Plg242::trailEmissionCounter,
     sizeof VS::Effects::Plg242::trailEmissionCounter},  // G00756 D_800FD480
    {"EFFECT/PLG255.BIN", 0x38EC,
     sizeof VS::Effects::Plg255::trailEmissionCounter,
     &VS::Effects::Plg255::trailEmissionCounter,
     sizeof VS::Effects::Plg255::trailEmissionCounter},  // G00758 D_800FD0EC
    {"EFFECT/PLG255.BIN", 0x38F0,
     sizeof VS::Effects::Plg255::particleEmissionCounter,
     &VS::Effects::Plg255::particleEmissionCounter,
     sizeof VS::Effects::Plg255::particleEmissionCounter},  // G00759 D_800FD0F0
    {"EFFECT/PLG263.BIN", 0x4770,
     sizeof VS::Effects::Plg263::particleEmissionCounter,
     &VS::Effects::Plg263::particleEmissionCounter,
     sizeof VS::Effects::Plg263::particleEmissionCounter},  // G00765 D_800FDF70
    {"EFFECT/PLG265.BIN", 0x65B8,
     sizeof VS::Effects::Plg265::particleEmissionCounter,
     &VS::Effects::Plg265::particleEmissionCounter,
     sizeof VS::Effects::Plg265::particleEmissionCounter},  // G00767 D_800FFDB8
    {"EFFECT/PLG265.BIN", 0x65BC,
     sizeof VS::Effects::Plg265::trailEmissionCounter,
     &VS::Effects::Plg265::trailEmissionCounter,
     sizeof VS::Effects::Plg265::trailEmissionCounter},  // G00768 D_800FFDBC
    {"EFFECT/PLG265.BIN", 0x65C0,
     sizeof VS::Effects::Plg265::particleEmissionCounter2,
     &VS::Effects::Plg265::particleEmissionCounter2,
     sizeof VS::Effects::Plg265::particleEmissionCounter2},  // G00769
                                                             // D_800FFDC0
    {"EFFECT/PLG266.BIN", 0x56A0,
     sizeof VS::Effects::Plg266::particleEmissionCounter,
     &VS::Effects::Plg266::particleEmissionCounter,
     sizeof VS::Effects::Plg266::particleEmissionCounter},  // G00770 D_800FEEA0
    {"EFFECT/PLG266.BIN", 0x56A4,
     sizeof VS::Effects::Plg266::particleEmissionCounter2,
     &VS::Effects::Plg266::particleEmissionCounter2,
     sizeof VS::Effects::Plg266::particleEmissionCounter2},  // G00771
                                                             // D_800FEEA4
    {"EFFECT/PLG266.BIN", 0x56A8,
     sizeof VS::Effects::Plg266::trailEmissionCounter,
     &VS::Effects::Plg266::trailEmissionCounter,
     sizeof VS::Effects::Plg266::trailEmissionCounter},  // G00772 D_800FEEA8
    {"EFFECT/PLG291.BIN", 0x3CD8,
     sizeof VS::Effects::Plg291::trailEmissionCounter,
     &VS::Effects::Plg291::trailEmissionCounter,
     sizeof VS::Effects::Plg291::trailEmissionCounter},  // G00776 D_800FD4D8
    {"EFFECT/PLG300.BIN", 0x4B4C,
     sizeof VS::Effects::Plg300::particleEmissionCounter,
     &VS::Effects::Plg300::particleEmissionCounter,
     sizeof VS::Effects::Plg300::particleEmissionCounter},  // G00782 D_800FE34C
    {"EFFECT/PLG301.BIN", 0x2D24,
     sizeof VS::Effects::Plg301::particleEmissionCounter,
     &VS::Effects::Plg301::particleEmissionCounter,
     sizeof VS::Effects::Plg301::particleEmissionCounter},  // G00785 D_800FC524
    {"SLUS_010.40", 0x1FD48, sizeof VS::Audio::Driver::recentTickCostTotal,
     &VS::Audio::Driver::recentTickCostTotal,
     sizeof VS::Audio::Driver::recentTickCostTotal},  // G01827 D_8002F548
    {"SLUS_010.40", 0x1FD4C, sizeof VS::Audio::Seq::tickCounter,
     &VS::Audio::Seq::tickCounter,
     sizeof VS::Audio::Seq::tickCounter},  // G01828 D_8002F54C
    {"SLUS_010.40", 0x1FD50, sizeof VS::Audio::Driver::recentTickCosts,
     &VS::Audio::Driver::recentTickCosts,
     sizeof VS::Audio::Driver::recentTickCosts},  // G01829 D_8002F550
    {"EFFECT/PLG074.BIN", 0x577C, 4u, VS::Content::plg074TrailEmissionCounter,
     sizeof VS::Content::plg074TrailEmissionCounter},
});

constexpr auto kMesh10Data = std::to_array<VS::Extract::EffectTemplateSource>({
    {"avalanche-1.mesh", "EFFECT/PLG069.BIN", 0x3C24,
     VS::Extract::TemplateKind::kMesh},
    {"meteor-1.mesh", "EFFECT/PLG077.BIN", 0x4108,
     VS::Extract::TemplateKind::kMesh},
    {"last-ascension.mesh", "EFFECT/PLG129.BIN", 0x3DE8,
     VS::Extract::TemplateKind::kMesh},
    {"cherry-ronde.mesh", "EFFECT/PLG137.BIN", 0x478C,
     VS::Extract::TemplateKind::kMesh},
    {"gravis-aether.mesh", "EFFECT/PLG153.BIN", 0x3504,
     VS::Extract::TemplateKind::kMesh},
    {"trinity-pulse.mesh", "EFFECT/PLG154.BIN", 0x1A9C,
     VS::Extract::TemplateKind::kMesh},
    {"scene-order-and-chaos-room.mesh", "EFFECT/PLG260.BIN", 0xB2C,
     VS::Extract::TemplateKind::kMesh},
});

using TemplateSource = VS::Extract::EffectTemplateSource;
constexpr auto kTiledRingData = std::to_array<TemplateSource>({
    {"terra-ward.tiled-ring", "EFFECT/PLG049.BIN", 19448,
     VS::Extract::TemplateKind::kRing},
    {"avalanche-1.tiled-ring", "EFFECT/PLG069.BIN", 15576,
     VS::Extract::TemplateKind::kRing},
    {"radial-surge-1.tiled-ring", "EFFECT/PLG073.BIN", 22332,
     VS::Extract::TemplateKind::kRing},
    {"acid-flow.tiled-ring", "EFFECT/PLG085.BIN", 6752,
     VS::Extract::TemplateKind::kRing},
    {"cherry-ronde.tiled-ring", "EFFECT/PLG137.BIN", 18496,
     VS::Extract::TemplateKind::kRing},
    {"papillon-reel.tiled-ring", "EFFECT/PLG138.BIN", 13660,
     VS::Extract::TemplateKind::kRing},
    {"mistral-edge.tiled-ring", "EFFECT/PLG143.BIN", 7780,
     VS::Extract::TemplateKind::kRing},
    {"black-nebula.tiled-ring", "EFFECT/PLG146.BIN", 24700,
     VS::Extract::TemplateKind::kRing},
    {"accursed-umbra.tiled-ring", "EFFECT/PLG148.BIN", 12540,
     VS::Extract::TemplateKind::kRing},
    {"emetic-bomb.tiled-ring", "EFFECT/PLG150.BIN", 12828,
     VS::Extract::TemplateKind::kRing},
    {"scythe-wind.tiled-ring", "EFFECT/PLG160.BIN", 6940,
     VS::Extract::TemplateKind::kRing},
    {"scene-fear-of-the-fall-flag.tiled-ring", "EFFECT/PLG242.BIN", 15456,
     VS::Extract::TemplateKind::kRing},
    {"scene-the-flayed-confessional.tiled-ring", "EFFECT/PLG265.BIN", 26008,
     VS::Extract::TemplateKind::kRing},
});

// Ring and closed ring palettes (#289): eight four-byte entries each.
constexpr auto kRingPaletteData = std::to_array<TemplateSource>({
    {"terra-ward.open-ring", "EFFECT/PLG049.BIN", 19416,
     VS::Extract::TemplateKind::kRing},
    {"aqua-ward.open-ring", "EFFECT/PLG050.BIN", 11812,
     VS::Extract::TemplateKind::kRing},
    {"phantom-shield.closed-ring", "EFFECT/PLG053.BIN", 6868,
     VS::Extract::TemplateKind::kRing},
    {"flame-sphere-1.open-ring", "EFFECT/PLG061.BIN", 13584,
     VS::Extract::TemplateKind::kRing},
    {"flame-sphere-1.closed-ring", "EFFECT/PLG061.BIN", 13616,
     VS::Extract::TemplateKind::kRing},
    {"gaea-strike-1.closed-ring", "EFFECT/PLG065.BIN", 16692,
     VS::Extract::TemplateKind::kRing},
    {"gaea-strike-1.open-ring", "EFFECT/PLG065.BIN", 16724,
     VS::Extract::TemplateKind::kRing},
    {"meteor-1.repeating-ring", "EFFECT/PLG077.BIN", 16824,
     VS::Extract::TemplateKind::kRing},
    {"meteor-1.unbound-ring", "EFFECT/PLG077.BIN", 17496,
     VS::Extract::TemplateKind::kRing},
    {"tornado.open-ring", "EFFECT/PLG081.BIN", 10828,
     VS::Extract::TemplateKind::kRing},
    {"tornado.closed-ring", "EFFECT/PLG081.BIN", 10860,
     VS::Extract::TemplateKind::kRing},
    {"thunderbolt.closed-ring", "EFFECT/PLG082.BIN", 14476,
     VS::Extract::TemplateKind::kRing},
    {"judgment.closed-ring", "EFFECT/PLG086.BIN", 19344,
     VS::Extract::TemplateKind::kRing},
    {"apocalypse.closed-ring", "EFFECT/PLG087.BIN", 25052,
     VS::Extract::TemplateKind::kRing},
    {"bloody-sin.closed-ring", "EFFECT/PLG128.BIN", 28528,
     VS::Extract::TemplateKind::kRing},
    {"last-ascension.open-ring", "EFFECT/PLG129.BIN", 15784,
     VS::Extract::TemplateKind::kRing},
    {"last-ascension.secondary-ring", "EFFECT/PLG129.BIN", 16664,
     VS::Extract::TemplateKind::kRing},
    {"wyrm-scorn.closed-ring", "EFFECT/PLG134.BIN", 12656,
     VS::Extract::TemplateKind::kRing},
    {"rending-gale.closed-ring", "EFFECT/PLG135.BIN", 12652,
     VS::Extract::TemplateKind::kRing},
    {"papillon-reel.open-ring", "EFFECT/PLG138.BIN", 13628,
     VS::Extract::TemplateKind::kRing},
    {"advent-sign.closed-ring", "EFFECT/PLG142.BIN", 13752,
     VS::Extract::TemplateKind::kRing},
    {"advent-sign.open-ring", "EFFECT/PLG142.BIN", 13784,
     VS::Extract::TemplateKind::kRing},
    {"mistral-edge.closed-ring", "EFFECT/PLG143.BIN", 7812,
     VS::Extract::TemplateKind::kRing},
    {"black-nebula.open-ring", "EFFECT/PLG146.BIN", 25376,
     VS::Extract::TemplateKind::kRing},
    {"bear-claw.open-ring", "EFFECT/PLG147.BIN", 8976,
     VS::Extract::TemplateKind::kRing},
    {"iron-ripper.open-ring", "EFFECT/PLG149.BIN", 3108,
     VS::Extract::TemplateKind::kRing},
    {"emetic-bomb.open-ring", "EFFECT/PLG150.BIN", 13500,
     VS::Extract::TemplateKind::kRing},
    {"gravis-aether.open-ring", "EFFECT/PLG153.BIN", 13748,
     VS::Extract::TemplateKind::kRing},
    {"trinity-pulse.closed-ring", "EFFECT/PLG154.BIN", 6988,
     VS::Extract::TemplateKind::kRing},
    {"hex-flux.closed-ring", "EFFECT/PLG158.BIN", 15160,
     VS::Extract::TemplateKind::kRing},
    {"scythe-wind.open-ring", "EFFECT/PLG160.BIN", 6972,
     VS::Extract::TemplateKind::kRing},
    {"giga-tempest.open-ring", "EFFECT/PLG161.BIN", 21608,
     VS::Extract::TemplateKind::kRing},
    {"giga-tempest.secondary-ring", "EFFECT/PLG161.BIN", 21644,
     VS::Extract::TemplateKind::kRing},
    {"spiral-scourge.transposed-ring", "EFFECT/PLG162.BIN", 14732,
     VS::Extract::TemplateKind::kRing},
    {"spiral-scourge.open-ring", "EFFECT/PLG162.BIN", 14764,
     VS::Extract::TemplateKind::kRing},
    {"spiral-scourge.closed-ring", "EFFECT/PLG162.BIN", 14796,
     VS::Extract::TemplateKind::kRing},
    {"sanctus-flare.closed-ring", "EFFECT/PLG166.BIN", 14656,
     VS::Extract::TemplateKind::kRing},
    {"sanctus-flare.open-ring", "EFFECT/PLG166.BIN", 14688,
     VS::Extract::TemplateKind::kRing},
    {"lotus-palm.closed-ring", "EFFECT/PLG167.BIN", 16420,
     VS::Extract::TemplateKind::kRing},
    {"vermillion-aura.open-ring", "EFFECT/PLG169.BIN", 15764,
     VS::Extract::TemplateKind::kRing},
    {"vermillion-aura.closed-ring", "EFFECT/PLG169.BIN", 15796,
     VS::Extract::TemplateKind::kRing},
    {"retribution.open-ring", "EFFECT/PLG170.BIN", 20548,
     VS::Extract::TemplateKind::kRing},
    {"retribution.closed-ring", "EFFECT/PLG170.BIN", 21220,
     VS::Extract::TemplateKind::kRing},
    {"scene-smeltry-camera-roll.closed-ring", "EFFECT/PLG236.BIN", 14736,
     VS::Extract::TemplateKind::kRing},
    {"scene-smeltry-camera-roll.transposed-ring", "EFFECT/PLG236.BIN", 14768,
     VS::Extract::TemplateKind::kRing},
    {"scene-smeltry-camera-roll.open-ring", "EFFECT/PLG236.BIN", 14800,
     VS::Extract::TemplateKind::kRing},
    {"scene-dream-of-the-holy-land-room.closed-ring", "EFFECT/PLG250.BIN", 7720,
     VS::Extract::TemplateKind::kRing},
    {"scene-hopes-of-the-idealist.open-ring", "EFFECT/PLG263.BIN", 18224,
     VS::Extract::TemplateKind::kRing},
    {"scene-hopes-of-the-idealist.transposed-ring", "EFFECT/PLG263.BIN", 18256,
     VS::Extract::TemplateKind::kRing},
    {"scene-battle-mode-transition.closed-ring", "EFFECT/PLG272.BIN", 9840,
     VS::Extract::TemplateKind::kRing},
    {"scene-prisoner-summoning.closed-ring", "EFFECT/PLG291.BIN", 15580,
     VS::Extract::TemplateKind::kRing},
    {"scene-hewn-from-nature-surface.closed-ring", "EFFECT/PLG297.BIN", 13808,
     VS::Extract::TemplateKind::kRing},
    {"scene-hewn-from-nature-surface.open-ring", "EFFECT/PLG297.BIN", 13840,
     VS::Extract::TemplateKind::kRing},
    {"scene-family-farewell-mirror.repeating-ring", "EFFECT/PLG300.BIN", 19280,
     VS::Extract::TemplateKind::kRing},
    {"scene-family-farewell-mirror.foreground-repeating-ring",
     "EFFECT/PLG300.BIN", 19312, VS::Extract::TemplateKind::kRing},
    {"scene-family-farewell-transition.closed-ring", "EFFECT/PLG301.BIN", 11560,
     VS::Extract::TemplateKind::kRing},
});

void CheckTemplateReloads();

struct DiscReadLogScope {
  static constexpr unsigned kSector = 123;
  static constexpr unsigned kSize = 4;
  Content::DataStore::ScopedOverride store;
  std::filesystem::path root =
      std::filesystem::temp_directory_path() /
      ("vs-disc-read-log-" +
       std::to_string(
           std::chrono::steady_clock::now().time_since_epoch().count()));
  std::string asset = root.filename().string() + ".BIN";
  const std::array<u8, kSize> expected{1, 2, 3, 4};
  VS::Core::LogObserver previous_observer = VS::Core::SetLogObserver({});
  VS::Core::LogLevel previous_console =
      VS::Core::SetConsoleLogLevel(VS::Core::LogLevel::Off);

  ~DiscReadLogScope() noexcept(false) {
    VS::Core::SetLogObserver(std::move(previous_observer));
    VS::Core::SetConsoleLogLevel(previous_console);
    VS::Core::SetLogLevel(VS::Core::LogLevel::Info);
    VS::Core::SetLogChannels("*");
    std::error_code error;
    std::filesystem::remove_all(root, error);
  }

  void Open() const {
    std::filesystem::create_directories(root / "disc");
    std::ofstream manifest(root / Content::DataStore::ManifestName);
    manifest << "lba\tsize\tform\tpath\n"
             << kSector << '\t' << kSize << "\traw\t" << asset << '\n';
    manifest.close();
    REQUIRE(manifest.good());
    std::ofstream file(root / "disc" / asset, std::ios::binary);
    file.write(reinterpret_cast<const char*>(expected.data()), kSize);
    file.close();
    REQUIRE(file.good());
    REQUIRE(Content::DataStore::Open(root).has_value());
    VS::Core::SetLogLevel(VS::Core::LogLevel::Debug);
    REQUIRE(VS::Core::SetLogChannels("content"));
  }
};

void CheckDiscReadPayload(const DiscReadLogScope& scope) {
  std::array<u8, DiscReadLogScope::kSize> buffer{};
  REQUIRE(VS::Content::ReadDiscBytes(DiscReadLogScope::kSector,
                                     DiscReadLogScope::kSize,
                                     buffer.data()) == 1);
  CHECK(buffer == scope.expected);
}

std::filesystem::path FindRepoDisc() {
  for (auto dir = std::filesystem::current_path();
       dir.has_parent_path() && dir != dir.parent_path();
       dir = dir.parent_path()) {
    if (auto cue = dir / "disks" / "SLUS-01040.cue";
        std::filesystem::exists(cue)) {
      return cue;
    }
  }
  return {};
}
}  // namespace

TEST_CASE("NormalizeDiscPath", "[content]") {
  CHECK(Content::NormalizeDiscPath("\\map\\zone009.znd;1") ==
        "MAP/ZONE009.ZND");
  CHECK(Content::NormalizeDiscPath("/SLUS_010.40") == "SLUS_010.40");
}

TEST_CASE("Module data copies validate both source and destination extents",
          "[content][module]") {
  const std::array<unsigned char, 8> source{0, 1, 2, 3, 4, 5, 6, 7};
  std::array<unsigned char, 4> destination{9, 9, 9, 9};
  VS::Content::ModuleDataEntry entry{"fixture", 2, 4, destination.data(), 4};
  REQUIRE(Content::CopyModuleDataEntry(entry, source));
  CHECK(destination == std::array<unsigned char, 4>{2, 3, 4, 5});
  const auto saved = destination;
  entry.size = 5;
  CHECK_FALSE(Content::CopyModuleDataEntry(entry, source));
  entry.size = 4;
  entry.offset = 6;
  CHECK_FALSE(Content::CopyModuleDataEntry(entry, source));
  entry.offset = UINT32_MAX;
  CHECK_FALSE(Content::CopyModuleDataEntry(entry, source));
  CHECK(destination == saved);
  const std::array<unsigned char, 5> odd_source{1, 2, 3, 4, 5};
  std::array<unsigned char, 6> padded_destination{9, 9, 9, 9, 9, 9};
  VS::Content::ModuleDataEntry odd_entry{"fixture", 0, 5,
                                         padded_destination.data(), 6};
  REQUIRE(Content::CopyModuleDataEntry(odd_entry, odd_source));
  CHECK(padded_destination == std::array<unsigned char, 6>{1, 2, 3, 4, 5, 9});
}

TEST_CASE("Module relocation maps native strides and rejects unsafe interiors",
          "[content][module]") {
  std::array<std::uintptr_t, 3> pointers{};
  std::array<unsigned char, 8> bytes{};
  std::array<unsigned char, 16> expanded{};
  const std::array<VS::Content::ModuleSymbol, 4> symbols{{
      {"fixture", 0x1000, 12, pointers.data(), sizeof pointers, 4,
       sizeof pointers[0]},
      {"fixture", 0x2000, 8, expanded.data(), sizeof expanded, 0, 0},
      {"SLUS_010.40", 0x3000, 8, bytes.data(), sizeof bytes, 1, 1},
      {"fixture", 0x4000, 0, expanded.data(), 0, 0, 0},
  }};
  CHECK(Content::ResolveModuleAddress(symbols, "fixture", 0x1004) ==
        &pointers[1]);
  CHECK(Content::ResolveModuleAddress(symbols, "fixture", 0x1002) == nullptr);
  CHECK(Content::ResolveModuleAddress(symbols, "fixture", 0x100C) == nullptr);
  CHECK(Content::ResolveModuleAddress(symbols, "fixture", 0x2000) ==
        expanded.data());
  CHECK(Content::ResolveModuleAddress(symbols, "fixture", 0x2004) == nullptr);
  CHECK(Content::ResolveModuleAddress(symbols, "fixture", 0x3007) == &bytes[7]);
  CHECK(Content::ResolveModuleAddress(symbols, "fixture", 0x3008) == nullptr);
  CHECK(Content::ResolveModuleAddress(symbols, "fixture", 0x4000) ==
        expanded.data());
  CHECK(Content::ResolveModuleAddress(symbols, "fixture", 0x4004) == nullptr);
  CHECK(Content::ResolveModuleAddress(symbols, "other", 0x1000) == nullptr);
}

TEST_CASE("Pointer table relocation preserves destinations on invalid input",
          "[content][module]") {
  std::array<int, 2> values{};
  std::array<void*, 3> destination{&values[0], &values[0], &values[0]};
  std::array<unsigned, 3> addresses{0x1000, 0, 0x1004};
  const std::array<VS::Content::ModuleSymbol, 1> symbols{{
      {"fixture", 0x1000, sizeof values, values.data(), sizeof values,
       sizeof(int), sizeof(int)},
  }};
  const std::span<const unsigned char> image{
      reinterpret_cast<const unsigned char*>(addresses.data()),
      sizeof addresses};
  VS::Content::ModulePointerTable table{"fixture",          0, 3,
                                        destination.data(), 3, nullptr};
  REQUIRE(Content::RelocateModulePointerTable(table, image, symbols));
  CHECK(destination == std::array<void*, 3>{&values[0], nullptr, &values[1]});
  const auto saved = destination;
  addresses[2] = 0x2000;
  CHECK_FALSE(Content::RelocateModulePointerTable(table, image, symbols));
  CHECK(destination == saved);
  addresses[2] = 0x1004;
  table.capacity = 2;
  CHECK_FALSE(Content::RelocateModulePointerTable(table, image, symbols));
  CHECK(destination == saved);
  table.capacity = 3;
  table.offset = UINT32_MAX;
  CHECK_FALSE(Content::RelocateModulePointerTable(table, image, symbols));
  CHECK(destination == saved);
}

TEST_CASE(
    "Extracted US modules initialize every required data and dispatch entry",
    "[content][module][disc]") {
  const auto cue = FindRepoDisc();
  if (cue.empty()) {
    SKIP("Repository disc location is unavailable");
  }
  const auto root = cue.parent_path().parent_path() / "Native" / "data";
  if (!std::filesystem::exists(root / Content::DataStore::ManifestName)) {
    SKIP("Extracted Native/data is unavailable");
  }
  REQUIRE(Content::DataStore::OpenShared(root).has_value());
  REQUIRE(VS::Content::LoadModuleData() == 0);
  CheckTemplateReloads();
  CHECK(Tests_ActionDefinitionsLoaded() == 1);
  CHECK(CheckMenuDiscStringsLoaded() == 1);
  for (const auto& table : VS::Content::ModulePointerTables()) {
    INFO(table.module << " offset " << table.offset);
    CHECK(table.count <= table.capacity);
  }
}

namespace {

constexpr std::size_t kTrapAuditTransformCapacity = 64;
constexpr std::size_t kTrapAuditRoomCapacity = 1024;
constexpr std::size_t kTrapAuditRoomBytes = std::size_t{8} * 1024 * 1024;
constexpr std::size_t kFloorTriggerRecordBytes = 12;
constexpr std::size_t kFloorTriggerKindOffset = 6;
constexpr std::uint16_t kNonTrapFloorTriggerKind = 0x10;

// The original room file's floor trigger records; none for a placeholder
// room.
std::vector<std::byte> TrapAuditFloorRecords(std::span<const std::byte> file,
                                             std::size_t& empty_rooms) {
  const auto room = Content::DecodeMpdFile(file);
  if (!room) {
    FAIL(room.error());
    return {};
  }
  if (!room->room) {
    ++empty_rooms;
    return {};
  }
  const auto records =
      Content::MpdSection(*room, Content::MpdRoomSection::kFloorTriggers);
  REQUIRE(records.size() % kFloorTriggerRecordBytes == 0);
  return {records.begin(), records.end()};
}

void CollectRoomTrapKinds(const Content::DataStore& store,
                          const Content::DataStore::Entry& entry,
                          std::vector<std::uint16_t>& kinds,
                          std::size_t& empty_rooms) {
  INFO(entry.path);
  REQUIRE(entry.size <= kTrapAuditRoomBytes);
  const auto bytes = store.ReadAll(entry);
  REQUIRE(bytes);
  const auto records =
      TrapAuditFloorRecords(std::as_bytes(std::span(*bytes)), empty_rooms);
  for (std::size_t offset = 0; offset < records.size();
       offset += kFloorTriggerRecordBytes) {
    const auto kind = static_cast<std::uint16_t>(
        std::to_integer<std::uint8_t>(
            records[offset + kFloorTriggerKindOffset]) |
        (static_cast<std::uint16_t>(std::to_integer<std::uint8_t>(
             records[offset + kFloorTriggerKindOffset + 1]))
         << 8));
    if (kind != kNonTrapFloorTriggerKind &&
        std::ranges::find(kinds, kind) == kinds.end()) {
      kinds.push_back(kind);
    }
  }
}

void CollectOriginalTrapKinds(const Content::DataStore& store,
                              std::vector<std::uint16_t>& kinds) {
  std::size_t rooms = 0;
  std::size_t empty_rooms = 0;
  for (const auto& entry : store.Entries()) {
    if (entry.path.starts_with("MAP/") && entry.path.ends_with(".MPD")) {
      REQUIRE(++rooms <= kTrapAuditRoomCapacity);
      CollectRoomTrapKinds(store, entry, kinds, empty_rooms);
    }
  }
  REQUIRE(rooms != 0);
  REQUIRE(empty_rooms < rooms);
  REQUIRE_FALSE(kinds.empty());
}

void CheckTrapSourcePointIndependence(
    std::span<const VS::Effects::TransformDefinition> definitions) {
  std::array<VS::Effects::TransformState, kTrapAuditTransformCapacity> first{};
  std::array<VS::Effects::TransformState, kTrapAuditTransformCapacity> second{};
  VS::Effects::TransformEndpoints endpoints{
      .emit_from = {.type = 5, .position = {123, 234, 345, 0}},
      .emit_to = {.type = 4, .actor = 0, .part = 0xFD}};
  CHECK(VS::Effects::InitializeTransformStates(definitions, endpoints, first) ==
        definitions.size());
  endpoints.emit_from.position = {-321, -432, -543, 0};
  CHECK(VS::Effects::InitializeTransformStates(definitions, endpoints,
                                               second) == definitions.size());
  for (std::size_t index = 0; index < definitions.size(); ++index) {
    INFO("definition " << index << " flags " << definitions[index].flags);
    CHECK(first[index] == second[index]);
  }
}

// Effect `effect_id`'s converted package (EFFECT/ENNN.P), its transforms bound
// as the runtime binds them.
void CheckTrapPackageSourcePoints(const Content::DataStore& store,
                                  std::uint16_t effect_id) {
  INFO("effect " << effect_id);
  const auto effect = Content::LoadEffectPackage(store, effect_id);
  if (!effect) {
    FAIL(effect.error());
    return;
  }
  REQUIRE(*effect != nullptr);
  if (*effect == nullptr) {
    return;
  }
  const auto& transforms = (*effect)->package.transforms;
  std::vector<VS::Effects::TransformDefinition> definitions;
  if (transforms) {
    std::ranges::transform(*transforms, std::back_inserter(definitions),
                           VS::Effects::TransformDefinitionOf);
  }
  REQUIRE(definitions.size() <= kTrapAuditTransformCapacity);
  CheckTrapSourcePointIndependence(definitions);
}

}  // namespace

TEST_CASE("Initial trap packages do not select their unwritten source point",
          "[content][trap-source-audit][disc]") {
  const auto cue = FindRepoDisc();
  if (cue.empty()) {
    SKIP("Repository disc location is unavailable");
  }
  const auto root = cue.parent_path().parent_path() / "Native" / "data";
  Content::DataStore::ScopedOverride restore;
  REQUIRE(Content::DataStore::OpenShared(root).has_value());
  const auto* store = Content::DataStore::Get();
  REQUIRE(store != nullptr);
  constexpr std::array<std::uint16_t, 3> kPackages{6, 7, 8};
  for (const std::uint16_t effect_id : kPackages) {
    CheckTrapPackageSourcePoints(*store, effect_id);
  }
}

TEST_CASE("Original room trap kinds have bounded source-package mappings",
          "[content][trap-kind-audit][disc]") {
  const auto cue = FindRepoDisc();
  if (cue.empty()) {
    SKIP("Repository disc location is unavailable");
  }
  Content::DataStore::ScopedOverride restore;
  REQUIRE(Content::DataStore::OpenShared(cue.parent_path().parent_path() /
                                         "Native" / "data")
              .has_value());
  const auto* store = Content::DataStore::Get();
  REQUIRE(store != nullptr);
  std::vector<std::uint16_t> kinds;
  CollectOriginalTrapKinds(*store, kinds);
  for (const auto kind : kinds) {
    INFO("trap kind " << kind);
    REQUIRE(kind < kNonTrapFloorTriggerKind);
    const auto effect = static_cast<std::uint16_t>(kind + 6);
    REQUIRE(Content::EffectPackagePublished(*store, effect));
    CheckTrapPackageSourcePoints(*store, effect);
  }
}

TEST_CASE("Disc image: ISO9660 directory and file read", "[content][disc]") {
  const auto cue = FindRepoDisc();
  if (cue.empty()) {
    SKIP("disks\\SLUS-01040.cue not present");
  }
  auto disc = Content::Disc::Open(cue);
  REQUIRE(disc.has_value());
  CHECK((*disc)->IsImage());
  auto exe = (*disc)->Find("SLUS_010.40");
  REQUIRE(exe.has_value());
  auto data = (*disc)->ReadFile(*exe);
  REQUIRE(data.has_value());
  REQUIRE(data->size() > 8);
  CHECK(std::string(reinterpret_cast<const char*>(data->data()), 8) ==
        "PS-X EXE");
  CHECK((*disc)->Find("BATTLE/BATTLE.PRG").has_value());
}

TEST_CASE(
    "Room SFX binding preserves native pointers and adjacent music tables",
    "[content][audio][layout]") {
  REQUIRE(TestsRoomSfxBankBinding() == 1);
}

TEST_CASE("Module relocation rejects null targets and unnamed symbols",
          "[content][module]") {
  constexpr unsigned kAddress = 0x1000;
  constexpr unsigned kExtent = 8;
  std::array<unsigned char, kExtent> target{};
  const std::array<VS::Content::ModuleSymbol, 2> symbols{{
      {"fixture", kAddress, kExtent, nullptr, kExtent, 1, 1},
      {nullptr, kAddress, kExtent, target.data(), kExtent, 1, 1},
  }};
  CHECK(VS::Content::ResolveModuleAddress(symbols, "fixture", kAddress) ==
        nullptr);
  CHECK(VS::Content::ResolveModuleAddress(symbols, "fixture", kAddress + 1) ==
        nullptr);
}

TEST_CASE("Generated module extents stop before the next source symbol",
          "[content][module]") {
  // #280: interior addresses resolve only inside their own source symbol.
  constexpr const char* kBattle = "BATTLE/BATTLE.PRG";
  constexpr unsigned kArmorLoss = 0x800F1A10;
  constexpr unsigned kNextAfterArmorLoss = 0x800F1A20;
  constexpr unsigned kLastLimb = 5;
  constexpr unsigned kRoomMask = 0x800E8508;
  constexpr unsigned kTriggerMarkerBytes = 0x800E8548;
  constexpr unsigned kLastRoomWord = 15;
  const auto symbols = VS::Content::ModuleSymbols();
  CHECK(Content::ResolveModuleAddress(
            symbols, kBattle,
            kArmorLoss + (kLastLimb * sizeof(std::int16_t))) == nullptr);
  CHECK(Content::ResolveModuleAddress(symbols, kBattle, kNextAfterArmorLoss) ==
        nullptr);
  // The countable room mask is the field locations catalog's now (#62): its
  // retired words resolve nowhere, and the next symbol stays its own.
  CHECK(Content::ResolveModuleAddress(
            symbols, kBattle,
            kRoomMask + (kLastRoomWord * sizeof(std::uint32_t))) == nullptr);
  CHECK(Content::ResolveModuleAddress(symbols, kBattle, kTriggerMarkerBytes) ==
        VS::Content::battleTriggerMarkerBytes);
}

TEST_CASE(
    "ISO directory parsing rejects truncated records and overflowing sizes",
    "[content][disc]") {
  struct ImageFile {
    std::filesystem::path path =
        std::filesystem::temp_directory_path() /
        ("vs-iso-" +
         std::to_string(
             std::chrono::steady_clock::now().time_since_epoch().count()) +
         ".iso");
    ~ImageFile() {
      std::error_code error;
      std::filesystem::remove(path, error);
    }
  } image_file;
  constexpr usize kSectorBytes = Content::Disc::SectorData;
  constexpr usize kDescriptor = 16 * kSectorBytes;
  constexpr usize kRoot = kDescriptor + 156;
  constexpr usize kDirectory = 18 * kSectorBytes;
  std::vector<u8> image(19 * kSectorBytes);
  image[kDescriptor] = 1;
  const std::string signature = "CD001";
  std::copy(signature.begin(), signature.end(),
            image.begin() + kDescriptor + 1);
  image[kRoot] = 34;
  image[kRoot + 2] = 18;
  image[kRoot + 11] = 8;
  image[kRoot + 32] = 1;
  const auto open_image = [&] {
    std::ofstream stream(image_file.path, std::ios::binary);
    stream.write(reinterpret_cast<const char*>(image.data()),
                 static_cast<std::streamsize>(image.size()));
    stream.close();
    return Content::Disc::Open(image_file.path);
  };
  REQUIRE(open_image().has_value());
  SECTION("record header") { image[kDirectory] = 1; }
  SECTION("record name") {
    image[kDirectory] = 34;
    image[kDirectory + 32] = 40;
  }
  SECTION("directory extent") {
    std::fill_n(image.begin() + kRoot + 10, sizeof(u32), UINT8_MAX);
  }
  CHECK_FALSE(open_image().has_value());
}

namespace {
struct MovieScope {
  std::vector<u16> pixels;
  std::filesystem::path temporary;
  std::optional<VS::Movie::PlaybackSession> session;

  ~MovieScope() {
    try {
      Restore();
    } catch (const std::exception& error) {
      std::fputs(error.what(), stderr);
    }
  }
  void Restore() {
    session.reset();
    Render::GamePages().Upload(
        {0, 0, Render::PageSpace::kWidth, Render::PageSpace::kHeight},
        pixels.data());
    if (!temporary.empty()) {
      std::error_code error;
      std::filesystem::remove_all(temporary, error);
      if (error) {
        VS::Core::LogError("test", "Movie fixture cleanup: {}",
                           error.message());
      }
    }
  }

  std::filesystem::path CopyToUnicodeRoot(const std::filesystem::path& root) {
    temporary =
        std::filesystem::temp_directory_path() /
        ("vs-movie-" +
         std::to_string(
             std::chrono::steady_clock::now().time_since_epoch().count()));
    temporary += L" spaces-\u6E2C\u8A66";
    std::filesystem::create_directories(temporary / "disc" / "MOV");
    std::filesystem::copy_file(root / Content::DataStore::ManifestName,
                               temporary / Content::DataStore::ManifestName);
    std::filesystem::copy_file(root / "disc" / "MOV" / "TITLE.STR.mkv",
                               temporary / "disc" / "MOV" / "TITLE.STR.mkv");
    return temporary;
  }

  std::expected<VS::Movie::PlaybackFrame, std::string> Update(
      std::uint32_t elapsed_ticks) {
    auto opened = VS::Movie::PlaybackSession::Open("MOV/TITLE.STR");
    if (!opened) return std::unexpected(opened.error());
    session.emplace(std::move(*opened));
    return session->Update(elapsed_ticks);
  }
};

std::filesystem::path MovieDataRoot() {
  const auto cue = FindRepoDisc();
  return cue.empty() ? std::filesystem::path{}
                     : cue.parent_path().parent_path() / "Native" / "data";
}

bool HasConvertedMovie(const std::filesystem::path& root) {
  return !root.empty() &&
         std::filesystem::exists(root / "disc/MOV/TITLE.STR.mkv");
}

std::expected<VS::Movie::PlaybackFrame, std::string> WaitForAudioClock(
    VS::Movie::PlaybackSession& session) {
  for (int waited_ms = 0; waited_ms < 1500; waited_ms += 5) {
    SDL_Delay(5);
    auto audio = session.PumpAudio(0);
    if (!audio) return std::unexpected(audio.error());
    if (audio->queued_frames >
        static_cast<std::uint64_t>(audio->sample_rate) / 10U) {
      return std::unexpected("movie audio queue exceeded 100 ms");
    }
    if (audio->consumed_frames >=
        static_cast<std::uint64_t>(audio->sample_rate)) {
      return session.Update(0);
    }
  }
  return std::unexpected("movie audio clock did not consume one second");
}

void CheckMovieFrameShape(const VS::Movie::PlaybackFrame& frame) {
  CHECK(frame.video.width == 320);
  CHECK(frame.video.height == 224);
  CHECK(frame.video.rgba.size() == static_cast<usize>(frame.video.width) *
                                       static_cast<usize>(frame.video.height));
  CHECK(frame.video.stride_pixels == frame.video.width);
}

void CheckMovieFrameTiming(const VS::Movie::PlaybackFrame& frame,
                           u16 original_page_pixel) {
  CHECK((frame.clock_source == VS::Movie::ClockSource::kLogicalTicks &&
         !frame.audio.audible));
  CHECK(frame.audio.total_frames > 0);
  CHECK(frame.audio.queued_frames <=
        static_cast<std::uint64_t>(frame.audio.sample_rate) / 10U);
  CHECK(frame.video.presentation_time_ns <= frame.presentation_time_ns);
  CHECK(frame.presentation_time_ns - frame.video.presentation_time_ns <=
        100'000'000);
  CHECK(Render::GamePages().At(0, 0) == original_page_pixel);
}

void CheckAudioClockFrame(const VS::Movie::PlaybackFrame& frame) {
  CHECK((frame.clock_source == VS::Movie::ClockSource::kAudioSamples &&
         frame.audio.audible && frame.audio.consumed_frames > 0));
  CHECK(frame.audio.queued_frames <=
        static_cast<std::uint64_t>(frame.audio.sample_rate) / 10U);
  CHECK((frame.video.presentation_time_ns <= frame.presentation_time_ns &&
         frame.presentation_time_ns - frame.video.presentation_time_ns <=
             100'000'000));
}

void CheckFallbackFrame(const VS::Movie::PlaybackFrame& frame) {
  CHECK((frame.clock_source == VS::Movie::ClockSource::kRealtimeFallback &&
         !frame.audio.audible));
}

void CheckRestartedMovieFrame(const VS::Movie::PlaybackFrame& frame) {
  CHECK((frame.clock_source == VS::Movie::ClockSource::kAudioSamples &&
         frame.audio.audible));
}

void CheckMovieDeviceLossAndReopen(VS::Movie::PlaybackSession& session,
                                   VS::Audio::AudioDevice& device) {
  device.Close();
  REQUIRE(device.Open());
  auto failed_device_update = session.Update(0);
  REQUIRE(failed_device_update.has_value());
  CheckFallbackFrame(*failed_device_update);

  session.Close();
  CHECK_FALSE(session.Update(0).has_value());
  auto reopened = VS::Movie::PlaybackSession::Open("MOV/TITLE.STR");
  if (!reopened) FAIL(reopened.error());
  auto restarted = reopened->Update(0);
  REQUIRE(restarted.has_value());
  CheckRestartedMovieFrame(*restarted);
}

struct MovieAudioOutput {
  std::optional<std::string> previous_driver;
  const bool owns_subsystem = SDL_WasInit(SDL_INIT_AUDIO) == 0;
  VS::Audio::AudioDevice device;
  std::unique_ptr<SDL_AudioStream,
                  decltype(&VS::Audio::AudioDevice::CloseSource)>
      probe_stream{nullptr, VS::Audio::AudioDevice::CloseSource};
  SDL_AudioDeviceID probe_device = 0;
  std::atomic<bool> non_silent_output = false;

  MovieAudioOutput() {
    if (owns_subsystem) {
      if (const char* driver = SDL_GetHint(SDL_HINT_AUDIO_DRIVER)) {
        previous_driver = driver;
      }
      REQUIRE(SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy"));
      REQUIRE(SDL_InitSubSystem(SDL_INIT_AUDIO));
    }
    REQUIRE(VS::Audio::AudioDevice::Primary() == nullptr);
    REQUIRE(device.Open());
  }

  void AttachProbe() {
    probe_stream.reset(device.OpenSource(37800, 2));
    REQUIRE(probe_stream != nullptr);
    probe_device = SDL_GetAudioStreamDevice(probe_stream.get());
    REQUIRE(probe_device != 0);
    REQUIRE(SDL_SetAudioPostmixCallback(probe_device, ObserveOutput, this));
  }

  bool DetachProbe() {
    if (probe_device == 0) return true;
    const bool detached =
        SDL_SetAudioPostmixCallback(probe_device, nullptr, nullptr);
    probe_device = 0;
    probe_stream.reset();
    return detached;
  }

  bool HasNonSilentOutput() const {
    return non_silent_output.load(std::memory_order_relaxed);
  }

  ~MovieAudioOutput() {
    if (probe_device != 0 &&
        !SDL_SetAudioPostmixCallback(probe_device, nullptr, nullptr)) {
      std::fputs("movie audio probe could not detach\n", stderr);
      std::abort();
    }
    probe_device = 0;
    probe_stream.reset();
    device.Close();
    if (owns_subsystem) {
      SDL_QuitSubSystem(SDL_INIT_AUDIO);
      SDL_ResetHint(SDL_HINT_AUDIO_DRIVER);
      if (previous_driver &&
          !SDL_SetHint(SDL_HINT_AUDIO_DRIVER, previous_driver->c_str())) {
        std::fputs("audio driver hint could not be restored\n", stderr);
        std::abort();
      }
    }
  }

  static void SDLCALL ObserveOutput(void* context, const SDL_AudioSpec* spec,
                                    float* data, int bytes) {
    if (spec == nullptr || data == nullptr || bytes <= 0) return;
    auto& output = *static_cast<MovieAudioOutput*>(context);
    const auto sample_count = static_cast<std::size_t>(bytes) / sizeof(float);
    for (std::size_t sample = 0; sample < sample_count; ++sample) {
      if (data[sample] > 0.0001f || data[sample] < -0.0001f) {
        output.non_silent_output.store(true, std::memory_order_relaxed);
        return;
      }
    }
  }
};
}  // namespace

TEST_CASE("Converted intro movie decodes without changing page ownership",
          "[content][movie][disc]") {
  const auto root = MovieDataRoot();
  if (!HasConvertedMovie(root)) {
    SKIP("Converted intro movie is unavailable");
  }
  const bool unicode_path = GENERATE(false, true);
  Content::DataStore::ScopedOverride restore;
  MovieScope scope{{Render::GamePages().Pixels().begin(),
                    Render::GamePages().Pixels().end()},
                   {},
                   std::nullopt};
  const auto opened =
      unicode_path ? Content::DataStore::Open(scope.CopyToUnicodeRoot(root))
                   : Content::DataStore::OpenShared(root);
  REQUIRE(opened.has_value());
  Render::GamePages().Fill(
      {0, 0, Render::PageSpace::kWidth, Render::PageSpace::kHeight}, 255, 0,
      255);
  const u16 before = Render::GamePages().At(0, 0);
  auto frame = scope.Update(600);
  if (!frame) FAIL(frame.error());
  CheckMovieFrameShape(*frame);
  CheckMovieFrameTiming(*frame, before);
}

TEST_CASE("Movie session rejects a truncated converted asset during startup",
          "[content][movie][disc]") {
  const auto root = MovieDataRoot();
  if (!HasConvertedMovie(root)) {
    SKIP("Converted intro movie is unavailable");
  }
  Content::DataStore::ScopedOverride restore;
  MovieScope scope{{Render::GamePages().Pixels().begin(),
                    Render::GamePages().Pixels().end()},
                   {},
                   std::nullopt};
  const auto truncated_root = scope.CopyToUnicodeRoot(root);
  const auto movie_path = truncated_root / "disc" / "MOV" / "TITLE.STR.mkv";
  std::ifstream input(movie_path, std::ios::binary);
  REQUIRE(input.good());
  const std::array<char, 4> cluster_id = {'\x1F', '\x43', '\xB6', '\x75'};
  const std::vector<char> bytes((std::istreambuf_iterator<char>(input)),
                                std::istreambuf_iterator<char>{});
  const auto first_cluster = std::search(bytes.begin(), bytes.end(),
                                         cluster_id.begin(), cluster_id.end());
  REQUIRE(first_cluster != bytes.end());
  REQUIRE(first_cluster != bytes.begin());
  std::filesystem::resize_file(
      movie_path,
      static_cast<std::uintmax_t>(std::distance(bytes.begin(), first_cluster)));
  REQUIRE(Content::DataStore::Open(truncated_root).has_value());

  auto opened = VS::Movie::PlaybackSession::Open("MOV/TITLE.STR");
  CHECK_FALSE(opened.has_value());
  if (!opened) CHECK_FALSE(opened.error().empty());
}

namespace {
void CheckSuspendedMovie(VS::Movie::PlaybackSession& session) {
  const auto before = session.Update(0);
  if (!before) FAIL(before.error());
  SDL_Delay(550);
  session.ResumeClock();
  const auto after = session.Update(0);
  if (!after) FAIL(after.error());
  CheckRestartedMovieFrame(*after);
  CHECK(after->presentation_time_ns == before->presentation_time_ns);
}
}  // namespace

TEST_CASE("A focus pause longer than the movie stall limit is not audio loss",
          "[content][movie][audio][disc][cadence]") {
  const auto root = MovieDataRoot();
  if (!HasConvertedMovie(root)) SKIP("Converted intro movie is unavailable");
  Content::DataStore::ScopedOverride restore;
  REQUIRE(Content::DataStore::OpenShared(root));
  MovieAudioOutput output;
  REQUIRE(output.device.SetPaused(true));
  auto session = VS::Movie::PlaybackSession::Open("MOV/TITLE.STR");
  if (!session) FAIL(session.error());
  CheckSuspendedMovie(*session);
  REQUIRE(output.device.SetPaused(false));
  auto playing = WaitForAudioClock(*session);
  if (!playing) FAIL(playing.error());
  CheckAudioClockFrame(*playing);
}

TEST_CASE("Movie session follows audio output and recovers after device loss",
          "[content][movie][audio][disc]") {
  const auto root = MovieDataRoot();
  if (!HasConvertedMovie(root)) {
    SKIP("Converted intro movie is unavailable");
  }
  Content::DataStore::ScopedOverride restore;
  REQUIRE(Content::DataStore::OpenShared(root).has_value());
  MovieAudioOutput output;
  output.AttachProbe();
  auto opened = VS::Movie::PlaybackSession::Open("MOV/TITLE.STR");
  if (!opened) FAIL(opened.error());
  auto session = std::move(*opened);

  auto frame = WaitForAudioClock(session);
  if (!frame) FAIL(frame.error());
  CheckAudioClockFrame(*frame);
  CHECK(output.HasNonSilentOutput());
  REQUIRE(output.DetachProbe());
  CheckMovieDeviceLossAndReopen(session, output.device);
}

TEST_CASE(
    "Disc read rejects unrepresentable sizes without changing request state",
    "[content][disc]") {
  REQUIRE(TestsDiscReadSizeContract() == 1);
}

TEST_CASE("Repeated disc reads retain diagnostics without increasing Info logs",
          "[content][disc][reentry][diagnostics]") {
  DiscReadLogScope scope;
  scope.Open();
  std::vector<std::pair<VS::Core::LogLevel, std::string>> messages;
  VS::Core::SetLogObserver([&messages](const VS::Core::LogRecord& record) {
    if (record.channel == "content" &&
        record.message.starts_with("disc read: ")) {
      messages.emplace_back(record.level, record.message);
    }
  });
  for (int read = 0; read < 2; ++read) {
    CheckDiscReadPayload(scope);
  }
  REQUIRE(messages.size() == 2);
  CHECK(messages[0].first == VS::Core::LogLevel::Info);
  CHECK(messages[1].first == VS::Core::LogLevel::Debug);
  const std::string expected_message =
      "disc read: " + scope.asset + " (sector 123, 4 bytes, raw)";
  CHECK(messages[0].second == expected_message);
  CHECK(messages[1].second == expected_message);
  VS::Core::SetLogLevel(VS::Core::LogLevel::Info);
  CheckDiscReadPayload(scope);
  CHECK(messages.size() == 2);
}

TEST_CASE("Manifest sector extents do not wrap at uint32 boundaries",
          "[content][manifest]") {
  Content::DataStore::Entry entry{"fixture", 0, UINT32_MAX, "raw"};
  CHECK(entry.SectorCount() == 2097152);
  CHECK(entry.ContainsSector(2097151));
  CHECK_FALSE(entry.ContainsSector(2097152));
}

TEST_CASE("Manifest high-LBA ranges retain their upper boundary",
          "[content][manifest]") {
  Content::DataStore::Entry entry{"fixture", UINT32_MAX - 1, 4096, "raw"};
  CHECK(entry.ContainsSector(UINT32_MAX));
  CHECK_FALSE(entry.ContainsSector(0));
}

TEST_CASE("Manifest sector rounding preserves empty and partial entries",
          "[content][manifest]") {
  Content::DataStore::Entry entry{"fixture", 10, 0, "raw"};
  for (const u32 size : {0u, 1u, 2048u}) {
    entry.size = size;
    CHECK(entry.SectorCount() == 1);
    CHECK(entry.ContainsSector(10));
    CHECK_FALSE(entry.ContainsSector(11));
  }
  entry.size = 2049;
  CHECK(entry.SectorCount() == 2);
}

namespace {
void CheckTemplateSourceBytes(const Content::DataStore& store,
                              const VS::Content::ModuleDataEntry& expected) {
  INFO(expected.module << " offset " << expected.offset);
  const auto* file = store.Find(expected.module);
  REQUIRE(file != nullptr);
  std::vector<u8> source(expected.size);
  REQUIRE(store.Read(*file, expected.offset, source));
  const std::span native_bytes(static_cast<const u8*>(expected.target),
                               expected.size);
  CHECK(std::ranges::equal(native_bytes, source));
}

void CheckTemplateBinding(const VS::Extract::EffectTemplateSource& expected) {
  INFO(expected.module << " offset " << expected.offset);
  const auto all = VS::Extract::EffectTemplateSources();
  const auto at = std::ranges::find(all, expected.id,
                                    &VS::Extract::EffectTemplateSource::id);
  REQUIRE(at != all.end());
  CHECK(at->module == expected.module);
  CHECK(at->offset == expected.offset);
  CHECK(at->kind == expected.kind);
}

void CheckTemplateBytes(const Content::EffectTemplates& library,
                        const VS::Extract::EffectTemplateSource& source) {
  CAPTURE(source.module, source.id);
  const auto& store = *Content::DataStore::Get();
  const auto* file = store.Find(source.module);
  REQUIRE(file != nullptr);
  const auto rebuilt = VS::Extract::EncodeEffectTemplate(library, source);
  if (!rebuilt) FAIL(rebuilt.error());
  std::vector<u8> original(rebuilt->size());
  REQUIRE(store.Read(*file, source.offset, original));
  CHECK(std::ranges::equal(*rebuilt, std::as_bytes(std::span(original))));
}

void CheckBoundTemplates() {
  const auto library = VS::Effects::plugins::BoundTemplates();
  CHECK(library.palettes.size() == 73);
  CHECK(library.profiles.size() == 18);
  CHECK(library.meshes.size() == 7);
  for (const auto& source : VS::Extract::EffectTemplateSources()) {
    CheckTemplateBytes(library, source);
  }
  // The sunder renderer shares the acid-flow table.
  CheckTemplateBytes(library, {"acid-flow.tiled-ring", "EFFECT/PLG139.BIN",
                               6752, VS::Extract::TemplateKind::kRing});
  for (const auto& [id, mesh] : library.meshes) {
    CAPTURE(id);
    for (usize i = 0; i < mesh.vertices.size(); ++i) {
      CHECK(mesh.vertices[i].color == (i < 4 ? 0 : 1));
    }
    REQUIRE(mesh.faces.size() == 16);
    for (const auto& face : mesh.faces) {
      for (auto index : face.vertices) CHECK(index < 10);
      for (auto uv : face.uvs) CHECK(uv < 6);
    }
  }
}

void CheckBoundStyles() {
  auto expected = Content::LoadEffectStyles(*Content::DataStore::Get());
  if (!expected) FAIL(expected.error());
  CHECK(VS::Effects::trailAdditiveColors == expected->additive);
  CHECK(VS::Effects::trailColors == expected->distortion);
  CHECK(VS::Effects::actionVariantValues == expected->variants);
  CHECK(VS::Effects::pairedParticleColorPresets == expected->paired);
  CHECK(VS::Effects::particleColorPresetTable == expected->tables);
}

void CheckTemplateReloads() {
  for (const auto& entry : Content::ModuleDataEntries()) {
    CHECK_FALSE(std::string_view(entry.module).starts_with("EFFECT/PLG"));
  }
  CheckBoundTemplates();
  CheckBoundStyles();
  VS::Effects::Plg073::ringColorFactors.front().rows.fill(0);
  VS::Effects::trailColors.fill({});
  VS::Effects::actionVariantValues.fill(0);
  VS::Effects::particleColorPresetTable.fill({});
  REQUIRE(VS::Content::LoadModuleData() == 0);
  CheckBoundTemplates();
  CheckBoundStyles();
}
}  // namespace

TEST_CASE("Every Mesh10 instance imports complete vertex and triangle tables",
          "[content][module][mesh10]") {
  const unsigned index =
      GENERATE(Catch::Generators::range(0u, unsigned{kMesh10Data.size()}));
  CheckTemplateBinding(kMesh10Data[index]);
}

TEST_CASE("Every tiled ring imports all eight transparency color modes",
          "[content][module][tiled-ring]") {
  const unsigned index = GENERATE(Catch::Generators::range(0u, 13u));
  CheckTemplateBinding(kTiledRingData[index]);
}

TEST_CASE("Every ring palette imports all eight transparency color modes",
          "[content][module][effects-rings]") {
  const unsigned index =
      GENERATE(Catch::Generators::range(0u, unsigned{kRingPaletteData.size()}));
  CheckTemplateBinding(kRingPaletteData[index]);
}

TEST_CASE("LFO relocation imports source data instead of host code pointers",
          "[content][module][lfo-source]") {
  std::array<std::int16_t, 5> samples{1000, -1000, 0, 0, -2};
  std::array<unsigned, 66> addresses{};
  addresses[65] = 0x1000;
  std::array<void*, 66> destination{};
  int host_code = 7;
  const VS::Content::ModuleSymbol code{"fixture", 0x1000, 0, &host_code,
                                       0,         0,      0};
  const VS::Content::ModuleSymbol source{
      "fixture", 0x1000, sizeof samples, samples.data(), sizeof samples, 2, 2};
  const std::span<const unsigned char> image{
      reinterpret_cast<const unsigned char*>(addresses.data()),
      sizeof addresses};
  VS::Content::ModulePointerTable table{"fixture",          0,  66,
                                        destination.data(), 66, &source};
  REQUIRE(
      Content::RelocateModulePointerTable(table, image, std::span(&code, 1)));
  CHECK(destination[65] == samples.data());
  CHECK(destination[0] == nullptr);
}

TEST_CASE("Native LFO catalogue covers the encoded unsigned byte domain",
          "[content][module][lfo-source]") {
  CHECK(std::size(VS::Audio::Seq::kLfoWaveforms) == 256);
}

TEST_CASE(
    "Unbounded source LFO programs remain unavailable rather than fabricated",
    "[content][module][lfo-source]") {
  std::array<std::int16_t, 8> samples{1000, -1000, 0, 0, -2, 0, 0, 32767};
  std::array<unsigned, 2> addresses{0x1000, 0x100A};
  std::array<void*, 2> destination{};
  const VS::Content::ModuleSymbol source{
      "fixture", 0x1000, sizeof samples, samples.data(), sizeof samples, 2, 2};
  const std::span<const unsigned char> image{
      reinterpret_cast<const unsigned char*>(addresses.data()),
      sizeof addresses};
  VS::Content::ModulePointerTable table{"fixture",          0, 2,
                                        destination.data(), 2, &source};
  REQUIRE(Content::RelocateModulePointerTable(table, image, {}));
  CHECK(destination[0] == samples.data());
  CHECK(destination[1] == nullptr);
}

TEST_CASE(
    "Invalid LFO source ownership preserves the complete destination table",
    "[content][module][lfo-source]") {
  std::array<std::int16_t, 5> samples{1000, -1000, 0, 0, -2};
  std::array<unsigned, 2> addresses{0x1000, 0x1001};
  int sentinel = 7;
  std::array<void*, 2> destination{&sentinel, &sentinel};
  const auto saved = destination;
  VS::Content::ModuleSymbol source{
      "fixture", 0x1000, sizeof samples, samples.data(), sizeof samples, 2, 2};
  const std::span<const unsigned char> image{
      reinterpret_cast<const unsigned char*>(addresses.data()),
      sizeof addresses};
  VS::Content::ModulePointerTable table{"fixture",          0, 2,
                                        destination.data(), 2, &source};
  CHECK_FALSE(Content::RelocateModulePointerTable(table, image, {}));
  CHECK(destination == saved);
  addresses[1] = 0x1000;
  source.nativeSize = 1;
  CHECK_FALSE(Content::RelocateModulePointerTable(table, image, {}));
  CHECK(destination == saved);
}

namespace {
void LoadOriginalLfoModules() {
  const auto cue = FindRepoDisc();
  if (cue.empty()) SKIP("Repository disc location is unavailable");
  const auto root = cue.parent_path().parent_path() / "Native" / "data";
  if (!std::filesystem::exists(root / Content::DataStore::ManifestName)) {
    SKIP("Extracted Native/data is unavailable");
  }
  REQUIRE(Content::DataStore::OpenShared(root).has_value());
  REQUIRE(VS::Content::LoadModuleData() == 0);
}

std::vector<u8> ReadOriginalLfoImage() {
  const auto* store = Content::DataStore::Get();
  REQUIRE(store != nullptr);
  const auto* entry = store->Find("SLUS_010.40");
  REQUIRE(entry != nullptr);
  auto image = store->ReadAll(*entry);
  REQUIRE(image.has_value());
  return std::move(*image);
}

const VS::Content::ModuleSymbol& LoadedLfoOwner() {
  const auto tables = VS::Content::ModulePointerTables();
  const auto found = std::ranges::find(
      tables, reinterpret_cast<void**>(VS::Audio::Seq::kLfoWaveforms),
      &VS::Content::ModulePointerTable::target);
  REQUIRE(found != tables.end());
  REQUIRE(found->sample_source != nullptr);
  return *found->sample_source;
}

void CheckOriginalLfoOwner(const VS::Content::ModuleSymbol& owner,
                           std::span<const u8> image) {
  REQUIRE(owner.address == 0x80010000);
  REQUIRE(owner.size == 0x52000);
  REQUIRE(owner.nativeSize == owner.size);
  CHECK(std::memcmp(owner.target, image.data() + 0x800, owner.size) == 0);
}

std::int16_t ReadOriginalLfoSample(std::span<const u8> image,
                                   std::uint32_t address) {
  REQUIRE(address >= 0x80010000);
  const auto offset = std::uint64_t{0x800} + address - 0x80010000;
  REQUIRE(offset + 2 <= image.size());
  const auto word = static_cast<std::uint16_t>(
      image[offset] | (static_cast<unsigned>(image[offset + 1]) << 8));
  return std::bit_cast<std::int16_t>(word);
}

std::int16_t AdvanceOriginalLfo(std::span<const u8> image,
                                std::uint32_t& address) {
  if (ReadOriginalLfoSample(image, address) == 0 &&
      ReadOriginalLfoSample(image, address + 2) == 0) {
    const auto delta = ReadOriginalLfoSample(image, address + 4);
    address = static_cast<std::uint32_t>(static_cast<std::int64_t>(address) +
                                         static_cast<std::int64_t>(delta) * 2);
  }
  const auto value = ReadOriginalLfoSample(image, address);
  address += 2;
  return value;
}

void CheckOriginalLfoProgram(std::span<const u8> image,
                             const VS::Content::ModuleSymbol& owner,
                             unsigned selector) {
  const auto offset = std::size_t{0x209A0} + selector * sizeof(std::uint32_t);
  std::uint32_t address = 0;
  std::memcpy(&address, image.data() + offset, sizeof address);
  auto* cursor = VS::Audio::Seq::kLfoWaveforms[selector];
  REQUIRE(reinterpret_cast<const u8*>(cursor) ==
          static_cast<const u8*>(owner.target) + (address - owner.address));
  for (int sample = 0; sample < 1024; ++sample) {
    const auto expected = AdvanceOriginalLfo(image, address);
    if (cursor[0] == 0 && cursor[1] == 0) cursor += cursor[2];
    CHECK(*cursor++ == expected);
  }
}
}  // namespace

TEST_CASE("Original LFO source aliases retain every bounded sample and loop",
          "[content][module][lfo-source][disc]") {
  LoadOriginalLfoModules();
  const auto image = ReadOriginalLfoImage();
  const auto& owner = LoadedLfoOwner();
  CheckOriginalLfoOwner(owner, image);
  REQUIRE(VS::Audio::Seq::kLfoWaveforms[65] != nullptr);
  unsigned supported = 0;
  for (unsigned selector = 0; selector < 256; ++selector) {
    if (VS::Audio::Seq::kLfoWaveforms[selector] != nullptr) {
      CheckOriginalLfoProgram(image, owner, selector);
      ++supported;
    }
  }
  CHECK(supported == 231);
}

namespace {
void CheckIndependentTrailCursors() {
  VS::Effects::Plg073::trailEmissionCounter = 5;
  VS::Content::plg074TrailEmissionCounter[0] = 7;
  CHECK(VS::Effects::Plg073::trailEmissionCounter == 5);
  CHECK(VS::Content::plg074TrailEmissionCounter[0] == 7);
  Content::ResetModuleDefaults();
  CHECK(VS::Effects::Plg073::trailEmissionCounter == 0);
  CHECK(VS::Content::plg074TrailEmissionCounter[0] == 0);
}
}  // namespace

namespace {
template <typename T>
void CheckNativeTable(const Content::DataStore& store, std::string_view module,
                      std::size_t offset, const T& table) {
  CAPTURE(module, offset);
  const auto* file = store.Find(module);
  REQUIRE(file != nullptr);
  const auto bytes = std::as_bytes(std::span(&table, 1));
  std::vector<u8> source(bytes.size());
  REQUIRE(store.Read(*file, offset, source));
  CHECK(std::ranges::equal(bytes, std::as_bytes(std::span(source))));
  CHECK(std::ranges::none_of(
      Content::ModuleDataEntries(), [&](const auto& entry) {
        return module == entry.module && offset == entry.offset;
      }));
}

void CheckWarpSamples(std::span<const u8> image) {
  constexpr std::size_t kOctant = 0x31214;
  constexpr std::size_t kRoots = kOctant + 516;
  REQUIRE(image.size() >= kRoots + 384);
  const auto sample = [&](std::size_t at) {
    return unsigned{image[at]} | (unsigned{image[at + 1]} << 8);
  };
  for (int i = 0; i <= 512; ++i) {
    CHECK(VS::Core::Math::Arctangent2(i, 512) / 2 == image[kOctant + i]);
  }
  for (std::size_t index = 64; index < 256; ++index) {
    const auto expected = sample(kRoots + 2 * (index - 64));
    CHECK(VS::Core::Math::SquareRootInteger(static_cast<int>(index << 18)) ==
          expected);
  }
  CHECK(VS::Core::Math::MaskedVectorLength(1, 0) ==
        (sample(kOctant + 388) >> 12));
  CHECK(VS::Core::Math::MaskedVectorLength(-32768, -32768) ==
        (sample(kOctant + 132) << 3));
}
}  // namespace

TEST_CASE(
    "Engine rules reproduce their original consumed extents without startup "
    "copies",
    "[content][module][module-rules][disc]") {
  LoadOriginalLfoModules();
  const auto& store = *Content::DataStore::Get();
  constexpr auto kBattle = "BATTLE/BATTLE.PRG";
  constexpr auto kMain = "SLUS_010.40";
  CheckNativeTable(store, kBattle, 0x13BC, VS::Battle::Ai::kTimedStatusFlags);
  CheckNativeTable(store, kBattle, 0x807D0,
                   VS::Field::kGimmickRollOrientations);
  CheckNativeTable(store, kBattle, 0x80830,
                   VS::Field::kGimmickOrientationRotations);
  CheckNativeTable(store, kBattle, 0x8318C, VS::Render::kGlyphPixelExpansion);
  CheckNativeTable(store, kMain, 0x1FDA0, VS::Audio::Seq::kOpcodeLengths);
  CheckNativeTable(store, kMain, 0x1FE00,
                   VS::Audio::Seq::kExtendedOpcodeLengths);
  CheckNativeTable(store, kMain, 0x1FE20, VS::Audio::Seq::kNoteLengths);
  CheckNativeTable(store, kMain, 0x1FE38, VS::Audio::Seq::kIdleProgram);
  CheckNativeTable(store, kMain, 0x1FE3C, VS::Audio::Seq::kSemitonePitches);
  CheckNativeTable(store, kMain, 0x1FF9C, VS::Audio::Mixer::kPanGains);
  CheckWarpSamples(ReadOriginalLfoImage());
}

TEST_CASE("Native module defaults restore dirty state without overlay copies",
          "[content][module][module-defaults][disc]") {
  LoadOriginalLfoModules();
  const auto& store = *Content::DataStore::Get();
  const auto copies = Content::ModuleDataEntries();
  for (const auto& original : kOriginalDefaults) {
    INFO(original.module << " offset " << original.offset);
    REQUIRE(std::ranges::find(copies, original.target,
                              &Content::ModuleDataEntry::target) ==
            copies.end());
    CheckTemplateSourceBytes(store, original);
    std::ranges::fill(
        std::span(static_cast<u8*>(original.target), original.size), u8{0x55});
  }
  REQUIRE(Content::LoadModuleData() == 0);
  for (const auto& original : kOriginalDefaults) {
    CheckTemplateSourceBytes(store, original);
  }
}

TEST_CASE(
    "PLG074 source sharing preserves identical code and independent state",
    "[content][module][plg074][disc]") {
  LoadOriginalLfoModules();
  const auto* store = Content::DataStore::Get();
  const auto* first = store->Find("EFFECT/PLG073.BIN");
  const auto* second = store->Find("EFFECT/PLG074.BIN");
  REQUIRE(first != nullptr);
  REQUIRE(second != nullptr);
  const auto original = store->ReadAll(*first);
  const auto duplicate = store->ReadAll(*second);
  REQUIRE(original.has_value());
  REQUIRE(duplicate.has_value());
  REQUIRE(original->size() == 22400);
  CHECK(*original == *duplicate);
  CheckIndependentTrailCursors();
}

TEST_CASE("PLG073 and PLG074 import all eight ring-arc color rows",
          "[content][module][plg074][ring-arc][disc]") {
  const VS::Extract::EffectTemplateSource expected{
      "radial-surge-1.open-ring", "EFFECT/PLG073.BIN", 0x575C,
      VS::Extract::TemplateKind::kRing};
  CheckTemplateBinding(expected);
  LoadOriginalLfoModules();
  CheckTemplateBytes(VS::Effects::plugins::BoundTemplates(), expected);
  REQUIRE(VS::Content::LoadModuleData() == 0);
  auto shared = expected;
  shared.module = "EFFECT/PLG074.BIN";
  CheckTemplateBytes(VS::Effects::plugins::BoundTemplates(), shared);
}

namespace {
struct ContentWorkspaceState {
  char saved = VS::Content::overlayWorkspaceOwner;
  ContentWorkspaceState() { VS::Content::overlayWorkspaceOwner = 0; }
  ~ContentWorkspaceState() { VS::Content::overlayWorkspaceOwner = saved; }
};

struct ActorAssetState {
  decltype(VS::Actors::actorRecords) saved_records = VS::Actors::actorRecords;
  decltype(VS::Content::legacyActorAssetRequests) saved_requests =
      VS::Content::legacyActorAssetRequests;
  std::array<VS::Actors::ActorRecord, 4> records{};
  std::array<std::byte, 16> sequence{};

  ActorAssetState() {
    std::fill_n(VS::Actors::actorRecords.begin(), saved_records.size(),
                nullptr);
    VS::Content::legacyActorAssetRequests.fill({});
    for (std::size_t index = 0; index < records.size(); ++index) {
      records[index].model_id = 7;
      VS::Actors::actorRecords[index] = &records[index];
    }
  }

  ~ActorAssetState() {
    std::copy(saved_records.begin(), saved_records.end(),
              VS::Actors::actorRecords.begin());
    VS::Content::legacyActorAssetRequests = saved_requests;
  }
};

}  // namespace

TEST_CASE("Overlay workspace claims preserve the owning tag",
          "[content][semantic-names][workspace]") {
  ContentWorkspaceState state;
  CHECK(Content::AcquireLiveOverlayWorkspace(6) == 1);
  CHECK(VS::Content::overlayWorkspaceOwner == 6);
  CHECK(Content::AcquireLiveOverlayWorkspace(2) == 0);
  CHECK(VS::Content::overlayWorkspaceOwner == 6);
  CHECK(Content::ReleaseLiveOverlayWorkspace(2) == 0);
  CHECK(VS::Content::overlayWorkspaceOwner == 6);
}

TEST_CASE("Overlay workspace release permits a subsequent different owner",
          "[content][semantic-names][workspace]") {
  ContentWorkspaceState state;
  VS::Content::overlayWorkspaceOwner = 6;
  CHECK(Content::ReleaseLiveOverlayWorkspace(6) == 1);
  CHECK(VS::Content::overlayWorkspaceOwner == 0);
  CHECK(Content::ReleaseLiveOverlayWorkspace(6) == 0);
  CHECK(Content::AcquireLiveOverlayWorkspace(2) == 1);
  CHECK(Content::ReleaseLiveOverlayWorkspace(2) == 1);
  CHECK(VS::Content::overlayWorkspaceOwner == 0);
}

TEST_CASE("Sequence release distinguishes actor slots from one-based banks",
          "[content][semantic-names][sequence]") {
  ActorAssetState state;
  state.records[0].sequence_model_id = 5;
  CHECK(Content::ReleaseLiveActorSequence(0, 0) == 0);
  CHECK(state.records[0].sequence_model_id == 0);
  // Kind 1 names shared bank 1, not actor slot 1.
  state.records[1].sequence_model_id = 5;
  CHECK(Content::ReleaseLiveActorSequence(1, 1) == 0);
  CHECK(state.records[1].sequence_model_id == 5);
  CHECK(Content::ReleaseLiveActorSequence(1, 1) == 0);
}

TEST_CASE("Special actor model release clears only its record slot",
          "[content][semantic-names][sequence]") {
  ActorAssetState state;
  state.records[2].model_id = 0x7F;
  CHECK(Content::ReleaseLiveActorModel(2) == 0);
  CHECK(VS::Actors::actorRecords[2] == nullptr);
  CHECK(VS::Actors::actorRecords[3] == &state.records[3]);
  CHECK(Content::ReleaseLiveActorModel(2) == -1);
  CHECK(Content::ReleaseLiveActorModel(17) == -1);
}
