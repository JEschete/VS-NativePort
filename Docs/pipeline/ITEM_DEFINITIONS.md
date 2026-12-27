# Asset Pipeline: item definitions

[Asset pipeline index](../ASSET_PIPELINE.md)

### 4.12 Native item identities (#499)

`VS.Extract items <datadir>` (also part of `tables`) imports `MENU\ITEMNAME.BIN` and
the item-specific descriptions from `MENU\ITEMHELP.BIN` into
`catalogs\items\items.csv`, its schema and `catalogs\items\import\items.json`.
Version 6 adds blade and shield model references alongside text and consumable actions.

| Column | Contract |
|---|---|
| `id` | Unique semantic definition identity. Native inventories and saves retain this string, not the import number. |
| `legacy_id` | Optional original ITEMNAME/inventory number. Leave the cell empty for a native-only definition. A supplied value must be unique, nonzero, within the original domain and consistent with `kind`. |
| `kind` | Named item kind, independent of whether an import number exists. Unknown kinds are refused. |
| `name` | Native text ID in `text.catalog.en`. Nonempty references must resolve after text layers are merged; an empty value explicitly retains an identity-only definition. |
| `use_action` | An `actions.csv` ID for a consumable or grimoire. Leave empty for no action. In a layer, `none` clears an existing binding. Other kinds cannot bind use actions. |
| `help` | Native text ID for the item-specific description. Empty means no item-specific help; `none` clears a layered binding. Shared stat and category templates are separate. |
| `model` | Registered `weapon-models` ID for a blade or shield. Its material selects the named palette variant. Other kinds cannot specify a model. |
| `display_name` | Informational label only. It is not a runtime name or an implicit presentation alias. |

Multiple native definitions may have no import number. They do not share a
fabricated zero record, and native catalog references remain bound to their
issuing catalog. Original numeric lookup remains an explicit compatibility
mapping; absent or out-of-domain numbers resolve to no definition.

[Workshop results](WORKSHOP_RECIPES.md) refer to these same identities. A native-only
result needs neither an item import number nor a workshop record number. Crafting
properties belong to the recipe; names, help and equipment appearance belong to the item.

The existing `catalog-layers.json` compiler merges definitions by ID and validates
the resulting catalog before publishing its SQLite cache. A layer can add, for
example:

```csv
id,kind,name,help,model,_op
blade.practice-knife,blade,text.item.blade.practice-knife.name,text.item.blade.practice-knife.help,model.weapon.battle-knife,add
shield.practice-buckler,shield,text.item.shield.practice-buckler.name,,model.weapon.buckler,add
```

The layer must also supply these IDs in its `text\strings.en.json` overlay.
Imported IDs follow `text.item.<original semantic definition ID>.name` and `.help`;
renaming an authored definition does not silently rename its imported text.
Names preserve native spacing markup rather than the informational label's
normalization. Native text and catalog references have no 24-byte record limit.

Leaving the weapon editor blank takes the blade's current `name`, not its
import number. Cancel change preserves an existing instance name; a new unnamed
assembly defaults to the blade. Only the editable instance is limited to 20
columns and 24 bytes including the terminator. Spacing occupies one column and
two bytes. Palette changes are label styling, not player input. An unavailable,
blank or unrepresentable default returns to editing without storing a partial name.

Unforced conversion upgrades registered versions 1-5, preserving existing
cells, row/column order, labels and authored references. The importer fills a missing `use_action`
column from original aliases and the action catalog, never from row order. Version 3 empty names stay
empty. Only older tables initialize names through a known import alias.
Base use actions must resolve in the base action table before publication. Bind
an action introduced by a layer in that layer or a later one, not in the base CSV.
The importer binds models from the original workshop records and registered model
outputs, never by guessing a slug from the current item name. Run the model conversion
before importing original blade and shield bindings. An explicit model is resolved
by ID and never replaced by an instance's import number on a failed load.
The v2 import document retains original name bytes, consumed text extents and earlier
provenance metadata. When the source is present, its `help` section records the original
table including padding, the source hash and the consumed extents of the bound entries.
Blades, grips, accessories, gems and miscellaneous items have individual entries;
shields and worn armour use shared descriptions. The separate `item-help` text owner
does not replace existing name edits. Exact original reconstruction is offline-only.

For [#500](https://github.com/JEschete/VS-NativePort/issues/500), rerun `items`
without `--force` to add the `equipment-names` and `equipment-help` owners to
`text\strings.en.json`. They complement `items` and `item-help` without taking
over any item definition. `OtherNameId` maps material slots 254-260 in source
order. Blank, placeholder and reserved slots retain separate provenance, not
inventory identities. Suffix bytes after name terminators are not characters.

`OtherHelp` maps the original entry ranges through the
[equipment roles](../../Native/Content/include/Content/ItemHelpText.hpp).
`EquipmentTitleRanks` selects a weapon or armour title by class or affinity
and tier, with an independent runner-up prefix. Keep the no-prefix and reserved
stat fields empty. Each `text.equipment.line.*` template uses its named values
exactly once, in any order: `class` takes `prefix` and `title`, `weapon` takes
`material`, `category`, `damage` and `hands`, `armor` takes `material` and
`category`, and `grip` takes `grip`. Include the desired line break in the
second line. These arguments are not positions in a translated sentence.

Inventory inspection and Status share `EquipmentStatHelp`. The selected page
chooses class, affinity or damage type. Primary attributes use the `attack`
roles for weapons, blades and grips, `defense` for shields and armour, and
`stat` otherwise. Gauge selection starts with phantom points, then damage
points. The empty socket explanation is independent of the empty row label.

The shared text contributor owns its IDs without replacing save, bestiary or
other contributors, even on a forced item reimport. Existing native font metrics
remain unchanged. Foreign ownership and changed sources are refused by the
publication rules; `--force` authorizes reimport of this converter's own outputs,
not foreign files. Unsupported versions are not silently migrated. Repeated
conversion preserves unchanged outputs.

**Current scope:** identity, native name data, layered compilation and native
inventory/save representation. DataStore validates name and help references, including
cached rows. Legacy inventory and storage export refuses a used item without an import
number before writing records. A named appearance must also have a registered `OBJ/<NN>.WEP`
source. The exporter projects that number, not a stale instance byte. A model without
such a mapping remains valid for native play and saves. [Room loot and placement drops](ROOMS.md) resolve
native-only definitions separately from the original-number maps; event operands
and locks that require import numbers still reject such definitions.

Equipment carries the same identity. `Items::EquipmentPart` holds its item
`definition` and `kind`; its numeric `id` is an import mapping only, and
zero means no mapping, not absent equipment. `Items::HasEquipment` and
`Items::EquipmentKind` decide presence and kind for spawning, affinity, loot,
damage, preview, status, recovery and menu readers. Enemy blade and grip
loadouts can name native-only items, and native save validation compares the
equipment's definition, kind and mapping. Relative `sub_id` values exist only in
import/export records, not native loadouts.

Inventory and container category sorts for miscellaneous items use definition order
in the merged catalog, not `legacy_id`. Equal definitions retain their previous
relative order. Sorting by quantity uses the current stack count.

Loot uses `key` and `sigil` to block discard and stack consolidation (#662).
An unopened single-entry chest can still be left intact. Only claiming a mapped
key or sigil updates an original script flag. The leave, organize and shield
disassembly prompts resolve the item's `name` as native glyphs, spacing and
palette choices, independent of the item-number table. The existing information
box still owns presentation and confirmation.

The live loot list uses `name` for loose parts, equipment and stacks. Assembled
weapons keep their instance name. Long labels scroll inside the available width
after the icon and stack count. Gems, accessories and miscellaneous stacks use
`help` directly; omitting it clears the prior description. Both use the menu's
variable font, not the save prompt advances. Equipment stat templates are separate.

Inventory, shortcut and container lists retain definition labels independently
of their fixed-size legacy row records. Store and
Remove resolve active rows against the source inventory and confirmation rows
against the staged transfer. Rebuilding or closing a list releases its bindings.
Inspection resolves the same labels as the visible rows; selecting an item still
uses the checked handle, not a text ID.

Attached blades, grips and gems use their own definition's `name` in equipment
details, Status and Setup. The assembled weapon retains its player-assigned
name. Assembly slots and combination ingredients and results also use the shared
item label. Only an absent part or result shows the workshop placeholder; a
missing definition or unresolved named label is an error.

The workshop pickers, inventory, storage, loot and equipment details use the
same blade and grip help contract: the authored `help` supplies the first
line; leave room for the shared equipment line below it. Named rows retain
the selected template and its semantic values through scrolling and preview.
An authored material name takes priority over the original material role.
Styles in a substituted value do not change the surrounding text. A workshop
warning replaces both lines while a part is disabled. Shields and worn armor
use the class and armor templates. Equip and Status use the item's `name`
and show accessory `help` directly.

The player model, preview and native save validator resolve the item model and the
instance material's `appearance` together. Model numbers retained on imported
instances are not hand selectors for a named model. A blade's combat category
selects the stance regardless of the model shown. For model-less imports and
numbered script requests, `ImportedWeaponModelId` resolves one registered owner
across the original number's aliases. Save preflight checks the native model and
material palette, not just whether the original file can be opened (#661).

For example, a layer can set `id,use_action` to `consumable.cure-root,action.tonic` if its
action table supplies `action.tonic`. The item list, shortcut and inspection use the resolved action.
Original ranked spells advance through unlocked ranks; a native action never aliases those ranks by
its low byte. A stack with no binding is not usable.

Item selections retain the full action index and the inventory's checked stack handle separately.
Commit consumes that instance only. A cancelled or stale selection cannot spend a replacement stack.

Desktop and Combat Lab draw catalog labels, inline item names and item help on the
[native field target](../plan/SYSTEMS.md#62-graphics-enginerender) ([#648](https://github.com/JEschete/VS-NativePort/issues/648)).
Rows retain their place between backgrounds and foreground icons and cursors,
including the feathered edges of scrolling lists. The item screen binds
the current catalog, not a private copy of the original text files.
An identity-only definition is not a display label. Supply a `name` ID
before displaying it. Imported parts without a native identity resolve
through the bound inventory's original-number map, never a different owner.
