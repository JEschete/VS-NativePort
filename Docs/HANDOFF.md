# Current Handoff

## Current state

Starting revision: `main` at `8bdad46600ee1451a06fdcbfef61653e13061500`.
The owner authorized work through closure of
[#199](https://github.com/JEschete/VS-NativePort/issues/199), including blockers.
It remains open. Publication, exact-revision CI and preflight evidence belong
on [the issue](https://github.com/JEschete/VS-NativePort/issues/199).
The [equipment-import checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7478562660)
is published.

- Maintained-code prerequisites #559/#531/#572, dependency tracking #567,
  zone/model freshness #568/#571 and optional-reference preservation #569 are closed.
- #198 is closed: production room loading owns a typed `RoomInstance`;
  EC-04-T-MPD is retired.
- Inherited catalogs cover body plans, species, components, armor, equipment
  assemblies, loadouts, loot, enemy scalars/part/AI/action data and actor policy.
- The graph uses concrete body, animation and equipment producers, with
  transactional optional `DataStore` registration. Complete source graph
  emission and production actor construction are not implemented.
- `enemy-csv` v4 requires actor bindings, inherited orbiting policy and the
  loadout `unarmed_name` column. Older registrations fail explicitly.
  `catalog.enemies` is one output anchored to BATTLE, owning every graph CSV
  and schema; other consumed sources must be hashed dependencies.
  Items/materials/actions remain shared.
- `DecodeZoneEnemyFields` reuses the original zone layouts without a CSV
  round trip. It retains every limb/equipment slot, including zeros, with
  source-domain/action/reserved-byte checks. These are import rows, not
  native definitions.
- `ImportEnemyAiParameters` resolves packed settings and BATTLE presets.
  `ImportEnemyActorBinding` preserves template identity independently of
  appearance, importing explicit policy and secondary SHP dependencies.
- `ImportEnemyEquipment` emits component/armor/assembly/socket/loadout/loot
  rows and native-text contributions using supplied semantic enemy/body
  keys and concrete appearances. Final stats, socket holes, ordered rational
  drops and consumed unarmed labels are retained.
- Pending graph preflight now reuses `DataStore::LoadResources`,
  `CatalogDatabase::Preview`, `PreviewNativeTextAssets` and
  `LoadEnemyCatalogGraph`. It needs no valid old enemy CSV/text and publishes
  no store, cache or files. Runtime loading still refuses invalid graphs.
- `PrepareTextContributions` prepares multiple source owners through the
  sole shared text writer, preserving per-source authored edits and complete
  pending base text. Duplicate owners/IDs and inconsistent source hashes fail.

## Work in progress and next step

Continue #199 using its bounded #200/#58/#47 handoffs and the
[data contracts](plan/DATA_CONTRACTS.md). Do not require whole neighboring-issue
closure where a verified shared contract suffices, or weaken #199's own gates.

Emit the complete source enemy/body-plan graph through the existing
conversion/manifest pipeline. Reuse the field decoder and AI/actor/equipment
importers; do not duplicate source offsets. Finish semantic identities,
species/body plans, scalar/part/mobility/action rows and source provenance.
Preserve distinct variants, authored edits, complete dependency hashes and
stable repeat conversion. Validate prepared tables, text and real resources
together before publishing. Preflight must declare all relevant shared
catalog families when current layers patch them.

Compare expanded native reloads against all original records before
publication. Equipment corpus checks currently use isolated per-record
catalogs and a synthetic ordered body plan; they do not establish aggregate
semantic identities or runtime adoption. Retain consumed unarmed names when
constructing native instances.

The actor importer assumes each original template's trailing ZUD index names
its own slot; validate that precondition. Do not substitute the ZUD visual
header's model ID. A required secondary body uses selector plus one without
byte narrowing; a zero sector count substitutes source model zero before
offset lookup. Bare policy suppresses secondary requests. Retain SLUS,
BATTLE and the resolved SHP as hashed dependencies.

Then integrate native Zone membership/environment and room-owned Spawn
bindings. Current zone tables still build `ZndTemplate` bytes,
`ConvertedZones` rebuilds ZND for `RoomLoadingLive`, and spawning starts from
`CharacterInit`. CombatLab also reads raw templates. Replace these with
immutable definitions and independent instances; keep original reconstruction
offline. Migrate persisted semantic identities alongside definitions.

## Contracts to preserve

- Follow [enemy catalogs](pipeline/ENEMY_CATALOGS.md),
  [behavior bindings](pipeline/ENEMY_BINDINGS.md),
  [equipment templates](pipeline/EQUIPMENT_TEMPLATES.md) and
  [model readers](pipeline/MODEL_READERS.md).
- Native identity is the enemy ID/catalog handle, not compatibility selectors
  or provenance. Missing actor rows inherit whole bindings; present rows
  replace them, including empty optional references.
- Preserve unnamed/zero-HP parts and untagged bone-zero/name-zero fallbacks.
  Mobility zero retains a first-part planning reference with status checks disabled.
- Preserve directed damage shares, exact equipment stats, rational drop
  denominators and RNG order. Do not reapply material bonuses to final stats.
  Mutable equipment uses the player's equipment system.
- Appearance is separate from item identity. Blade-only cinematic weapons
  are nondropping; absent special animation means no new bank, not stop.
- Keep battle banks with different bone counts: playback deliberately skips
  a nonzero mismatch. Special-action binding separately checks compatibility.
- Apply saved room settings, waypoint gates, collision-radius scaling,
  near-distance capping and view-cosine calculation at runtime. Wider catalog
  storage does not establish wider live arithmetic.

## Open limits

- EC-04-T-ZND remains active. Source emission, native Zone/environment and
  room-owned Spawn contracts are incomplete.
- Production spawning, mutable equipment, AI/actions, death/drop, bestiary,
  legacy scripts and CombatLab have not adopted the graph.
- Production archetypes still rebuild ZUD. SHP/WEP geometry validation uses
  encoders; typed banks do not establish playback or #200/#203/#205 completion.
- `CharacterTemplate` owns equipment values but still uses Items layouts and
  builders; #58 does not retire live consumers (#542).
- Distinct similarly named variants, authored controller combat/equipment/drop
  behavior and reset/cancel/unload/reentry/save restoration remain required.
- Complete all-zone reconciliation, seeded cold reads and real production
  consumption beyond old format limits remain required.
- Event bytecode (#202) and PS1 save/story/NG+ migration (EC-09) are separate.
  Other follow-ups: #556, #557, #558, #552, #554, #562, #566.
- #570 tracks existing render-test size findings; no baseline weakening.
- Retain referenced milestone logs. Run one heavy job at a time with focused
  Debug and disc-backed Release selections; no retired promotion tooling.
  Comparable replays use `--fixed-frame-ticks 7`.
