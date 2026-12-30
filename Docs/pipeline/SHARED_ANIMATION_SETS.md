# Asset Pipeline: shared animation sets

Part of [character models, section 6.2.1](CHARACTER_MODELS.md#621-container-schema-and-optional-extension).
Implementation: [#206](https://github.com/JEschete/VS-NativePort/issues/206).

## Imported representation

Converter `esq-json` version 8 writes each `OBJ\E*.ESQ` as
`models\animation-sets\<slug>.json`, registered under its
[semantic ID](#semantic-set-ids), in schema `vs.animation-set` version 7
([AnimationSet.hpp](../../Native/Content/include/Content/AnimationSet.hpp),
[animation-set.schema.json](../../Native/Content/schemas/animation-set.schema.json)).
Clip identities are still source-derived. Requests resolve through the
[request catalog](#shared-set-request-catalog).

### Semantic set IDs

Plan D26 names sets after the content that uses them
([AnimationSetNaming.hpp](../../Native/Tools/Extract/include/Extract/AnimationSetNaming.hpp)).
A set is `animation-set.<slug>` after the first room, in room file path order,
that has an area-map name and loads it: its entry or door scripts, an event file
its triggers run, or an event those scripts chain to (opcode 0xF7), load the set
with opcode 0x3A in a set-loading mode. `OBJ\E010.ESQ` is
`animation-set.entrance-to-darkness`. Otherwise a direct load by a non-debug
event, then a direct load by a registered scene-only room, supplies the scene
role (`animation-set.scene-manor-standoff`). Only an incomplete import without
a known producer falls back to `untitled-<nnn>`. A repeated slug takes `-2`,
`-3` in set path order. The IDs follow from the extracted files, not edited
labels. Source-derived IDs (`animation-set.obj.e010`) and previous untitled
IDs remain direct aliases in `manifest.json`, not valid native request IDs.

On existing named roots, `scene-set-authoring <datadir>` moves the remaining
sets and paired sheets and updates image IDs, request rows and registered
room/event `load_object_model` references in one rollback batch. It preserves
edited banks, pixels and labels and refuses occupied destinations. Use the
manifest's `alias_of` targets for references in separate mods or unregistered
scripts; this command does not write those files. `authoring` and non-forced
`models` include this step. The seeded cold reads use the previous filenames
for sampling order, not as runtime keys.

`authoring` and non-forced `models` runs upgrade version 7 roots: each set file
moves to its new name, its manifest output takes the new ID with the old one as
an alias, and request rows naming an old ID are renamed. File contents and
labels are unchanged. An existing file at the new name is refused; a run
interrupted after moving files resumes, and the manifest publishes last. Later
runs rename request rows that still name an alias.

A set contains ordered entries: `source_selector` (the original model number or
model kind, kept only to rebuild the ESQ offline; `null` for an entry authored
natively), `source_texture_row` (original placement or `null`), `actor_models`,
a bone count, `skeleton.parent_joints` and a bank in
the `vs.actor-animation` form. Each `actor_models` item names a registered
native model (`model.character.<name>`), its original `legacy_model_id` and a
`texture_region` (`null` or `{"model": "<native model ID>", "origin_y": <pixel
row>}`). The skeleton lists each joint's parent by zero-based joint index: the
root is `null`, and every other parent precedes its child. Its length equals
the bone count. Original root-parent bytes remain in SHP import provenance;
they are unused by native hierarchy evaluation. The region model ID
selects the paired native texture definition's region, not the actor's geometry
or palette-lender identity. Native origins are independent of source rows and
validated against their resolved image, not the original 256-row sheet.
It lives separately because multiple models play it. Native definitions
have no 15-entry ceiling; only offline ESQ encoding retains that original limit.

Associations come from `BATTLE.PRG` tables, not filenames (`EsqConversion.cpp`).
The original game plays the first entry whose selector matches a model's number
or kind; conversion records that result as each entry's explicit
`actor_models`. Native binding selects the entry that lists the actor's model
and that model's texture region. It never consults the kind table or selectors;
an unlisted model binds no shared animation. The set tables identify source
extents. Conversion rejects:

- An entry no listed model plays, or bound models with different bone counts
  or joint-parent layouts.
- A texture row whose selector is not a listed model number.
- Duplicate selectors, an unlisted set or a table entry with no listed set.

Definitions also reject an entry without actor models, a model ID or legacy
model number that two entries bind, a non-ID model reference, an empty region
model and a repeated source selector. A texture region belongs to the actor
model that draws it. Offline reconstruction (`AnimationSetSourceFileOf`)
refuses an entry without a source selector, which no ESQ file can hold.

Each output depends on `BATTLE.PRG` and every bound model; changing a dependency
invalidates conversion. Banks preserve their word-alignment padding.
Source quirks stay explicit:

- A final track command may be cut off by its bank/next element. The original
  clips end before that cut. Preserve the cut bytes as unread data, but reject
  an authored clip that would play into them.
- Bytes between the pieces clips reference are unread pool elements too (239
  across the corpus, cut commands included). They keep file order for exact
  offline reconstruction; native validation refuses a reference to one, so
  playback never reads them.
- Unused mappings beyond the declared clip headers are
  `{"unavailable_source_clip": n}`, distinct from a valid clip or intentional
  `null` slot. The number is provenance for exact offline reconstruction, not
  a native clip identity. Native selection reports an error without inventing
  a clip, silently selecting nothing or falling back to packed bytes.
  Import still rejects headers extending beyond their bank
  ([#602](https://github.com/JEschete/VS-NativePort/issues/602)).

## Shared-set definitions and publication

`Content::LoadAnimationSetDefinition` resolves a registered set ID, rechecks
source/dependencies and parses a fresh immutable authored snapshot. Missing
outputs, changed dependencies, provenance mismatches, duplicate selectors and
invalid bank references fail explicitly. Earlier owners survive edits and
store teardown. `ValidateAnimationSetDefinition` never invokes an encoder.

Gameplay and previews use `LoadPlayableAnimationSet`. Four single-model,
single-clip bindings have additional script requests for clip 0:

| Set | Model | Declared map | Playback request |
| --- | --- | --- | --- |
| `animation-set.scene-secondary-residence-one-week-later` | `model.character.secondary-residence-epilogue-actor` | `[0]` | 1 ([#725](https://github.com/JEschete/VS-NativePort/issues/725)) |
| `animation-set.scene-headquarters-night-2` | `model.character.headquarters-night-shared-actor` | `[null, 0]` | 3, leaving 2 unbound ([#748](https://github.com/JEschete/VS-NativePort/issues/748)) |
| `animation-set.scene-demo-standoff` | `model.character.dinas-walk-demo-actor` | `[0]` | 1 ([#748](https://github.com/JEschete/VS-NativePort/issues/748)) |
| `animation-set.scene-picnic-vision-2` | `model.character.picnic-vision-actor` | `[0]` | 1 ([#750](https://github.com/JEschete/VS-NativePort/issues/750)) |

Aliases require the matching set and model identities (including their
previous names) and the exact declared map. Authored mappings, including
explicit `null` entries, take precedence. Authoring and offline reconstruction
keep the declared map. Runtime selection never reads motion bytes as mappings.

Production stages and validates the set before binding any actor. Every bound
actor must have the declared bone count and exact normalized
joint-parent layout from its owned native model, including actors initialized
after publication. Different lengths are allowed; different hierarchies are not.
Aliasing immutable bank owners retain the set;
pose/event cursors stay actor-local. A pose loop restarts the selected clip
even when another actor has switched the scene's shared bank.
This layout check is not a semantic
skeleton identity or retargeting contract. Paired requests retain native texture
definitions and resolve every explicit region before publication. Exact-model
texture binding checks the recipient's indexed depth; missing/ambiguous regions,
invalid images and out-of-bounds origins fail explicitly. Actor bindings and
queued image copies retain their immutable sources through retirement.

The three ordinary shared slots are separate from the actor-local special slot
and require retirement before replacement. Paired requests retain their
publication tick without reading a packed ETM, allocating a staging buffer or
reserving a texture page. Texture-only replacement requires the currently loaded
native set and preflights every actor before retiring the outgoing source.
Cancellation discards staged owners; invalid input never publishes the set.
Retirement prechecks displaced-vertex unwind and texture ownership
before changing actors. Busy/refused retirement preserves bindings and selected
poses for retry ([#603](https://github.com/JEschete/VS-NativePort/issues/603)).

Production shared loading reconstructs neither ESQ nor ETM and requires neither
encoder. `LoadConvertedAnimationSet` and `LoadConvertedActorTexture` remain
explicit offline reconstruction APIs.
`RequireConversions` requires current `esq-json` outputs at startup.
Both keyed facial channels, scripted overlays and frame-zero resets queue
image-local native copies in the existing presentation FIFO. Motion reset and
initialization check each actor's native source, not a compatibility page. Bank
switches restore through the outgoing source only when the incoming binding is
absent, preserving the channel's frame threshold. The typed control state carries
source availability rather than original rows
([#611](https://github.com/JEschete/VS-NativePort/issues/611)).
Shared banks bind only native sets: the actor record keeps the original's
three shared-bank pointers and its texture-row bytes as reserved layout, and
the slot-3 pointer is the actor's `special_sequence`. Shared-bank lookups and
facial frame, overlay, reset and update paths read only native sources, and
the per-bank texture-page globals (G00397, G00398) are retired. A record
without a native source copies nothing; a frame request for a bank without
native shared textures is refused. Shared definitions do not share destination
pixels or palette state. Production actor drawing consumes the owned
texture directly, without parallel compatibility copies. Texture retirement
queues outgoing restoration before clearing bank and actor source owners;
queued operations retain the retired source through presentation
([#207](https://github.com/JEschete/VS-NativePort/issues/207)).

## Shared-set request catalog

Battle scripts and actor setup request a shared bank by number. Converter
`animation-set-requests-csv` version 1 writes
`catalogs\actors\animation-set-requests.csv` with its schema, registered as
`catalog.actors.animation-set-requests`
([AnimationSetRequests.hpp](../../Native/Content/include/Content/AnimationSetRequests.hpp)).
Each row maps a `legacy_request` number to a registered `animation_set` and an
`effect_texture` named after it (`actor-texture.entrance-to-darkness`), or an
empty cell for none. The number is a compatibility key, not a set identity;
an alias id in either column is refused.

Rows are imported once from the `BATTLE.PRG` set and sheet file tables
(G00052-G00055), after models and actor textures; a table entry whose set or
texture has no registered output refuses conversion. The table depends on
`BATTLE.PRG`. Non-forced `models` and `authoring` runs keep authored rows.
`LoadAnimationSetRequests` requires a current output and rejects a set that is
not an `esq-json` output or a texture that is not an `etm-png` output.

Production resolves native requests only through the catalog. A request
without a row, or a paired texture request whose row has no texture, is
refused; nothing falls back to file-table or sector translation. Texture-only
replacement keeps the loaded set. The packed bank parse, the ETM read and
upload, and their module state (G00051-G00055, G00066, G00393-G00395, G00404,
G00414, G00418, G00421) are retired: a common or effect bank request without a
native definition is refused
([#206](https://github.com/JEschete/VS-NativePort/issues/206)).

## Shared-set source mapping upgrade

`VS.Extract authoring <datadir>` and non-forced `models` runs upgrade version 2
sets without replacing other edits. Before marking a mapping unavailable, the
upgrade verifies its original source hash and matches selector, animation index
and source clip. An authored broken reference that is not an original alias is
refused, not repaired. Files replace atomically; the converter version publishes
last so interruption is retryable. A second run leaves current files unchanged.

If an authored bank grows until an unavailable source number overlaps a real
clip, the native unavailable state remains valid, but offline encoding refuses
that lossy representation instead of turning provenance into a playable clip.

The motion authoring stage upgrades version 3 sets to named commands and scale
flags without changing their values or bindings. Commands declare `frames`
and `delta_per_frame` with explicit x/y/z axes; null retains that axis's previous
delta. Flags name `initial_scales` and `scale_tracks`. The shared bank contract,
units and cross-format upgrade stages are in
[section 6.2.1](CHARACTER_MODELS.md#621-container-schema-and-optional-extension)
([#607](https://github.com/JEschete/VS-NativePort/issues/607)).

The next stage upgrades version 4 sets to explicit texture references. It
hash-verifies the original ESQ, identifies the original region containing each
authored row, resolves that region's model through the current manifest ID and
retains the relative row as `origin_y`. It preserves labels and motion edits;
missing/ambiguous registrations and conflicting new fields are refused without
publishing the affected file. Already-current files survive interrupted retries,
and the converter manifest publishes last. Original rows remain available only
for offline reconstruction; native actor bindings leave placement rows unset.

The version 5-to-6 stage declares each entry's skeleton from its bound original
models. It caches source inputs for the batch, verifies the original ESQ and
every recorded dependency, and refuses unresolved bindings or models with
conflicting hierarchies. Only the schema version and skeleton contracts change;
labels, authored motion, entry order and native texture references survive.
Current files validate without rewriting on interrupted retries. Missing
contracts never fall back to bone-count-only binding.

The version 7 stage upgrades version 5 and 6 sets to explicit actor models. It
verifies the original ESQ, `BATTLE.PRG` and every recorded model dependency,
derives each entry's models with the original first-match rule and resolves
their registered IDs. `selector` becomes `source_selector`, and each authored
texture region moves to the actor model whose number was the old selector.
Labels, authored motion, version 6 skeletons and entry order survive; version 5
sets gain skeletons in the same pass. The result must read back as the derived
definition. Native readers require version 7.

## Original scene prerequisites

An external event does not necessarily create every actor it uses. The E087
component in MAP101 (zone 27, room 0) requires the original room's actor 2 for
its initial ground-point camera queries. Keep `room_events: "production"`:
the room's entry events and placements run before the external request at the
first free-control frame. An isolated empty-placement fixture removes that
actor; starting E087 alone only restores original placements in later rooms.

Use the original E087 -> MAP415 -> E089 chain, including its sound-bank setup,
not direct MAP415 or a substituted actor/bank. A component request does not
establish earned combat/campaign progression
([#608](https://github.com/JEschete/VS-NativePort/issues/608)).

## Production use

The [production inspector and exact texture exports](../CHARACTER_INSPECTION.md)
use the shared native playback state. The [seeded cold read](ANIMATION_SETS_COLD_READ.md)
read ten binding and motion records and checked an edit of each through
production binding and playback. [glTF animation previews](ANIMATION_PREVIEWS.md)
show a model playing a set's bound entry in standard tools and check edited re-exports.
Entries are keyed by their actor models; source selectors and rows are
offline provenance, and EC-04-T-ESQ is retired. Two explicit compatibility
mappings remain with actor identity (#48, #200): `legacy_model_id`, the model
number live actors carry, and the request catalog's `legacy_request`, the set
number event scripts name. Clip indexes are local to the bank; [pose requests](ACTOR_ANIMATION.md#reading-a-pose-request)
select map entries, not global clip identities.
