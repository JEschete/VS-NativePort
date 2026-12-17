# Asset Pipeline: relational enemy catalogs

[Zone pipeline, section 6.9](ZONES.md)

## Enemy definitions

`Content::EnemyCatalog` owns inherited enemy scalars/part maps, AI parameters, mobility/target/action
bindings, explicit actor policy and their species/body-plan, equipment, loadout, loot and action catalogs.
This partial [#199](https://github.com/JEschete/VS-NativePort/issues/199)
implementation includes optional provenance; actor adoption remains open.

The [complete graph loader](MODEL_READERS.md#enemy-catalog-graph) composes these
catalogs with concrete resource bindings and optional transactional `DataStore`
registration. Source emission and actor adoption remain separate gates.

`catalogs/enemies/enemies.csv` has these columns:

| Columns | Contract |
|---|---|
| `id,extends` | Stable enemy identity and optional parent; `none` clears the parent. |
| `species,loadout,loot` | Required after inheritance, including explicit empty loadout/loot definitions when appropriate. |
| `name` | Optional native-text override. A blank root uses the species name; `none` explicitly makes the enemy unnamed. |
| `archetype` | Optional appearance override. A blank root uses the species archetype. |
| `hp,mp,strength,intelligence,agility` | Initial values before the existing spawn variance and stat clamp. Zero MP consumes no variance draw in the native rule. |
| `reach` | Added to each weapon range extent, in 32-world-unit steps. |
| `recovery_delay_bonus` | Added to applicable action delays before their 256/35 battle-update scaling. |
| `movement_class,walk_speed,gait_class,run_speed` | Named walking/alternate capability sets and speeds before the existing 9/10 spawn scaling. Exact flight/drop walking gaits also control initial placement; alternate gaits do not. |
| `status_immunities` | Shared named status flags; spell-immunity also starts active under the native spawn rule. |
| `mobility` | Ordered mobility-array identity; blank inherits, `none` clears, a present array replaces rather than merges. Required after inheritance. |
| `default_target_part` | Semantic body-plan part used for whole-actor targeting; required after inheritance. |

Layers merge before scalar inheritance; blank values inherit, explicit zero/`none` overrides.
Species name/archetype defaults resolve after inheritance. All numeric/capability/status fields
must be complete afterward. Enemy quantities use unsigned 32-bit storage rather than the original
byte/halfword limits. `ActorStats` keeps full runtime speeds; root-motion components are capped
to `-32768..32767`. AI speed bytes are compatibility mirrors. Movement capabilities and status
names are unchanged.

`Parse` and `Load` resolve species, loadout and loot handles into the owned dependency snapshot,
then call `EquipmentTemplateCatalog::ValidateEnemyBinding`. Both default and overridden
archetypes must pass the required body producer and species body-plan skeleton check. Native-text
and body dependencies revalidate even on a SQL cache hit; body resolution is reused only within
one load. Missing references, incomplete rows, cycles, incompatible bodies and equipment/loot
graphs fail with source-row context before publication.

`EnemyCatalogSources` registers the enemy, part, damage-share, mobility, action, import and actor-binding schemas with the existing
layer/SQLite compiler. Dense enemy
handles are catalog-owned; copying a snapshot retains its handles, unrelated catalogs reject
them, and loading new layers does not mutate an earlier snapshot. The graph loader validates
all owned catalogs and resources before store/cache publication; actor adoption remains open.

### Original-record provenance

`catalogs/enemies/enemy-imports.csv` keys each source record by its own `id`, with an `enemy` owner.
An enemy may retain multiple originals when identical source records share one definition.
The remaining columns are `source,source_sha256,zone_index,template_index,template_offset,sub_type,model_id,ai_settings`.
The source is a canonical data-relative ZND path and its lowercase SHA-256 digest. The zone selector,
zero-based template index and byte offset from the ZND start identify the original record.
The remaining fields retain its original 16-bit actor subtype, 8-bit actor/model selector and
32-bit packed AI settings, including preset distinctions which resolved native values can share.
These source widths do not constrain native definition identities or quantities.

`EnemyDefinition::imports` owns records sorted by source path and template index. Provenance is
**not inherited** or an inverse spawn lookup; native variants may independently cite the same original.
No rows means no original, not index zero. All numeric source fields allow zero.
Layers add, patch or remove individual rows without changing the owner's other origins or older snapshots.
Missing owners, duplicate row IDs or repeated `(enemy,source,template_index)` keys, malformed hashes,
unsafe paths and invalid source widths fail.

Provenance is not re-read at runtime. `ReadEnemySourceRecords` authenticates original
ZND records ([source binding](ENEMY_SOURCE.md#definition-row-emission)).
[Explicit-identity publication](ENEMY_SOURCE.md#explicit-identity-publication)
authenticates dependencies; production adoption remains open.

`DecodeZoneEnemyFields` emits checked rows for every limb/equipment slot,
rejecting unpreserved bytes and unresolved actions. Original kind and unsigned
AI word are import metadata, not runtime selectors. `Extract::enemy_source`
shares validation and projection. These are not native definitions.

The template `model_id` is not interchangeable with the ZUD header's visual model ID.
`SpawnRoomEnemy` uses the former for allocation, secondary-body policy, actor identity and its body
request (the original read that byte back through the template's own zone slot, #199), not the ZUD header. `FindActorByModelId` and event actor references also consume
the actor identity. The [explicit actor binding](ENEMY_BINDINGS.md#actor-identity-and-body-policy)
preserves a separate compatibility selector and named body policy. Production adoption remains open;
it must not infer actor identity from appearance or use this original-record table as a gameplay fallback.

### Named-part statistics and directed damage shares

| Table | Columns | Contract |
|---|---|---|
| `catalogs/enemies/enemy-parts.csv` | `id,enemy,part,hp,agility_defense_bonus,chain_evasion,type_none,type_blunt,type_edged,type_piercing,affinity_physical,affinity_air,affinity_fire,affinity_earth,affinity_water,affinity_light,affinity_dark,actions` | Named-part statistics and replaceable action-array reference; every resolved body-plan part must have complete values, including zero-HP or unnamed parts. |
| `catalogs/enemies/enemy-damage-shares.csv` | `id,enemy,source_part,target_part,percent` | Directed part HP/armor-DP damage shares for splash-distributing action categories. Unlisted pairs contribute zero. |

Both maps use the enemy scalar table's validated inheritance graph after layer merging.
Parts merge by semantic `part`, with only nonblank fields overriding the parent. Shares merge by
the directed `(source_part,target_part)` pair; blank inherits a present share and zero explicitly
clears its contribution. Duplicate keys under different row IDs and unknown enemy owners are
errors. Patch removal deletes the authored override, so an inherited value may reappear.

Final part statistics follow body-plan order, not CSV or lexical key order. HP is unsigned 32-bit;
agility defense and the four type/seven affinity ratings are signed 32-bit. Chain evasion remains
`0..255` because its gameplay unit is 1/255: `ChainHitChance` computes the base percentage as
`(255-value)*100/255` before the separately applied hit modifiers. This bound is a probability
scale, not a storage-width claim. No zero-HP or unnamed part is silently removed.

Every damage-share endpoint must exist in the resolved body plan, including zero-valued rows.
Shares are sparse and ordered by the target body's part order; loading does not allocate a dense
part-count-squared matrix. Values may exceed 100 and need not sum to 100. `DistributeHitLimbDamage`
applies the source part's shares to each target's HP and armor DP for the native splash categories;
the actor's HP loses the original hit once. Other action categories retain their even, selected-part
or no-distribution rules. These catalogs do not change that runtime code yet.

### AI parameters and behavior bindings

The [behavior-binding contracts](ENEMY_BINDINGS.md) define the replaceable mobility and
per-part action arrays, body-key and animation validation, the source mobility-zero distinction,
and explicit AI quantities/policies. These bindings are catalog integration, not production
AI/status/targeting/action adoption.

## Species

`Content::SpeciesCatalog` binds species identities to owned body plans and validated archetypes.
[Source composition](ENEMY_SOURCE.md#complete-row-composition) emits these rows
with the identities the [identity policy](ENEMY_IDENTITY.md) assigns; runtime adoption remains #199 work.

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
The species interface does not invent a behavior registry or replace enemy AI parameters,
equipment, mutable-instance and source-provenance contracts.

## Body plans

`Content::BodyPlanCatalog` owns ordered semantic parts. [Source import](ENEMY_SOURCE.md#source-body-plans)
preserves original bindings; aggregate conversion and actor adoption remain open.
`SpeciesCatalog` validates actual archetype skeletons before publication.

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
This is the composition layer; [equipment-template payloads and import](EQUIPMENT_TEMPLATES.md) are separate.
Production instances must use the player's equipment system, not an enemy-only model.

| Table | Columns | Contract |
|---|---|---|
| `catalogs/enemies/loadouts.csv` | `id,extends,weapon,shield,accessory,unarmed_name` | Identity, parent, equipment and optional native-text label when no weapon is equipped. |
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
`armor-loadouts`, respectively. The typed [payload catalogs](EQUIPMENT_TEMPLATES.md) provide the equipment-kind
resolver; source producers and production adoption remain open.
`LoadoutEquipmentResolver` is required and must validate the template payload, dependencies and
requested equipment kind, including armor versus accessory. Validation runs on every catalog load,
including SQL cache hits, with reuse only for identical kind/ID pairs within that load. SQL identity
existence alone does not establish equipment compatibility.

Each enemy binding must call `EquipmentTemplateCatalog::ValidateEnemyBinding` with its
loadout, species' resolved body plan and loot definition. It calls `ValidateLoadoutBodyPlan`
and rechecks all equipment identities/kinds against the actual equipment snapshot, including
slots with no loot rolls. A prior loadout callback or SQL cache hit is not sufficient.
The composition catalog cannot validate body-part names in isolation because loadouts may be shared
by different species. Missing owners, duplicate IDs, cycles, wrong equipment kinds and unresolved
references fail without publishing a partial catalog. Dense references are catalog-scoped, and
reloading layers does not mutate earlier catalog snapshots. Complete typed/graph validation must
succeed before `PublishCache`.

## Equipment loot

`Content::EnemyLootCatalog` implements the shareable equipment-loot definitions for
[#199](https://github.com/JEschete/VS-NativePort/issues/199); room spawns carry its rolls into
`Actors::BuildLiveEnemyTemplate`'s template.

CSV remains authoritative; `EnemyLootCatalogSources` registers both tables with the existing
`CatalogDatabase` layer compiler. The corresponding `TableSpec` functions emit versioned,
machine-readable schemas. Validate with `LoadEnemyLoot` before publishing a compiled cache.

| Table | Columns | Contract |
|---|---|---|
| `catalogs/enemies/loot.csv` | `id` | One stable equipment-loot identity, shareable by enemy definitions. An empty table of rolls is valid. |
| `catalogs/enemies/loot-rolls.csv` | `id,loot,order,source,limb,chance_num,chance_den` | Each stable roll belongs to an existing loot definition. Order is contiguous from zero within that definition, independent of CSV row order. |

`source` is `equipped-weapon`, `equipped-shield`, `equipped-accessory`, or `equipped-armor`.
Only armor names a `limb`, using the body plan's semantic part identity.
`EquipmentTemplateCatalog::ValidateEnemyBinding` checks that part against the specific body's
plan even for a zero chance. It rejects positive chances for absent weapon, shield, accessory
or part armor, and for blade-only cinematic weapons. Zero-chance absent slots remain valid;
this is graph validation, not a change to roll execution. Inputs must already be structurally
validated by their respective catalogs. The complete EnemyDef loader and production caller
remain pending. Items and their mutable durability/affinities belong to the actor, not the shared loot table.
Carried-item drops remain part of room spawn definitions.

Probabilities are exact integer fractions: `0 <= chance_num <= chance_den`, with a positive denominator
no greater than `INT32_MAX`, the existing random API's positive draw bound. Enemy templates retain that
fraction in native actor state through loot generation; byte-sized equipment `drop_rate` fields remain
compatibility data and are not the draw source for catalog-authored chances. Do not reduce imported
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
references to whole loot definitions, integrated enemy binding, native actor/drop adoption, and the
required corpus, lifecycle and actual combat/drop evidence. Passing the catalog tests does not
establish those gates.
