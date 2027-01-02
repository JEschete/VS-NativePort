#pragma once

#include <filesystem>
#include <string_view>

#include "Boot/Session.hpp"
#include "Items/InventoryModel.hpp"

namespace VS::Game::Save {

struct FileMenuLiveResources;

void ConfigureDirectory(std::filesystem::path root);
void ResetFileMenuSession();
void ResetFileMenuSession(FileMenuLiveResources& resources);
void ShutdownFileMenus();
[[nodiscard]] bool EnabledSavePoint();

enum class QuickResult { kWaiting, kClosed, kResume };
struct QuickPrompt {
  std::string_view message;
  bool confirming = false;
  bool yes = false;
  bool load = false;
};
[[nodiscard]] QuickPrompt CurrentQuickPrompt();
void BeginQuickFile(bool save);
[[nodiscard]] QuickResult UpdateQuickFile(bool eligible);
void CancelQuickFile();

// Runs one frame of the container-file picker; init begins it. Returns 0
// while open, 1 once a file is selected and -1 when cancelled.
int SelectContainer(int init);
int SelectContainer(int init, FileMenuLiveResources& resources);
// 1 when native saves exist (or cannot be read), so TITLE focuses Continue.
int InitialTitleSelection();
// Draws the active native file screen when it belongs to the title (true) or
// the in-game (false) menu.
void DrawFileOverlay(bool title);
void DrawFileOverlay(FileMenuLiveResources& resources, bool title);
// The selected file's container storage; aborts without a selection.
[[nodiscard]] VS::Items::InventoryModel& ContainerInventory();
void ReleaseContainer();
// A successful write retires rollback; reset/shutdown cancel an unfinished
// owned chest session and clear all borrowed presentation bindings.
void AcceptContainerChanges();
void CancelContainerSession();
// TITLE stages the clear save its session offered after the ending committed
// the clear. Reset/return to title/shutdown release the owned staging copy.
void StageClearGame(const VS::Boot::ClearSaveOffer& offer);

}  // namespace VS::Game::Save
