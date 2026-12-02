#pragma once
// Hand-maintained (tools/port/owned.csv).
// The menu framework's session: the typed State (Framework.hpp) the main menu,
// its submenus, the battle flow and the diagnostics read and write, the list
// rows and overlay read its host keeps, and the presentation workspace it lends
// the screens (the menu table, the string buffer, the row types and the
// background stay where their allocations put them), the remembered
// cursors and the container save submenu's session.

#include <cstddef>
#include <cstdint>
#include <span>

#include "Items/ItemRecords.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Container/Storage.hpp"
#include "Menu/Framework/Framework.hpp"

namespace VS::Content {
struct DiscQueueSlot;
}  // namespace VS::Content

namespace VS::Menu {
// decomp: D_800EB9CE (BATTLE/BATTLE.PRG src/BATTLE/BATTLE.PRG/5BF94.c:361)
extern char textBoxBufferIndex;
// decomp: D_800F4CD0 (BATTLE/BATTLE.PRG src/BATTLE/BATTLE.PRG/5BF94.c:420)
inline constexpr int kTextBoxOrderingTableCount = 102;
extern std::uint32_t textBoxOrderingTables[kTextBoxOrderingTableCount];
}  // namespace VS::Menu

namespace VS::Menu::Framework {
// The session's framework variables. The Live entries run the framework on
// them; the menu hosts, the battle flow and the diagnostics read and write
// them here.
[[nodiscard]] State& SessionState();

// A list the host allocated or adopted, and its entry count.
struct TrackedItems {
  ItemText* items = nullptr;
  std::size_t count = 0;
};
// The main menu's list rows (MAINMENU.PRG _itemsText).
[[nodiscard]] TrackedItems& SessionItemRows();

// The menu overlay read in flight, or null.
[[nodiscard]] VS::Content::DiscQueueSlot*& MenuOverlayRequest();

// The loot the loot menu shows; the State keeps them as opaque ids.
[[nodiscard]] VS::Items::LootListNode* SessionLootLists();
[[nodiscard]] VS::Items::BattleLoot* SessionLootEntry();
void SetSessionLootLists(VS::Items::LootListNode* lists);
void SetSessionLootEntry(VS::Items::BattleLoot* entry);

// The session's presentation workspace: the menu table, string buffer and row
// types the framework Host lends every screen (Host::Rows, Strings and
// RowTypes), and the unpacked menu background. The live host points the first
// three into one high-end block it allocates when a menu opens (the forty rows,
// then the strings, then the row types) and the background into a block of its
// own; releasing or forgetting a block empties every view of it.
struct Workspace {
  // decomp: vs_battle_menuItems (BATTLE/BATTLE.PRG
  // src/BATTLE/BATTLE.PRG/battleUi.h:277): the forty rows of the workspace
  // block, or null with no workspace.
  std::span<MenuRow> rows;
  // decomp: vs_battle_stringBuf (BATTLE/BATTLE.PRG
  // src/BATTLE/BATTLE.PRG/battleUi.h:296)
  std::span<char> strings;
  // decomp: vs_battle_rowTypeBuf (BATTLE/BATTLE.PRG
  // src/BATTLE/BATTLE.PRG/battleUi.h:294)
  std::span<std::int32_t> row_types;
  // decomp: menuBgUnpackedBuf (BATTLE/BATTLE.PRG
  // src/BATTLE/BATTLE.PRG/5BF94.c:363; was _menuBgUnpackedBuf)
  std::span<std::uint32_t> background;
};
[[nodiscard]] Workspace& SessionWorkspace();

// The remembered menu cursors, item categories and selected equipment. They
// last the whole session: no menu program's reload resets them.
// decomp: D_800F4EE8 (BATTLE/BATTLE.PRG src/BATTLE/BATTLE.PRG/battleUi.h:301)
[[nodiscard]] MenuMemory& SessionMenuMemory();

// The container save submenu's session. BeginSession fills both fields and
// EndSession frees the storage and empties the pointer.
struct ContainerSession {
  // decomp: vs_mainMenu_containerEmptyBackup (MENU/MAINMENU.PRG
  // src/MENU/MAINMENU.PRG/58EC.c:59). The container save submenu keeps the
  // "container empty" setting here for the session and restores it on exit
  // (MENU7.PRG src/MENU/MENU7.PRG/260.c:710, 876).
  char empty_backup = 0;
  // decomp: vs_menu_inventoryStorage (MENU/MAINMENU.PRG
  // src/MENU/MAINMENU.PRG/C48.c:44). The container session's heap storage: the
  // inventory snapshot restored on exit and the container copies the transfer
  // screens edit (MENU7.PRG src/MENU/MENU7.PRG/260.c:711-901, MENUD.PRG
  // 234.c:266-599); null outside the session.
  VS::Menu::container::InventoryStorage* storage = nullptr;
};
[[nodiscard]] ContainerSession& SessionContainer();
}  // namespace VS::Menu::Framework
