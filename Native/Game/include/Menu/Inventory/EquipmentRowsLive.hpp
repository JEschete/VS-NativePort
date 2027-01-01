#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstdint>
#include <span>

namespace VS::Menu::Framework {
struct Context;
}  // namespace VS::Menu::Framework

// Bindings from the equipment choice list and preview model reload
// (EquipmentRows.hpp) to MENU3.PRG's list globals (Inventory.hpp), the game
// heap, the menu rows, the controller, the equipment stat panel, the preview
// actor and the asset queue, keeping the original call shapes. A row count
// outside the list's capacity, a list text outside a live game heap payload,
// a cursor or scroll position outside the list, an accessory outside the
// bound armor table and a missing preview actor or Ashley model slot are
// refused with a throttled warning.
namespace VS::Menu::Inventory {
struct EquipmentRowSource;
struct EquipmentModelChoice;
bool ReplaceLiveFieldModel(int slot, const EquipmentModelChoice& choice);
bool ReplaceLiveFieldSequence(int category);
int ReloadLiveEquipmentChoice(const EquipmentModelChoice& choice);
// decomp: MENU3.PRG populateMenuRows (src/MENU/MENU3.PRG/16C.c:38; was
// _populateMenuRows). menu_text holds a name and a description string (or NULL)
// per row.
void LiveCreateEquipmentRows(std::span<const EquipmentRowSource> rows);
// LiveCreateEquipmentRows on a screen's framework context.
void CreateOwnedEquipmentRows(Framework::Context& framework,
                              std::span<const EquipmentRowSource> rows);
// decomp: MENU3.PRG getSelectedItemRow (src/MENU/MENU3.PRG/16C.c:100; was
// _getSelectedItemRow).
int LiveSelectedEquipmentRow();
// decomp: MENU3.PRG processEquipSubMenu (src/MENU/MENU3.PRG/16C.c:107; was
// _processEquipSubMenu).
void UpdateLiveEquipmentChoices(int has_sfx);
void UpdateOwnedEquipmentChoices(Framework::Context& framework, int has_sfx);
// decomp: MENU3.PRG populateUiAccessory (src/MENU/MENU3.PRG/16C.c:306; was
// _populateUiAccessory).
void SetLiveAccessoryPreviewStats(int accessory_id);
// decomp: MENU3.PRG loadObjectData (src/MENU/MENU3.PRG/68C4.c:13; was
// _loadObjectData). A refusal returns 0, as a finished reload does, so the
// caller stops waiting.
int ReloadLiveEquipmentModels(int category, int wep_id, int material);
// decomp: MENU3.PRG func_80109320 (src/MENU/MENU3.PRG/68C4.c:90). Returns 1 for
// a two-handed weapon category.
int LiveIsTwoHandedWeapon(int category);
// decomp: MENU3.PRG populateDataSlot (src/MENU/MENU3.PRG/68C4.c:103; was
// _populateDataSlot).
void QueueLiveEquipmentModel(int wep_id, int material);
// Refusals logged since start-up.
[[nodiscard]] std::uint64_t LiveEquipmentRowsRefusalCount();
}  // namespace VS::Menu::Inventory
