# Asset Pipeline: enemy behavior bindings

[Relational enemy catalogs](ENEMY_CATALOGS.md)

These are validated catalog contracts under
[#199](https://github.com/JEschete/VS-NativePort/issues/199), not production runtime adoption.

## Actor identity and body policy

`catalogs/enemies/enemy-actor-bindings.csv` has one complete binding per owning
enemy, keyed by `id`. An absent row inherits the parent's whole binding. A present
row replaces it, including empty optional fields; roots need an explicit row.
Layer merging precedes this inheritance.

| Column | Contract |
|---|---|
| `id` | Owning semantic enemy ID; no parallel actor-identity registry. |
| `legacy_model_id` | Optional 8-bit compatibility selector for copied script/model consumers. Empty means unmapped; zero is valid. It is neither native identity nor the visual ZUD header model ID. |
| `secondary_body` | Optional stable character-model ID; empty or `none` clears it. This is a separately loaded SHP, not the archetype's weapon. |
| `model_less` | Named `enabled`/`disabled` policy for placement without model geometry, equipment models or animation banks. It is not derived from the compatibility selector. |

The resolved `EnemyActorBinding` belongs to the immutable enemy definition.
Native identity remains its semantic ID/catalog handle, with the species'
existing optional `legacy_kind` mapping kept separately. Original-record
provenance does not supply any missing binding field and is never inherited.
A native variant can inherit or replace actor policy without claiming an original
record or requiring a compatibility selector.

Source emission must preserve the actual distinction in `SpawnRoomEnemy`:
the current template model selects allocation and the secondary-body policy;
the template selected by its ZUD index supplies the body request's model selector.
`QueueRoomEnemyParts` loads the secondary character model at that latter selector
plus one, rather than reading the ZUD weapon section. Model-less policy comes
from the template's special selector. These are import rules, not runtime
fallbacks from optional provenance or appearance.

For original templates whose validated trailing ZUD index names their own slot,
`ImportEnemyActorBinding` reads SLUS secondary policy and resolves the BATTLE
SHP read through the extracted file manifest. A zero sector count uses the
native loader's explicit model-zero substitution before offset lookup. Selector
plus one is not narrowed to a byte: request 256 may substitute model zero, but
has no offset entry of its own. Missing, truncated or mismatched source reads
fail; filenames are not guessed from selectors. Bare policy suppresses the
secondary request. The imported binding retains the original compatibility
selector and names the resolved native model; its separate source path must
join both modules in hashed dependencies. Graph emission remains separate.

The `character-models` SQL identity source comes from validated `shp-gltf`
registrations. `EnemySecondaryBodyResolver` must validate each named payload;
the concrete graph loader uses `LoadCharacterModelDefinition`. Missing producers
and malformed/stale models fail before publication, including on SQL-cache hits.
Checks are shared only within one load. This binding is not yet adopted by
allocation, script lookup, model queues or saved actor state.

## Mobility and default target

| Table | Columns | Contract |
|---|---|---|
| `catalogs/enemies/enemy-mobility-sets.csv` | `id` | Replaceable ordered array identity; empty arrays are valid. |
| `catalogs/enemies/enemy-mobility-parts.csv` | `id,set,order,part,status_check` | Stable patch identity, owning array, contiguous order from zero, semantic part and named `enabled`/`disabled` status participation. |

Every referenced part must exist in each consuming enemy's body plan, even when `status_check`
is disabled. Arrays preserve duplicates and order; there is no two-entry catalog limit.
Unknown owners, missing sets, duplicate/gapped orders, invalid status names and missing body parts
are errors. Patches apply before inheritance and typed binding; changes invalidate the compiled
cache without modifying previously loaded snapshots. A child replaces the entire array by naming
another set or `none`, not by appending to its parent's bindings.

The split between the part reference and `status_check` preserves a proven native distinction:
`RestoreMovement` and `RecoveredStatuses` in
[StatusLifecycle.cpp](../../Native/Game/src/Battle/StatusLifecycle.cpp) ignore source mobility index zero,
while `AdvanceSimulationStats` reads that same index as limb zero. `DeriveLimbInjuryStatuses`
also reads both indices before excluding zero from the cripple-status decision.
Import therefore retains each zero as a reference to the body's first part with `status_check`
disabled, not as an omitted entry. Nonzero source references enable the check. Planning evaluates
the ordered part references regardless of this flag; live cripple checks use enabled entries.
The first source binding's enabled state also gates player-specific limb-status recovery.
An explicitly empty native array has no bindings; it is not equivalent to two imported zero entries.

`default_target_part` is independently inherited and validated. It does not use the mobility zero
sentinel: original target index zero denotes the body's first part. The native targeting, action
preview and presentation paths currently retain their numeric interfaces; these catalog bindings
do not yet migrate those runtime consumers or widen their part counts.

## Per-part action arrays

| Table | Columns | Contract |
|---|---|---|
| `catalogs/enemies/enemy-action-sets.csv` | `id` | Replaceable ordered action-array identity; empty sets are valid. |
| `catalogs/enemies/enemy-actions.csv` | `id,set,order,action,animation,refuse_animation` | Stable patch identity, owning array, contiguous evaluation order, semantic action ID, optional special animation-bank ID and explicit request-refusal policy. |

The part map's `actions` field follows the same scalar inheritance as its stats: blank inherits,
`none` clears, and a different set replaces the whole array. Each action row explicitly names an
action/animation or `none`; blank row fields are errors, not inherited slots. Empty slots, repeated
actions and their order remain intact. The catalog does not impose the original four-slot limit.
Missing sets, orphan rows, duplicate/gapped orders and unresolved actions are errors.

`refuse_animation` is explicitly `enabled` or `disabled`. Enabled requires
`animation=none` and represents a failed request which leaves the current bank
unchanged, not a successful no-op. Its production consumer must report ordinary
asset-request failure without replacing the bank. This preserves original
requests whose selected body slot contains no whole source sectors; it does not
permit a named missing asset or suppress validation errors. The source Gremlin
case and remaining production verification are tracked in
[#573](https://github.com/JEschete/VS-NativePort/issues/573).

The enemy snapshot owns the existing `ActionCatalog`; action IDs must resolve in that actual
validated dependency, not merely an external SQL identity list. Duplicate action identities are
refused. The existing action catalog's compatibility-index storage is not widened by this binding.
The separately validated model/animation producer registers `animations` through
`CatalogIdentitySource`; do not create a duplicate authored animation CSV.

`EnemyAnimationResolver(archetype, animation)` is required for each referenced bank. It must
validate the current payload, dependencies and compatibility with the resolved archetype body.
Checks are shared only for identical archetype/bank pairs within one load and run again on SQL
cache hits. A missing resolver or producer refusal aborts the complete enemy load. Bindings retain
animation references even on empty action slots and validate them rather than discarding data.

The concrete producer path resolves `LoadActorArchetypeDefinition` and
`LoadCharacterAnimationDefinition`, then calls `ValidateActorAnimationBinding`.
It requires matching actual body/bank bone counts and validates the bank's typed
references, tracks and events. This is not general skeleton retargeting. Retaining
a mismatched imported battle bank in an archetype is a separate operation from
accepting it as a special-action replacement; see [typed resource readers](MODEL_READERS.md).
This path is included in optional transactional `DataStore` registration.

Model glTF owns named banks in `ShpModelDocument::sequences`, with original special slots
mapped through `sequence_bank_ids.special`. `ImportEnemyAnimationBinding` resolves
the copied low nibble through these producers, not new slot identities. Template
model 2 instead uses the equipped **weapon category**, not weapon material, in
the BATTLE special-bank table. A zero weapon model uses bare-hands category 10,
not category zero ([#575](https://github.com/JEschete/VS-NativePort/issues/575));
an empty entry uses category 2, slot 0. The actual
SEQ file extent must match the extracted manifest. Template identity remains
independent of the visual archetype header.

Nonempty actions outside the native 141-223 special-bank range do not consume
the selector; retain its original value through source provenance rather than
inventing a reference. Nonzero selections on empty action slots retain their
valid bank references. An empty source bank produces explicit `refuse_animation`,
while missing declared bank identities and malformed source reads remain errors.
The caller validates actual bank/body compatibility and retains BATTLE, body
and resolved SEQ dependencies before publishing the complete graph.

An absent animation binding means no new special bank: `SpecialSequenceFile` returns done for
source selection zero without replacing the current sequence. It does not mean stop animation.
The native action slot's copied index is its original slot position; it remains import provenance,
not a new authored behavior selector.

These are validated catalog bindings and a bounded source importer, not complete
graph conversion or a new animation player. Runtime presentation, script slot
access and AI enumeration still require adoption.

## Explicit AI parameters

The enemy row inherits these fields individually; blank inherits and zero, `disabled` or `none`
overrides. Every field is required after inheritance. Quantities use unsigned 32-bit storage
rather than preset indices or source byte/halfword limits. Named policies reuse the existing
zone-table domains; switches use `enabled`/`disabled`.

| Columns | Units and behavior |
|---|---|
| `facing_turn_scale` | Angular step is scale times 8 at collision radius <=128, times 2 above it, in 1/4096-turn units per issued command. Zero disables target facing; this is not a waiting delay despite older native member names. |
| `wander_move_period,wander_rest_period` | Wander-update counts. At a phase boundary a masked draw below 44 out of 128 repeats that phase. A zero move period never walks. |
| `wander_restart_exponent` | Restart draw mask is `(2^exponent)-1`; domain 0..30 because the actual masked-random API requires a positive signed range. Import takes the source rate's low five bits and retains the complete source rate as provenance. |
| `step_height,tile_step_limit` | Rise/drop threshold in world height units and maximum combined x/z tiles in a movement step, including gap crossing. Tile limit is at least one. |
| `view_angle,perception_range_squared` | Field of view 0..360 degrees and far perception distance squared in world units squared. The cosine uses the integer-truncated half-angle; near perception is capped at 1536 squared. |
| `relation_category,flee_rule` | Existing named initial relationship and flee policies; the latter includes the fleeing-status rule. |
| `avoided_trap_marks` | Flags `flag_100`, `flag_200`, `disabled`, or `none`: existing room navigation marks, not guessed physical trap classes. |
| `approaches_target_point,chases_lost_target` | Approach a nearby target's current point; chase a lost target's last tile rather than look around. |
| `walks_to_waypoints` | Use active room waypoints for eligible candidates, except under patrol-combat behavior. |
| `area_lock,ignores_line_of_sight` | Keep ground movement in the current area unless stuck; bypass the body-height sight-line check while retaining range/view checks. |
| `decays_hostility,shares_ally_hostility` | Neutralize hostility after 121 unperceived perception updates; adopt allies' hostilities. |
| `hostile_on_harm,hostile_on_unprovoked_harm` | Become hostile to an attacker (only Ashley when both are enabled); become hostile on harm not retaliating for own earlier harm. |
| `can_ally_with_ashley` | Ashley's beneficial action may form an alliance; harm from Ashley ends it. |
| `orbiting_boss` | Use the orbiting-boss state instead of the room decision state. This explicit policy is independent of optional original subtype mappings. |

Room saved settings still override relationship, hostility, flee and terrain policy: original
saved bits 1..11 replace settings bits 21..31, leaving bits 0..20 template-owned. Movement flags
0xC0 retain the existing live terrain mask rather than applying the template's mask.
Source terrain selectors 1 and 2 share an effective mask but remain distinct import provenance.
Collision radius, waypoint availability and selected room decision remain runtime inputs.

These meanings follow `ActorSettings`, `Wander`, `TargetApproach`, `ActorCommands`,
`DecisionPrimitives` and the existing room trap-mark contract. The catalog defines orbiting
policy but does not allocate its state or select a room decision: runtime binding and lifecycle
adoption remain open. Wider storage does not establish wider live arithmetic.

### Source preset import

`Extract::ImportEnemyAiParameters` bounds-checks the original BATTLE image and
resolves the packed template settings into explicit native parameters. It reads
the first halfword of each view/height pair, six-byte wander records, the four
facing scales and terrain masks, and eight squared perception ranges. Wander
restart uses the rate's low five bits. It imports orbiting policy from original
subtypes `0xAC`/`0xAD`, rather than requiring a native consumer to recover it from
compatibility data.

This importer does not apply room saved flags, collision-radius scaling,
waypoint availability, near-distance capping or view-cosine calculation; those
remain runtime operations on the imported parameters. Graph emission must retain
the packed word and module source in provenance/dependency ownership. This is a bounded
source decoder, not complete graph emission or a publishing converter.

## Definition row emission

`Extract::ImportEnemyDefinition` emits enemy-family tables, text and sorted
unique dependency paths from checked source rows, explicit semantic bindings,
provenance, a body plan and the AI/actor/animation importers. It publishes nothing.

The six source limbs map through validated body-plan **order**, not incoming
vector or lexical order. Every part, directed damage share (including zero),
four-slot action array, repeated mobility reference and explicit refusal is
retained. An empty source name emits `none`, rather than inheriting a species
name. Scalar fields preserve their source values before runtime scaling,
variance and masking; AI switches/enums/flags use their schema's named domains.
Action names must identify exactly one nonzero entry in the supplied source
catalog. Invalid source rows, body order/bones, part indices, provenance
kind/model/AI/template-index mismatches and inconsistent archetypes fail.

`ReadEnemySourceRecords` authenticates original ZND filename/zone selectors,
derives SHA-256 and `ZndTemplateOffset` positions from the actual source, and
retains each original template beside its checked fields and provenance.
It reuses `DecodeZoneEnemyRecords` for exact ZUD read extents and reserved/slot
checks, as does the existing zone converter. It reads no authored zone/enemy CSVs,
requires only the shared action table for field projection, and neither resolves
room membership nor converts textures. Empty zones remain valid; malformed
containers, inconsistent selectors and unresolved ZUD/actions fail. A row emitter
alone still does not authenticate caller-supplied provenance.

`ReadEnemySources` collects every raw ZND in the resource store's manifest,
sorted by source path and original slot. Empty zones retain their source hashes.
Noncanonical/invalid filenames, non-raw entries, missing files and manifest-size
mismatches fail. Each distinct original archetype loads through its real typed
producer before recipe sharing; producer errors retain zone/archetype context.
The owned collection retains every original and typed resource.
It accepts `DataStore::LoadResources`, needs no valid old
zone/enemy CSVs, and publishes no active store, SQL cache or files. Its zone
dependency list is not the complete final graph dependency set.

Returned dependencies include BATTLE, SLUS, ZND, the archetype/body and selected
secondary SHP/special SEQ sources. Before publication, the aggregate converter
must hash them and include the transitive resource/equipment/text dependencies,
validate the complete pending graph against real producers, and publish it
transactionally through existing ownership rules. Semantic graph emission and
publication remain open.

## Source body plans

`ReadLimbDisplayNames` shares the bounded BATTLE label reader with asset labeling:
the original pointer table, plain-text bounds/termination checks and removal of
the leading UI marker have one implementation. A graph importer requires this
source; optional informational labeling retains its existing missing-file policy.

`ImportEnemyBodyPlan` projects a typed SHP body and those labels into all six
source-ordered parts. As in native spawning, the first bone whose **low** limb
nibble is source index plus one supplies the anchor and name tag. High-nibble
matches and later duplicates do not replace it. An untagged part retains bone
zero and empty name, even if bone zero itself has a different tag. A tagged bone
with name zero retains its actual anchor and empty name. Missing skeletons,
out-of-range selected name tags and a nonempty source name zero fail.

Part keys derive from labels, expanding `R.ARM`, `L.ARM`, `R.LEG` and `L.LEG` to
`right-arm`, `left-arm`, `right-leg` and `left-leg`. Empty labels use `unlabeled`;
collisions take the next free `-2`, `-3` suffix in source order. Display text
retains the original label. The caller supplies a semantic body-plan ID and owns BATTLE/body
dependencies; a skeleton anchor is not a glTF scene-node index.

## Source archetype sharing

`CanonicalEnemyArchetypes` groups already validated source recipes for aggregate
import. Only each root's ID, original path and hash are excluded from equality.
Every header field and the complete body, weapon, shield, common bank and battle
bank must match, including optional presence, model identities, model-owned
special-bank references and payloads. Similar names or appearance are not proof
of equivalence. Distinct model identities stay distinct even when their geometry
looks identical.

The lexically first existing archetype ID owns an equivalent group, independent
of input order. Repeated identical snapshots are accepted; missing bodies,
invalid IDs and conflicting snapshots of one ID fail. No assets, manifest aliases
or enemy identities are published. The aggregate importer must retain **every**
original root and its
transitive resources as dependencies and every original enemy as provenance.
Equipment, actor policy, stats, AI, actions and drops still need comparison before
enemy definitions can share; archetype equivalence alone is insufficient.
