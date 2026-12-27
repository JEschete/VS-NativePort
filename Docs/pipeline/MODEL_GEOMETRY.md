# Asset Pipeline: native model geometry

[Character resource readers](MODEL_READERS.md) |
[Character models and animation, section 6.2](CHARACTER_MODELS.md)

## Typed mesh renderer handoff

`Render::BuildModelMesh` compiles decoded Content geometry into owned
`Render::ModelMesh` arrays. Content does not depend on rendering mechanisms;
the compiler belongs to Engine.Render under plan section 3.
It preserves vertex groups, polygon parts,
per-corner UVs/colours, drawing flags and limb-palette ownership without writing
source headers, offsets or polygon records. Source-only metadata remains in the
authoring document. Invalid geometry or limb ownership returns an error.

The actor asset queue/record binding, live geometry adapter and actor-sound
record adapter compile in Game, where their actor, weapon and frame-state
dependencies belong. Actor-sound policy cores remain in Engine behind their host
interface. Existing declarations retain their include paths; this ownership correction
does not retire the byte consumers tracked by
[#199](https://github.com/JEschete/VS-NativePort/issues/199).

`Render::ProjectModelMesh` checks all groups, matrix indices, vertex coverage and
output capacity before touching the workspace or transformer. Its capacity comes
from the supplied spans, not the legacy 768-vertex scratchpad or byte group count.
An optional instance-position span must match the immutable mesh's vertex count;
it permits animation displacement without copying polygons or group metadata.
Model drawing preflights all referenced vertices and polygon topology, and
validates limb ranges when a pulse selects them. Both output paths share culling,
depth, limb selection and appearance policy. Adaptive quads split typed corner
data without packing temporary triangles or narrowing vertex indices.
`DrawModelMesh` retains the packet compatibility output.
`DrawNativeModelMesh` submits owned-image polygons through `ModelPolygonQueue`,
with explicit base/pulsed palette rows and image-local UVs; it does not serialize
or decode packets. Invalid native materials log a specific refusal before
submission. The remaining production texture/palette and deferred-update
bindings are tracked by [#207](https://github.com/JEschete/VS-NativePort/issues/207).

`Actors::PoseWeaponBones` writes into caller-owned transform spans instead of a
four-bone array. It retains the attachment root even for an empty skeleton and
preflights capacity and every later parent before changing any output. Parent-tip
translation, fixed-point rotation and angle wrapping use the existing weapon
math. The compatibility chain wrapper still supplies its original four-bone
capacity; the owned weapon path below uses the caller-sized API.

Existing byte entry points decode into the shared polygon policy and use its
compatibility output. That output is not source-model reconstruction; it also
does not establish complete owned-material adoption.

## Owned live actor geometry

Game's `ActorGeometryResource` retains an immutable SHP document and compiled
mesh. The existing exact-record asset binding owns each `ActorGeometryInstance`:
independent displaced positions, bone pose-lock slots and projection arrays.
Resource reuse compares the entire definition and assigned compatibility texture
V origin. Mesh UVs stay image-local; only packet output adds the atlas placement,
including its existing byte wrapping. Placement changes do not rewrite UVs.
The pose capacity remains a deliberate current Game constraint.

`BindLiveActorGeometry` installs this geometry component after validating the
record's matching skeleton count. Invalid replacements leave the prior instance
intact. Live pose construction, skeleton tags, attachment/endpoint queries,
color-layout selection, polygon drawing, animation vertex events and pose locks
consume the owned data without a legacy model pointer. Vertex arithmetic retains
signed 16-bit wrapping. Record replacement cannot access an earlier binding;
reset and legacy resource rebinding retire the native geometry.

`ApplyActorModelLayout` validates the typed layout before assigning live actor
fields. It does not copy a source block, and clears compatibility bank
locations/sizes rather than publishing provenance as native resource selectors.
Invalid reserved-field domains leave the record unchanged. This supplied-input
operation does not initialize animation/joint state or acquire textures.

Ordinary live model-load requests resolve their registered SHP source into a
typed definition and borrowed texture before entering the asset queue's native
path ([#203](https://github.com/JEschete/VS-NativePort/issues/203)). The compatibility
source table still supplies identity, including its zero-sector model-zero
policy; missing or invalid native data refuses without byte reconstruction.
Modelless actors remain explicit.

The queue also accepts supplied `ActorAssetRequest::native_model` documents.
It binds an empty owned actor slot,
applies the named layout and tagged-joint defaults, retains the embedded native
bank and acquires/uploads its own texture. A cold own-texture load stages, binds
and finishes on separate updates; an identical resident definition reuses its
resource in one update. Native mesh counts stay in owned geometry, not narrowed source
mirrors. Shared definitions retain independent pose/vertex state and the
request's template identity.

Ordinary common/battle and body-selected special sequence requests resolve the
retained body's stable bank references. The request owns an alias into that
immutable snapshot, not a restored source address. Native sequence staging,
resident reuse and Ashley's material-bank follow-up remain intact. An empty
common/battle slot plays nothing; an absent requested special slot refuses and
preserves the prior bank. Material-model selection and shared work banks remain
separate compatibility paths.

Borrowers supply a resolved `native_texture` document, or an explicit
`native_texture_lender` resource from the current resource epoch. A document
reuses a current resource with the same texture snapshot when available;
otherwise the borrower acquires and uploads its own texture lease without a
hidden lender actor. Resolution occurs when the queued request runs, so earlier
queued bodies can supply the lease. The queue validates the
resolved texture's dimensions and color layout, retains its index depth, copies
both palettes and takes independent texture references. As with the existing
borrower path, the binding update completes without an upload/UV-fix update.
Immutable body reuse compares
both the body and resolved texture definitions; changing the lender cannot
reuse stale pixels. Missing/retired lenders and incompatible bindings refuse
explicitly. Borrowers retain their leases after the lender instance unloads.
Cold borrowing and resident reuse check capacity before taking instance/resource
references; an exhausted backend counter refuses without wrapping.
Texture allocation requires an entirely free aligned run, including both slots
of a small two-slot texture ([#584](https://github.com/JEschete/VS-NativePort/issues/584)).

Target-zero/model-six requests reload only the resident native texture.
The replacement must match its dimensions, index depth, palette size and color
layout. Unchanged definitions reuse their resource; changed textures reuse the
slot only when the actor exclusively owns both the resource and texture leases.
Otherwise the reload acquires a separate texture and updates the geometry's
compatibility placement without replacing mutable vertices, pose locks, pose
or animation banks.
The body definition, template identity and layout remain intact; palette variant
zero is restored. Old borrowers and retained snapshots keep their original
pixels and leases. Failed commits release only new reservations, and staging
cancellation or displacement never discards the resident actor.

An explicit shared native model resource also supplies its body and current
texture snapshot to parse/clone requests. Menu previews therefore retain
texture-only reloads without reading a legacy model or mutating the source
instance. Reuse requires a current resource epoch; numeric model identity alone
does not select a native resource.

The existing resource registry owns the immutable document and its texture
lease; each instance also holds its own texture references. Cancellation and
failed publication release the exact record bound by that request, even after
another record occupies its slot. Resource reset retires resource leases; actor
owners still release their instances. A retained resource from an earlier reset
epoch cannot release a new epoch's lease.

Typed bodies retain and play model-local sound programs; the last same-ID actor
release stops the bank. Texture-only reloads do not consume sound programs.
The immutable model resource registers its [typed sound bank](AUDIO_SEQUENCE_CONTROL.md)
until its last owner releases it, including retained snapshots (#594, #501).
Raw embedded sequence bytes are refused rather than reconstructed. Stable
semantic lender authoring and the remaining SHP compatibility callers are still
open under [#203](https://github.com/JEschete/VS-NativePort/issues/203).
Supplied native-body tests are not authored-enemy gameplay acceptance.

### Owned texture bindings

`ActorTextureResource` retains the resolved texture definition separately from
the geometry definition and compiles an immutable indexed image at its full
index capacity. `ActorTextureInstance` owns independent pixels and normal/pulsed
palette state. Its palettes start unbound: preview padding is not a gameplay
color source. Partial updates bind exact color words; materials refuse any used
index without a binding, including after queued submission. Pixel restoration
removes patch-only dependencies without resetting palette animation.
Palette merges copy only supplied entries in the common index range, preserving
the other participant's colors without authorizing padding.

The queue validates and retains the texture image before actor publication or
uploads; the exact-record binding installs its instance after body palette setup.
Resident reuse, borrowing and cloning share the immutable texture,
not mutable pixels or colors. Texture-only reload stages a replacement before
publication and retains that actor's supplied palette bindings before applying
the new body's colors; cancellation keeps the old component. Record replacement, unload
and resource reset retire the binding, while retained materials keep their
image and definition owners without retaining compatibility texture leases.

Initial native loading preserves slot 16's normal-palette relationship to slot 1's
pulsed palette in either load order. Slot 16's pulsed binding stays unbound by
policy. Pulsed faces read the base palette plus 18 rows, which for slot 16
is a row that no actor palette publishes into. In production that palette is
never consumed, because only the menu previews bind slot 16
(`kPreviewCompanionSlot`, `kEnemyPreviewCompanionSlot`), and only battle
targeting starts pulses. A pulsed draw of slot 16 is refused rather than given
an invented palette. Slots 12-15 inherit slot 1's normal/pulsed bindings, not
their own body colors; absent sources stay unbound.

Palette presentation refreshes live, exact-record texture bindings from emitted
colors, including appearance/equipment writes, pulse updates/restarts and scene
transitions. Accepted writes authorize only their supplied entries. Locked loads
do not authorize entries, and an animated load does not publish until its packed
block is emitted. Initialization can cancel pending output while retaining staged
colors; those colors authorize bindings only when a later block emits them.
Unbound padding stays unbound, and retired images do not receive later updates.
Actor 9's normal/pulsed sources retain their scene-effect/gimmick sharing.

`FrameTextureCopies` retains each destination and either an immutable image or
a live texture source. Copies use image-local pixel rectangles, execute FIFO,
and preserve untouched pixels and palette bindings. A self-copy snapshots its
source at execution, after earlier queued writes. The frame bridge executes at
the pre-scene bucket's exit only when the walk visited that bucket; repeated
walks replay the operations. Clearing/rebinding the bucket, starting its next
frame, closing or abandoning the list discards queued ownership.

Keyed frames, scripted overlays and scrolling share image-local copy
calculations; only compatibility placement adds page, bank-row and slot
coordinates. Frame origins and widths retain independent horizontal
quantization, including unaligned imported cells.

Owned actors' scrolling queues image-local self-copies, retaining the full
actor texture owner. Layer order, timer/carry rules, bouncing and the imported
4-/8-bit controller's horizontal copy quantum remain unchanged. Native copies
do not depend on a compatibility texture slot. Same-model actors each advance
their own texture instance; only legacy shared textures suppress duplicate
scrolling. Native copies do not also write the compatibility surface.

The initial asset loader still reaches palette sources through the existing
compatibility adapter. Both keyed facial channels, scripted overlays and
frame-zero resets now queue copies from retained, explicitly bound native
regions. The native branch does not require a compatibility row/page, and queued
copies retain the source and destination across retirement. Initial native
targets bind after palette/record preparation but before motion-reset callbacks
can request the first facial frames
([#610](https://github.com/JEschete/VS-NativePort/issues/610)).

World actors and menu previews submit native polygons with their exact-record
owned texture and normal/pulsed palette bindings. The queue respects the current
ordering-table offset and the existing equivalent primitive-buffer budget.
Deferred texture updates precede scene polygons; submitted materials retain their
texture even if the actor is retired before the table walk. Missing native
materials are reported, not replaced by compatibility packets. Production paired
loading no longer reconstructs ETM. Legacy-only geometry, weapons and gimmicks
retain their existing output paths
([#207](https://github.com/JEschete/VS-NativePort/issues/207)).

`Render::AnimatedPalette` owns individual palette transition state without a
scene row or upload destination. It shares the scene animator's load, transform,
delta-table tick and reset implementation, including locked writes, STP and pulse
legs. The Game binding publishes its changed colors to native actor textures;
actor loads publish initial palettes by actor slot and role, not CLUT rows
([#207](https://github.com/JEschete/VS-NativePort/issues/207)).
The scene animator owns these same palette objects. Its compatibility commit
assembles the packed row block only at the output boundary; native producers
can update an individual owned palette without a second transition state.
Game owns the live scene binding and its room/actor policy; Engine retains
the reusable palette animation kernel.

## Native room assembly

`BuildLiveEnemyTemplate` resolves the enemy's archetype and catalog secondary-body
reference into owned definitions before spawning. Borrowed textures resolve the
retained lender source mapping through the conversion manifest; missing or invalid
sources fail, without requiring a resident lender actor. The current numeric
lender field is still an authoring migration limit.

`SpawnRoomEnemy` submits typed body, equipment and common/battle bank requests from
those definitions, without allocating, encoding or reading a ZUD container. The
catalog's secondary-body reference controls allocation and geometry. Template model
identity remains distinct from visual identity; the secondary's compatibility
model number remains the template number plus one. Missing required components
refuse before actor allocation. Queue failure, cancellation and failed installation
use the same owned-part cleanup as other room enemies.

Non-catalog compatibility templates still explicitly select the old ZUD path;
failed native loading never selects it. Material work/category-special banks
also use [typed definitions](MODEL_READERS.md); shared animation sets and overlay
work remain separate adoption gates.
This production producer handoff does not complete the shared inspector,
authoring, reference-pose or lighting acceptance of #203-#207.

The encyclopedia preview also resolves typed archetype parts and its historical
companion selection before submitting owned requests
([#203](https://github.com/JEschete/VS-NativePort/issues/203)). It allocates only
the model-record buffer, retains definitions through ticket completion or
cancellation, and never falls back to raw reads on native resolution failure.
Room and preview producers share `LoadCharacterTextureDefinition` for borrowed
textures. The explicit byte-source preview host remains for compatibility
ownership tests; the production host does not select it.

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

Room and encyclopedia equipment also use the typed path above. Other ZUD-derived byte-parser
requests, semantic production identities and controller-driven native enemy edits
remain separate work; this does not retire their compatibility bridges.
