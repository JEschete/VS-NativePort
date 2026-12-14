// MENU5.PRG's area map state and tables.
#include "Menu/Map.hpp"

#include <cstdint>

#include "Menu/Framework/Program.hpp"
#include "Menu/MapDrawing.hpp"
#include "Menu/MapLoading.hpp"
#include "Menu/MapMarkers.hpp"

namespace VS::Menu::map {
namespace {
struct MapProgramState {
  static constexpr Framework::ProgramSet kPrograms{
      Framework::MenuProgram::kMenu5};
  AreaMapState map;
};
}  // namespace

// decomp: mapNames (src/MENU/MENU5.PRG/4D8.c:421); contents: the module image
// (ModuleData.cpp).
std::uint16_t mapNames[kMapNameWords];
// decomp: connectingMaps (src/MENU/MENU5.PRG/4D8.c:902); contents: the module
// image (ModuleData.cpp).
std::uint16_t connectingMaps[kConnectingMapWords];
// decomp: doors (src/MENU/MENU5.PRG/4D8.c:905); contents: the module image
// (ModuleData.cpp).
std::uint16_t doors[kDoorNameWords];

AreaMapState& AreaMap() {
  return Framework::ProgramState<MapProgramState>().map;
}
}  // namespace VS::Menu::map
