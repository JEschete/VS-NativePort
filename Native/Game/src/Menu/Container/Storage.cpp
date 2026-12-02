// Copied from the decomp by tools/port/copy_to_native.py; see each item's
// decomp line.
#include "Menu/Container/Storage.hpp"

#include <cstdint>

#include "Items/ContainerIndexing.hpp"
#include "Menu/Framework/Program.hpp"

// decomp: D_80109A82 (D_80109A82@src/MENU/MENUD.PRG/234.c)
std::uint16_t VS::Menu::container::transferredMiscCount;

namespace VS::Menu::container {
namespace {
// decomp: containerItemCapacities
// (containerItemCapacities@src/MENU/MENUD.PRG/234.c)
struct CapacityState {
  static constexpr Framework::ProgramSet kPrograms{
      Framework::MenuProgram::kMenuD};
  Items::ContainerCapacities capacities = Items::kContainerCapacities;
};
}  // namespace

Items::ContainerCapacities& ContainerItemCapacities() {
  return Framework::ProgramState<CapacityState>().capacities;
}
}  // namespace VS::Menu::container
