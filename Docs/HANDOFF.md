# Current Handoff

## Current revision and work

Native implementation revision: `a170098a6d484a0a373e14da4f205a5e8b187541`.
The owner authorized work through closure of
[#199](https://github.com/JEschete/VS-NativePort/issues/199), including blockers.
It remains open; a verified adoption slice is not completion.
The [weapon adoption checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7504835699)
records its publication and verification. Subsequent evidence belongs on the
issues, not in this document.

Standalone weapon loads now resolve registered typed definitions without WEP
reconstruction. Game owns immutable compiled geometry and independent dynamic
pose/projection storage. Live drawing and skeleton queries use that storage.
Complete-definition equality permits reuse after current-input validation;
changed definitions do not inherit stale geometry or texture leases. Cancellation,
release, empty geometry and reset follow the existing owned-record lifecycle.
The queue retains its resolution/binding/publication updates and resident-resource
fast path, preserving the existing replay timing. ZUD-derived byte-parser requests
are not migrated by this slice.

[#583](https://github.com/JEschete/VS-NativePort/issues/583) still blocks the full
Debug regression gate. SHA, bulk file capture and
[lazy animation diagnostics](https://github.com/JEschete/VS-NativePort/issues/583#issuecomment-7505125366)
have measured improvements. Enemy resource identity collection now verifies its
explicit output batch with one operation-local source-hash map, retaining full
hashing, physical alias checks and fresh verification on independent calls.
The latest unchanged complete regression still exceeded the corpus limit; its
[failure checkpoint](https://github.com/JEschete/VS-NativePort/issues/583#issuecomment-7508425430)
records the exact revision and retained late reports. Many corpus cases had not
started, and neither replay ran.
Playback-reach validation also defers bone diagnostic strings until failure,
preserving the exact root/travel/rotation/scale refusals. Archetype readers now
reuse immutable parsed templates only after capturing and comparing current
JSON bytes and location. Inline banks share template ownership; four recent
templates are retained independently of the existing four-model cache. Every
load still resolves and validates external components, including after edits,
deletion and restoration.

The shared JSON reader now collects movable object members and reserves each
completed ordered object before assembly. It retains the existing tokenizer,
strict parsing, value types, duplicate-key behavior, member order and errors.
The [JSON checkpoint](https://github.com/JEschete/VS-NativePort/issues/583#issuecomment-7509179807)
records its bounded model-producer improvement. Subsequent
[publication samples](https://github.com/JEschete/VS-NativePort/issues/583#issuecomment-7509203332)
identified portable SHA compression in source verification as a separate
remaining cost. DataStore now hashes captured bytes through checked Windows CNG
in Engine.Platform; Core's portable implementation and digest representation
remain unchanged. Every byte, source stamp, alias check and independent-call
freshness rule is retained, and provider failures are explicit. The resulting
publication improvement justifies the next complete Debug gate, not a claim
that it passes. Do not raise the
timeout, remove cases or assertions, or refresh the baseline. Focused passes and
separate replay comparisons are not substitutes for that gate.

## Next actions

1. Confirm the latest exact-revision CI and run the unchanged complete Debug
   regression after verified system-provider source hashing. The scoped
   publication and Release corpus passes do not replace the full Debug gate.
2. Preserve a late partial corpus
   report if it approaches the deadline; do not infer case order from an older
   run. Keep #583 open until all selected tests and both configured replays pass.
3. Continue owned native actor/archetype adoption, including weapon/shield
   producers, body geometry, animation playback and mutable instance ownership.
   Keep reconstruction offline; the remaining byte adapters are migration debt.
   Body adoption must include per-instance vertex displacement and bone pose-lock
   state, skeleton/attachment queries, texture reload/borrowing, and model sounds;
   moving only polygon drawing would leave active byte consumers.
4. Adopt concrete native Zone/environment loading and room-owned Spawn bindings,
   then production enemy identities, equipment, actions, death/drop, bestiary,
   script, CombatLab and persisted-state consumers.
5. Complete semantic curation and the actual controller-driven authored enemy,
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
  #570 tracks existing render-test size findings; #583 remains unresolved.
- Run one heavy job at a time. Retain referenced evidence, use scoped Debug and
  disc-backed Release selections, and keep `--fixed-frame-ticks 7` for comparable
  replays. Never revive retired promotion tooling or read removed decompilations.
