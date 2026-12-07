# Current Handoff

## Current state

Verified code revision: `main` at `a687ac1c355df89fd9fcc90927c3260347a5455e`.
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

The [body-plan checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7466302317)
provides ordered semantic part keys, display text and explicit skeleton anchors through schema/layer
loading and catalog-owned references, without six-part, byte-index or fixed-name storage limits.
The [species checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7466537695)
integrates those definitions into `SpeciesCatalog`, with native-text references,
the shared bestiary/combat class domain, optional source-kind provenance and required archetype-body
validation. It owns resolved body plans and revalidates external bodies/text even on a SQL cache hit.
See the [catalog contracts](pipeline/ENEMY_CATALOGS.md).
No new source producer or runtime adoption is claimed.

The [reference-removal checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7467155289)
adds opt-in explicit `none` reference overrides. Empty cells mean inheritance;
equipment removal is a distinct value preserved through SQL `NULL` and checked metadata.
Cache integrity checks run on the query-only memory snapshot, because a read-only SQLite file
connection skips CHECK validation.
The [loadout observations](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7466802012)
also require preserving appearance separately from item identity and supporting nondropping,
blade-only cinematic equipment without inventing grips.

The [loadout checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7467450160)
adds `LoadoutCatalog`: inherited weapon/shield/accessory references and named-part armor
maps, sharing the scalar inheritance validator's graph. It requires equipment-kind validation on
every load and body-plan compatibility at enemy binding.
No production equipment-template producer or runtime adoption is claimed.

The [armor checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7467894446)
provides complete initial armor/accessory/shield-base values through `ArmorTemplateCatalog`,
semantic item/material/model references, inherited overrides, item-kind-derived categories and
appearance validation. The [component checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7468142683)
adds complete blade/grip/gem values through `WeaponComponentCatalog`, sharing numeric/material
validation with armor and retaining distinct component shapes, named domains and field units.
The [assembly checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7468452034)
provides `EquipmentTemplateCatalog`: owned weapon/shield assemblies, replaceable ordered
socket arrays, native-text names and the real equipment-kind resolver for loadouts. Blade/grip
compatibility shares the menu's table. Blade-only assemblies retain no grip/sockets.
The [binding checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7468775435)
adds `ValidateEnemyBinding`: actual equipment-snapshot revalidation, named-part
checks and refusal of positive drops from absent equipment or blade-only weapons. Zero-chance
absent slots remain valid. This validator does not execute loot or provide production adoption.
The [enemy scalar checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7469101637)
adds `EnemyCatalog`, integrating the validator with owned species/loadout/loot/
equipment dependencies and inherited initial stats, movement and status scalars, native-text
name overrides and body-validated archetype overrides.
The [part-map checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7469378795)
adds inherited named-part statistics and directed DP-splash maps, using the same
enemy inheritance graph and requiring complete body-plan coverage. Zero-HP parts remain present;
damage shares stay sparse, preserve direction and need not sum to 100.
The [part-binding checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7469532069)
adds replaceable semantic mobility arrays and default-target bindings. Imported
zero mobility indices must retain a first-part reference for planning with live status checks
disabled; treating them as absent would change the existing planning behavior.
Current work adds replaceable per-part action arrays, validates identities against the actual
owned action catalog, and requires producer validation of special banks against each resolved
archetype, including cache hits. AI parameters and complete import provenance remain. Next
complete those models and Spawn loading, then source producers and adoption.
Final supplied part stats must not receive material bonuses again. Mutable instances belong to the existing
player equipment system.

The remaining core work is complete EnemyDef / Loadout / Spawn catalogs and integrated typed loading,
including semantic definition and persisted spawn identities, complete source-variant reconciliation,
named body-part references, inheritance of joined maps, and validation of all shared references.
The approved archived enemy scheme is linked from plan section 9. Its illustrative values are not source facts.

The current zone tables still build `ZndTemplate` bytes. `ConvertedZones` rebuilds a ZND container for
`RoomLoadingLive`, and enemy spawning starts from `CharacterInit`. Replace this production path with
immutable native definitions and independently owned instances; keep exact legacy encoding offline.
CombatLab's encounter catalog also still reads raw zone templates and must adopt the same definitions.

## Open limits

- EC-04-T-ZND remains active. Species source conversion and complete enemy/loadout catalogs are missing.
- Missing informational limb labels do not establish unused limbs or absent bone bindings. Preserve
  untagged limbs' bone-zero/name-zero fallback and all stats/actions where the native rule applies.
- Room references and saves still retain positional zone/template/spawn identity. Migrate persisted
  identities with the new definitions, without introducing a parallel identity framework.
- Joined armor maps and equipment payloads have typed catalogs; source producers and mutable instance
  construction are absent. Action-list replacement and final enemy graph completeness remain outstanding.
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
