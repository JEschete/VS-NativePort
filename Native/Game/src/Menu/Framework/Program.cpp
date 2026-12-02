// Hand-maintained.
// The framework's store of program state (Program.hpp).
#include "Menu/Framework/Program.hpp"

#include <array>
#include <optional>
#include <ranges>
#include <vector>

#include "Content/DiscLayout.hpp"

namespace VS::Menu::Framework {
namespace {
using VS::Content::disc::Locate;

struct ProgramFile {
  int lba = 0;
  MenuProgram program = MenuProgram::kMainMenu;
};

constexpr std::array kProgramFiles = {
    ProgramFile{.lba = Locate("MENU/MAINMENU.PRG").lba,
                .program = MenuProgram::kMainMenu},
    ProgramFile{.lba = Locate("MENU/MENU0.PRG").lba,
                .program = MenuProgram::kMenu0},
    ProgramFile{.lba = Locate("MENU/MENU1.PRG").lba,
                .program = MenuProgram::kMenu1},
    ProgramFile{.lba = Locate("MENU/MENU2.PRG").lba,
                .program = MenuProgram::kMenu2},
    ProgramFile{.lba = Locate("MENU/MENU3.PRG").lba,
                .program = MenuProgram::kMenu3},
    ProgramFile{.lba = Locate("MENU/MENU4.PRG").lba,
                .program = MenuProgram::kMenu4},
    ProgramFile{.lba = Locate("MENU/MENU5.PRG").lba,
                .program = MenuProgram::kMenu5},
    ProgramFile{.lba = Locate("MENU/MENU7.PRG").lba,
                .program = MenuProgram::kMenu7},
    ProgramFile{.lba = Locate("MENU/MENU8.PRG").lba,
                .program = MenuProgram::kMenu8},
    ProgramFile{.lba = Locate("MENU/MENU9.PRG").lba,
                .program = MenuProgram::kMenu9},
    ProgramFile{.lba = Locate("MENU/MENUA.PRG").lba,
                .program = MenuProgram::kMenuA},
    ProgramFile{.lba = Locate("MENU/MENUB.PRG").lba,
                .program = MenuProgram::kMenuB},
    ProgramFile{.lba = Locate("MENU/MENUC.PRG").lba,
                .program = MenuProgram::kMenuC},
    ProgramFile{.lba = Locate("MENU/MENUD.PRG").lba,
                .program = MenuProgram::kMenuD},
    ProgramFile{.lba = Locate("MENU/MENUE.PRG").lba,
                .program = MenuProgram::kMenuE},
    ProgramFile{.lba = Locate("MENU/MENUF.PRG").lba,
                .program = MenuProgram::kMenuF},
};

// Oldest first.
std::vector<detail::ProgramStateSlot*>& ProgramStates() {
  static std::vector<detail::ProgramStateSlot*> states;
  return states;
}
}  // namespace

std::optional<MenuProgram> ProgramAt(int lba) {
  for (const ProgramFile& file : kProgramFiles) {
    if (file.lba == lba) {
      return file.program;
    }
  }
  return std::nullopt;
}

namespace detail {
ProgramStateSlot::ProgramStateSlot(ProgramSet programs) : programs_(programs) {
  ProgramStates().push_back(this);
}
}  // namespace detail

void EndProgramState(MenuProgram program) {
  // Every release runs before any state restarts, so a release still sees the
  // program's other state as the program left it.
  std::vector<detail::ProgramStateSlot*> ending;
  for (detail::ProgramStateSlot* slot : ProgramStates()) {
    if (slot->Programs().Contains(program)) {
      ending.push_back(slot);
    }
  }
  for (detail::ProgramStateSlot* slot : std::views::reverse(ending)) {
    slot->Release();
  }
  // A state a release entered first restarts with the rest.
  for (detail::ProgramStateSlot* slot : ProgramStates()) {
    if (slot->Programs().Contains(program)) {
      slot->Restart();
    }
  }
}
}  // namespace VS::Menu::Framework
