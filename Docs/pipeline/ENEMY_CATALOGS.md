# Asset Pipeline: relational enemy catalogs

[Zone pipeline, section 6.9](ZONES.md)

## Equipment loot

`Content::EnemyLootCatalog` implements the shareable equipment-loot definitions for
[#199](https://github.com/JEschete/VS-NativePort/issues/199). This catalog is not yet emitted by the
zone converter or consumed by production death/drop handling. EC-04-T-ZND remains active.

CSV remains authoritative; `EnemyLootCatalogSources` registers both tables with the existing
`CatalogDatabase` layer compiler. The corresponding `TableSpec` functions emit versioned,
machine-readable schemas. Validate with `LoadEnemyLoot` before publishing a compiled cache.

| Table | Columns | Contract |
|---|---|---|
| `catalogs/enemies/loot.csv` | `id` | One stable equipment-loot identity, shareable by enemy definitions. An empty table of rolls is valid. |
| `catalogs/enemies/loot-rolls.csv` | `id,loot,order,source,limb,chance_num,chance_den` | Each stable roll belongs to an existing loot definition. Order is contiguous from zero within that definition, independent of CSV row order. |

`source` is `equipped-weapon`, `equipped-shield`, `equipped-accessory`, or `equipped-armor`.
Only armor names a `limb`, using the body plan's semantic part identity. The enemy loader must validate
that part against the specific enemy's body plan; this equipment-only catalog cannot validate it in
isolation. Items and their mutable durability/affinities belong to the actor, not the shared loot table.
Carried-item drops remain part of room spawn definitions.

Probabilities are exact integer fractions: `0 <= chance_num <= chance_den`, with a positive denominator
no greater than `INT32_MAX`, the existing random API's positive draw bound. Do not reduce imported
fractions: `0/255`, `37/255`, and `255/255` retain denominator 255. Changing the draw bound is not an
equivalent replay operation even if the mathematical probability is unchanged.

The source behavior is defined by `Items::QueueEnemyLoot` and its roll helpers in
`Native/Game/src/Items/Loot.cpp`: reserve a loot entry first, then roll weapon, shield and accessory,
followed by present limb armor in limb order; copy guaranteed carried items without drawing, then
roll the random carried item only when present. Zero and certain equipment chances still draw.
The random comparison is strictly `draw < numerator`; duplicate-dropper detection happens after
rolling. Source conversion and runtime adoption must preserve these conditions and ordering.

The immutable catalog exposes owner-tagged dense references following `ItemCatalog`. A reference
from an unrelated catalog, a default reference, or an out-of-range index does not resolve.
Malformed identities, duplicate table/roll IDs, missing owner tables, invalid probabilities,
inappropriate limb fields and duplicate/gapped draw positions are refused.

Remaining #199 work includes conversion and deduplication of actual source loot, inherited enemy
references to whole loot definitions, body-plan validation, native actor/drop adoption, and the
required corpus, lifecycle and actual combat/drop evidence. Passing the catalog tests does not
establish those gates.
