// MENU5.PRG's area map state and tables.
#include "Menu/Map.hpp"

#include <cstdint>

#include "Content/DiscLayout.hpp"
#include "Content/DiscQueue.hpp"
#include "Field/MinimapScene.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/MapDrawing.hpp"
#include "Menu/MapLoading.hpp"
#include "Menu/MapMarkers.hpp"

using VS::Content::disc::LocateAs;

namespace VS::Menu::map {
namespace {
struct MapProgramState {
  static constexpr Framework::ProgramSet kPrograms{
      Framework::MenuProgram::kMenu5};
  AreaMapState map;
};
}  // namespace

// decomp: sceneArmFiles (src/MENU/MENU5.PRG/4D8.c:380)
const VS::Content::DiscFile kSceneArmFiles[kSceneCount] = {
    LocateAs<VS::Content::DiscFile>("SMALL/DUMMY.ARM"),
    LocateAs<VS::Content::DiscFile>("SMALL/SCEN001.ARM"),
    LocateAs<VS::Content::DiscFile>("SMALL/SCEN002.ARM"),
    LocateAs<VS::Content::DiscFile>("SMALL/SCEN003.ARM"),
    LocateAs<VS::Content::DiscFile>("SMALL/SCEN004.ARM"),
    LocateAs<VS::Content::DiscFile>("SMALL/SCEN005.ARM"),
    LocateAs<VS::Content::DiscFile>("SMALL/SCEN006.ARM"),
    LocateAs<VS::Content::DiscFile>("SMALL/SCEN007.ARM"),
    LocateAs<VS::Content::DiscFile>("SMALL/SCEN008.ARM"),
    LocateAs<VS::Content::DiscFile>("SMALL/SCEN009.ARM"),
    LocateAs<VS::Content::DiscFile>("SMALL/SCEN010.ARM"),
    LocateAs<VS::Content::DiscFile>("SMALL/SCEN011.ARM"),
    LocateAs<VS::Content::DiscFile>("SMALL/SCEN012.ARM"),
    LocateAs<VS::Content::DiscFile>("SMALL/SCEN013.ARM"),
    LocateAs<VS::Content::DiscFile>("SMALL/SCEN014.ARM"),
    LocateAs<VS::Content::DiscFile>("SMALL/SCEN015.ARM"),
    LocateAs<VS::Content::DiscFile>("SMALL/SCEN016.ARM"),
    LocateAs<VS::Content::DiscFile>("SMALL/SCEN017.ARM"),
    LocateAs<VS::Content::DiscFile>("SMALL/SCEN018.ARM"),
    LocateAs<VS::Content::DiscFile>("SMALL/SCEN019.ARM"),
    LocateAs<VS::Content::DiscFile>("SMALL/SCEN020.ARM"),
    LocateAs<VS::Content::DiscFile>("SMALL/SCEN021.ARM"),
    LocateAs<VS::Content::DiscFile>("SMALL/SCEN022.ARM"),
    LocateAs<VS::Content::DiscFile>("SMALL/SCEN023.ARM"),
    LocateAs<VS::Content::DiscFile>("SMALL/SCEN024.ARM"),
    LocateAs<VS::Content::DiscFile>("SMALL/SCEN025.ARM"),
    LocateAs<VS::Content::DiscFile>("SMALL/SCEN026.ARM"),
    LocateAs<VS::Content::DiscFile>("SMALL/SCEN027.ARM"),
    LocateAs<VS::Content::DiscFile>("SMALL/SCEN028.ARM"),
    LocateAs<VS::Content::DiscFile>("SMALL/SCEN029.ARM"),
    LocateAs<VS::Content::DiscFile>("SMALL/SCEN030.ARM"),
    LocateAs<VS::Content::DiscFile>("SMALL/SCEN031.ARM"),
};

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
