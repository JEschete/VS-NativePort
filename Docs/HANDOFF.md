# Current Handoff

## Current state

Verified starting revision: `main` at `036ca878a91c4076de7158230e8bad985450c95e`.
The owner authorized work through closure of
[#199](https://github.com/JEschete/VS-NativePort/issues/199), including blockers.
It remains open: catalog and resource-reader checkpoints are not production adoption.
Publication and exact-revision CI for this checkpoint are recorded on the issue,
not duplicated here.

- Maintained-code prerequisites #559 and #531, dependency tracking #567,
  zone/model freshness #568/#571 and optional-reference preservation #569 are closed.
- #198 is closed: production room loading owns a typed `RoomInstance`;
  EC-04-T-MPD is retired.
- Typed inherited catalogs cover body plans, species, weapon components, armor,
  equipment assemblies, loadouts, loot and enemy scalars/part/AI/action data.
  They share layer/SQLite compilation and immutable owned dependency snapshots.
- Original enemy provenance is optional, non-inherited and never a gameplay fallback;
  [provenance checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7472533779).
- Stable-ID model/bank readers and typed archetype assembly own their components.
  Concrete enemy animation validation uses the actual resolved body and bank,
  even on SQL-cache hits;
  [binding checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7472106836).
- Named banks use native validation without discarded SEQ encoding;
  [named-bank checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7472665629).
- Embedded SHP banks use optional typed ownership, keeping
  explicit reconstruction at byte-returning bridges and offline verification;
  [embedded-bank checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7473236956).
  Original reconstruction, source comparisons, repeat conversion and authored
  reload behavior remain covered. This does not establish production playback.
- Native bank validation and typed model/bank/archetype readers now use the
  existing named event forms without a live Game stride-table input;
  [event-validation checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7473505575).
  Explicit legacy reconstruction still checks the supplied source strides.

## Work in progress and next step

Continue #199 using its bounded #200/#58/#47 handoffs and the
[data contracts](plan/DATA_CONTRACTS.md). Do not require full neighboring-issue
closure where a verified shared contract suffices, or weaken #199's own gates.

Next complete native resource/catalog registration and source emission.
The existing `SeqEventForms` contract removes the event-table obstacle without
new metadata, default strides or Game initialization. Known operands match the
named fields; ignored bytes are retained, not interpreted. Preserve the
Content/Game boundary and validate the full dependency graph before publishing
compiled catalogs or the new `DataStore`.

Then complete consumed definition fields and actor identity, room-owned Spawn
loading, source conversion, all-zone reconciliation and production adoption.
The current zone tables still build `ZndTemplate` bytes, `ConvertedZones` rebuilds
ZND for `RoomLoadingLive`, and spawning starts from `CharacterInit`. CombatLab also
reads raw zone templates. Replace these paths with the same immutable definitions
and independently owned instances; keep legacy encoding offline.

Do not substitute an archetype header's visual model ID for the template actor
selector. Allocation, secondary-body policy and script lookup consume the latter.
`ZoneEnemyModel(zud)` also reads the template byte, not the ZUD header.
Native identity binding is pending;
[identity trace](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7472322895).

Archetype assembly retains declared banks even when a battle bank has a different
bone count: `ParseBattleSequence` skips a nonzero mismatch. Special-action binding
separately requires actual compatible counts. See
[typed model readers](pipeline/MODEL_READERS.md).

SHP/WEP geometry validation still uses encoders. Typed embedded/named banks remove
bank serialization constraints, not geometry or playback bridges. Do not claim
#200/#203/#205 completion from these APIs.

## Contracts to preserve

- Follow [enemy catalogs](pipeline/ENEMY_CATALOGS.md) and
  [behavior bindings](pipeline/ENEMY_BINDINGS.md). The archived enemy scheme is
  linked from plan section 9; illustrative values are not source facts.
- Preserve unnamed and zero-HP parts, including untagged bone-zero/name-zero
  fallbacks. Mobility zero retains a first-part planning reference with live
  status checking disabled, rather than removing the binding.
- Preserve sparse directed damage shares, exact equipment stats, rational loot
  denominators and RNG order. Do not reapply material bonuses to final stats.
  Mutable equipment belongs to the existing player equipment system.
- Keep appearance separate from item identity. Blade-only cinematic weapons are
  nondropping; absent special animation means no new bank, not stop animation.
- Preserve room saved settings, waypoint/movement gates, preset distinctions and
  unused source bits. Wider native quantities do not imply wider live arithmetic.

## Open limits

- EC-04-T-ZND remains active. Source producers, native zone membership/environment
  definitions, Spawn catalogs and integrated loading are incomplete.
- Room references and saves retain positional identities. Migrate persisted
  identities alongside definitions, without a parallel identity framework.
- Catalogs are not source-emitted or adopted by production spawning, mutable
  equipment, AI, actions, death/drop, bestiary or CombatLab.
- Production archetypes still rebuild ZUD. `CharacterTemplate` owns equipment
  values but uses Items layouts/builders; #58 does not retire live consumers (#542).
- Distinct similarly named variants, authored controller combat/equipment/drop
  behavior and reset/cancel/unload/reentry/save restoration remain required.
- All-zone reconciliation, seeded cold reads and a real production consumer
  exceeding an old file limit remain required. Synthetic capacity tests do not suffice.
- Event bytecode (#202) and PS1 save/story/NG+ migration (EC-09) remain separate.
  Other follow-ups: #556, #557, #558, #552, #554, #562, #566.
- #570 tracks existing render-test size findings; the baseline is unchanged.
- Run one heavy job at a time. Use focused Debug tests and Release for disc-backed
  selections. Do not run retired promotion tooling. Comparable replays use
  `--fixed-frame-ticks 7`.
