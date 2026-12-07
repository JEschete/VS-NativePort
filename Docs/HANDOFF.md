# Current Handoff

## Current state

Starting revision: `main` at `58b7cdfcb55d8f21b6b631a45cdf9c213aac5c62`.
The owner authorized work through closure of
[#199](https://github.com/JEschete/VS-NativePort/issues/199), including blockers.
It remains open. Publication, exact-revision CI and equipment-import evidence
belong on [the issue](https://github.com/JEschete/VS-NativePort/issues/199).

- Maintained-code prerequisites #559/#531/#572, dependency tracking #567,
  zone/model freshness #568/#571 and optional-reference preservation #569 are closed.
- #198 is closed: production room loading owns a typed `RoomInstance`;
  EC-04-T-MPD is retired.
- Inherited catalogs cover body plans, species, components, armor, equipment
  assemblies, loadouts, loot, enemy scalars/part/AI/action data and actor policy.
- The graph uses concrete body, animation and equipment producers, with
  transactional optional `DataStore` registration. Source graph emission and
  production actor construction are not implemented.
- `enemy-csv` v4 requires actor bindings, inherited orbiting policy and the
  loadout `unarmed_name` column.
  Older registrations are refused rather than supplied inferred defaults.
  `catalog.enemies` is one output anchored to BATTLE, owning every graph CSV
  and schema; other consumed sources must be hashed dependencies.
  Items/materials/actions remain shared.
- `ImportEnemyAiParameters` resolves packed settings and BATTLE presets into
  native parameters. Orbiting policy is explicit, not recovered at runtime from
  optional subtype mappings.
- `ImportEnemyActorBinding` imports original template policy from SLUS and
  resolves secondary body reads through BATTLE and the extracted file manifest.
  It preserves the template compatibility selector independently of the resolved
  model and returns the SHP source path for dependency ownership.
- `DecodeZoneEnemyFields` reuses the original zone layouts without an intermediate
  CSV round trip. It retains every limb/equipment slot, including zeros, with
  source-domain/action/reserved-byte checks. These are import rows, not native
  definitions; source byte reconstruction is not native graph reload evidence.
- `ImportEnemyEquipment` emits component/armor/assembly/socket/loadout/loot rows
  and native-text contributions, using caller-supplied semantic enemy/body keys
  and concrete appearances. It preserves final stats, socket holes and ordered
  rational drops. It does not publish the complete enemy family.
- Unarmed source weapon labels are consumed by the status menu. They remain
  native-text loadout references, not fabricated items; explicit trailing
  spacing is retained by native parsing/layout. Names inherit or explicitly
  clear, and cannot coexist with an equipped weapon.
- Text/resource identities load before graph validation. Cache hits revalidate
  resources; failed loads publish neither cache nor store. Retained snapshots
  survive store replacement. Typed model/bank/archetype readers need no live
  Game event-stride table.

## Work in progress and next step

Continue #199 using its bounded #200/#58/#47 handoffs and the
[data contracts](plan/DATA_CONTRACTS.md). Do not require whole neighboring-issue
closure where a verified shared contract suffices, or weaken #199's own gates.

Emit the complete source enemy/body-plan graph through the
existing conversion/manifest pipeline. Reuse the complete field decoder and
the AI and actor-policy importers; do not duplicate source field offsets.
Preserve every consumed field, semantic identities, distinct source variants,
authored edits, complete hashes and stable repeat conversion. Compare expanded
native reloads against source records before publication. Source codec, AI and
body-read comparisons are not complete native enemy preservation or gameplay evidence.
Equipment corpus checks use independent per-record catalogs and a synthetic
ordered body plan; they do not establish complete semantic identities or runtime
adoption. Preserve the consumed unarmed name when constructing native instances.

Pending graph validation must not require a previously valid enemy family.
`DataStore::Open` currently loads that family; resource-only conversion preflight
has not been implemented. Reuse its resource readers and existing catalog
compiler/transaction machinery, not a fallback or parallel loading framework.

The actor importer assumes an original template's trailing ZUD index names its
own slot; validate that source precondition. Do not substitute the ZUD visual
header's model ID. A required secondary body uses selector plus one without
byte narrowing. A zero sector count substitutes source model zero before offset
lookup; request 256 has no offset entry of its own. Native bindings name the
resolved resource directly, with both modules and the resolved SHP retained as
hashed dependencies. Bare policy suppresses secondary requests.

Then integrate native Zone membership/environment and room-owned Spawn bindings.
Current zone tables still build `ZndTemplate` bytes, `ConvertedZones` rebuilds ZND
for `RoomLoadingLive`, and spawning starts from `CharacterInit`. CombatLab also
reads raw templates. Replace these with immutable definitions and independent
instances; keep original reconstruction offline. Migrate persisted identities
alongside definitions without a parallel identity framework.

## Contracts to preserve

- Follow [enemy catalogs](pipeline/ENEMY_CATALOGS.md),
  [behavior bindings](pipeline/ENEMY_BINDINGS.md),
  [equipment templates](pipeline/EQUIPMENT_TEMPLATES.md) and
  [model readers](pipeline/MODEL_READERS.md).
- Native identity remains the enemy ID/catalog handle, not compatibility
  selectors or provenance. Missing actor rows inherit complete parent bindings;
  present rows replace them, including empty optional references.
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
