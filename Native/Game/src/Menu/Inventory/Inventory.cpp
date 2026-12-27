#include "Menu/Inventory/Inventory.hpp"

#include <cstdint>
#include <vector>

#include "Menu/Framework/Program.hpp"

namespace VS::Menu::Inventory {
namespace {
// items1.h:20-21 start the slide at 0 when either program loads.
struct PreviewSlide {
  static constexpr Framework::ProgramSet kPrograms{
      Framework::MenuProgram::kMenu3, Framework::MenuProgram::kMenuB};
  // decomp: ashleyYOffset (src/MENU/items1.h:20)
  // decomp: ashleyRenderState (src/MENU/items1.h:21)
  Framework::AshleyPreviewState preview;
};
}  // namespace

Framework::AshleyPreviewState& AshleyPreview() {
  return Framework::ProgramState<PreviewSlide>().preview;
}

// decomp: secondaryTitleAnimationStep (src/MENU/items1.h:68)
std::uint8_t secondaryTitleAnimationStep;
// decomp: itemCategoryIconsAnimationStep (src/MENU/items1.h:69)
std::uint8_t itemCategoryIconsAnimationStep;
// decomp: statusCommandAnimationStep (src/MENU/items1.h:70)
std::uint8_t statusCommandAnimationStep;
// decomp: selectedItemCategoryIconOnTop (src/MENU/items1.h:71)
std::uint8_t selectedItemCategoryIconOnTop;
// decomp: exitToBattle (src/MENU/items1.h:72)
std::int32_t exitToBattle;
// decomp: secondaryTitleEnabled (src/MENU/toggleUi.h:1)
std::uint8_t secondaryTitleEnabled;
// decomp: itemCategoryIconsEnabled (src/MENU/toggleUi.h:2)
std::uint8_t itemCategoryIconsEnabled;
// decomp: statusCommandState (src/MENU/toggleUi.h:3)
std::uint8_t statusCommandState;

// decomp: miscActions (src/MENU/MENU3.PRG/16C.c:24)
std::vector<std::int32_t> miscActions;
// decomp: itemsText (src/MENU/MENU3.PRG/16C.c:28)
Framework::ItemText* itemsText;
// decomp: selectedItemRow (src/MENU/MENU3.PRG/16C.c:29)
std::int32_t selectedItemRow;
// decomp: state (src/MENU/MENU3.PRG/16C.c:30)
std::uint8_t equipListStep;
// decomp: menuRowCount (src/MENU/MENU3.PRG/16C.c:31)
std::int32_t menuRowCount;
// decomp: itemsFirstRow (src/MENU/MENU3.PRG/16C.c:32)
std::int32_t itemsFirstRow;
// decomp: equippedItem (src/MENU/MENU3.PRG/16C.c:33)
std::optional<Items::ItemHandle> equippedItem;
std::vector<std::optional<Items::ItemHandle>> equipmentChoices;
// decomp: menuTextTable (src/MENU/items0.h:120): filled from the disc
// (ModuleData.cpp).
// See text.inventory.* in the shared catalog.

}  // namespace VS::Menu::Inventory
