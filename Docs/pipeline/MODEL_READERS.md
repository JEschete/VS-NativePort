# Asset Pipeline: typed character resource readers

[Character models and animation, section 6.2](CHARACTER_MODELS.md)

`Content::LoadCharacterModelDefinition` and `LoadCharacterAnimationDefinition`
resolve stable IDs to immutable owned documents for the
[#199](https://github.com/JEschete/VS-NativePort/issues/199) producer handoff.
They take a `DataStore` and output ID, not a sector address, legacy read size
or live Game-module event table. The model result owns its geometry, image payload and banks;
an animation result shares ownership of its containing model snapshot.

## Validation and lifetime

`DataStore::RequireConversion` checks the requested converter version, fully
rehashes its original source/dependencies (including an alias's physical owner),
and requires its output files. It neither reads nor publishes the startup stamp
cache and does not require unrelated conversion families to be complete.
`RequireConversionOutputs` applies those checks to an explicit batch, reusing
each fully computed original-source hash only within that call. Enemy resource
identity collection uses this batch; independent calls rehash, including after
metadata-preserving edits. Authored payloads are still read and validated by
their producers ([#583](https://github.com/JEschete/VS-NativePort/issues/583)).

Typed geometry uses `ValidateShp` / `ValidateWep`, sharing group coverage,
polygon topology/reference and texture consistency checks with offline encoding.
These checks do not serialize a model. SHP header count limits, scaled vertex
offset capacity and the borrowed-texture size sentinel belong to the encoder;
the WEP encoder also retains its four-bone and 2,048-byte geometry-buffer gates.
Native readers therefore accept more than 255 vertex groups and weapon geometry
or skeletons exceeding those legacy weapon buffers. Invalid glTF bindings,
missing polygons, inconsistent textures and incomplete rotations still refuse
publication. A failed reload never changes an earlier owned snapshot.

The readers then decode current authored inputs and check manifest identity.
Animation reads also validate the owning model and the bank's registered ID.
The shared model decoder checks every owned bank against its actual bone count,
using `ValidateSeqBank` rather than an encoding attempt for named banks.
Their maps may exceed the original 255-entry container field and their tracks
may lie beyond legacy motion-offset capacity. Invalid clip/track references
still fail before publication, including after an earlier valid cached read.
This is not a general retargeting or cross-archetype skeleton-compatibility rule.

`ShpModelDocument::embedded_sequence` likewise owns an optional typed bank;
`shp.sequence` is empty in a document. A missing bank remains distinct from a
present bank, and removal/reload does not mutate earlier snapshots. Embedded
banks no longer need to fit legacy motion offsets just to load. Import uses
`DecodeShpSequence`; explicit byte reconstruction uses `EncodeShpModelDocument`.
The latter refuses ambiguous documents containing raw sequence bytes.
Conversion verifies the reconstructed original, including image source offsets,
without changing the glTF schema or serializing banks during native reads.

The model cache compares captured inputs and their location and parses that same
snapshot. File capture reads binary payloads into one sized buffer and refuses
failed seeks, short reads or growth beyond that captured extent; it does not
reuse file timestamps. A returned model/bank keeps its input snapshot alive, allowing weak
cache lookup while a caller still owns it; only four recent models are retained
strongly by the cache itself. Every load still revalidates registration and
captures all inputs before lookup, rather than trusting timestamps. Returned
models/banks survive cache eviction, edited files and store teardown without
changing earlier immutable results. Failed reads return errors, not stale resources.

## Archetype assembly and animation validation

`LoadActorArchetypeDefinition` resolves a registered archetype ID to an immutable
body, optional weapon/shield and optional common/battle banks. Named components
use their own validated conversions; an owned body must be the registered glTF
beside the archetype JSON and retain matching provenance. Inline banks share
ownership of the immutable parsed archetype document. No ZUD archive is
reconstructed, and no result is published if any
component fails. Earlier results remain valid after edits, failed reloads and
store teardown.

Parsed archetype reuse compares freshly captured JSON bytes and their location,
not timestamps. Its separate cache retains four recent templates strongly and
can reuse templates still owned through returned inline banks; the existing
four-model retention is unchanged. This caches parsing, not assembled resource
validation: every load still checks current registration/provenance and resolves
all external body, weapon, shield and animation components again. Changed or
deleted components fail even with an unchanged cached template, and restoring a
component remains retryable. Explicit offline ZUD reconstruction uses the same
parsed templates but retains all encoder limits.

Assembly preserves declared banks; it is not playback binding. In particular,
an imported battle bank can have a different bone count from the body. The
existing `ParseBattleSequence` deliberately leaves the actor unchanged for a
nonzero mismatched count. Do not reject the whole archetype, discard that bank's
provenance, or treat it as a compatible special-action replacement.
Species validation uses the resolved body's actual bone count, including when
the species SQL rows come from cache. `ValidateActorAnimationBinding` separately
requires a body, matching bank/body bone counts and valid native tracks/events
for a special-action replacement. This is the current index-based layout rule,
not skeleton retargeting. The enemy SQL-cache integration exercises this check
with freshly resolved archetype and bank producers, even on an empty action slot
that retains an animation binding.

`ValidateSeqBank` checks typed clip/track references, base clips, key domains,
nonzero command durations, playback reach and event scripts without encoding.
Event operands use the existing named `SeqEventForms` contract, independent of
serialized strides. Ignored events preserve their uninterpreted bytes without
requiring source lengths; terminators still carry no arguments and may occur only
at the end. Legacy import/reconstruction still uses explicit source stride tables,
including the additional skip for ignored-long events. There is no default table
or runtime raw-data read hidden behind native validation.
It retains the current typed field domains but imposes no serialized motion
offset or container size. Map entries must name actual clips. The two historical
ESQ entries whose maps interpret padding as clip headers are not silently
migrated to this stricter representation; the existing offline codec is unchanged.
Archetype assembly uses this validator for inline and referenced banks.

## Open adoption limits

These readers neither reconstruct a container nor use a legacy encoder for
geometry or animation validation. Explicit offline reconstruction retains its
format limits. The current model fields/readers still constrain bone counts,
polygon counts, vertex numbers, UVs and texture dimensions; this change does not
widen those domains or complete production geometry/playback adoption.
The native geometry and inline/named/embedded-bank capacity fixtures are producer
evidence, not production beyond-limit gameplay evidence.
The new APIs do not retire the SHP, SEQ or ZUD compatibility bridges or complete
[#200](https://github.com/JEschete/VS-NativePort/issues/200),
[#203](https://github.com/JEschete/VS-NativePort/issues/203) or
[#205](https://github.com/JEschete/VS-NativePort/issues/205).

### Native skeletal track core

Game's `StartNativePoseTracks` and `ApplyNativePoseTracks` consume the validated
`SeqBank` directly. Each pose has independent command-index and frame cursors;
serialized motion offsets and the pose vectors' compatibility cursor words are
not used. Base clips supply initial keys, while the playing clip supplies travel
and commands. Partial-axis deltas, signed wrapping, rotation masks, scale keys
and quarter-unit root movement retain the existing playback arithmetic.
An invalid start publishes no partial keys; track overruns are explicit results.
The caller must retain the immutable bank and its matching cursor state.

The shared event VM also accepts an owned immutable `SeqEvents` and an event
index. Native scripts do not use serialized frame bytes or the legacy stride
table. They retain the existing dispatch operations, modes, wait/reload behavior,
impact searches and run budgets. Reloaded cursors retain their owning snapshot;
invalid operands, missing owners and exhausted scripts report explicit stops.

The live actor adapters can bind these immutable banks through
`BindLiveNativeSequence`. The existing exact-record asset binding owns the banks,
selected snapshot and independent active/blend cursors, without putting
nontrivial ownership into raw actor-record storage. Live selection, start,
track stepping, event callback reloads and battle-window cursor restoration use
the typed sources. Full pose copies retain the matching snapshot and independent
cursors; vertex unwind uses the old bound clip and its length after a bank is
replaced. Common/battle resource copies preserve the native definitions rather
than publishing byte addresses. Invalid bindings leave existing resources intact;
record release and reset retire the instance.

The existing asset queue accepts an owned `SeqFile` in
`ActorAssetRequest::native_sequence`, publishing an aliasing bank owner rather
than allocating or reconstructing source bytes. Common, embedded, battle and
special actor-bank requests use the live binding. Cold loads retain a staging
update; resident non-Ashley actor-bank loads can publish immediately, while
special loads retain staging. Ashley battle loads still queue their material
work. Requests reject mixed native/byte sources and malformed banks before
binding, and preserve the deliberate nonzero mismatched-battle-bone skip.
Owned native requests recheck the target record before publication; cancellation
releases the pending definition and resets staging. Shared ESQ and material work
buffers explicitly refuse this actor-bank input rather than taking a byte fallback.

This is a live playback prerequisite for #199, not a production asset-loading
switch. Request producers still resolve legacy banks, and shared ESQ/work banks
remain byte-backed. The native map count is not narrowed to the old container
byte, but existing animation-ID, clip-map and frame-clock domains remain.
Native live fixtures beyond motion-offset and map-count capacity do not establish
authored enemy combat or body adoption. The SEQ compatibility bridge remains open.

## Typed mesh renderer handoff

`Render::BuildModelMesh` compiles decoded Content geometry into owned
`Render::ModelMesh` arrays. Content does not depend on rendering mechanisms;
the compiler belongs to Engine.Render under plan section 3.
It preserves vertex groups, polygon parts,
per-corner UVs/colours, drawing flags and limb-palette ownership without writing
source headers, offsets or polygon records. Source-only metadata remains in the
authoring document. Invalid geometry or limb ownership returns an error.

The actor asset queue/record binding and live geometry adapter compile in Game,
where their actor, weapon and frame-state dependencies belong. Their existing
compatibility declarations retain their include paths; this ownership correction
does not retire the byte consumers tracked by
[#199](https://github.com/JEschete/VS-NativePort/issues/199).

`Render::ProjectModelMesh` checks all groups, matrix indices, vertex coverage and
output capacity before touching the workspace or transformer. Its capacity comes
from the supplied spans, not the legacy 768-vertex scratchpad or byte group count.
`DrawModelMesh` preflights all referenced vertices and polygon topology before
emitting packets, and validates limb ranges when a pulse selects them.
It uses the same packet writer, culling, depth, palette and appearance rules as
the legacy entry points. Adaptive quads split typed corner data, without packing
temporary legacy triangles or narrowing their vertex indices.

`Actors::PoseWeaponBones` writes into caller-owned transform spans instead of a
four-bone array. It retains the attachment root even for an empty skeleton and
preflights capacity and every later parent before changing any output. Parent-tip
translation, fixed-point rotation and angle wrapping use the existing weapon
math. The compatibility chain wrapper still supplies its original four-bone
capacity; the owned weapon path below uses the caller-sized API.

The existing byte entry points now decode into that shared typed polygon writer.
This is the D21 renderer-boundary handoff, not complete production actor-resource
adoption: actor model resources, pose storage, frame workspaces and animation
vertex edits still need migration. Final GPU packets remain the existing rendering backend's
contract; they are not source-model reconstruction.

## Owned live weapon geometry

The live asset queue resolves ordinary weapon-load requests through their
registered WEP conversion and `LoadWeaponModelDefinition`. Explicit
`ActorAssetRequest::native_weapon` inputs use the same typed path. Neither path
encodes a WEP or copies geometry into the old fixed weapon buffer.
Standalone loads preserve the queue's resolution, instance-binding and
publication updates; an already resident resource still binds in one update.
Removing file reconstruction does not advance room readiness by a tick.

Game owns `WeaponGeometryResource`: the immutable document, compiled mesh and
rest-pose bones. Each exact live record owns independent pose matrices and
projection arrays sized from that resource. Live weapon drawing and skeleton
queries consume those arrays; the fixed matrices are only bounded compatibility
mirrors. Texture placement still follows the existing renderer's page contract,
and material palettes remain per-instance.

Resource reuse requires equal complete immutable definitions after current-input
validation, not a matching numeric model ID or an assumed reader cache hit.
An edited snapshot cannot reuse an earlier document's geometry
or texture lease. Shared resources retain their texture lease until the last
resource reference is released; cancellation and record release retire only the
instance's references. Session reset invalidates old resource-release callbacks.
Empty geometry still releases its texture, rather than using bone count as its
ownership test.

This is a bounded [#199](https://github.com/JEschete/VS-NativePort/issues/199)
adoption step. ZUD-derived byte-parser requests, actor bodies, animation playback,
semantic production identities and controller-driven native enemy edits remain
separate work; this does not retire their compatibility bridges.

## Equipment appearances

`LoadWeaponModelDefinition` exposes the same stable-ID typed weapon producer used
by archetype assembly. It validates conversion/source registration and current
authored files before returning immutable owned data. Earlier definitions survive
edits, failed reloads and store teardown.

`ResolveWeaponMaterialPalette` binds a semantic equipment material to its named
WEP palette row and checks the selected palette/handle extent. The explicit
`material.none` compatibility policy selects iron, matching the original map;
unknown materials do not fall back. The glTF variants remain previews, not the
runtime palette authority. Equipment catalog resolvers can use this producer
and binding together; cached shield-table validation exercises that path.

These are resource/binding contracts, not mutable equipment or rendering adoption.

## Enemy catalog graph

`EnemyCatalogGraphSources` selects the complete enemy-owned SQL graph: body plans,
species, components, armor, equipment assemblies, loadouts, loot and enemies.
`LoadEnemyCatalogGraph` composes their typed loaders with the shared item/material/action
catalogs and native text. Its callbacks resolve actual archetype bodies, special
animation banks and weapon/material appearances through the typed resource producers.
It returns an owned immutable graph without publishing the SQL cache.
An `EnemyCatalogResourceScope` resolves each referenced identity once during
that graph read and validates each archetype/animation pair once. Material
selection still validates each requested material. Failed resolutions are not
retained. Each subsequent graph load, including a SQL-cache hit, starts a new
scope and rechecks source freshness and current authored resources; no resource
resolution or body/animation compatibility decision from that scope is reused
across graph loads. Dependency collection similarly uses one fresh scope for
snapshot authentication and dependency traversal, without loading the same
archetype twice within that operation.

`EnemyCatalogResourceIdentities` derives the external archetype, animation, character-model
and weapon-model identity tables
from conversion registrations, validating source/dependency freshness and file presence.
The graph loader validates referenced payloads separately, including on SQL-cache hits.
Native text keeps its existing separate producer and typed reference checks; it is not
duplicated as a SQL identity table.

### Store registration

Converters use `DataStore::LoadResources` for an owned file/manifest/asset snapshot
without opening the previous gameplay graph or publishing a process store/cache.
Typed readers still validate resource versions, hashes and payloads. Pending
tables compile through `CatalogDatabase::Preview`, and prepared shared text
through `PreviewNativeTextAssets`; `LoadEnemyCatalogGraph` then validates the
combined immutable graph. None of these steps publishes files, cache or a
process store. The converter must publish the validated outputs transactionally;
this is not a runtime fallback for an invalid enemy family.

The optional `enemy-csv` version 6 family has one `catalog.enemies` output, anchored
to `BATTLE/BATTLE.PRG`; every other consumed source belongs in its hashed composite
dependencies. The global family owns all enemy graph CSV/schema files, rather than
publishing separate competing owners for shared species, equipment or loadouts.
Every graph table and schema must be listed in the output. Alias ownership,
wrong IDs/sources/versions, missing files and stale recorded sources are refused.
Source emission remains pending; existing data without this family retains its
current loading path.
The current family requires explicit actor-binding rows, validates their separate
character models, inherited orbiting AI policy, unarmed loadout labels and explicit
animation-request refusal policy. Source provenance has independent row IDs and
explicit enemy owners, allowing several originals per definition. Older registrations
are not silently upgraded or given inferred defaults.

`DataStore` requires the shared item, material and action families and native text
when the enemy family is registered. Text/assets load before graph validation.
All selected tables share the existing SQL cache; typed graph validation, including
resource callbacks, also runs on a cache hit. A rejected cached graph is rebuilt
from authoritative CSVs using the same identity inputs before final refusal.
Neither the cache nor the active store is published on a failed load.
`EnemiesShared` retains the immutable graph across store replacement.

Registration is not source conversion, complete consumed-field coverage, actor
construction, save migration or gameplay adoption.
