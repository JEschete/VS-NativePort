# Menu text roles

Part of [shared text authoring](TEXT.md#52-shared-catalog-ownership-and-encyclopedia-text)
([#500](https://github.com/JEschete/VS-NativePort/issues/500)). Run
`VS.Extract menu-text <datadir>` without `--force` to add newly supported roles
without replacing existing edits. The [section map](../../Native/Tools/Extract/include/Extract/IndexedText.hpp)
describes original import and offline reconstruction, not limits on authored text.

## Score

`text.menu.score.choice.*` names the four `UpdateTopMenu` pages.
Keep `reserved` blank: there is no fifth page. [Score records](../../Native/Content/include/Content/ScoreText.hpp)
pair `text.score.{title,stat,trial}.*` names with `.help`. Preserve leading spaces
when editing. `locked` IDs are separate from unlocked records and from bestiary text.
The record lists render these IDs directly; statistics share space with the numeric
value but keep independent scrolling per heading. See [rank labels](ENDING_RESULTS.md).

## Setup

[Setup](../../Native/Content/include/Content/SetupText.hpp) imports all of `MENU12.BIN`
as `text.setup.*`. `attach.weapon.slots` and `attach.shield.slots` take `{value:slot-count}`
from the selected equipment row. Keep the two reserved fields blank. `repair.complete`
waits for input; its arrow belongs to the view. No part of Setup's catalog comes from
the shared ITEMNAME/ITEMHELP request.

## Inventory and loot

[Inventory and loot roles](../../Native/Content/include/Content/InventoryText.hpp)
come from MENU3 and MENUB. `UpdateItemList` selects independent `text.inventory.*`
and `text.loot.*` labels and help for the same categories and Manage rows. Equipment
slot hints follow `UpdateEquipmentMenu`. Keep labels on one line and reserved
entries empty. Action help belongs to the action list, not the underlying inventory.

The [shared equipment roles](ITEM_DEFINITIONS.md) are independent of the menu
programs. `PopulateActions` and `AddOptionalRows` select `text.equipment.item.*`
and separate discard restrictions. `SortStats` and `Criteria` select paired
`text.equipment.sort.*` labels and `.help`; attack and defense keys are distinct.
Keep action and choice labels single-line. `discard.quantity` asks for a count;
the subsequent Yes/No choice uses `discard.ask`, not `discard.all`.

`text.loot.leave.protected`, `text.loot.disassemble.confirm` and
`text.loot.organize.confirm` each take `{value:item}` once, anywhere in the
message. The name comes from the staged definition or the individual weapon;
its palette does not affect the rest of the message. Keep choice prompts within
two lines. The protected-item and empty-chest messages wait for a button;
the view reserves the arrow and grows up to fourteen text rows.
Failure to present a confirmation cannot authorize
discard, disassembly or consolidation.

## Options and Rename

The [MENU8 roles](../../Native/Content/include/Content/SettingsText.hpp) are
separate `menu-options` and `menu-rename` contributions. `text.options.*` pairs
each setting or value with its `.help`. `OpenSettingsRows` shows nine settings;
the disabled puzzle row uses `puzzle-mode.disabled.help`. Default/reset entries
are preserved but not selectable. On/off variants are independent per setting.

`text.rename.keyboard` is the editable grid used for both drawing and typing.
Keep nine newline-separated rows of fourteen base-font glyphs, including
selectable spaces. Named symbols such as `{music}` and doubled literal braces
each occupy one cell. Commands fit eight fixed columns; confirmation choices
use scrolling labels. `text.rename.confirm` takes `{value:item}` once, the
proposed instance name. Its palette is independent of the surrounding sentence.
The five opening reserved fields stay empty. The grid does not change the
separate player weapon-name storage contract.

## Storage and transfers

[Container roles](../../Native/Content/include/Content/ContainerText.hpp) separate
the file picker's `text.storage.*` (MENU7) from `text.transfer.*` (MENUD).
The former asks whether to open storage and whether to save changes. Answering
No to the latter restores the original inventory. Both prompts use the storage
choices, not the transfer choices.

`UpdateTransferDirection` selects Remove or Store. `UpdateItemList` chooses
the category, pending list, per-item action and restriction help for that
direction; `UpdateTransferConfirmation` selects the matching confirmation at
row creation. Keep `reserved.before-restrictions` empty and headings, choices,
category and action labels on one line. Discard, sort and parent search share
the same native IDs as inventory.

## Break Arts

[MENU1 roles](../../Native/Content/include/Content/BreakArtText.hpp) use
`text.break-arts.category.<weapon>` with separate `.help` and `.locked`
records. The ten categories follow equipment order, with bare hands last.
`text.break-arts.view` and `.view.help` belong to the navigation row,
not a fifth art. Edit `text.break-arts.<learning-slug>.help` for the
description of a [learning tier](GAMEPLAY_CATALOGS.md#44-native-learning-requirements-499).
The actual action name stays with its action definition, so an authored
replacement can change the name without changing that tier's identity.

## Battle Abilities

[MENU2 roles](../../Native/Content/include/Content/AbilityText.hpp) follow the
chain and defense action orders. `text.ability.<action-slug>.help` belongs
to the action's original slot even when earlier actions are locked. The
assignment list supplies the 16-pixel button inset. Locked category messages
are centered by the view. The original absent-chain view omits its first
glyph, not the first byte of a Unicode character.

Learning choices have their own `text.ability.unlock.*` titles. `break-art`
takes `{value:weapon}` and `{value:action}` once each; `learned` takes only
`{value:action}`. Both accept reordered arguments and keep the action's own
symbols. The two question-mark placeholders are independent. `unknown-action`
is the existing reward help for actions with no mapped description; the one
before `select` is not a reward choice.

## Magic and teleportation

[MENU0 roles](../../Native/Content/include/Content/MagicText.hpp) use
`text.magic.<school>` with `.help` and `.locked` for each school. The four
spell lists in G00201-G00204 determine the order of the spell `.help` fields
before filtering by learned state. Warlock labels name the group, independently
of its numbered ranks. The other schools use the [action name](GAMEPLAY_CATALOGS.md)
directly. Only offline action export counts bytes; neither the list nor player
inspection uses an encoded name.

`text.teleport.<location>` and its `.help` match the `room_id` of each
[original save point](../../Native/Game/src/Menu/MagicCosts.cpp) to
`field-locations.csv`, before destination packing. A disabled save point
uses `text.teleport.disabled.help`. The last thirteen destination words are
zero. Their independent `placeholder.destination-36` through `-48` pairs
retain the visible fragments, not invented destinations. Only import and
reconstruction handle the ignored F6 EF pairs in these records.

## Map

[MENU5 roles](../../Native/Content/include/Content/MapText.hpp) name the
chooser and heading `text.map.area.<area-slug>` and the connection label
`text.map.exit.<area-slug>`. Both follow the scene identities in
`areas\<slug>.json`. Unvisited destinations use `text.map.exit.unvisited`.
`text.map.paling.caption` is the separate warning over the distorted map,
not the area title. Change individual room names in the area definitions.

`text.map.door.*` labels follow `DrawDoorStateMarker`'s door state, **not**
the inventory slot. Keys and sigils are named directly. A repeated latch,
Rood Inverse, one-way or unknown label names a room with that marker in its
area file; a shared state may label more than one room. The two one-way
markers in Bandit's Hollow are distinguished by their model X coordinates
(96 and 110). Reserved states and unused areas retain distinct empty entries.
