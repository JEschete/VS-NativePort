#pragma once

#include <cstdint>

namespace VS::Menu::Framework {
struct Context;
}  // namespace VS::Menu::Framework

// Binds the container list transfer (ContainerListTransfer.hpp) to MENUD's
// variables, the menu framework and the container helpers in the shapes the
// copied callers use. An invalid input is refused with a throttled warning
// on the "menu.container" channel and the entry returns 0.
namespace VS::Menu::container {
// BuildWeaponRow and BuildShieldRow in ContainerListTransfer.hpp serve the
// typed container workspace directly.
// decomp: setWeaponUi (src/MENU/MENUD.PRG/234.c:811; was _setWeaponUi),
// 801041E0.
// decomp: setShieldUi (src/MENU/MENUD.PRG/234.c:821; was _setShieldUi),
// 8010425C.

// decomp: func_80107490 (src/MENU/MENUD.PRG/234.c:2394), 80107490.
int LiveUpdateItemList(int transfer_direction_selection);
// decomp: func_801089BC (src/MENU/MENUD.PRG/234.c:3040), 801089BC.
int LiveUpdateTransferDirection(int initialize_direction_menu);
// decomp: vs_menuD_exec (src/MENU/MENUD.PRG/234.c:3133), 80108C6C.
int LiveUpdateScreen(std::uint8_t* screen_step);
struct TransferScreenState;
// The menu framework's transfer screen: one step of `screen_step` on the
// screen state it owns instead of the module's statics, running on the
// framework's context.
int LiveUpdateOwnedScreen(Framework::Context& framework,
                          std::uint8_t& screen_step,
                          TransferScreenState& owned);
// Calls the entries above have refused so far.
[[nodiscard]] std::uint64_t RefusedLiveContainerTransferCount();
}  // namespace VS::Menu::container
