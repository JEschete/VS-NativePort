# Asset Pipeline: relational enemy catalogs

[Zone pipeline, section 6.9](ZONES.md)

## Species

`Content::SpeciesCatalog` binds species identities to owned body plans and validated archetypes.
It is not yet emitted by source conversion or registered in production `DataStore`; enemy definitions,
spawn/kill/save identities and bestiary adoption remain #199 work.

| Table | Columns | Contract |
|---|---|---|
| `catalogs/enemies/species.csv` | `id,name,class,body_plan,archetype,legacy_kind` | Stable species identity, native-text name reference, enemy class, body-plan reference, default archetype, optional original actor kind. |

`class` uses the shared `EnemyClass` / `kEnemyClasses` domain (`human`, `beast`, `undead`, `phantom`,
`dragon`, `evil`), also used by bestiary definitions. `name` references the existing native-text
catalog; it is not an identity or a deduplication key. Different species may have the same displayed
name and original kind, including source-kind splits with different bodies.

`legacy_kind` is the original 16-bit actor `sub_type` solely for import/compatibility. An empty cell
means absent, not zero; zero remains a real source value. Native species do not require a source
kind, and catalog identity/count is not limited by the old 256 defeat flags.

`SpeciesCatalogSource` registers the table alongside `BodyPlanCatalogSources`. The separately
validated JSON/manifest producer supplies `archetypes` via `CatalogIdentitySource`; do not create
a duplicate authored archetype CSV. `SpeciesCatalog::Parse` and `Load` resolve every name and
body-plan reference and invoke the required `SpeciesBodyResolver` for each distinct archetype.
That producer must validate the archetype, dependencies and resolved body before returning its
bone count. The catalog checks every part's skeleton anchor and owns the body-plan catalog backing
its dense references. A producer failure aborts the whole species load with source-row context.

Archetype bodies and name references are revalidated even on a compiled SQL cache hit: retaining
an asset ID does not prove that its current payload is compatible. Producer results are shared
only within one catalog load. `PublishCache` remains gated on successful typed/graph validation.
The species interface does not invent a behavior registry or replace the pending enemy AI-parameter,
equipment, mutable-instance and source-provenance contracts.

## Body plans

`Content::BodyPlanCatalog` owns ordered semantic part definitions for species. This is a native
catalog contract, not yet a source converter or production actor binding. `SpeciesCatalog` resolves
its actual archetype bodies and calls `ValidateBodyPlanSkeleton` before publication.

| Table | Columns | Contract |
|---|---|---|
| `catalogs/enemies/body-plans.csv` | `id` | Stable body-plan identity. |
| `catalogs/enemies/body-parts.csv` | `id,body_plan,part,order,bone,name` | Stable patch identity, owning plan, local semantic part key, evaluation order, skeleton anchor, and authored display text. |

`part` is the key referenced by enemy limb statistics, armor, actions and loot, not the display
text or an implicit row position. It is unique within its plan; the row's `id` is globally unique.
Parts sort by `order`, which must be contiguous from zero. Imported plans must retain source limb
order, including parts with no anatomical label. Display text may be empty without discarding
the part or its binding. The native `ActorSpawning.cpp` retains stats and actions even when a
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

## Loadout composition

`Content::LoadoutCatalog` owns fully expanded equipment references and named-part armor maps.
This is the composition layer, not the complete equipment-template payloads, source converter or
production instance builder. Those remain #199 work; mutable equipment must still use the player's
equipment system rather than a separate enemy-only model.

| Table | Columns | Contract |
|---|---|---|
| `catalogs/enemies/loadouts.csv` | `id,extends,weapon,shield,accessory` | Stable loadout identity, optional parent, and clearable equipment-template references. |
| `catalogs/enemies/loadout-armor.csv` | `id,loadout,part,armor` | Stable patch identity, owning loadout, semantic body-part key, and clearable armor-template reference. |

Layers merge before inheritance. Blank equipment cells inherit; `none` explicitly removes a
reference. A root with neither a value nor a parent has no equipment in that slot. Armor maps merge
by local `part`: a present template replaces that part, blank retains the inherited value, and `none`
removes it. Removing an override row in a patch restores the parent's binding rather than removing
the equipment. Duplicate authored part keys within a loadout are errors even when row IDs differ.

`ResolveTableInheritance` exposes the same validated graph used by `ExpandTableInheritance`, so
scalar and joined-map expansion share cycle/missing-parent checks and parent-first traversal.
Source row order need not be topological. Resolved maps sort by semantic part key, not by combat
or loot-roll order; the body plan and loot definition own those orders. There is no six-part map cap.

`weapon`, `shield`, and armor/accessory references target `weapon-loadouts`, `shield-loadouts`, and
`armor-loadouts`, respectively. Armor payload loading is described below; weapon/shield assembly
payloads and source producers are not yet implemented. Blade, grip and gem component payloads
are described below.
`LoadoutEquipmentResolver` is required and must validate the template payload, dependencies and
requested equipment kind, including armor versus accessory. Validation runs on every catalog load,
including SQL cache hits, with reuse only for identical kind/ID pairs within that load. SQL identity
existence alone does not establish equipment compatibility.

Each enemy binding must call `ValidateLoadoutBodyPlan` with its species' resolved body plan.
The composition catalog cannot validate body-part names in isolation because loadouts may be shared
by different species. Missing owners, duplicate IDs, cycles, wrong equipment kinds and unresolved
references fail without publishing a partial catalog. Dense references are catalog-scoped, and
reloading layers does not mutate earlier catalog snapshots. Complete typed/graph validation must
succeed before `PublishCache`.

## Armor equipment templates

`Content::ArmorTemplateCatalog` loads immutable initial values for limb armor, accessories and
shield bases. These are definitions, not another mutable equipment system. Source conversion,
shield assembly/gems, and construction of the existing player/actor equipment instances remain
#199 work; this catalog is not yet registered in production `DataStore`.

`catalogs/items/armor-loadouts.csv` has schema `armor-loadouts`:

| Fields | Meaning |
|---|---|
| `id,extends` | Stable template identity and optional parent. Layers merge before inheritance. |
| `item` | Semantic item reference. Only shields, helms, breast armor, leggings, gloves and accessories are accepted. |
| `material` | Validated material reference, including `material.none`. |
| `model` | Explicit `weapon-models` appearance reference for a shield base; absent for other armor. Blank inherits; `none` clears. |
| `current_dp,max_dp` | Initial and maximum DP, in hundredths of a displayed point. |
| `current_pp,max_pp` | Initial and maximum PP, in whole points. |
| `gem_capacity` | Shield socket count; zero for limb armor and accessories. Socket contents belong to the assembled shield. |
| `strength,intelligence,agility` | Final initial part contributions, not bonuses to be added to an item definition. |
| `type_none,type_blunt,type_edged,type_piercing` | Signed damage-type ratings. |
| `class_human,class_beast,class_undead,class_phantom,class_dragon,class_evil` | Signed opponent-class ratings for physical hits. |
| `affinity_physical,affinity_air,affinity_fire,affinity_earth,affinity_water,affinity_light,affinity_dark` | Signed affinity ratings. |

Each rating point adds one percent of equipment defense; an accessory also contributes one attack
percent per four rating points. These are the existing `Items::BuildShieldStatsFromParts`,
`BuildArmorStatsFromPart` and `BuildAccessoryStatsFromPart` inputs, not precomputed aggregate
actor totals. DP/PP units follow `Menu::Framework::SetDpPp`.

The item's declared kind determines the equipment category; it is not another editable field.
Import must verify that the original category agrees. Legacy item/sub-ID mappings remain in the
item catalog/import path, not as duplicate authored template identities. Appearance stays independent
of the item's ID. Material assignment does not recalculate the supplied attributes or ratings:
the native equipment builders copy these final values and assign material separately.

Every item, material and numeric field must resolve after inheritance; missing root values are not
silently zero-filled. Explicit zero overrides are valid. Initial DP/PP cannot exceed their maxima.
`ArmorTemplateCatalog` owns the item catalog backing its item references, and its own dense handles
refuse foreign/default references.

Shield appearances require an `EquipmentAppearanceResolver` that validates the model, selected
material/palette and dependencies. Results are shared by model/material pair only within one load;
payloads are revalidated on SQL cache hits. Non-shield templates need no appearance resolver.
Material identities retain the existing compatibility policy; additional kinds remain #542 work.

Stored quantities use unsigned 32-bit values and contributions/ratings signed 32-bit values,
without inherited byte/16-bit storage truncation. This does not authorize extra live sockets or
wider gameplay arithmetic: the existing player equipment policy and #542 migration still apply.
Synthetic wide-value tests are not production beyond-limit evidence. All source preservation,
runtime construction, durability/drop and lifecycle gates remain open.

## Blade, grip and gem templates

`Content::WeaponComponentCatalog` owns three distinct immutable component families, with
catalog-owned item references and kind-checked component handles:

| Table | Family-specific fields |
|---|---|
| `catalogs/items/blade-loadouts.csv` | `material,model,category,current_dp,max_dp,current_pp,max_pp,damage_type,cost_type,cost,recovery_delay,range_x,range_y,range_z,attack_shape,attack_pitch`, class and affinity ratings |
| `catalogs/items/grip-loadouts.csv` | `category,gem_capacity`, damage-type ratings |
| `catalogs/items/gem-loadouts.csv` | `effect`, class and affinity ratings |

All three have `id,extends,item,strength,intelligence,agility`. Ratings use the named column
families above, not ordinal suffixes. Item references must resolve to the matching blade/grip/gem
kind. Layers merge before inheritance; every field except `extends` must resolve afterward.
Zero and named `none` values override rather than inherit. `extends=none` detaches a parent, so
the remaining row must be complete. Source template fields that do not belong to that component's
consumed payload remain import provenance, not editable union-like placeholders.

The schema uses existing named domains for blade category, grip family, damage type, attack
resource, volume shape and gem effect. Gem effects are a sparse domain, not arbitrary integers
or a bit set; unknown values are refused. Effects only activate in the equipment kind whose
native consumer reads them. A `none` attack resource requires zero cost.

Blade appearance is an explicit model reference, independent of item identity, validated with
the selected material/palette on every load. Identical pairs share validation only within one
load. DP is in hundredths of a displayed point and PP in whole points; current values cannot
exceed maxima. Material assignment does not reapply stat bonuses.

Range extents are in 32-world-unit steps before actor reach. Pitch is in 1/32-turn steps within
one turn. The stored blade shape is retained, but effective targeting uses the action's shape.
Recovery delay follows the existing `(blade delay + actor bonus) * 256 / 35` battle-update
formula. These meanings come from the native equipment, range and recovery consumers documented
by `ZoneTables.cpp`, not from inferred file offsets.

Attributes and ratings use signed 32-bit values; quantities use unsigned 32-bit values. Grip
ratings contribute attack for the blade's damage type. Weapon class/affinity totals add the
blade and socketed gems, not the grip; attributes add all present parts. This is the existing
`Items::BuildWeaponStatsFromParts` contract. Shield gems use the same gem definitions.

`WeaponComponentCatalogSources` registers the three tables with the existing CSV/SQLite
compiler. Validate the typed payloads and external dependencies before publishing a cache.
This is not yet production `DataStore` registration, source conversion, assembled weapon/shield
validation or mutable instance construction. Socket policy, blade/grip compatibility,
blade-only nondropping cinematics, runtime arithmetic and all #199 adoption gates remain open.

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
