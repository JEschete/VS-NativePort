# Current Handoff

## Current revision and work

Native implementation revision: `0bb7a41853ee0ce70d5b2a94dcb3f868ed04ec36`.
The owner authorized work through closure of
[#199](https://github.com/JEschete/VS-NativePort/issues/199), including blockers.
It remains open; a verified adoption slice is not completion.
Evidence belongs on [#199](https://github.com/JEschete/VS-NativePort/issues/199),
not in this document. Historical results do not verify subsequent changes.

The body geometry slice binds supplied typed SHP definitions through the
existing exact-record owner. Immutable meshes share only when the complete
definition and texture V origin match; each actor owns displaced vertices,
pose-lock slots and projection storage. Live poses, drawing, color layout,
skeleton tags, attachments, endpoints, animation locks and vertex-event unwind
work without a legacy model pointer. Invalid replacements preserve the existing
instance, and displaced records cannot access stale bindings. See
[model geometry](pipeline/MODEL_GEOMETRY.md).

SHP documents now own named `ShpLayout` values. Native JSON validation does not
pack source bytes; explicit source import/reconstruction retains the original
block. Supplied typed layouts apply directly to actor fields after validation,
without publishing provenance bank locations as native resource selectors.
See [model readers](pipeline/MODEL_READERS.md).

Supplied `native_model` queue requests now initialize the owned actor's layout,
tagged joints, defaults and embedded bank, upload an owned texture and publish
native geometry. Cold and resident timing, template identity, independent
mutable instances and existing resource leases are retained. Partial-load
cancellation/failure releases the exact bound record, not a foreign occupant.
Resource reset retires resource leases; owners still release their instances.

This is not the automatic body-loading switch. Borrowed textures, Ashley's
texture-only reload and model sound programs are explicitly refused until
adopted. Body/archetype producers remain open. `ActorSoundLive.cpp` still lives
in Engine while depending
on Game state; migrate its ownership rather than adding another Engine-to-Game
dependency or a host-pointer sound encoding.

The [standalone weapon checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7504835699)
uses registered typed definitions, immutable geometry and independent live
pose/projection state. Full-definition reuse retains texture ownership and the
existing cold/resident queue timing. ZUD-derived byte-parser producers remain.

[Native live playback](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7512025147)
owns bank snapshots and independent active/blend track/event cursors in the
existing exact-record binding. Selection, copies, callbacks, battle-window
restoration and old-bound unwind retain their owners.
The [native sequence queue](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7512690966)
publishes supplied definitions without reconstructing bytes and rechecks target
ownership before publication. It preserves common/embedded/battle/special roles,
cold staging, resident publication, mismatched-battle-bone skips and Ashley's
material-work follow-up. Automatic producers and shared ESQ/work banks remain
byte-backed; existing animation-ID, clip-map and frame-clock domains remain.
See [model readers](pipeline/MODEL_READERS.md).

[#583 is closed](https://github.com/JEschete/VS-NativePort/issues/583#issuecomment-7510443589).
Bounded reuse, ordered JSON assembly and checked system SHA-256 retain complete
source verification and independent-load freshness. Do not change timeouts,
selections, assertions or baselines.

## Next actions

1. Complete native texture borrowing and Ashley's texture-only reload, then
   model-local sound programs around the supplied body queue. Borrowed SHP
   payloads currently retain only a numeric source lender and UV size: resolve
   an explicit native definition/resource reference, not another model-ID
   selector. Keep raw actor records trivial and reuse the existing owner.
2. Resolve production body/archetype and sequence requests from stable typed
   definitions into the owned queue, including ZUD weapon/shield producers.
   Retain queue timing, template identity and mismatched-battle-bank skips.
   Do not extend legacy address-based selectors as the destination. Shared
   ESQ/work bank adoption remains separate where it does not block native enemies.
3. Adopt concrete native Zone/environment loading and room-owned Spawn bindings,
   then production enemy identities, equipment, actions, death/drop, bestiary,
   script, CombatLab and persisted-state consumers.
4. Complete semantic curation and the actual controller-driven authored enemy,
   variant, equipment/drop, transition and save-restoration evidence required by
   #199. Close only after every acceptance and exact-revision CI gate passes.

Use #199's bounded #200/#58/#47 handoffs and
[data contracts](plan/DATA_CONTRACTS.md); whole neighboring-issue closure is not
required where a demonstrated shared contract suffices.

## Existing adopted and producer contracts

- #198 is closed: production rooms own typed `RoomInstance` state;
  EC-04-T-MPD is retired.
- Inherited enemy catalogs own body/species, component/armor/assembly/loadout,
  rational loot, scalar/part/AI/action and actor-policy definitions. Complete
  graph loading and optional transactional store registration exist; full
  production actor adoption does not.
- `enemy-csv` v6 retains multiple original records, independent import-row
  identities and explicit owners. Origins never inherit. Actor bindings,
  orbiting policy, unarmed labels and explicit `refuse_animation` are preserved.
- `ReadEnemySources` retains all original records, archetypes and zones,
  including empty zones. Dependency collection authenticates module/shared
  inputs, resource closure and source snapshots.
- `ImportEnemyGraph` composes all tables from supplied semantic identities
  without merging enemies by appearance/name. Complete immutable components
  can be shared before weighted species-base inheritance.
  `CanonicalEnemyGraphIdentities` is opt-in complete-definition sharing, not a
  naming or persisted-identity migration policy.
- `ConvertEnemyGraph` prepares one graph/text/manifest publication batch,
  validates real resources and current layers, and preserves unchanged authored
  values. Import fingerprints refuse generated identity/reference regrouping
  even under force. Changed source claims/generated values require force.
  Old graphs without an import snapshot require explicit migration.
  `VS.Extract enemies` accepts explicit source-binding CSV/schema inputs; it
  neither invents identities nor joins automatic extraction.
- `vs.zone` v1 defines room/enemy membership and explicit texture/palette,
  music and wave-bank identities with strict resource validation. Concrete
  source publication, store loading and production zone adoption remain open.
- `LoadAudioBankResource` owns registered native SFZ paths and validates current
  inputs/metadata. SFZ/WAV playback and the live audio switch remain separate.
  Original music IDs pass through the wave-bank map, not an identity mapping.
- Typed SHP/WEP readers validate without encoding. Typed inline/named/embedded
  banks use structural validation without legacy motion offsets. Offline
  reconstruction retains the original format limits. Current reader domains
  are not unlimited and these producer contracts do not establish playback.
- `Render::BuildModelMesh`, caller-sized projection and shared polygon emission
  belong to Engine.Render (#582); Content does not depend on rendering.
  Game owns the live asset queue and actor/frame adapters. GPU packets remain
  the rendering backend contract, not reconstructed source-model records.
- Shared text has per-ID ownership and complete owner hashes; only
  `PrepareTextContributions` writes it. Publication has bounded rollback, not
  crash recovery or concurrent-reader atomicity. #576-#581 track the resolved
  stale-cleanup and alias/ownership contracts.
- Enemy graph resource reuse is scoped to one graph read. Independent loads
  remain fresh; failed resolutions stay retryable and material selections and
  distinct animation/body pairs validate independently.

## Contracts to preserve

Follow [enemy catalogs](pipeline/ENEMY_CATALOGS.md),
[behavior bindings](pipeline/ENEMY_BINDINGS.md),
[source composition/publication](pipeline/ENEMY_SOURCE.md),
[equipment templates](pipeline/EQUIPMENT_TEMPLATES.md) and
[model readers](pipeline/MODEL_READERS.md).

- Native identity is the enemy ID/catalog handle, not provenance or numeric
  selectors. Missing actor rows inherit whole bindings; present rows replace
  them, including empty optional references.
- Preserve template identity separately from the ZUD visual model. Source actor
  bindings require the original ZUD index to name its slot. Secondary-body
  requests add one without byte narrowing and resolve model-zero substitution
  before bounds. Bare policy suppresses requests; hash SLUS/BATTLE/resolved SHP.
- Special animation selects equipped weapon category, not material. Bare hands
  use category 10; model 2 falls back from an empty entry to category 2/slot 0.
  Absent bindings retain the bank; explicit refusal also reports failure.
- Preserve all six imported limbs, including unnamed/zero-HP and untagged
  bone-zero/name-zero cases. First matching low-nibble bone wins. Mobility zero
  retains a first-part planning reference with status checks off.
- Preserve directed damage shares, final equipment stats, exact rational drop
  rates and RNG order. Do not reapply material bonuses. Immutable sharing must
  not share mutable equipment/instance state.
- Appearance and item identity are distinct. Blade-only cinematic weapons are
  nondropping. Action-bank/body compatibility differs from retaining mismatched
  imported battle banks that skipped playback never consumes.
- Saved room settings, waypoint gates, collision-radius scaling, near-distance
  capping and view-cosine calculation apply at runtime. Wider catalog storage
  alone does not establish wider live arithmetic.
- Migrate authored references and persisted identities together. Names and
  appearance do not establish equivalence. The owner was unavailable for naming
  clarification: verified equipment/action/stat/location qualifiers are a
  possible direction, not approval for invented roles or collapsed variants.

## Open limits

- EC-04-T-ZND remains active: zone tables build `ZndTemplate` bytes,
  `ConvertedZones` rebuilds ZND for `RoomLoadingLive`, spawning starts from
  `CharacterInit`, and CombatLab still reads raw templates.
- Production archetypes still rebuild ZUD. Typed resources do not complete
  #200/#203/#205 or retire their reconstruction/playback bridges.
- `CharacterTemplate` owns equipment values but still uses Items layouts and
  builders; #58 does not retire broader live equipment consumers (#542).
- [#573](https://github.com/JEschete/VS-NativePort/issues/573) tracks the original
  zone-97 Gremlin's consumed Numbing Hook request with no source special bank.
  Import/loading represent explicit refusal. Production reporting, unchanged
  bank state across repeated refusals and actual action behavior remain to
  verify. #142 established movement, not offensive combat.
- All-zone reconciliation, seeded cold reads, distinct similarly named variants,
  actual authored controller combat/drop behavior, saved-state restoration and
  complete lifecycle evidence remain required. Isolated producer or render tests
  are not substitutes for those production gates.
- Event bytecode (#202), PS1 save/story/NG+ migration (EC-09), and follow-ups
  #556, #557, #558, #552, #554, #562 and #566 remain separate tracked limits.
  #570 tracks existing render-test size findings.
- Run one heavy job at a time. Retain referenced evidence, use scoped Debug and
  disc-backed Release selections, and keep `--fixed-frame-ticks 7` for comparable
  replays. Never revive retired promotion tooling or read removed decompilations.
