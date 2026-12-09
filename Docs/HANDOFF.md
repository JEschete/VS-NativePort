# Current Handoff

## Current state

The latest verified implementation is `8c0c4581076d3fda142276a93b24cac05da216a0`
(exact-revision CI
[run 48234705424](https://github.com/JEschete/VS-NativePort/actions/runs/48234705424)
succeeded). The owner authorized work through closure of
[#586](https://github.com/JEschete/VS-NativePort/issues/586), now closed, and then
[#199](https://github.com/JEschete/VS-NativePort/issues/199), which remains open.

This revision is milestone 1 of #199's
[adopted design](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7533870481).
Its evidence is on
[the M1 comment](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7541280509).

- **Rooms.** Each enemy placement in `room.json` names its semantic `enemy`. It
  keeps its zone template only as `template`, the `enemy-imports.csv` row, for
  traceability. The room converter is version 10, and the game refuses older
  rooms.
- **Loaders.** They refuse an enemy the catalog does not define, and any enemy
  placement when the data has no enemy catalog.
- **Extraction.** A full `VS.Extract extract` publishes the enemy graph before
  the rooms. This fixed [#589](https://github.com/JEschete/VS-NativePort/issues/589).
- **Content ledger.** Resynchronized, which fixed
  [#587](https://github.com/JEschete/VS-NativePort/issues/587).
- **Regression gate.** The Debug gate runs its tests in three parts
  ([#590](https://github.com/JEschete/VS-NativePort/issues/590)).

Production still spawns from the legacy zone `CharacterInit` records. Kill and
bestiary behavior remains kind-based, which the
[enemy identity policy](pipeline/ENEMY_IDENTITY.md) keeps compatible through
each species' `legacy_kind`.

## Next step

Continue #199 with the milestones that the
[M1 comment](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7541280509)
plans, in order:

1. **M2.** Build an enemy's `CharacterTemplate` from the published catalog by
   its `enemy` ID. An `[extract]` test compares it field for field with the
   ZND-decoded template of every imported row.
2. **M3.** Production spawning requires the enemy graph and has no raw ZND
   fallback.
3. **M4.** Zone records get semantic IDs and audio references. The ZND template
   tables are no longer published, and vs.zone v1 is deleted.
4. **M5.** Room spawning builds through the catalog. Retire EC-04-T-ZND.
5. **M6.** Kills, the bestiary, saves and transitions use that path
   ([#573](https://github.com/JEschete/VS-NativePort/issues/573)).
6. **M7.** Fight a native variant outside its source zone in a controller
   replay.
7. **M8.** Verify determinism and invalidation.
8. **M9.** Run the full gates, post the closing evidence and close #199.

## Open limits

- [#592](https://github.com/JEschete/VS-NativePort/issues/592): every process
  that opens data with the enemy catalog revalidates the whole graph. The data
  stage measured 55.0 s in Debug against 5.70 s without the catalog. Since M1,
  every fresh extraction publishes the catalog.
- A room's bound `enemy` is not yet a recorded dependency of its
  `enemy-imports.csv` row. After an identity migration only
  `VS.Extract rooms <dir> --force` binds the rooms again (M8).
- The fixes for [#588](https://github.com/JEschete/VS-NativePort/issues/588)
  (labelled room glTF against its schema) and
  [#570](https://github.com/JEschete/VS-NativePort/issues/570) are on
  `easy/closures`, which the owner merges. Until then:
  - the #588 schema subtests fail against extracted data;
  - a header-widened `--tidy` scan reports #570's two `LegacyGpuTests.cpp`
    findings as new. They are baselined under renumbered Catch2 names;
    [#591](https://github.com/JEschete/VS-NativePort/issues/591) tracks the
    keys.
- Persisted enemy-state restoration and zone and room transitions remain
  unverified.
- Do not close #199 until every original acceptance gate and its
  exact-revision CI are verified. Keep adjacent issue work out of scope unless
  its contract blocks these gates. Follow
  [ENEMY_IDENTITY.md](pipeline/ENEMY_IDENTITY.md),
  [ENEMY_CATALOGS.md](pipeline/ENEMY_CATALOGS.md),
  [ENEMY_BINDINGS.md](pipeline/ENEMY_BINDINGS.md) and
  [ZONE_DEFINITIONS.md](pipeline/ZONE_DEFINITIONS.md).
