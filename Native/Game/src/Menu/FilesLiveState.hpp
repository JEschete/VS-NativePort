#pragma once
// Hand-maintained (tools/port/owned.csv).
// Shared overlay assets and compatibility state for file-screen callers that
// have not moved to an owned Files::State yet. FilesLive.cpp defines them;
// MENU7's per-screen state keeps its mutable message, cursor, unsaved flag and
// progress counter without using these globals.

#include <cstdint>
#include <optional>

#include "Content/CardText.hpp"
#include "Legacy/Psx.hpp"

namespace VS::Menu::Files {
// decomp: containerStrings (MENU/MENU7.PRG src/MENU/MENU7.PRG/260.c:470; was
// _containerStrings): halfword offsets, then the strings; ModuleData.cpp fills
// it from the disc string table.
// decomp: _dataNotSaved (MENU/MENU7.PRG 260.c)
extern char dataNotSaved;
// decomp: _fileProgressCounter (MENU/MENU7.PRG 260.c)
extern int fileProgressCounter;
// decomp: _memoryCardMessage (MENU/MENU7.PRG 260.c): the text table's
// message, the native file menu's footer, or null.
extern std::optional<std::uint16_t> memoryCardMessage;
// decomp: _selectCursorXy (MENU/MENU7.PRG 260.c)
extern int selectCursorXy;
// decomp: _textTable (MENU/MENU7.PRG 260.c): MCMAN.BIN's text once the menu
// resources load.
extern const Content::CardMessages* dataMessages;
// decomp: _frameBuf (TITLE/TITLE.PRG 22C.c)
extern char frameBuf;
}  // namespace VS::Menu::Files
