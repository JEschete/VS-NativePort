# Current Handoff

## Current state

Starting revision: `main` at `27d6729760eb6eaf81d51be570eb4f461140869e`.
The owner authorized work through closure of
[#199](https://github.com/JEschete/VS-NativePort/issues/199), including blockers.
It remains open. Publication and exact-revision CI for the source AI checkpoint
are recorded in the [issue evidence](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7475587915).

- Maintained-code prerequisites #559/#531, dependency tracking #567,
  zone/model freshness #568/#571 and optional-reference preservation #569 are closed.
- #198 is closed: production room loading owns a typed `RoomInstance`;
  EC-04-T-MPD is retired.
- Inherited catalogs cover body plans, species, components, armor, equipment
  assemblies, loadouts, loot, enemy scalars/part/AI/action data and actor policy.
- The graph uses concrete body, animation and equipment producers, with
  transactional optional `DataStore` registration. Source graph emission and
  production actor construction are not implemented.
- `enemy-csv` v3 requires explicit actor bindings and inherited orbiting policy.
  Older registrations are refused rather than supplied inferred defaults.
  `catalog.enemies` is one output anchored to BATTLE, owning every graph CSV
  and schema; other consumed sources must be hashed dependencies.
  Items/materials/actions remain shared.
- Actor bindings contain an optional compatibility model selector, a separate
  secondary character-model reference and named model-less policy. Native identity
  remains the enemy ID/catalog handle, not provenance or a new registry.
- `ImportEnemyAiParameters` resolves the original packed settings and BATTLE
  presets into native parameters. It checks source bounds and preserves the
  six-byte wander stride, first halfwords of view/height pairs and five-bit
  restart exponent. Orbiting policy is authored explicitly, not inferred by a
  native consumer from optional subtype mappings.
- Text/resource identities load before graph validation. Cache hits revalidate
  resources; failed loads publish neither cache nor store. Retained snapshots
  survive store replacement. Typed model/bank/archetype readers need no live
  Game event-stride table.

## Work in progress and next step

Continue #199 using its bounded #200/#58/#47 handoffs and the
[data contracts](plan/DATA_CONTRACTS.md). Do not require whole neighboring-issue
closure where a verified shared contract suffices, or weaken #199's own gates.

Emit the graph through the existing conversion/manifest pipeline. Preserve every
consumed field, semantic identities, distinct source variants, authored edits,
complete hashes and stable repeat conversion. Reuse native code, source codecs,
text contributions and Git history. AI source comparison is not complete enemy
preservation, graph publication or gameplay evidence.

Do not substitute the ZUD visual model ID for template actor identity.
`QueueRoomEnemyParts` loads a separate SHP at the template's body selector plus
one, not the ZUD weapon section. Resolve the actual model-file table, including
its explicit source model-zero substitution; native bindings name the resolved
resource directly and never silently replace missing references.

Then integrate native Zone membership/environment and room-owned Spawn bindings.
Current zone tables still build `ZndTemplate` bytes, `ConvertedZones` rebuilds ZND
for `RoomLoadingLive`, and spawning starts from `CharacterInit`. CombatLab also
reads raw templates. Replace these with immutable definitions and independent
instances; keep original reconstruction offline. Migrate persisted identities
alongside the definitions without a parallel identity framework.

## Contracts to preserve

- Follow [enemy catalogs](pipeline/ENEMY_CATALOGS.md),
  [behavior bindings](pipeline/ENEMY_BINDINGS.md),
  [equipment templates](pipeline/EQUIPMENT_TEMPLATES.md) and
  [model readers](pipeline/MODEL_READERS.md).
- Preserve unnamed/zero-HP parts and untagged bone-zero/name-zero fallbacks.
  Mobility zero retains a first-part planning reference with status checks disabled.
- Preserve directed damage shares, exact equipment stats, rational loot
  denominators and RNG order. Do not reapply material bonuses to final stats.
  Mutable equipment uses the player's equipment system.
- Appearance is separate from item identity. Blade-only cinematic weapons are
  nondropping; absent special animation means no new bank, not stop animation.
- Keep declared battle banks whose bone counts differ from the body:
  playback deliberately skips a nonzero mismatch. Special-action binding
  separately requires compatible counts.
- Apply saved room settings, waypoint/movement gates, collision-radius scaling,
  near-distance capping and view-cosine calculation at runtime. Preserve original
  preset distinctions and unused bits as provenance. Wider catalog storage does
  not establish wider live arithmetic.

## Open limits

- EC-04-T-ZND remains active. Source emission, native Zone/environment and
  room-owned Spawn contracts are incomplete.
- Production spawning, mutable equipment, AI/actions, death/drop, bestiary,
  legacy scripts and CombatLab have not adopted the graph.
- Production archetypes still rebuild ZUD. SHP/WEP geometry validation still uses
  encoders; typed banks do not establish playback or #200/#203/#205 completion.
- `CharacterTemplate` owns equipment values but still uses Items layouts/builders;
  #58 does not retire live consumers (#542).
- Distinct similarly named variants, authored controller combat/equipment/drop
  behavior and reset/cancel/unload/reentry/save restoration remain required.
- Complete field-by-field all-zone reconciliation, seeded cold reads and real
  production consumption beyond old format limits remain required.
- Event bytecode (#202) and PS1 save/story/NG+ migration (EC-09) remain separate.
  Other follow-ups: #556, #557, #558, #552, #554, #562, #566.
- #570 tracks existing render-test size findings; the baseline is unchanged.
- Retain referenced logs under distinct milestone prefixes. Run one heavy job
  at a time, with focused Debug and disc-backed Release selections; no retired
  promotion tooling. Comparable replays use `--fixed-frame-ticks 7`.
