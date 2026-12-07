# Current Handoff

## Current state

Implementation worktree based on `fdf81bba6c3b19b813dc9052e2bcbbf80cf8d834`.
The owner authorized work through closure of
[#199](https://github.com/JEschete/VS-NativePort/issues/199), including blockers.
It remains open. Fixing revisions and verification evidence belong on
[the issue](https://github.com/JEschete/VS-NativePort/issues/199).
An unresolved naming decision does not block explicit-identity publication or
independent native adoption work.

- #198 is closed: production room loading owns a typed `RoomInstance`;
  EC-04-T-MPD is retired.
- Inherited enemy catalogs own body/species, component/armor/assembly/loadout,
  exact rational loot, scalar/part/AI/action and actor-policy definitions.
  Complete typed graph loading and optional transactional `DataStore`
  registration are implemented; production actor adoption is not.
- `enemy-csv` v6 retains multiple original records per definition, independent
  import-row identities and explicit owners. Origins never inherit.
  It requires actor bindings, inherited orbiting policy and unarmed labels.
  Explicit `refuse_animation` preserves a failed consumed request without
  replacing the current bank; it is not an absent binding or successful no-op.
- `ReadEnemySources` retains all original records, archetypes and zones,
  including empty ones, without old zone/enemy tables. The dependency collector
  authenticates module/shared-input/resource closure and original snapshots.
- `ImportEnemyGraph` composes every graph table from caller-supplied semantic
  identities. It preserves complete definition distinctions, original records,
  explicit none/zero values and named resource identities. It shares complete
  immutable components/arrays before weighted species-base inheritance.
  `CanonicalEnemyGraphIdentities` is opt-in complete-definition sharing within
  supplied species, not a naming or persisted-identity migration policy.
- `ConvertEnemyGraph` connects composition/authentication to pending CSV/text
  and real-resource preflight, then one prepared publication batch. It uses
  all registered catalog families and current layers, preserves unchanged
  authored values, and does not reload the active store or publish a SQL cache.
  Its import-only fingerprints refuse generated identity/reference regrouping
  even under force. Changed source claims/generated values require force.
  Existing graphs without the import snapshot require explicit migration.
  `VS.Extract enemies` now accepts explicit source-binding CSV/schema inputs;
  it does not invent semantic identities or join automatic extraction yet.
- `vs.zone` v1 defines native room/enemy membership, explicit texture/palette
  identities and independent music/wave-bank references. Its strict reader
  requires typed resource validation. This is a definition contract, not
  store loading, source publication or production zone adoption.
- `LoadAudioBankResource` resolves registered wave-bank output IDs/aliases,
  validates freshness and metadata, and owns declared native SFZ paths.
  It does not derive directories from bank numbers or reconstruct WAVE.
  SFZ/WAV playback and the live audio switch remain separate adoption work.
- Typed SHP/WEP readers validate geometry without serializing a legacy model.
  Shared structural validation preserves malformed-data refusals; offline
  encoders retain their header/offset and weapon buffer limits. Native group
  counts and weapon geometry/bones can exceed those encoder limits. Current
  field/reader domains and production asset consumers still need migration.
- `Render::BuildModelMesh` compiles typed Content geometry into owned renderer
  arrays. Its Engine.Render placement preserves the layer direction (#582).
  Native projection uses caller-sized workspaces; polygon emission shares the
  existing packet writer with checked legacy input adapters. Adaptive splitting
  no longer packs source triangles or narrows native vertex indices. Live actor
  resources, pose/workspace ownership and animation vertex edits are not adopted.
- Shared text has per-ID ownership and complete owner hashes; only
  `PrepareTextContributions` writes it. Prepared graph/text/manifest publication
  has bounded rollback, not crash recovery or concurrent-reader atomicity.
  Stale-cleanup failures distinguish committed outputs (#576/#577).
  Resource aliases retain declared identities and complete ownership claims
  (#578/#579/#580/#581).
- #582 is closed: typed mesh compilation belongs to Engine.Render. Its
  [verification checkpoint](https://github.com/JEschete/VS-NativePort/issues/582#issuecomment-7499501004)
  does not establish production actor adoption.
- Enemy graph validation now retains immutable resource resolutions only within
  one graph read. Each independent load starts fresh, failed reads remain
  retryable, and material selections and distinct animation/body pairs validate
  independently. The unchanged full Debug regression is still the acceptance
  gate for the corpus timeout repair [#583](https://github.com/JEschete/VS-NativePort/issues/583).

## Work in progress and next actions

Continue #199 using its bounded #200/#58/#47 handoffs and
[data contracts](plan/DATA_CONTRACTS.md). Whole neighboring-issue closure is not
required where a verified shared contract suffices.

First finish the in-flight full Debug regression and exact-revision CI for
[#583](https://github.com/JEschete/VS-NativePort/issues/583). Do not raise the
timeout, skip corpus cases or alter the baseline. This blocks the typed
renderer's overall regression checkpoint, not independent adoption analysis.

Explicit-identity publication now includes isolated full-corpus publication,
reload and stable repeats. Do not equate its test identities with production
naming or treat publication as issue completion.
Source identity-map intake is verified; its
[CI and evidence](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7496737676)
are published. Continue from the native Zone definition contract into concrete
resource/store loading, source publication and room-owned Spawn bindings. The
[zone contract checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7497051436)
does not establish production adoption. The
[wave-bank resource checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7497509081)
and [encoder-free typed validation](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7497966698)
are also verified. The typed mesh handoff now removes source-record requirements
at the renderer boundary. Next adopt owned native weapon resources through the
existing asset queue, texture leases and mutable-instance lifecycle, including
pose/projection storage and archetype weapon/shield producers. Do not retain the
four-bone or fixed geometry-buffer limits as native authoring requirements.
Music and wave-bank assets resolve separately: the original music ID passes
through the audio wave-bank map, not an identity mapping.
Replace live ZND/template rebuilding with immutable definitions and independent
mutable instances, keeping original reconstruction offline. Migrate persisted
semantic identities with consumers.

Semantic curation remains open. The
[complete emitted-row comparison](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7493769464)
does not authorize positional IDs, invented roles or collapsing kind/model
identities. The owner was unavailable for naming-policy clarification.
Names/appearance alone do not establish equivalence.
The failed Noesis accessibility attempt established no model identity; its Open
dialog may still need closure through approved UI tools. Workshop sessions are
closed. Continue other adoption work while obtaining stronger semantic evidence.

[#573](https://github.com/JEschete/VS-NativePort/issues/573) tracks the original
zone-97 Gremlin's consumed Numbing Hook requests with no source special bank.
Import/loading represent explicit refusal. Production reporting, current-bank
state before/after repeated requests, and actual action behavior still need
adoption and verification. #142 verified movement, not offensive combat.

## Contracts to preserve

- Follow [enemy catalogs](pipeline/ENEMY_CATALOGS.md),
  [behavior bindings](pipeline/ENEMY_BINDINGS.md),
  [source composition/publication](pipeline/ENEMY_SOURCE.md),
  [equipment templates](pipeline/EQUIPMENT_TEMPLATES.md) and
  [model readers](pipeline/MODEL_READERS.md).
- Native identity is the enemy ID/catalog handle, not provenance or compatibility
  selectors. Missing actor rows inherit whole bindings; present rows replace
  them, including empty optional references.
- Preserve template identity separately from the ZUD visual model. Source actor
  binding requires the original ZUD index to name its own slot. Secondary-body
  requests add one without byte narrowing and resolve model-zero substitution
  before bounds. Bare policy suppresses requests; hash SLUS/BATTLE/resolved SHP.
- Special animation selects equipped weapon category, not material. Bare hands
  use category 10; model 2 falls back from an empty entry to category 2/slot 0.
  Absent bindings keep the bank; explicit refusal also reports failure.
- Preserve all six imported limbs, including unnamed/zero-HP and untagged
  bone-zero/name-zero cases. First matching low-nibble bone wins.
  Mobility zero retains a first-part planning reference with status checks off.
- Preserve directed damage shares, final equipment stats, rational drop rates
  and RNG order. Do not reapply material bonuses. Mutable equipment uses the
  player's system; immutable sharing must not share mutable state.
- Appearance and item identity are distinct. Blade-only cinematic weapons are
  nondropping. Action-binding bank/body compatibility differs from retaining
  mismatched imported battle banks that skipped playback never consumes.
- Saved room settings, waypoint gates, collision-radius scaling, near-distance
  capping and view-cosine calculation apply at runtime. Wider catalog storage
  alone does not establish wider live arithmetic.
- Authored identity migration must preserve behavior, not merely edited orphan
  rows. Sharing/regrouping requires authored references and persisted identities
  to move together.

## Open limits

- EC-04-T-ZND remains active. Existing zone tables build `ZndTemplate` bytes;
  `ConvertedZones` rebuilds ZND for `RoomLoadingLive`; spawning starts from
  `CharacterInit`, and CombatLab reads raw templates.
- Concrete native Zone/environment loading and room-owned Spawn contracts, production spawning,
  mutable equipment, AI/actions, death/drop, bestiary, script and CombatLab
  adoption remain incomplete.
- Production archetypes still rebuild ZUD; typed geometry validation is separate
  from those reconstruction bridges.
  Typed banks do not establish playback or #200/#203/#205 completion.
- `CharacterTemplate` owns equipment values but still uses Items layouts and
  builders; #58 does not retire live consumers (#542).
- Distinct similarly named variants, actual authored controller combat and
  equipment/drop behavior, reset/cancel/unload/reentry and saved-state restoration
  remain required. Complete all-zone reconciliation, seeded cold reads and
  real-consumer edits beyond old limits are also required.
- Event bytecode (#202) and PS1 save/story/NG+ migration (EC-09) are separate.
  Other follow-ups: #556, #557, #558, #552, #554, #562, #566.
- #570 tracks existing render-test size findings; #583 tracks the current corpus
  timeout. Do not weaken baselines or claim the interrupted regression passed.
- Retain referenced logs, run one heavy job at a time and use focused Debug /
  disc-backed Release selections. Comparable replays use
  `--fixed-frame-ticks 7`. Do not revive retired promotion tooling.
