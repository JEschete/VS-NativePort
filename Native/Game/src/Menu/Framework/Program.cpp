// Hand-maintained.
// The framework's store of program state (Program.hpp).
#include "Menu/Framework/Program.hpp"

#include <array>
#include <memory>
#include <optional>
#include <ranges>
#include <utility>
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

struct StoredState {
  std::unique_ptr<detail::ProgramStateSlot> slot;
  detail::ProgramStateSlot** cache = nullptr;
};

// Oldest first.
std::vector<StoredState> programStates;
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
ProgramStateSlot& AddProgramState(std::unique_ptr<ProgramStateSlot> slot,
                                  ProgramStateSlot** cache) {
  ProgramStateSlot& added = *slot;
  programStates.push_back({.slot = std::move(slot), .cache = cache});
  *cache = &added;
  return added;
}
}  // namespace detail

void EndProgramState(MenuProgram program) {
  // Taken out first: a release that uses another state of the program starts
  // a fresh instance, as the reloaded program would.
  std::vector<StoredState> kept;
  std::vector<StoredState> ending;
  for (StoredState& stored : programStates) {
    (stored.slot->Programs().Contains(program) ? ending : kept)
        .push_back(std::move(stored));
  }
  programStates = std::move(kept);
  for (StoredState& stored : std::views::reverse(ending)) {
    stored.slot->Release();
    *stored.cache = nullptr;
    stored.slot.reset();
  }
}
}  // namespace VS::Menu::Framework
