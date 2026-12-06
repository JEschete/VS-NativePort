# Asset Pipeline: relational enemy catalogs

[Zone pipeline, section 6.9](ZONES.md)

## Body plans

`Content::BodyPlanCatalog` owns ordered semantic part definitions for species. This is a native
catalog contract, not yet a source converter or production actor binding. Species must resolve
their actual archetype body and call `ValidateBodyPlanSkeleton` before publication.

| Table | Columns | Contract |
|---|---|---|
| `catalogs/enemies/body-plans.csv` | `id` | Stable body-plan identity. |
| `catalogs/enemies/body-parts.csv` | `id,body_plan,part,order,bone,name` | Stable patch identity, owning plan, local semantic part key, evaluation order, skeleton anchor, and authored display text. |

`part` is the key referenced by enemy limb statistics, armor, actions and loot, not the display
text or an implicit row position. It is unique within its plan; the row's `id` is globally unique.
Parts sort by `order`, which must be contiguous from zero. Imported plans must retain source limb
order, including parts with no anatomical label. Display text may be empty without discarding
the part or its binding. The original `ActorSpawning.cpp` retains stats and actions even when a
limb has no matching tagged bone.

`bone` is a zero-based index in the resolved body's skeleton bone array, not a byte offset or a
glTF scene-node index. Different parts may intentionally share an anchor, including bone zero.
The species/archetype loader must reject an index outside that body's bone count. Missing
informational labels alone do not prove a missing bone: import must inspect actual model bindings
and preserve the native fallback only where it applies.

The catalog does not impose the old six-part, byte-sized bone-index or fixed display-name limits.
That does not establish that current combat supports an arbitrary body plan. Empty plans are
structurally valid; an enemy's target, mobility, action, armor and loot references still require
validation against its plan. Production policy and cross-catalog validation remain #199 work.

`BodyPlanCatalogSources` registers the tables with the existing layer/SQLite compiler, and their
`TableSpec` functions emit versioned schemas. `ParseBodyPlans` and `LoadBodyPlans` enforce the
same typed rules as programmatic construction; errors retain CSV source locations after patches.
Dense references are catalog-owned, and part lookup refuses foreign or invalid plan references.
Validate the typed catalog and its graph before calling `PublishCache`.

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
