# Asset Pipeline: enemy behavior bindings

[Relational enemy catalogs](ENEMY_CATALOGS.md)

These are validated catalog contracts under
[#199](https://github.com/JEschete/VS-NativePort/issues/199), not production runtime adoption.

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
| `catalogs/enemies/enemy-actions.csv` | `id,set,order,action,animation` | Stable patch identity, owning array, contiguous evaluation order, semantic action ID and optional special animation-bank ID. |

The part map's `actions` field follows the same scalar inheritance as its stats: blank inherits,
`none` clears, and a different set replaces the whole array. Each action row explicitly names an
action/animation or `none`; blank row fields are errors, not inherited slots. Empty slots, repeated
actions and their order remain intact. The catalog does not impose the original four-slot limit.
Missing sets, orphan rows, duplicate/gapped orders and unresolved actions are errors.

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

Model glTF already owns named banks in `ShpModelDocument::sequences`, with original special slots
mapped through `sequence_bank_ids.special`. Source conversion must resolve special selections
through those producers (including the native material/model exception), not author new slot IDs.
An absent animation binding means no new special bank: `SpecialSequenceFile` returns done for
source selection zero without replacing the current sequence. It does not mean stop animation.
The native action slot's copied index is its original slot position; it remains import provenance,
not a new authored behavior selector.

These are validated catalog bindings, not a new animation player, converter or production actor
action consumer. Runtime presentation, script slot access and AI enumeration still require adoption.
