# Current Handoff

## Current state

Verified starting revision: `main` at `1e5279cabed10e80e9f8d2eda3965a50e20da0c6`.
The owner authorized work through closure of
[#199](https://github.com/JEschete/VS-NativePort/issues/199), including blockers.
It remains open. Publication and exact-revision CI for explicit actor policy
are recorded in the [issue checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7475221817).

- Maintained-code prerequisites #559/#531, dependency tracking #567,
  zone/model freshness #568/#571 and optional-reference preservation #569 are closed.
- #198 is closed: production room loading owns a typed `RoomInstance`;
  EC-04-T-MPD is retired.
- Inherited catalogs cover body plans, species, components, armor, equipment
  assemblies, loadouts, loot, enemy scalars/part/AI/action data and actor policy.
- The complete graph uses concrete body, animation and equipment producers,
  with optional transactional `DataStore` registration. Source emission and
  production actor construction are not implemented.
- `enemy-csv` v2 requires the actor-binding table; v1 is refused rather than
  supplied inferred policy. `catalog.enemies` is one output anchored to BATTLE,
  with all other consumed sources hashed as dependencies and every graph
  CSV/schema owned by that output. Items/materials/actions remain shared.
- Actor bindings contain an optional compatibility model selector, a separate
  secondary character-model reference and named model-less policy. An absent
  row inherits the complete parent binding; a present row replaces it. Native
  identity remains the enemy ID/catalog handle, not provenance or a new registry.
- Native text and resource identities load before graph validation. Cache hits
  revalidate concrete resources; failed loads publish neither cache nor store.
  `EnemiesShared` retains earlier snapshots.
- `text.catalog.en` keeps separate typed checks, not an SQL identity table.
  Typed model/bank/archetype readers need no live Game event-stride table;
  explicit legacy reconstruction still validates source strides.

## Work in progress and next step

Continue #199 using its bounded #200/#58/#47 handoffs and the
[data contracts](plan/DATA_CONTRACTS.md). Do not require whole neighboring-issue
closure where a verified shared contract suffices, or weaken #199's own gates.

Emit the graph from source through the existing conversion/manifest pipeline.
Preserve every consumed field, semantic identities, distinct source variants,
authored edits, complete hashed dependencies and stable repeat conversion.
Reuse native code, zone codecs, text contributions and Git history. Synthetic
registration and binding fixtures are not source/corpus or gameplay evidence.

Do not substitute the ZUD visual model ID for template actor identity.
`SpawnRoomEnemy` uses the current template selector for allocation/body policy;
`ZoneEnemyModel` reads the selected template's model byte for its body request.
`QueueRoomEnemyParts` loads a separate SHP at the latter selector plus one,
not the ZUD weapon section. Import must resolve the actual model-file table
(including its explicit source model-zero substitution), not guess from a
filename. Native bindings name the resolved resource directly.

Then integrate native Zone membership/environment, room-owned Spawn bindings,
all-zone reconciliation and real consumers. Current zone tables still build
`ZndTemplate` bytes, `ConvertedZones` rebuilds ZND for `RoomLoadingLive`, and
spawning starts from `CharacterInit`. CombatLab also reads raw templates.
Replace these with immutable definitions and independent instances; keep original
reconstruction offline. Optional provenance must never supply gameplay defaults.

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

- EC-04-T-ZND remains active. Source emission, native zone/environment and
  room-owned Spawn contracts are incomplete.
- Actor construction, legacy script consumers and persisted identities have
  not adopted the explicit native actor binding. Migrate saves alongside
  definitions, without a parallel identity framework.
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
- Use distinct evidence prefixes for each milestone and retain referenced logs.
  Run one heavy job at a time; use focused Debug and disc-backed Release selections.
  Do not run retired promotion tooling. Comparable replays use `--fixed-frame-ticks 7`.
