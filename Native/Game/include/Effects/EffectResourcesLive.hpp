#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstddef>
#include <cstdint>
#include <expected>
#include <string>
#include <vector>

#include "Content/EffectPackageLoading.hpp"
#include "Effects/EffectResources.hpp"

// Live binding for the effect resources (EffectResources.hpp) over the
// battle's package records (VS::Effects::package, VS::Effects::actionPackage,
// VS::Effects::secondaryPackage, VS::Effects::savedPackage), owned loader
// state, the renderer table (VS::Effects::effectRenderers) and the EFFPURGE.BIN
// purge tables. The host reads and uploads through generation-owned disc
// requests, file-sized images, the high heap, VRAM and the texture pages.
//
// Effect packages are converted definitions (#216) bound without a disc
// read: a package's views point into its converted package and the runtime
// records built from it (PackageBinding.hpp), which the package's binding
// keeps until a later package replaces that block. Its sound programs bind
// as the room sound effect bank and its audio stream through the room
// stream slot.
namespace VS::Effects {
struct LiveEffectPackage;

// Binds the converted package `document` into `package`: each block it has
// replaces the one bound before it, and its sprites must sample
// `palette_rows`. A package whose sprites, sound programs or audio stream
// cannot be bound is refused with a diagnostic and binds nothing (false).
[[nodiscard]] bool BindLiveEffectPackage(
    LiveEffectPackage& package, const Content::SharedEffectDocument& document,
    EffectPaletteRows palette_rows);
// func_800D8060 (6F014.c:746) for the package converted from
// EFFECT/ENNN.P: E000 samples the system palette, any other package the
// rows its effect's configured CLUT fills. False (refused, reported) when
// the package is not published or cannot be bound.
[[nodiscard]] bool BindLiveEffectPackageNumber(LiveEffectPackage& package,
                                               std::uint32_t number);
// Whether the open store publishes the package converted from
// EFFECT/ENNN.P.
[[nodiscard]] bool LiveEffectPackagePublished(std::uint32_t number);

// Loader snapshots borrow buffer identities; storing one does not transfer
// ownership. Package context still mirrors the battle's package records.
[[nodiscard]] EffectResourceState LoadLiveEffectResourceState();
void StoreLiveEffectResourceState(const EffectResourceState& state);
[[nodiscard]] EffectResourceContext LoadLiveEffectResourceContext();
// Stores the current and saved packages; the action and secondary packages
// are fixed records.
void StoreLiveEffectResourceContext(const EffectResourceContext& context);
// The EFFPURGE.BIN tables (D_800FAE4C-D_800FB34C).
[[nodiscard]] EffectPurgeTables LiveEffectPurgeTables();
// The converted palette of the FBC `source` reads (the live host's
// LoadPalette): its 256-word rows from the open extracted-data store, or why
// it is missing or invalid.
[[nodiscard]] std::expected<std::vector<std::uint16_t>, std::string>
LoadLiveEffectPalette(DiscRead source);
// The converted texture page of the FBT `source` reads (the live host's
// LoadTexturePage): its 64x256 packed words from the open extracted-data
// store, or why it is missing or invalid.
[[nodiscard]] std::expected<std::vector<std::uint16_t>, std::string>
LoadLiveEffectTexture(DiscRead source);

// func_800D7814 (6F014.c:446).
void LiveInitializeEffectResources();
// func_800D7890 (6F014.c:460).
void LiveSelectEffectResourceContext(int use_primary_context);
// func_800D78B8 (6F014.c:471).
void LiveSaveEffectResourceContext();
// func_800D78CC (6F014.c:473).
void LiveRestoreEffectResourceContext();
// func_800D78F0 (6F014.c:477).
void LiveUpdateParticleGravityAndDrag();
// The loads report where they left the load; a refusal is logged.
// vs_battle_loadEffPurge (6F014.c:570).
[[nodiscard]] LoadProgress LiveLoadEffectPurgeOverlay();
// func_800D7C5C (6F014.c:592).
void LiveReleaseEffectPackageResources();
// AbandonEffectResourceLoads over the live loader state.
void LiveAbandonEffectResourceLoads();
void LiveReleaseEffectPurgeOverlay();
// func_800D7CFC (6F014.c:612).
[[nodiscard]] LoadProgress LiveUpdateEffectTextureLoading();
// func_800D7EF4 (6F014.c:681).
[[nodiscard]] LoadProgress LiveUpdateEffectPluginLoading();
// vs_battle_setEffectExec (6F014.c:725): installs plugin entry `entry` as
// renderer `index`; false (refused) past either table.
bool LiveSetEffectRenderer(PluginEntry entry, int index);
// func_800F9800 (EFFPURGE 0.c:590): updates every named entry point without
// a renderer slot, which each behavior refuses; 0.
int LiveInvokeAllPluginUpdates();
// vs_effpurge_exec (EFFPURGE 0.c:911): the action request's effect.
void LiveConfigureEffectResources();
}  // namespace VS::Effects
