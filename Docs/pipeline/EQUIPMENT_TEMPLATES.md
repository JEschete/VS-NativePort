# Asset Pipeline: equipment templates

[Relational enemy catalogs](ENEMY_CATALOGS.md) | [Zone pipeline, section 6.9](ZONES.md)

These immutable definitions support [#199](https://github.com/JEschete/VS-NativePort/issues/199).
Complete source-graph publication, mutable Items construction and actual combat/drop adoption remain
open. They are not a competing enemy-only equipment system.

## Armor equipment templates

`Content::ArmorTemplateCatalog` loads complete initial values for limb armor, accessories and
shield bases. `catalogs/items/armor-loadouts.csv` has schema `armor-loadouts`:

| Fields | Meaning |
|---|---|
| `id,extends` | Stable template identity and optional parent. Layers merge before inheritance. |
| `item` | Semantic item reference: shield, helm, breast armor, leggings, glove or accessory. |
| `material` | Validated material reference, including `material.none`. |
| `model` | Explicit `weapon-models` appearance reference for a shield base; absent for other armor. Blank inherits; `none` clears. |
| `current_dp,max_dp` | Initial and maximum DP, in hundredths of a displayed point. |
| `current_pp,max_pp` | Initial and maximum PP, in whole points. |
| `gem_capacity` | Shield socket count; zero for limb armor and accessories. Contents belong to the assembled shield. |
| `strength,intelligence,agility` | Final initial part contributions, not bonuses added to an item definition. |
| `type_none,type_blunt,type_edged,type_piercing` | Signed damage-type ratings. |
| `class_human,class_beast,class_undead,class_phantom,class_dragon,class_evil` | Signed opponent-class ratings for physical hits. |
| `affinity_physical,affinity_air,affinity_fire,affinity_earth,affinity_water,affinity_light,affinity_dark` | Signed affinity ratings. |

Each rating point adds one percent of equipment defense; accessories also contribute one attack
percent per four rating points. These are `Items::BuildShieldStatsFromParts`,
`BuildArmorStatsFromPart` and `BuildAccessoryStatsFromPart` inputs, not precomputed actor totals.
DP/PP units follow `Menu::Framework::SetDpPp`.

The item's kind determines category; it is not another editable field. Import must verify the
original category agrees. Legacy item/sub-ID mappings remain in the item catalog/import path,
not duplicate authored identities. Appearance is independent of item identity. Material assignment
does not recalculate attributes or ratings: native builders copy final values and assign material
separately.

Every item, material and numeric field must resolve after inheritance; missing values are not
zero-filled. Explicit zero overrides are valid. Initial DP/PP cannot exceed maxima.
`ArmorTemplateCatalog` owns the item catalog backing its item references; its own dense handles
refuse foreign/default references.

Shield appearances require an `EquipmentAppearanceResolver` validating model, selected
material/palette and dependencies. Results are shared by model/material pair only within one load
and revalidated on SQL cache hits. Non-shields need no appearance resolver. Native material
identities are independent of appearance: an authored kind explicitly reuses a supported palette
without taking its identity or workshop eligibility (#542).
The [typed weapon producer and material binding](MODEL_READERS.md#equipment-appearances)
provide the concrete appearance check, including when shield table rows came from cache.

Quantities use unsigned 32-bit values and contributions/ratings signed 32-bit values, without
byte/16-bit truncation. This does not authorize extra live sockets or wider gameplay arithmetic.
Synthetic wide-value tests are not production beyond-limit evidence; #542 and all #199 source,
runtime, durability/drop and lifecycle gates still apply.

## Source equipment import

`Extract::ImportEnemyEquipment` projects `DecodeZoneEnemyFields` into component, armor, assembly,
socket, loadout and loot rows. The caller supplies the semantic enemy ID, ordered body plan and explicit
weapon/shield resources. The source's six limbs map to body-plan order, not vector or lexical order.
Item/sub-ID/kind/category checks run before projection; nonempty anonymous parts are refused.
Wrapper material overrides the blade/shield/armor part material without reapplying stat bonuses.
Sparse sockets retain their positions and declared capacity; blade-only weapons remain nondropping.

Names contribute to the existing native-text catalog. A label with no blade becomes loadout
`unarmed_name`, not fabricated equipment: the native status view still displays that name.
The reference inherits, `none` clears it, and a resolved weapon and unarmed label cannot coexist.
Typed loadout parsing revalidates text even on cache hits. Explicit trailing spacing remains a
native-text token; it is not discarded as padding.

Loot retains weapon, shield, accessory and six named armor rolls in source order, each with denominator
255, including zero/guaranteed probabilities. Runtime must still skip absent armor rolls, not the first
three slots, and keep drawing after the retained armor-drop slots fill. Carried items belong to spawns.

This importer returns in-memory rows and strings, not files or mutable instances. Its caller must
validate the complete typed graph/resources, retain original provenance and dependencies, and publish
all outputs/text transactionally through the existing conversion pipeline. Source-only equipment
slots and byte limits are not native authoring limits.

## Blade, grip and gem templates

`Content::WeaponComponentCatalog` owns distinct immutable families with catalog-owned item
references and kind-checked component handles:

| Table | Family-specific fields |
|---|---|
| `catalogs/items/blade-loadouts.csv` | `material,model,category,current_dp,max_dp,current_pp,max_pp,damage_type,cost_type,cost,recovery_delay,range_x,range_y,range_z,attack_shape,attack_pitch`, class and affinity ratings |
| `catalogs/items/grip-loadouts.csv` | `category,gem_capacity`, damage-type ratings |
| `catalogs/items/gem-loadouts.csv` | `effect`, class and affinity ratings |

All have `id,extends,item,strength,intelligence,agility`. Ratings use the named column families
above, not ordinal suffixes. Item references must match the blade/grip/gem kind. Layers merge before
inheritance; every field except `extends` must resolve afterward. Zero and named `none` override
rather than inherit. `extends=none` detaches a parent, requiring a complete remaining row.
Source fields outside the component's consumed payload remain import provenance, not editable
union-like placeholders.

Schemas use existing named domains for blade category, grip family, damage type, attack resource,
volume shape and gem effect. Gem effects are sparse, not arbitrary integers or a bit set; unknown
values fail. Effects only activate in the equipment kind whose native consumer reads them.
A `none` attack resource requires zero cost.

Blade appearance is an explicit model reference independent of item identity, validated with
material/palette on every load. Identical pairs share validation only within one load.
DP/PP units and bounds match armor; material assignment does not reapply bonuses.

Range extents use 32-world-unit steps before actor reach. Pitch uses 1/32-turn steps within one
turn. Stored blade shape is retained, but effective targeting uses the action shape. Recovery
delay follows `(blade delay + actor bonus) * 256 / 35` battle updates. These meanings follow the
native equipment, range and recovery consumers documented by `ZoneTables.cpp`, not inferred offsets.

Attributes/ratings are signed 32-bit; quantities unsigned 32-bit. Grip ratings contribute attack
for the blade's damage type. Weapon class/affinity totals add blade and gems, not grip; attributes
add all present parts, as `Items::BuildWeaponStatsFromParts` does. Shields use the same gem definitions.

`WeaponComponentCatalogSources` registers the three tables with the CSV/SQLite compiler.
Validate typed payloads and external dependencies before cache publication. This is not source
conversion or production instance construction. Live socket policy, cinematic drop binding,
runtime arithmetic and #199 adoption remain open.

## Assembled equipment

`Content::EquipmentTemplateCatalog` owns component and armor catalogs and resolves weapon/shield
assemblies. `Validate(kind,id)` supplies the real `LoadoutEquipmentResolver`; shield bases cannot
masquerade as assembled shields, nor accessories as limb armor. Dense assembly handles are
kind-checked and catalog-owned. Socket entries name immutable templates, not shared mutable gems.

| Table | Columns | Contract |
|---|---|---|
| `catalogs/items/weapon-loadouts.csv` | `id,extends,blade,grip,name,gems` | Required blade, optional grip/name/socket array after inheritance. |
| `catalogs/items/shield-loadouts.csv` | `id,extends,base,gems` | Required shield-kind armor base and optional socket array. |
| `catalogs/items/equipment-gem-sets.csv` | `id` | Reusable socket array; no socket rows means empty. |
| `catalogs/items/equipment-gem-sockets.csv` | `id,set,socket,gem` | Stable row ID, owning array, zero-based position, gem template or explicit `none`. |

Layers merge before assembly inheritance. `blade` and `base` must resolve; blank optional cells
inherit and `none` clears. `name` references the existing native-text catalog, revalidated on cache
hits. An absent name is intentional, not generated.

Arrays **replace**, not merge by socket: `gems` selects one complete array. A different set replaces
all slots; `none` clears all. Positions within a set must be unique and contiguous from zero,
independent of row order. Holes require `gem=none`, never silent filling. Sorting/checking rows does
not allocate up to an untrusted socket number. The array cannot exceed grip/shield capacity.
Repeated references to one gem template are valid; the instance builder must create separate gems.

Blade/grip compatibility shares the exact native menu table in `Content/EquipmentAssembly.hpp`,
not a second authored rule. A blade without grip is retained with no sockets, supporting cinematic
assemblies without invented grips. This does **not** make it inventory-deliverable: enemy/loot graph
binding must reject nonzero weapon-drop chances for blade-only assemblies before production adoption.

All component, base, name and socket references must resolve before cache publication. Layer loading
yields independent snapshots. The catalog does not replace production zone/spawn/drop paths, relax
the three-socket live policy or retire #542. Source conversion, final enemy/loot binding, persistence
and actual combat/drop evidence remain #199 completion gates.
