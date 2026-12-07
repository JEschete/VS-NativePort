# Current Handoff

## Current state

Verified starting revision: `main` at `d76f71ab30a370bde32b0ec6a0fa50023e0ed469`.
The owner authorized work through closure of
[#199](https://github.com/JEschete/VS-NativePort/issues/199), including blockers.
It remains open. Publication and exact-revision CI for transactional enemy
registration are recorded in the [issue checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7474771295).

- Maintained-code prerequisites #559/#531, dependency tracking #567,
  zone/model freshness #568/#571 and optional-reference preservation #569 are closed.
- #198 is closed: production room loading owns a typed `RoomInstance`;
  EC-04-T-MPD is retired.
- Inherited catalogs cover body plans, species, weapon components, armor,
  equipment assemblies, loadouts, loot and enemy scalars/part/AI/action data.
- `LoadEnemyCatalogGraph` composes the complete graph with concrete body,
  special-animation and weapon/material producers. The optional `enemy-csv` v1
  family now publishes owned immutable graphs through transactional `DataStore`
  registration; source emission and production actors are not implemented.
- `catalog.enemies` is one global output anchored to `BATTLE/BATTLE.PRG`, with
  other consumed sources recorded as hashed dependencies. It owns every graph
  CSV/schema file. Items/materials/actions remain shared catalogs.
- Native text and resource identities load before graph validation. Cache hits
  revalidate concrete resources; failed loads publish neither cache nor store.
  `EnemiesShared` retains earlier snapshots.
- Native text keeps typed checks: `text.catalog.en` is reserved by
  `CatalogDatabase`, not an SQL identity table.
- Typed model/bank/archetype readers own their components and need no live Game
  event-stride table. Explicit legacy reconstruction still validates source strides.
  Typed weapon loading binds materials to real palette rows, including the
  explicit `material.none`/iron compatibility policy.

## Work in progress and next step

Continue #199 using its bounded #200/#58/#47 handoffs and the
[data contracts](plan/DATA_CONTRACTS.md). Do not require whole neighboring-issue
closure where a verified shared contract suffices, or weaken #199's own gates.

Finish the native identity/consumed-field contract and emit the graph from source
through the existing manifest and layer/SQLite pipeline. Reuse native code,
existing zone codecs and Git history. Preserve authored edits, complete hashed
dependency ownership and stable repeat conversion. The registration fixture has
a converted synthetic archetype and a nonempty enemy graph; it is not corpus
conversion or production gameplay evidence.

The template `model_id` is not the ZUD visual model ID. Allocation, secondary-body
policy, actor identity and script lookup consume the former; `ZoneEnemyModel`
also reads the template byte. Native identity must preserve this explicitly and
must not fall back to the optional, non-inherited original-record provenance.
See the [identity trace](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7472322895).

Then integrate native Zone membership/environment, room-owned Spawn bindings,
all-zone reconciliation and real consumers. Current zone tables still build
`ZndTemplate` bytes, `ConvertedZones` rebuilds ZND for `RoomLoadingLive`, and
spawning starts from `CharacterInit`. CombatLab also reads raw templates.
Replace these with immutable definitions and independent instances; keep original
reconstruction offline.

## Contracts to preserve

- Follow [enemy catalogs](pipeline/ENEMY_CATALOGS.md),
  [behavior bindings](pipeline/ENEMY_BINDINGS.md),
  [equipment templates](pipeline/EQUIPMENT_TEMPLATES.md) and
  [model readers](pipeline/MODEL_READERS.md). Archived examples are not source facts.
- Preserve unnamed/zero-HP parts and untagged bone-zero/name-zero fallbacks.
  Mobility zero retains a first-part planning reference with status checks disabled.
- Preserve directed damage shares, exact equipment stats, rational loot
  denominators and RNG order. Do not reapply material bonuses to final stats.
  Mutable equipment uses the player's equipment system.
- Appearance is separate from item identity. Blade-only cinematic weapons are
  nondropping; absent special animation means no new bank, not stop animation.
- Keep declared battle banks whose bone counts differ from the body:
  `ParseBattleSequence` deliberately skips a nonzero mismatch. Special-action
  binding separately requires compatible counts.
- Preserve saved room settings, waypoint/movement gates, preset distinctions and
  unused source bits. Wider native storage does not imply wider live arithmetic.

## Open limits

- EC-04-T-ZND remains active. Source emission, complete actor identity, native
  zone/environment and room-owned Spawn contracts are incomplete.
- Room references and saves retain positional identities; migrate persisted
  identities alongside definitions, without a parallel identity framework.
- Catalogs are not adopted by production spawning, mutable equipment, AI,
  actions, death/drop, bestiary or CombatLab.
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
