# Asset Pipeline: enemy source composition

[Enemy catalogs](ENEMY_CATALOGS.md) | [Behavior bindings](ENEMY_BINDINGS.md) | [Identity policy](ENEMY_IDENTITY.md)

Source graph composition is a partial
[#199](https://github.com/JEschete/VS-NativePort/issues/199) contract.
Explicit-identity publication, command-line intake and the
[identity policy](ENEMY_IDENTITY.md) generator are implemented. Runtime adoption
remains open.

## Definition row emission

`Extract::ImportEnemyDefinition` emits enemy-family tables, text and sorted
unique dependency paths from checked source rows, explicit semantic bindings,
provenance, a body plan and the AI/actor/animation importers. It publishes nothing.

The six source limbs map through validated body-plan **order**, not incoming
vector or lexical order. Every part, directed damage share (including zero),
four-slot action array, repeated mobility reference and explicit refusal is
retained. An empty source name emits `none`, rather than inheriting a species
name. Scalar fields preserve their source values before runtime scaling,
variance and masking; AI switches/enums/flags use their schema's named domains.
Action names must identify exactly one nonzero entry in the supplied source
catalog. Invalid source rows, body order/bones, part indices, provenance
kind/model/AI/template-index mismatches and inconsistent archetypes fail.

`ReadEnemySourceRecords` authenticates original ZND filename/zone selectors,
derives SHA-256 and `ZndTemplateOffset` positions from the actual source, and
retains each original template beside its checked fields and provenance.
It reuses `DecodeZoneEnemyRecords` for exact ZUD read extents and reserved/slot
checks, as does the existing zone converter. It reads no authored zone/enemy CSVs,
requires only the shared action table for field projection, and neither resolves
room membership nor converts textures. Empty zones remain valid; malformed
containers, inconsistent selectors and unresolved ZUD/actions fail. A row emitter
alone still does not authenticate caller-supplied provenance.

`ReadEnemySources` collects every raw ZND in the resource store's manifest,
sorted by source path and original slot. Empty zones retain their source hashes.
Noncanonical/invalid filenames, non-raw entries, missing files and manifest-size
mismatches fail. Each distinct original archetype loads through its real typed
producer before recipe sharing; producer errors retain zone/archetype context.
The owned collection retains every original and typed resource.
It accepts `DataStore::LoadResources`, needs no valid old zone/enemy CSVs, and
publishes no active store, SQL cache or files. Its zone dependency list is not
the complete final graph dependency set.

Returned dependencies include BATTLE, SLUS, ZND, the archetype/body and selected
secondary SHP/special SEQ sources. The aggregate converter must authenticate
their complete closure as below, validate the complete pending graph against
real producers, and publish it transactionally through existing ownership rules.

## Authenticated source closure

`CollectEnemyGraphDependencies` returns sorted unique source/hash claims from
the original collection, composed graph and shared input registrations. It
retains empty zones and every original archetype, not only canonical winners.
Zone/record and BATTLE/SLUS snapshots must match current raw bytes and manifest
sizes; conflicting hashes fail rather than blessing a newer source. Original
archetype snapshots must still match fresh typed loads, including authored
resource identities and payloads.

The closure follows declared body/equipment/bank IDs, model-owned banks and
schema-declared graph resource references, including secondary models and
selected special banks. Named registrations and physical alias owners both
contribute their sources/dependencies. Typed producers validate resources;
visited identities terminate model/bank ownership cycles. Texture lenders and
module inputs come from their producers' recorded hashes, not an indiscriminate
scan of every output for a source. Shared item/action/material registrations
are included. Every dependency path emitted by composition must have an
authenticated claim; an unexplained path is an error, not a new hash to accept.

Collection neither reads old zone/enemy catalogs nor requires their freshness.
It does not consume the shared text output being replaced: imported names come
from the authenticated ZND/BATTLE inputs. Current shared text ownership remains
the text writer's responsibility. This step writes no files, stamps or cache;
native table/text validation and transactional publication are separate gates.

## Source body plans

`ReadLimbDisplayNames` shares the bounded BATTLE label reader with asset labeling:
the original pointer table, plain-text bounds/termination checks and removal of
the leading UI marker have one implementation. A graph importer requires this
source; optional informational labeling retains its existing missing-file policy.

`ImportEnemyBodyPlan` projects a typed SHP body and those labels into all six
source-ordered parts. As in native spawning, the first bone whose **low** limb
nibble is source index plus one supplies the anchor and name tag. High-nibble
matches and later duplicates do not replace it. An untagged part retains bone
zero and empty name, even if bone zero itself has a different tag. A tagged bone
with name zero retains its actual anchor and empty name. Missing skeletons,
out-of-range selected name tags and a nonempty source name zero fail.

Part keys derive from labels, expanding `R.ARM`, `L.ARM`, `R.LEG` and `L.LEG` to
`right-arm`, `left-arm`, `right-leg` and `left-leg`. Empty labels use `unlabeled`;
collisions take the next free `-2`, `-3` suffix in source order. Display text
retains the original label. The caller supplies a semantic body-plan ID and owns
BATTLE/body dependencies; a skeleton anchor is not a glTF scene-node index.

## Source archetype sharing

`CanonicalEnemyArchetypes` groups already validated source recipes for aggregate
import. Only each root's ID, original path and hash are excluded from equality.
Every header field and the complete body, weapon, shield, common bank and battle
bank must match, including optional presence, model identities, model-owned
special-bank references and payloads. Common/battle banks also retain their
named resource IDs: equal payloads do not make different names, or named and
inline-owned bindings, interchangeable
([#579](https://github.com/JEschete/VS-NativePort/issues/579)). Body, weapon and
shield bindings retain their declared model IDs, not just the resolved physical
file owner's identity ([#580](https://github.com/JEschete/VS-NativePort/issues/580)).
Equipment row composition uses those declared IDs too and refuses inconsistent
payload/reference snapshots instead of substituting a physical owner's ID.
Similar names or appearance are not proof
of equivalence. Distinct model identities stay distinct even when their geometry
looks identical.

The lexically first existing archetype ID owns an equivalent group, independent
of input order. Repeated identical snapshots are accepted; missing bodies,
invalid IDs and conflicting snapshots of one ID fail. No assets, manifest aliases
or enemy identities are published. The aggregate importer must retain **every**
original root and its transitive resources as dependencies and every original
enemy as provenance. Archetype equivalence alone cannot justify sharing enemies.

## Complete row composition

`ImportEnemyGraph` consumes the authenticated collection, shared item/action
catalogs, BATTLE/SLUS sources and limb labels. Its caller must supply exactly one
`EnemyGraphIdentity` for each original `(source,template_index)`, naming the
semantic enemy, species and body plan. These source keys are explicit import
mappings, not native identities. Missing, duplicate or extra bindings fail.
The composer does not invent a naming policy or infer species from display names.

It derives the body plans and emits every table in `EnemyCatalogGraphSources`,
including empty tables. Sharing a body-plan ID requires identical complete,
ordered parts, not a union of independently named rows. Species sharing requires
the same class, body-plan ID and original kind. The first original in source/slot
order supplies the default name/archetype; expanded enemies retain their
original names and appearances.

The supplied recipe-sharing map is revalidated against complete typed resources.
Enemy appearance references use the canonical recipe only after original
per-record import succeeds. Repeated enemy IDs require equality of **all** emitted
enemy, AI, actor, action, equipment, loadout and ordered rational-drop rows and
their text; only original-record rows differ. Conflicting shared IDs fail rather
than retaining the first record or combining partial definitions. Every original
keeps its own import row, including when definitions share.

Tables, rows, text and dependency paths are deterministic regardless of input
order. Dependencies retain all original roots and zones, including empty zones.
Composition produces no files, cache or active store. The pending output still
requires whole-graph validation against native resource producers and complete
transitive hash ownership before publication. Composition does not select
semantic identities.

## Pending graph declarations

`DataStore::CatalogSources` selects every registered table family from the
pending conversion manifest using the runtime's own family rules. It validates
registration versions/dependencies and enemy CSV/schema ownership without
reading files or publishing caches. Use these declarations for
`CatalogDatabase::Preview`, rather than an enemy-only list that cannot recognize
patches to other registered families.

This metadata step does not establish source freshness or validate table/resource
contents. Compile pending tables with current layers, preview pending text, and
load the typed graph against real resources before `PublishPreparedBatches`.
Runtime loading retains its separate source/dependency and resource checks.
Text owners can supply complete composite hashes through the existing
`TextContribution::dependencies` contract ([shared text ownership](TEXT.md#52-shared-catalog-ownership-and-encyclopedia-text)).
The aggregate enemy converter must coordinate all affected source owners.
The shared authoring guard refuses replacement when any recorded primary or
dependency source path/hash changes, including added or removed dependencies,
unless explicitly forced ([#581](https://github.com/JEschete/VS-NativePort/issues/581)).
Force does not grant ownership of foreign files. This guard compares claims;
source authentication and authored-identity migration remain separate steps.

## Explicit-identity publication

### Source binding intake

`VS.Extract enemies <datadir> <bindings.csv> [--force]` reads an explicit import
mapping, not a naming heuristic. `VS.Extract enemy-bindings` writes one by the
[identity policy](ENEMY_IDENTITY.md#generating-the-bindings). Full `extract` runs
both before the rooms, whose placements name the enemies: it writes
`<datadir>\enemy-source-bindings.csv` only when that file is absent, so an edited
mapping is kept. `tables` runs neither.

The CSV columns are `source,template_index,enemy,species,body_plan`. Each original
`(source,template_index)` must occur exactly once; `source` is its canonical ZND
path and `template_index` its zero-based original slot. The remaining columns
are caller-assigned semantic IDs. Different original keys may deliberately name
the same enemy, subject to complete-definition equality during composition.
Missing, extra, duplicate or unsafe keys and invalid native IDs fail explicitly.
No distinct supplied enemy IDs are automatically merged.

Place the supplied [enemy-source-bindings.schema.json](../../Native/Content/schemas/catalogs/enemies/enemy-source-bindings.schema.json)
beside the CSV, named `<bindings-stem>.schema.json` (`enemy-bindings` writes it). The declaration must match
the compiled version-1 contract; unknown versions/fields are refused. Column
order in the CSV is independent of declaration order, and optional `display_name`
is informational. Keep this input outside runtime catalog-layer directories:
it maps originals for import, not spawn lookup or native gameplay identity.

`ConvertDiscEnemies` reads this checked mapping, acquires a fresh resource store,
collects original sources, reads base item/action catalogs and BATTLE limb labels,
then calls `ConvertEnemyGraph`. Current layers are applied during final preflight,
not silently baked into source import. The publisher's fingerprints cover the
mapping's generated identities/references; renaming or regrouping still requires
explicit authored/persisted-identity migration. The input file is caller-owned,
not rewritten or treated as a raw-disc dependency.

### Publication and repeat ownership

`ConvertEnemyGraph` composes caller-supplied identities and authenticates the
complete generated dependency closure before preparing any writes. It requires a
fresh resource-only store. It checks pending registration for **all** current
families, previews selected CSVs with current patches, previews shared text with
the real font and text layers, and loads the complete typed enemy graph against
native resource producers. Preflight failures leave files, the active store and
the SQL cache unchanged. No old enemy catalog load or legacy reconstruction is
required.

The `catalog.enemies` output owns every graph CSV/schema and
`catalogs/enemies/import/graph.json`. This import-only `vs.enemy-graph-import`
version-1 record stores SHA-256 fingerprints of generated values and of
generated row identities/reference topology, including original-to-enemy
bindings and text IDs. It is not a native identity or authoring table.
Unchanged generation retains authored CSV and string values and preflights those
retained values. Identical repeats preserve output bytes and timestamps.
Missing CSVs/schemas can be regenerated only when their original generation is
known; missing or malformed import metadata is refused.

Changed source claims or generated values require explicit force. A changed
generated identity/reference topology is refused **even with force**: regrouping,
renaming or changing canonical ownership needs a separate migration of authored
references and persisted identities. After a [model role upgrade](CHARACTER_MODELS.md),
`enemies` can migrate the import record only if **both** previous fingerprints
match the generated graph projected through same-source aliases. This includes
the former lexical representative of each equivalent archetype group and the
two original stat schemas. Authored CSVs and shared text stay authoritative;
their current values are not used to manufacture a matching fingerprint.
Existing outputs without this import record
also require migration. The guard does not forbid ordinary native CSV edits or
patches, which still pass through typed validation. Generated schemas must match
the compiled schema unless explicitly regenerated with force.

Shared text uses the `enemy-graph` owner and the complete generated source claims.
The text owner covers its exact contributed IDs across the `text.*` namespaces,
not other contributors' strings. Conflicting shared-source claims require a
coordinated owner update and are refused by this single-owner entry point.
Prepared graph, text and manifest files publish through one
`PublishPreparedBatches` rollback batch. This is not crash recovery or
concurrent-reader atomicity, and does not reload the active store or publish a
SQL cache. Post-commit stale-cleanup failures explicitly report that the outputs
were committed. Resource-only snapshots must be reacquired for subsequent conversion.

## Complete enemy grouping

`CanonicalEnemyGraphIdentities` is an opt-in pass before composition. It checks
the same complete input/binding contracts, then compares unreduced enemy,
equipment, loadout, action, AI, actor, mobility and drop tables with their text.
Only generated local row/text IDs and their declared references are normalized
for comparison; original-record rows are excluded. Scalar values, local part
keys, array order, names, explicit-none presence and external resource identities
remain exact. Supplied species identities remain distinct.

An equal group takes the lexically first supplied enemy ID, independently of
input order. Every source binding remains, ordered by source and template slot;
subsequent composition emits all their provenance rows and counts all originals
when selecting the species base. The pass neither invents semantic names nor
merges species/body plans. These import-time aliases are not a migration policy
for published authored rows, patch references or saved identities.

## Equipment and loadout sharing

The composer shares immutable components, complete gem-socket arrays, weapon and
shield assemblies, then complete loadouts. Equality retains every payload field,
including model identity, final stats, durability, capacity, empty sockets and
their positions. Loadouts compare both their header and complete named-part armor
map. Equal text values can share despite different generated text IDs; absent
and explicit-none references remain distinct. Names alone never establish
equipment equality.

The lexically first existing ID owns equal payloads. Every declared table
reference is updated through its schema, including loot targets and assembly
components. Sharing precedes enemy inheritance, so equal loadouts can inherit.
This is source-definition reduction, not mutable-instance sharing: production
construction must still create independent equipment through the player system.

## Inherited variants and ordered sharing

After checking complete per-record definitions, the composer shares equal
action, mobility and loot arrays. Equality excludes only each set/member's
generated identity and owner reference; it includes every ordered payload cell,
including empty action slots, animation refusal, status-check participation,
body-part keys and unreduced rational drop probabilities. The lexically first
existing set ID owns an equal array. Other members and all referencing cells
are updated together; member order values are preserved.

Within each explicitly bound species, the enemy with the most original import
rows is the base. Equal counts choose the lexically first enemy ID, independent
of input order. Every other enemy extends that base directly: no generated
chains or cross-species inheritance. Equal optional scalars become blank
inherited cells. Equal displayed names may inherit even when their text IDs
differ. Distinct values, including zero and explicit `none`, remain overrides.

Joined part statistics inherit by semantic part key, with unchanged fields
blank and wholly unchanged rows omitted. Directed damage shares inherit by both
endpoints; changed zero values explicitly clear a parent's contribution.
Identical whole actor bindings are omitted in children; any difference retains
the full replacing binding. Original-record rows never inherit or disappear.
