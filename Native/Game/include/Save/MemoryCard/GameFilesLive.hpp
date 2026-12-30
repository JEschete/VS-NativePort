#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstddef>
#include <cstdint>

#include "Save/MemoryCard/GameFiles.hpp"

namespace VS::Save {
struct CardFileInfoRecord;
struct GameSaveImage;
}  // namespace VS::Save

// Binds the memory-card save cores (GameFiles.hpp) to the libapi card calls,
// the card globals both save screens share and the game state, in the shapes
// the copied MENU7.PRG and TITLE.PRG callers use. The PS1 card adapter (EC-09)
// owns its workspace (#62): three save images, the five slot summary records,
// the published directory and the last transfer's error offset. The save
// screens open it when their assets load and close it when they free them; a
// call while it is closed is reported and fails. The native save store and the
// title Continue presentation do not use it.
namespace VS::Save::MemoryCard {
// A NUL-terminated card path. Each builder reuses its own buffer, so one of
// each can be live at once (a rename passes both).
char* BuildLiveSaveFilename(int channel, int file_number);
char* BuildLiveTemporaryFilename(int channel, int file_number);
// NewestSaveSlot over the workspace's slot summaries; 0 while it is closed.
int NewestLiveSaveSlot();
// The matching slot plus one, or 0.
int FindLiveMatchingSaveSlot();
// n for save file n, -n for its temporary file, 0 for any other name. Reads
// at most a directory name's 20 characters.
int ParseLiveSaveFileNumber(const char* name);
// Nonzero when a checksum fails or `block_count` is outside 0..92. Reads
// max(block_count, 2) blocks of `image`.
int HasLiveChecksumError(const GameSaveImage* image, int block_count);
void DecodeLiveSaveBytes(std::uint32_t key, void* bytes, std::size_t count);
// Over the published directory: the mask of the temporary files erased, or
// 0x80 when an erase failed.
int DeleteLiveRedundantTemporaryFiles(int channel);
// Lists `port`'s directory into the published directory and fills the slot
// summaries; nonzero when a redundant temporary file could not be erased.
int ScanLiveSaveDirectory(int port);
// 0, or -1 when the file could not be created.
int CreateLiveSaveFile(int port, int file_number);
// `begin_port` nonzero restarts for that port; a CardReadiness value
// (GameFiles.hpp).
int AdvanceLiveCardReadiness(int begin_port);
// The same check with TITLE.PRG's own statics (22C.c:457 _memcardEventHandler).
int AdvanceLiveTitleCardReadiness(int begin_port);
// 0 when the incoming image is valid (and, when `apply`, applied); else 1.
int ValidateAndApplyLiveLoadedSave(int apply);
// `target_file` is zero-based.
void PackageLiveGameSave(int target_file);
// 0 while running, 1 when done, -1 when given up.
int ReadLiveSaveStep(int request);
int WriteLiveSaveStep(int request);
// kApplied includes committing the staged inventory and campaign.
[[nodiscard]] IntroSnapshotResult LoadLiveIntroSnapshotStep(int action);
void CancelLiveIntroSnapshot();
// The title's keystream, which also encodes the clear-game save.
std::uint32_t NextLiveTitleCipherBits(int bits);
void PackageLiveClearSave(int target_file);

// Opens the workspace with cleared images and summaries; the directory and
// the error offset carry over.
void ResetLiveCardWorkspace();
void CloseLiveCardWorkspace();
// Slot `slot`'s summary record, or null while closed or outside the slots.
VS::Save::CardFileInfoRecord* LiveCardSummary(int slot);
// Workspace image `index` (0 outgoing, 1 incoming, 2 stashed), or null.
std::byte* LiveCardWorkspaceImage(std::size_t index);
// Copies image `from` over image `to`; false while closed or out of range.
bool MoveLiveSaveImage(std::size_t to, std::size_t from);
// Decodes the summary record the outgoing image carries into slot `slot`;
// false while closed or outside the slots.
bool LoadLiveWrittenSummary(int slot);
void ClearLiveCardDirectory();
// The last card transfer's error offset.
std::int8_t LiveTransferErrorOffset();
}  // namespace VS::Save::MemoryCard
