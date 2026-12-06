# Current Handoff

## Current state

Verified code revision: `main` at `51850f84d2ee5d75e4e9dbbab2681fe7b73dbbed`.
The owner authorized work through closure of
[#199](https://github.com/JEschete/VS-NativePort/issues/199), including its blockers.
It remains open: the shared prerequisites below do not establish relational enemy or typed zone adoption.

- The maintained-code prerequisites #559 and #531 are closed.
- #567 and #568 are closed. Offline conversion tracks composite dependencies, and runtime zone-table
  reuse compares captured authoring content rather than timestamps or sizes. Failed reloads report errors.
- #199's movement and gait capabilities have named domains with lossless authoring migration.
  [Movement checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7464490345).
- Optional scalar overrides now distinguish absence from explicit zero or `none` through layers and SQLite.
  [Override checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7464850590).
- Field-level inheritance expands after layers merge, rejects cycles and missing parents, and revalidates
  merged rows. #569 is closed: optional references remain absent through alias resolution and SQL NULL
  storage without disabling foreign keys.
  [Inheritance checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7465179175).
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

The current work adds immutable external identity snapshots to the catalog compiler so forthcoming enemy
definitions can reference JSON/manifest-owned archetypes and rooms without duplicate authored CSV tables.
Verify cache invalidation and SQL reference enforcement, publish that interface, then implement the native
species/body-plan and complete enemy/loadout definitions and their producers.

The remaining core work is Species / EnemyDef / Loadout / Loot / Spawn catalogs and typed loading,
including semantic definition and persisted spawn identities, complete source-variant reconciliation,
named body-part references, inheritance of joined maps, and validation of all shared references.
The approved archived enemy scheme is linked from plan section 9. Its illustrative values are not source facts.

The current zone tables still build `ZndTemplate` bytes. `ConvertedZones` rebuilds a ZND container for
`RoomLoadingLive`, and enemy spawning starts from `CharacterInit`. Replace this production path with
immutable native definitions and independently owned instances; keep exact legacy encoding offline.
CombatLab's encounter catalog also still reads raw zone templates and must adopt the same definitions.

## Open limits

- EC-04-T-ZND remains active. No complete native enemy catalog has been implemented.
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
