#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "Effects/EffectResources.hpp"

// Live binding for the effect resources (EffectResources.hpp) over the
// battle's package records (VS::Effects::package, VS::Effects::actionPackage,
// VS::Effects::secondaryPackage, VS::Effects::savedPackage), owned loader
// state, the renderer table (VS::Effects::effectRenderers) and the EFFPURGE.BIN
// purge tables. The host reads and uploads through generation-owned disc
// requests, file-sized images, the high heap, VRAM and the texture pages; sound
// blocks bind through the room sound banks.
//
// The block walk keeps each package's typed block views alongside the legacy
// pointers it publishes, so the typed readers (curves, transforms, gravity)
// see a block only while the package still points at it. The walk accepts
// only the loaded package buffer (bounded by its file size and heap payload)
// and the built-in empty package; other pointers are refused with a
// diagnostic. The C-shaped entries keep the original signatures for the
// copied effect runtime.
namespace VS::Effects {
// The current package's view of a bound block, or an empty view when the
// package is unbound, lacks the block or no longer points at it. Texture
// tables are bound by TextureBindings.hpp and have no view here.
[[nodiscard]] std::span<std::byte> LiveBoundPackageBlock(PackageBlockType type);

// Walks `package` into the current package (func_800D8060), publishing the
// legacy block pointers and the curve and particle extents; nullopt
// (refused) without a current package.
std::optional<PackageWalk> BindLiveEffectPackage(std::span<std::byte> package);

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
// func_800D7BF8 (6F014.c:580).
[[nodiscard]] LoadProgress LiveLoadEffectPackage();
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
// func_800D8060 (6F014.c:746): the package buffer or the empty package.
void LiveBindEffectPackageBlocks(void* package);
// func_800F9800 (EFFPURGE 0.c:590): updates every named entry point without
// a renderer slot, which each behavior refuses; 0.
int LiveInvokeAllPluginUpdates();
// vs_effpurge_exec (EFFPURGE 0.c:911): the action request's effect.
void LiveConfigureEffectResources();
}  // namespace VS::Effects
