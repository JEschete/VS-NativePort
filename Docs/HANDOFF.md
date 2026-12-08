# Current Handoff

## Current state

The latest verified implementation is `189e5e0f0149637b5ce5383d5d4ee5ad4f3549a3`
(exact-revision CI
[run 48174009108](https://github.com/JEschete/VS-NativePort/actions/runs/48174009108)
succeeded). The owner authorized work through closure of
[#586](https://github.com/JEschete/VS-NativePort/issues/586), now closed, and then
[#199](https://github.com/JEschete/VS-NativePort/issues/199), which remains open.

The [enemy identity policy](pipeline/ENEMY_IDENTITY.md) assigns every original
`(source,template_index)` its enemy, species and body plan.
`VS.Extract enemy-bindings` writes the local mapping, and `VS.Extract enemies`
publishes the graph from it. The local `Native\data` holds the published graph:
455 bindings, 415 enemies, 168 species and 48 body plans. The evidence is on
[the #586 closing comment](https://github.com/JEschete/VS-NativePort/issues/586#issuecomment-7533045438).

Room JSON's stable template ID, which is provenance, reaches the live
actor-instance table. Production still spawns from legacy zone `CharacterInit`
records. Kill/bestiary behavior remains kind-based, which the policy keeps
compatible through each species' `legacy_kind`.

## Next step

Work on #199 in this order:

1. Give enemy placements the semantic `enemy` ID. Import resolves it once from
   the template's binding and keeps `template` as traceability. Zone definitions
   list the same IDs.
2. Construct production room enemies from the typed published catalog by that
   ID, with no inverse provenance lookup. Cover construction, asset loading,
   cancellation, retirement and room reset.
3. Continue with the remaining gates: equipment, actions and drops, kill and
   bestiary, save restoration, transitions, a native authoring edit without
   repacking, controller-driven evidence, and EC-04-T-ZND retirement.

## Open limits

- Production enemy archetypes still rebuild ZUD data. Native catalog loading and
  construction are not adopted by room spawning.
- Persisted enemy-state restoration and zone/room transitions remain unverified.
- Two local gates fail against extracted data and are not caused by #586:
  [#587](https://github.com/JEschete/VS-NativePort/issues/587) (stale content
  ledger notes) and [#588](https://github.com/JEschete/VS-NativePort/issues/588)
  (labelled room glTF against its schema). CI has no extracted data and skips
  both. #199's corpus-ledger gate needs #587 resolved.
- Do not close #199 until every original acceptance gate and exact-revision CI
  is verified. Keep adjacent issue work out of scope unless its contract blocks
  these gates. Follow [ENEMY_IDENTITY.md](pipeline/ENEMY_IDENTITY.md),
  [ENEMY_CATALOGS.md](pipeline/ENEMY_CATALOGS.md),
  [ENEMY_BINDINGS.md](pipeline/ENEMY_BINDINGS.md) and
  [ZONE_DEFINITIONS.md](pipeline/ZONE_DEFINITIONS.md).
