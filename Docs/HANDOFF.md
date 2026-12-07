# Current Handoff

## Current state

Starting revision: `main` at `2d9d0714722d3f7e54e26d5309fac419d7b34ad4`.
The owner authorized work through closure of
[#199](https://github.com/JEschete/VS-NativePort/issues/199), including blockers.
It remains open. Publication, exact-revision CI and verification evidence belong
on [the issue](https://github.com/JEschete/VS-NativePort/issues/199).
The [graph-inheritance checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7485805193)
is published.

- Maintained-code prerequisites #559/#531/#572, dependency tracking #567,
  zone/model freshness #568/#571, optional-reference preservation #569 and
  importer repairs #574/#575 are closed.
- #198 is closed: production room loading owns a typed `RoomInstance`;
  EC-04-T-MPD is retired.
- Inherited catalogs cover body plans, species, components, armor, equipment
  assemblies, loadouts, loot, enemy scalars/part/AI/action data and actor policy.
- The graph uses concrete body, animation and equipment producers, with
  transactional optional `DataStore` registration. Source row composition now
  accepts explicit identities; automatic identity assignment, publication and
  production actor construction remain unimplemented.
- `enemy-csv` v6 supports several original records per enemy definition, with
  independent import-row IDs and explicit owners. Origins never inherit.
  The family retains explicit `refuse_animation` policy on action bindings.
  Enabled requires no named bank and preserves a failed request without replacing
  the current bank. It is not a successful no-op or missing-asset fallback.
  Older registrations fail explicitly. The family also requires actor bindings,
  inherited orbiting policy and unarmed loadout labels.
- `catalog.enemies` is one output anchored to BATTLE, owning every graph CSV
  and schema; other consumed sources must be hashed dependencies.
  Items/materials/actions remain shared.
- `DecodeZoneEnemyFields` reuses original layouts without a CSV round trip.
  It retains every limb/equipment slot with source-domain/action/reserved-byte
  checks, plus original kind and packed AI metadata for preset/provenance use.
  Shared `Extract::enemy_source` validation/projection is reused by equipment
  and definition emission. These are import rows, not
  native definitions.
- AI, actor-policy and equipment importers emit explicit native values using
  supplied semantic identities and concrete resource bindings. Equipment retains
  final stats, socket holes, ordered rational drops and consumed unarmed labels.
- `ImportEnemyDefinition` emits the complete enemy-family rows, names and
  dependency paths, preserving source values and validated body-plan order.
  `ReadEnemySourceRecords` authenticates source filename/zone selectors,
  hashes and offsets from actual ZND input and retains original templates.
  It shares exact ZUD read/reserved-byte checks with the zone converter and
  requires no authored legacy zone/enemy tables, room resolution or texture
  conversion. Complete dependency authentication and graph publication remain.
- `ImportEnemyBodyPlan` uses typed SHP bone tags and the shared BATTLE limb-name
  reader, preserving first-match anchors, duplicate labels and untagged fallback.
  The body-plan identity is still supplied by its caller.
- `CanonicalEnemyArchetypes` supplies deterministic import-only recipe sharing.
  It ignores only root provenance; complete header/model/animation values and
  resource identities must match. It does not rewrite assets or merge enemy
  definitions. Preserve all root/resource dependencies when using its map.
- `ReadEnemySources` collects all original ZND records and typed archetypes
  from a resource-only store. It retains sorted hashes for empty zones, validates
  file sizes and canonical selectors, and keeps every root beside its sharing
  map. It reads no old zone/enemy catalogs and publishes no store, cache or files.
  Modules and transitive resource/text dependencies still need final ownership.
- `ImportEnemyGraph` composes all body/species/enemy/equipment tables from those
  sources and explicit semantic identities. It rejects conflicting complete
  body plans or repeated enemy IDs, normalizes only verified recipe aliases,
  and retains every original import row and root dependency. It shares equal
  ordered action/mobility/loot arrays and derives direct inherited variants from
  each species' most frequent original definition, with lexical ties. Part/share
  overrides and whole actor replacements preserve explicit zeros and original
  provenance. It also shares complete components, gem-socket arrays, assemblies
  and loadouts, including text values, model identities and named-part armor maps.
  Schema-declared references are rewritten together before enemy inheritance.
  It does not assign identities, publish or construct mutable instances.
  Shared species require matching class/body/kind; their first sorted original
  supplies default name/appearance, while enemies retain explicit overrides.
- `ImportEnemyAnimationBinding` resolves the copied low nibble through actual
  body-bank identities or the template-model-2 weapon-category table.
  Unused nonempty-action selectors remain provenance; valid empty-action bank
  references remain intact. Empty source banks explicitly preserve refusal.
- Pending graph preflight reuses `DataStore::LoadResources`,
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

The complete corpus reload uses explicit test identities, not a production semantic
naming policy; do not present those fixture IDs as authoring output.
Next supply stable semantic species/enemy/body-plan identities and integrate
`ReadEnemySources`/`ImportEnemyGraph` into the existing conversion/manifest
pipeline. Preserve authored edits, complete dependency hashes and stable repeat
conversion. Validate prepared tables, text and real resources together before
transactional publication. Preflight must declare all relevant shared catalog
families when current layers patch them.
The archived extraction scheme shares byte-identical originals, then derives
variants from each species' most common base. Multi-origin provenance now permits
that sharing without dropping source records. Use `CanonicalEnemyArchetypes`
for resource-aware comparison. Composition now checks complete emitted
enemy/equipment/drop equality for a supplied shared ID, then selects weighted
species bases and minimizes scalar/part/share/actor overrides. Complete immutable
equipment/loadout sharing is implemented; automatic definition grouping remains
open. Names or
appearance alone must never merge distinct enemies.

[#573](https://github.com/JEschete/VS-NativePort/issues/573) tracks the original
zone-97 Gremlin's consumed Numbing Hook requests with no source special bank.
Preserve the native failed-request/unchanged-bank outcome explicitly, rather than
inventing a replacement or silently dropping the request. The source importer
and catalog can represent it; production error reporting and actual action
behavior still need adoption and verification. The earlier #142 movement
verification did not demonstrate offensive combat.

Compare expanded native reloads against all original records. The composed
corpus now reloads through the complete graph loader and real resource producers,
in addition to the isolated per-record checks. Neither establishes production
semantic identities or runtime adoption.
Retain consumed unarmed names when constructing native instances.

Then integrate native Zone membership/environment and room-owned Spawn
bindings. Current zone tables still build `ZndTemplate` bytes,
`ConvertedZones` rebuilds ZND for `RoomLoadingLive`, and spawning starts from
`CharacterInit`. CombatLab also reads raw templates. Replace these with
immutable definitions and independent instances; keep original reconstruction
offline. Migrate persisted semantic identities alongside definitions.

## Contracts to preserve

- Follow [enemy catalogs](pipeline/ENEMY_CATALOGS.md),
  [behavior bindings](pipeline/ENEMY_BINDINGS.md),
  [source composition](pipeline/ENEMY_SOURCE.md),
  [equipment templates](pipeline/EQUIPMENT_TEMPLATES.md) and
  [model readers](pipeline/MODEL_READERS.md).
- Native identity is the enemy ID/catalog handle, not compatibility selectors
  or provenance. Missing actor rows inherit whole bindings; present rows
  replace them, including empty optional references.
- Template identity is independent of the visual archetype model. Actor import
  requires the original ZUD index to name its own slot. Secondary requests use
  selector plus one without byte narrowing and native model-zero substitution;
  bare policy suppresses them. Hash SLUS, BATTLE and the resolved SHP.
- Special-bank category is the equipped weapon category, not weapon material;
  no weapon model means bare-hands category 10. Model 2's empty category/slot
  entry uses category 2, slot 0. An absent binding
  keeps the current bank; explicit refusal also retains it but reports failure.
- Preserve unnamed/zero-HP parts and untagged bone-zero/name-zero fallbacks.
  Mobility zero retains a first-part planning reference with status checks disabled.
- Preserve directed damage shares, exact equipment stats, rational drop
  denominators and RNG order. Do not reapply material bonuses to final stats.
  Mutable equipment uses the player's equipment system.
- Appearance is separate from item identity. Blade-only cinematic weapons
  are nondropping. Special-action binding validates actual bank/body compatibility;
  this differs from retaining mismatched imported battle banks for skipped playback.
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
