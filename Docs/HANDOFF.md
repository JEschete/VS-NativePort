# Current Handoff

## Current state

Verified starting revision: `main` at `d7e7d730b03a7d26b23e56751d64e4d8d85ddc2d`.
The owner authorized work through closure of
[#199](https://github.com/JEschete/VS-NativePort/issues/199), including blockers.
It remains open: catalog/resource checkpoints are not production adoption.
Publication and exact-revision CI are recorded on the issue.

- Maintained-code prerequisites #559/#531, dependency tracking #567,
  zone/model freshness #568/#571 and optional-reference preservation #569 are closed.
- #198 is closed: production room loading owns a typed `RoomInstance`;
  EC-04-T-MPD is retired.
- Typed inherited catalogs cover body plans, species, weapon components, armor,
  equipment assemblies, loadouts, loot and enemy scalars/part/AI/action data.
  `LoadEnemyCatalogGraph` now composes their SQL loaders with concrete body,
  animation and equipment-appearance bindings, returning owned definitions without
  publishing the cache; [graph checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7474203403).
- External resource identities come from validated manifest registrations.
  Native text keeps separate typed checks: `text.catalog.en` is reserved by
  `CatalogDatabase`, not an SQL identity table.
- Original enemy provenance is optional, non-inherited and never a gameplay fallback;
  [provenance checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7472533779).
- Stable-ID model/bank readers and archetype assembly own their components.
  Enemy animation validation resolves the actual body and bank, even on SQL-cache hits;
  [binding checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7472106836).
- Named and embedded banks have typed ownership without discarded SEQ encoding;
  [named](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7472665629) and
  [embedded](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7473236956) checkpoints.
  Native readers validate events with named forms, not live Game stride tables;
  [event checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7473505575).
  Explicit legacy reconstruction still validates source strides.
- Typed weapon loading binds semantic materials to actual palette rows, including
  explicit `material.none`/iron compatibility;
  [weapon checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7473806121).

## Work in progress and next step

Continue #199 using its bounded #200/#58/#47 handoffs and the
[data contracts](plan/DATA_CONTRACTS.md). Do not require whole neighboring-issue
closure where a verified shared contract suffices, or weaken #199's own gates.

Wire the complete graph loader into transactional `DataStore` registration, then
source emission using the existing manifest and layer/SQLite compiler.
Items/materials/actions remain shared dependencies, not duplicate enemy catalogs.
Native text and resources must be ready before typed graph validation; cache and
global store publication must remain after it. Native readers do not require Game
initialization. Keep failed loads from replacing earlier owned snapshots.

No new enemy converter registration or global source-ownership policy has been
implemented. Inspect the shared ZND conversion contract before choosing one.
`EnemyCatalogGraphSources` covers the existing partial definition contracts,
not all consumed fields or runtime adoption.

Then finish consumed definition fields and actor identity, room-owned Spawn
loading, all-zone reconciliation and production adoption. Current zone tables
still build `ZndTemplate` bytes, `ConvertedZones` rebuilds ZND for
`RoomLoadingLive`, and spawning starts from `CharacterInit`. CombatLab also reads
raw templates. Replace these with immutable definitions and independent instances;
keep original reconstruction offline.

Do not substitute a ZUD visual model ID for the template actor selector.
Allocation, secondary-body policy, actor identity and script lookup consume the
latter; `ZoneEnemyModel(zud)` also reads the template byte. Native identity binding
is pending; [identity trace](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7472322895).

Archetypes retain declared banks even when a battle bank has a different bone count:
`ParseBattleSequence` skips a nonzero mismatch. Special-action binding separately
requires compatible counts. See [model readers](pipeline/MODEL_READERS.md).

## Contracts to preserve

- Follow [enemy catalogs](pipeline/ENEMY_CATALOGS.md),
  [behavior bindings](pipeline/ENEMY_BINDINGS.md) and
  [equipment templates](pipeline/EQUIPMENT_TEMPLATES.md).
  Archived scheme examples are not source facts.
- Preserve unnamed and zero-HP parts and untagged bone-zero/name-zero fallbacks.
  Mobility zero retains a first-part planning reference with live status checking
  disabled rather than removing the binding.
- Preserve sparse directed damage shares, exact equipment stats, rational loot
  denominators and RNG order. Do not reapply material bonuses to final stats.
  Mutable equipment uses the player's equipment system.
- Appearance is separate from item identity. Blade-only cinematic weapons are
  nondropping; absent special animation means no new bank, not stop animation.
- Preserve saved room settings, waypoint/movement gates, preset distinctions and
  unused source bits. Wider native storage does not imply wider live arithmetic.

## Open limits

- EC-04-T-ZND remains active. Source producers, native zone membership/environment,
  Spawn catalogs and integrated loading are incomplete.
- Room references and saves retain positional identities; migrate persisted
  identities alongside definitions, without a parallel identity framework.
- Native catalogs are not source-emitted or adopted by production spawning,
  mutable equipment, AI, actions, death/drop, bestiary or CombatLab.
- Production archetypes still rebuild ZUD. SHP/WEP geometry validation still uses
  encoders; typed banks do not establish playback or #200/#203/#205 completion.
- `CharacterTemplate` owns equipment values but uses Items layouts/builders;
  #58 does not retire live consumers (#542).
- Distinct similarly named variants, authored controller combat/equipment/drop
  behavior and reset/cancel/unload/reentry/save restoration remain required.
- All-zone reconciliation, seeded cold reads and real production consumption
  beyond an old format limit remain required; synthetic capacity tests do not suffice.
- Event bytecode (#202) and PS1 save/story/NG+ migration (EC-09) remain separate.
  Other follow-ups: #556, #557, #558, #552, #554, #562, #566.
- #570 tracks existing render-test size findings; the baseline is unchanged.
- Run one heavy job at a time. Use focused Debug and disc-backed Release selections.
  Do not run retired promotion tooling. Comparable replays use `--fixed-frame-ticks 7`.
