# Current Handoff

## Current state

Verified code revision: `main` at `fcd887a753d0f7bcdb523ca9ba4843f10b635216`.
The owner authorized work through closure of
[#199](https://github.com/JEschete/VS-NativePort/issues/199), including its blockers.
It remains open: catalog prerequisites do not establish production enemy or typed zone adoption.

- The maintained-code prerequisites #559 and #531 are closed.
- #567 and #568 are closed. Offline conversion tracks composite dependencies, and runtime zone-table
  reuse compares captured authoring content rather than timestamps or sizes. Failed reloads report errors.
- Movement/gait capabilities have named domains. Optional scalar overrides distinguish absence from zero
  or `none`. Inheritance expands after layers merge and rejects missing parents, cycles and invalid rows.
  #569 is closed: optional references remain absent through alias resolution and SQL NULL storage.
  [Inheritance checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7465179175).
- External identity snapshots now let CSV catalogs reference separately validated JSON/manifest producers
  without duplicate authored tables. They participate in cache invalidation and SQL foreign keys.
  [Identity checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7466134195).
- #198 is closed. Production room loading owns a typed `RoomInstance`; EC-04-T-MPD is retired.

## Work in progress and next step

Continue #199, using its bounded #200/#58/#47 handoffs and the
[data contracts](plan/DATA_CONTRACTS.md). Do not substitute full neighboring-issue closure for a
verified shared contract or weaken #199's own gates.

The verified ownership slice replaces the spawn template's encoded equipment pointer with owned values.
`CharacterTemplate` owns its optional weapon, shield, accessory and limb armor payload; decoding no
longer borrows `CharacterInit`. The live host still calls the existing Items builders. These values
retain the existing Items layouts and widths; this is not completion of live inventory migration (#542).
See the [ownership checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7465533493).
The [relational equipment-loot checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7465734359)
adds exact rational chances and explicitly ordered rolls through the existing catalog compiler.
These catalogs are not yet emitted from source data or consumed by production death/drop handling.

The current model slice adds `BodyPlanCatalog`: ordered semantic part keys, authored display text and
explicit skeleton anchors, with schema/layer loading and catalog-owned references. It does not impose
six-part, byte-index or fixed-name storage limits. Verify and publish this slice, then integrate it into
species and complete enemy/loadout definitions, source conversion and actual actor bindings. See the
[catalog contracts](pipeline/ENEMY_CATALOGS.md). No new source producer or runtime adoption is claimed.

The remaining core work is Species / EnemyDef / Loadout / Loot / Spawn catalogs and typed loading,
including semantic definition and persisted spawn identities, complete source-variant reconciliation,
named body-part references, inheritance of joined maps, and validation of all shared references.
The approved archived enemy scheme is linked from plan section 9. Its illustrative values are not source facts.

The current zone tables still build `ZndTemplate` bytes. `ConvertedZones` rebuilds a ZND container for
`RoomLoadingLive`, and enemy spawning starts from `CharacterInit`. Replace this production path with
immutable native definitions and independently owned instances; keep exact legacy encoding offline.
CombatLab's encounter catalog also still reads raw zone templates and must adopt the same definitions.

## Open limits

- EC-04-T-ZND remains active. Complete species, enemy and loadout catalogs are still missing.
- Missing informational limb labels do not establish unused limbs or absent bone bindings. Preserve
  untagged limbs' bone-zero/name-zero fallback and all stats/actions where the native rule applies.
- Room references and saves still retain positional zone/template/spawn identity. Migrate persisted
  identities with the new definitions, without introducing a parallel identity framework.
- The inheritance primitive handles scalar fields and list references, not join-table map expansion or
  final typed completeness. Native loaders must enforce those contracts after expansion.
- #200's archetype handoff still rebuilds ZUD archives; #58's semantic inventory persistence does not
  retire live equipment consumers (#542).
- Exact equipment values, rational drop probabilities and RNG order, similarly named variants,
  actual authored combat/drop/bestiary behavior, and reset/cancel/unload/reentry/save restoration remain gates.
- All-zone reconciliation, seeded cold reads and a real native consumer exceeding an old file limit
  remain required. Synthetic capacity tests and successful process exits are not substitutes.
- Room scripts and the event VM still run bytecode (#202). PS1 save import and complete story/NG+
  round trips remain EC-09 work.
- Other tracked follow-ups include #556, #557, #558, #552, #554, #562 and #566.
- Run one heavy job at a time. Use focused Debug selections and Release for disc-backed tests.
  Do not run retired promotion tooling. Deterministic replays use `--fixed-frame-ticks 7`.
