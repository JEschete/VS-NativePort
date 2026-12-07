# Current Handoff

## Current state

Starting revision: `main` at `d14787dcfcfb31006c2dde90c0d30ac9690374ee`.
The owner authorized work through closure of
[#199](https://github.com/JEschete/VS-NativePort/issues/199), including blockers.
It remains open. Publication, exact-revision CI and verification evidence belong
on [the issue](https://github.com/JEschete/VS-NativePort/issues/199).
The [complete-definition grouping checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7486959291)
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
- Source decoding, validation/projection and AI/actor/equipment/definition
  importers preserve consumed values and original provenance without a CSV
  round trip. `ReadEnemySourceRecords` authenticates original ZND selectors,
  hashes and offsets, sharing exact ZUD checks with the existing converter.
  It needs no authored legacy catalogs, room resolution or texture conversion.
  See [source composition](pipeline/ENEMY_SOURCE.md) for the complete contracts.
- `ImportEnemyBodyPlan` uses typed SHP bone tags and the shared BATTLE limb-name
  reader, preserving first-match anchors, duplicate labels and untagged fallback.
  The body-plan identity is still supplied by its caller.
- `CanonicalEnemyArchetypes` shares complete equal recipes, not enemy definitions.
  Preserve all original roots and transitive dependencies when using its map.
- `ReadEnemySources` collects all original ZND records and typed archetypes
  from a resource-only store. It retains sorted hashes for empty zones, validates
  file sizes and canonical selectors, and keeps every root beside its sharing
  map. It reads no old zone/enemy catalogs and publishes no store, cache or files.
  Modules and transitive resource/text dependencies still need final ownership.
- `ImportEnemyGraph` composes all body/species/enemy/equipment tables from
  explicit semantic identities. It retains every original, rejects conflicting
  shared definitions and shares complete immutable equipment and ordered arrays
  before deriving weighted species-base inheritance. Explicit zeros, none
  references, actor replacements, names and resource identities remain intact.
  It does not assign identities, publish or construct mutable instances.
- `CanonicalEnemyGraphIdentities` compares complete unreduced enemy/equipment
  graphs and text, normalizing only generated local identities/references.
  Equal definitions within a supplied species select the lexical first supplied
  enemy ID; every original binding remains and contributes to base frequency.
  External resource identities and all payload distinctions remain exact.
  This is import-time grouping, not a naming or persisted-identity migration policy.
- `ImportEnemyAnimationBinding` resolves the copied low nibble through actual
  body-bank identities or the template-model-2 weapon-category table.
  Unused nonempty-action selectors remain provenance; valid empty-action bank
  references remain intact. Empty source banks explicitly preserve refusal.
- Pending graph preflight reuses `DataStore::LoadResources`,
  `CatalogDatabase::Preview`, `PreviewNativeTextAssets` and
  `LoadEnemyCatalogGraph`. It needs no valid old enemy CSV/text and publishes
  no store, cache or files. `DataStore::CatalogSources` shares runtime family
  selection and enemy registration/ownership checks for pending manifests,
  including other registered families patched by current layers.
  Runtime loading retains source freshness and typed graph validation.
- `PrepareTextContributions` is the sole shared text writer; duplicate
  owners/IDs and inconsistent source hashes fail before publication.
  Composite per-owner source hashes now participate in edit preservation and
  complete registration; import-only ownership v2 reads v1 without losing edits.
  Shared-source changes require all affected owners in the prepared batch.
  [Composite text evidence](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7489960433).
  [#578](https://github.com/JEschete/VS-NativePort/issues/578#issuecomment-7489566501)
  is closed: dependency ordering is independent of contributor insertion.
- [#576](https://github.com/JEschete/VS-NativePort/issues/576#issuecomment-7488107369) is closed:
  bounded file rollback and Windows path/staging collision refusals, not crash
  recovery or a transaction spanning separate writer calls.
- [#577](https://github.com/JEschete/VS-NativePort/issues/577#issuecomment-7488648276) is closed:
  `PublishPreparedBatches`: pending files and manifest share one rollback batch,
  with metadata checks and post-commit stale removal. Save-text and bestiary use
  it; older callback-based converters are unchanged.
- [#579](https://github.com/JEschete/VS-NativePort/issues/579) preserves
  bank reference identities; [#580](https://github.com/JEschete/VS-NativePort/issues/580)
  preserves declared model IDs across file aliases. Full source collection is next.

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
`PublishPreparedBatches`. Preflight must declare all relevant shared catalog
families when current layers patch them.
Grouping retains every original and derives variants from the most common
species base. Names or appearance alone must never merge distinct enemies.
Before publication,
preserve authored changes when source equivalence or canonical owners change:
retaining an edited but newly unreferenced row is not preservation of its behavior.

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
