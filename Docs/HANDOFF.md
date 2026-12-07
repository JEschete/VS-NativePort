# Current Handoff

## Current state

Verified base revision: `main` at `8a58d94890254f53a7dd0e15402352b99661f859`.
The owner authorized work through closure of
[#199](https://github.com/JEschete/VS-NativePort/issues/199), including its blockers.
It remains open: catalog prerequisites do not establish production enemy or typed zone adoption.

- Maintained-code prerequisites #559 and #531, composite dependency tracking #567,
  content-sensitive zone cache invalidation #568 and optional-reference preservation #569 are closed.
- The content-sensitive model cache prerequisite #571 is closed;
  [verification and CI evidence](https://github.com/JEschete/VS-NativePort/issues/571#issuecomment-7470818665).
- #198 is closed. Production room loading owns a typed `RoomInstance`; EC-04-T-MPD is retired.
- `CharacterTemplate` owns decoded equipment values but still uses existing Items layouts/builders.
  This is not completion of live inventory migration (#542).
- Typed, inherited catalogs now cover body plans, species, weapon components, armor, equipment
  assemblies, loadouts, loot and enemy scalars/part statistics. They use validated semantic
  references, shared layer/SQLite compilation and immutable owned dependency snapshots.
- Enemy definitions own explicit inherited AI parameters, replaceable mobility and per-part action arrays, named default targets,
  and actual action dependencies. Special animation banks require producer validation against
  each resolved archetype, including cache hits.
  [Catalog checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7470456266).
- Optional per-enemy import provenance records source identity/hash/location and original selectors.
  It never inherits onto an authored child and is not a gameplay fallback;
  [provenance checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7472533779).
- Stable-ID model and bank readers are published;
  [producer checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7471299728).
  Typed archetype assembly now owns all declared components without reconstructing a ZUD.
  Inline animation validation no longer requires encoding. These are producer contracts,
  not production actor adoption;
  [archetype checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7471848999).

## Work in progress and next step

Continue #199 using its bounded #200/#58/#47 handoffs and the
[data contracts](plan/DATA_CONTRACTS.md). Do not substitute full neighboring-issue closure
for a verified shared contract or weaken #199's own gates.

The archetype and concrete enemy-animation checkpoints have passed exact-revision CI.
Actual archetype and bank producers feed the typed compatibility check even when SQL rows come from cache;
[binding checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7472106836).
The provenance relation also passed exact-revision CI. Current work publishes native validation
for model-owned named banks, removing their discarded SEQ encoding check;
[named-bank checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7472665629).
Confirm its exact-revision CI.
Next implement the remaining consumed definition fields and native resource/catalog registration,
room-owned Spawn loading, source conversion, all-zone reconciliation and production adoption.

Do not replace a template's actor/model selector with the archetype header's visual model ID.
Allocation, secondary-body policy and script actor lookup consume the template identity.
`ZoneEnemyModel(zud)` also reads the selected template's model byte, not the ZUD header.
Original selectors are now preserved as provenance, but their native runtime binding remains pending;
[identity trace](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7472322895).

Archetype assembly preserves declared banks separately from playback binding. Native
`ParseBattleSequence` deliberately ignores a nonzero bone-count mismatch; do not reject a whole
imported archetype or accept such a bank as a compatible special-action replacement. See
[typed model readers](pipeline/MODEL_READERS.md).

The current model readers take event strides explicitly. `DataStore::Open` also runs without live
game-module initialization; registration must not depend on an initialized BATTLE event-stride
global. Preserve the Content/Game boundary and validate the full dependency snapshot
before publishing a compiled catalog or native resource.

Named banks now use `ValidateSeqBank` in the shared model reader. The shared SHP and WEP
decoders still use encoders for geometry validation and embedded-bank storage.
The typed readers avoid reconstructing a container and parsing it again, but do not retire those
constraints or the model/animation compatibility bridges. Complete that separation before claiming
native model/playback adoption; do not treat the new APIs alone as #200/#203/#205 completion.

The current zone tables still build `ZndTemplate` bytes. `ConvertedZones` rebuilds a ZND container
for `RoomLoadingLive`, and enemy spawning starts from `CharacterInit`. Replace this production path
with immutable native definitions and independently owned instances; keep exact legacy encoding
offline. CombatLab's encounter catalog also reads raw zone templates and must adopt the same definitions.

## Contracts to preserve

- See [enemy catalogs](pipeline/ENEMY_CATALOGS.md) and
  [behavior bindings](pipeline/ENEMY_BINDINGS.md) for the current schemas and native semantics.
  The approved archived enemy scheme is linked from plan section 9; illustrative values are not source facts.
- Preserve every named or unnamed part, including zero-HP parts and untagged bone-zero/name-zero
  fallbacks. Imported mobility zero keeps a first-part reference for planning with live status
  checks disabled; it is not an absent entry.
- Preserve sparse directed damage shares, exact equipment stats, rational loot denominators and RNG
  order. Supplied final stats must not receive material bonuses again. Mutable instances belong
  to the existing player equipment system, not a parallel enemy equipment system.
- Keep appearance separate from item identity. Blade-only cinematic weapons are nondropping;
  an absent special animation means no new bank, not stop animation.
- Room saved settings, movement/waypoint gates, source preset distinctions and unused source bits
  must survive import and lifecycle adoption. Native quantities do not imply wider live arithmetic.

## Open limits

- EC-04-T-ZND remains active. Complete source producers, native zone membership/environment
  definitions, Spawn catalogs and integrated production loading are missing.
- Room references and saves retain positional zone/template/spawn identities. Migrate persisted
  identities with the new definitions without introducing a parallel identity framework.
- The catalogs are not yet source-emitted or adopted by production spawning, mutable equipment,
  AI, action enumeration, death/drop, bestiary or CombatLab consumers.
- Production archetype consumers still rebuild ZUD archives despite the new typed producer;
  #58's semantic inventory persistence does not retire live equipment consumers (#542).
- Distinct similarly named variants, actual authored combat/drop behavior, and
  reset/cancel/unload/reentry/save restoration remain acceptance gates.
- All-zone reconciliation, seeded cold reads and a real native consumer exceeding an old file
  limit remain required. Synthetic capacity tests and successful exits are not substitutes.
- Room scripts and the event VM still run bytecode (#202). PS1 save import and complete story/NG+
  round trips remain EC-09 work. Other tracked follow-ups: #556, #557, #558, #552, #554, #562, #566.
- [#570](https://github.com/JEschete/VS-NativePort/issues/570) tracks pre-existing render-test
  size findings exposed by the widened header-dependent tidy scan; the baseline is unchanged.
- Run one heavy job at a time. Use focused Debug selections and Release for disc-backed tests.
  Do not run retired promotion tooling. Deterministic replays use `--fixed-frame-ticks 7`.
