#pragma once

#include <expected>
#include <string>

#include "Boot/Session.hpp"
#include "Save/NativeSnapshot.hpp"

namespace VS::Game::Save {

// Game-fiber only. This does not grant save-point eligibility: callers must
// retain Field_CurrentSavePointId's floor-trigger and actor-state checks.
// Schema3 supports static collision layers0/1 and quiescent orbit cameras.
// A field menu may freeze horizontal walk/turn intent; only its position and
// facing are saved, and the normal room spawn resumes idle. Capture wraps
// current facing and yaw into 0..4095 without changing live state or signed
// turn history. Moving supports, attachment, active actor/camera motion,
// first-person, non-orbit/custom projection and unfinished transitions remain
// unsupported.
std::expected<Snapshot, std::string> Capture(
    const VS::Items::InventoryModel& storage);
// No application/mutation. Requires stable DataStore and module-table lifetime;
// concurrent DataStore::Open or module initialization is not synchronized here.
std::expected<void, std::string> ValidateContent(const Snapshot& state);
std::expected<void, std::string> ValidateContent(const Document& document);

// Storage uses its owned model in gameplay and semantic state in documents.
// Restoring a model resolves definitions through the open item catalog.
std::expected<VS::Items::InventoryState, std::string> StorageState(
    const VS::Items::InventoryModel& storage);
std::expected<VS::Items::InventoryModel, std::string> StorageInventory(
    const VS::Items::InventoryState& storage);

// Snapshot the ending's committed persistent inputs before title can change
// them. Never follows actors left by the ending; storage remains per file.
std::expected<VS::Boot::ClearSaveOffer, std::string> PrepareClearSaveOffer(
    int committed_clear_count);
// Validate and copy only the offer's captured inputs, not live boot/state
// records. A mismatched clear, active gameplay or wrong entry is refused.
std::expected<Document, std::string> CaptureClearGame(
    const VS::Boot::ClearSaveOffer& offer);

// After confirmation, before the C-only boot transition. Stages an owned copy
// and installs the persistent inputs consumed by the original boot/spawn code.
// Container ownership remains with the caller's per-file session manager.
// Clear games and card imports install their entry door and persistent state.
// They use natural placement/camera/RNG, not checkpoint finalization.
// Cancellation restores the prior state, including the play clock.
std::expected<void, std::string> PrepareResume(const Document& document);
bool ResumePending();
// Also call on reset, return to title, shutdown and an abandoned boot. Restores
// the pre-prepare inventory owner (including handle identity), persistent
// inputs and output mode; never follows old actor/room pointers. Cancel before
// tearing down the audio consumer.
void CancelResume();

// VS::Field::FinishRoomLoad: after camera setup and
// VS::Render::ConfigureFieldDisplay, before the temp_s4/event-trigger branch.
// The first zone load must preserve saved zone flags while ResumePending(),
// rather than resetting flags64..127.
// Spawned loadouts must belong to the installed inventory. No boot/longjmp is
// performed here. Failure leaves the pending state intact.
std::expected<void, std::string> FinishResume();

}  // namespace VS::Game::Save
