#include "Menu/Status/ActorStatus.hpp"

#include <cstdint>

#include "Menu/Framework/Program.hpp"

namespace VS::Menu::Status {  // NOLINT(readability-identifier-naming)
namespace {
struct ScreenProgramState {
  static constexpr Framework::ProgramSet kPrograms{
      Framework::MenuProgram::kMenu4};
  StatusScreenState screen;
};
}  // namespace

// decomp: statusStrings (src/MENU/MENU4.PRG/120.c:25): filled from the disc
// (ModuleData.cpp).
// See Content/StatusText.hpp for the catalog roles.

StatusScreenState& StatusScreen() {
  return Framework::ProgramState<ScreenProgramState>().screen;
}
}  // namespace VS::Menu::Status
