#pragma once
// TITLE.PRG's file screens: the screens' elements, flags and transfer
// progress. Their images are content (Title/TitleArt.hpp).
#include <cstddef>
#include <cstdint>

#include "Menu/Files.hpp"

namespace VS::Save {
struct CardFileInfoRecord;
}  // namespace VS::Save

namespace VS::Title {
// decomp: _backupMainSetting (_backupMainSetting@src/TITLE/TITLE.PRG/22C.c)
extern std::uint8_t savedMainMenuSetting;
// decomp: _containerDataEmpty (_containerDataEmpty@src/TITLE/TITLE.PRG/22C.c)
extern std::uint8_t isContainerDataEmpty;
// decomp: _dataNotSaved (_dataNotSaved@src/TITLE/TITLE.PRG/22C.c)
extern std::uint8_t hasUnsavedData;
// decomp: _fileMenuElements (_fileMenuElements@src/TITLE/TITLE.PRG/22C.c)
extern Menu::Files::Element fileMenuElements[Menu::Files::kElementCount];
// decomp: _fileMenuScreenFade (_fileMenuScreenFade@src/TITLE/TITLE.PRG/22C.c)
extern std::uint8_t fileMenuScreenFade;
// decomp: _filePreviousProgressCounter
// (_filePreviousProgressCounter@src/TITLE/TITLE.PRG/22C.c)
extern std::uint16_t previousTransferProgress;
// decomp: _fileProgressCounter (_fileProgressCounter@src/TITLE/TITLE.PRG/22C.c)
extern std::int32_t transferProgressCounter;
// decomp: _fileProgressPosition
// (_fileProgressPosition@src/TITLE/TITLE.PRG/22C.c)
extern std::uint16_t transferProgressPosition;
// decomp: _fileProgressTarget (_fileProgressTarget@src/TITLE/TITLE.PRG/22C.c)
extern std::uint16_t transferProgressTarget;
// decomp: _isSaving (_isSaving@src/TITLE/TITLE.PRG/22C.c)
extern std::uint8_t isSaving;
// decomp: _memoryCardMessage (_memoryCardMessage@src/TITLE/TITLE.PRG/22C.c)
extern char* memoryCardMessage;
// decomp: _saveFileInfo (_saveFileInfo@src/TITLE/TITLE.PRG/22C.c)
extern Save::CardFileInfoRecord* saveFileSummaries;
// decomp: _selectCursorColor (_selectCursorColor@src/TITLE/TITLE.PRG/22C.c)
extern std::uint8_t selectionCursorColor;
// decomp: _selectCursorXy (_selectCursorXy@src/TITLE/TITLE.PRG/22C.c)
extern std::int32_t selectionCursorPosition;
// decomp: _spmcimg (_spmcimg@src/TITLE/TITLE.PRG/22C.c)
extern char* memoryCardUiResource;
// decomp: _textTable (_textTable@src/TITLE/TITLE.PRG/22C.c)
extern std::uint16_t* saveMenuText;
}  // namespace VS::Title
