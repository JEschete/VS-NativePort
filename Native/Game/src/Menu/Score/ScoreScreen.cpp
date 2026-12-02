// Copied from the decomp by tools/port/copy_to_native.py; see each item's
// decomp line.
#include "Menu/Score/ScoreScreen.hpp"

#include <cstdint>

#include "Menu/Framework/Program.hpp"

namespace VS::Menu::Score {
namespace {
struct ScoreProgramState {
  static constexpr Framework::ProgramSet kPrograms{
      Framework::MenuProgram::kMenu9};
  ScoreScreenState screen;
};
}  // namespace

ScoreScreenState& ScoreScreen() {
  return Framework::ProgramState<ScoreProgramState>().screen;
}
}  // namespace VS::Menu::Score

// decomp: _menuText (_menuText@src/MENU/MENU9.PRG/238.c)
// contents: disc string table (ModuleData.cpp)
std::uint16_t VS::Menu::Score::menuText[VS::Menu::Score::kMenuTextWords];

// decomp: _rankText (_rankText@src/MENU/MENU9.PRG/238.c)
// contents: disc string table (ModuleData.cpp)
std::uint16_t VS::Menu::Score::rankText[VS::Menu::Score::kRankTextWords];
