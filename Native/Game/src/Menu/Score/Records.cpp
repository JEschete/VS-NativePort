// Copied from the decomp by tools/port/copy_to_native.py; see each item's
// decomp line.
#include "Menu/Score/Records.hpp"

#include <cstdint>

// decomp: _miscInfo (_miscInfo@src/MENU/MENU9.PRG/238.c)
// contents: disc string table (ModuleData.cpp)
std::uint16_t VS::Menu::Score::miscInfo[VS::Menu::Score::kMiscInfoWords];

// decomp: _statDescriptions (_statDescriptions@src/MENU/MENU9.PRG/238.c)
// contents: disc string table (ModuleData.cpp)
std::uint16_t
    VS::Menu::Score::statDescriptions[VS::Menu::Score::kStatDescriptionWords];

// decomp: _statHeaders (_statHeaders@src/MENU/MENU9.PRG/238.c)
// contents: disc string table (ModuleData.cpp)
std::uint16_t VS::Menu::Score::statHeaders[VS::Menu::Score::kStatHeaderWords];

// decomp: _timeAttackDescriptions
// (_timeAttackDescriptions@src/MENU/MENU9.PRG/238.c)
// contents: disc string table (ModuleData.cpp)
std::uint16_t VS::Menu::Score::timeAttackDescriptions
    [VS::Menu::Score::kTimeAttackDescriptionWords];

// decomp: _timeAttacks (_timeAttacks@src/MENU/MENU9.PRG/238.c)
// contents: disc string table (ModuleData.cpp)
std::uint16_t VS::Menu::Score::timeAttacks[VS::Menu::Score::kTimeAttackWords];

// decomp: _titleDescriptions (_titleDescriptions@src/MENU/MENU9.PRG/238.c)
// contents: disc string table (ModuleData.cpp)
std::uint16_t
    VS::Menu::Score::titleDescriptions[VS::Menu::Score::kTitleDescriptionWords];

// decomp: _titleText (_titleText@src/MENU/MENU9.PRG/238.c)
// contents: disc string table (ModuleData.cpp)
std::uint16_t VS::Menu::Score::titleText[VS::Menu::Score::kTitleTextWords];
