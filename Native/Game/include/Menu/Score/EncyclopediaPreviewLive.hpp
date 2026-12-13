#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstdint>

#include "Content/ActorAssets.hpp"

// Binds the encyclopedia preview (EncyclopediaPreview.hpp) to the shared
// model load step (VS::Content::objectDataLoadStep), the preview table
// (Content::EnemyPreviewArchetype, paletteFlags), the game heap, the battle
// asset queue and the actor records, in the shapes the copied score screen
// calls. The preview's state
// is MENU9.PRG program state instead of 592C.c's statics: the program's reload
// runs the checked cleanup below and restarts it. An id past the file table,
// an archetype without native definitions, a missing record and a load
// while an earlier preview still holds its blocks are refused and reported on
// the "menu.score" channel.
namespace VS::Menu::Score {  // NOLINT(readability-identifier-naming)
struct EnemyPreviewState;

// MENU9.PRG (57BC.c, 592C.c). The preview's parts are queued under
// Content::kEnemyPreviewActorAssetOwner (#48); a load that fails returns
// kEnemyPreviewFailed.
int LoadLiveEnemyPreview(int preview_code);
void FreeLiveEnemyPreview();
void InitializeLiveAshleyPreviewPose();
[[nodiscard]] bool QueueLiveEnemyModelRead(int preview_code);
int LoadLiveEnemyModelParts();
void FreeLiveEnemyModelBuffer();
// Native (#48): where the live preview's owned request binds `slot` of
// `table` (EnemyPreviewRecordMemory), the record memory its parts submit with
// (Content::ActorRecordMemory); kNone for another owner or when the preview
// holds no such part.
[[nodiscard]] Content::AssetAddress LiveEnemyPreviewRecordMemory(
    Content::ActorAssetOwner owner, Content::ActorRecordTable table, int slot);

// Abandon a stopped preview at any loading phase: cancels its own queued
// parts and read, then releases the records bound in its buffer. Refuses
// invalid ownership before freeing its backing buffers; foreign
// requests/records survive.
[[nodiscard]] bool CleanupLiveEnemyPreviewOwnedState();

// The bound state, for tests.
[[nodiscard]] EnemyPreviewState& LiveEnemyPreviewState();
// Inputs the binding refused since start-up.
[[nodiscard]] std::uint64_t LiveEnemyPreviewRefusals() noexcept;
}  // namespace VS::Menu::Score
