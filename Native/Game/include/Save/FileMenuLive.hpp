#pragma once
// Hand-maintained (tools/port/owned.csv).

// Binding from the MENU7 data screen's and TITLE screen's menu globals, the
// controller and the native save files to the typed file pickers
// (FileMenu.cpp). Each runs one frame over the pressed (Circle/Cross) and
// repeated (Up/Down) buttons and returns the original tri-state: 0 while
// running, 1 once finished and -1 when left. Boot transitions remain in the
// original callers after these frames return.
#include <array>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "Save/FileMenu.hpp"
#include "Save/NativeFilePresentation.hpp"
#include "Save/NativeFileText.hpp"
#include "Save/NativeFiles.hpp"

namespace VS::Menu::Files {
struct State;
}

namespace VS::Game::Save {

struct LiveFilePreview {
  FileInfo file;
  NativeFileSummary summary;
};

// Per-screen session, preview cache and selection for a live file picker.
struct FileMenuLiveResources {
  Menu::Files::FileMenuSession session;
  std::array<FileInfo, Menu::Files::kFileRows> files{};
  std::array<NativeFileSummary, Menu::Files::kFileRows> summaries{};
  std::array<std::unique_ptr<LiveFilePreview>, Menu::Files::kFileSlotCount>
      previews{};
  std::optional<FileInfo> confirmed;
  std::string status_id;
  NativeFileTextResources text;
  Menu::Files::State* files_state = nullptr;
};

}  // namespace VS::Game::Save

namespace VS::Menu {
int UpdateLiveDataSaveMenu(int init_state);
int UpdateLiveDataSaveMenu(int init_state,
                           VS::Game::Save::FileMenuLiveResources& resources);
int UpdateLiveDataLoadMenu(int init_fadeout);
int UpdateLiveDataLoadMenu(int init_fadeout,
                           VS::Game::Save::FileMenuLiveResources& resources);
int UpdateLiveLoadMenu(int init_fadeout);
int UpdateLiveLoadMenu(int init_fadeout,
                       VS::Game::Save::FileMenuLiveResources& resources);
int UpdateLiveSaveMenu(int init_state);
int UpdateLiveSaveMenu(int init_state,
                       VS::Game::Save::FileMenuLiveResources& resources);
// Owned session selection, empty after exit/reset. No encoded footer buffer.
[[nodiscard]] std::string_view LiveFileMenuStatusId();
}  // namespace VS::Menu
