# Asset Pipeline: character models

[Asset pipeline index](../ASSET_PIPELINE.md)

### 6.2 Character models (SHP + SEQ/ESQ + ETM → glTF), matching the Sydney reference

Runtime read errors (#518): missing, stale or invalid converted SHP, WEP, SEQ/ESQ and ETM data fails the
actor-asset request. The loader frees its unpublished file allocation and does not parse cleared bytes or fall back
to the extracted legacy file. Only a full legacy disc-request queue permits the existing synchronous fallback, and
that fallback's failure is checked too.

`resources\Sydney Losstarot (Dying)\6F.SHP.gltf` is the standard-tool preview baseline. Preserve that structure where compatible with the source; it does not override the lossless metadata or renderer requirements below:

| Element | Rule (from the reference) |
|---|---|
| asset | glTF 2.0, one scene, written as `.gltf` + `.bin` with textures as shared image files (§6.4) referenced by relative URI (D25). Blender and standard viewers open it directly, and textures can be edited without touching the model. A self-contained base64 `.gltf` or `.glb`, like the reference, is an export option only |
| mesh | one skinned mesh; attributes `POSITION`, `NORMAL`, `TEXCOORD_0`, `COLOR_0`, `JOINTS_0`, `WEIGHTS_0` + indices |
| skeleton | one node per SHP bone named `bone<N>` (N = SHP bone index), with rotation + translation; one `skin` with `inverseBindMatrices` |
| animations | **every** applicable SEQ/ESQ skeletal clip, one clip per animation, named `<SHP>_<bank>_<n>` (e.g. `6F_BT2_0`); texture/event tracks follow §6.2.2 |
| material | baseline: `KHR_materials_unlit`, `alphaMode: BLEND`, `metallicFactor: 0`, `roughnessFactor: 0.9`; split primitives/materials where source blend or lighting state differs |
| texture | the shared image files of §6.4 (PNG + `.image.json`), referenced by the material; sampler `magFilter/minFilter = 9728` (NEAREST), wrap `10497` (REPEAT) |

Additions the reference does not have, required by P4 (lossless). The initial contract uses `extras`; standard tools can display the baseline without interpreting VS behavior:
- `asset.extras.vs.schemaVersion`: version of the VS payload across the file's `extras.vs` objects (§6.2.1).
- `extras.vs.shp`: SHP header values the game uses (collision/size, shadow, overlay/attachment points for weapons and effects, magic points, bone groups, body-part mapping used by targeting).
- `extras.vs.seq` on each animation: the SEQ key data the game reads at runtime (frame count, per-key flags, sound/effect triggers, root-motion flags).
- `asset.extras.vs.textureAnimation`: actor-local atlas bindings, overlay regions, frame definitions and palette data; animation-local texture/event tracks live with `extras.vs.seq` (§6.2.2).
- Vertex colors and per-polygon flags (semi-transparency, double-sided, lighting mode) go in `COLOR_0` plus a per-primitive `extras.vs.polyFlags`. Group polygons by compatible flags rather than collapsing different states into one primitive.
- **Which SEQ/ESQ clips and ETM regions belong to which SHP** comes from the native loaders, event commands and imported ZUD associations, not file-name guessing. A matching prefix/stem is a candidate association, not proof.
- **Scale:** positions are the SHP's integer units at scale 1 (there is no scale field), so the loader gets exact integer values back.

**Runtime target:** typed `ModelDef` / `AnimationDef` consumers read glTF and native metadata directly. Actor
loads bind only the converted SHP, WEP and SEQ definitions (#203-#205); rebuilding those files is offline-only
(section 7's comparison), and D21's temporary renderer does not limit glTF authoring to SHP layouts.

**Also emitted** (optional, `--posed`): `<SHP>_posed.obj/.mtl/_0.png`, like the reference folder, for previews; the game never reads it.

**SHP conversion (#203, #205).** `VS.Extract models <datadir>` (and `extract`) converts every `OBJ\*.SHP` with
converter `shp-gltf` version 8 (`Extract/ShpModelConversion.hpp`, `Content/ShpModelFiles.hpp`,
`Content/ShpFile.hpp`), and carries every `OBJ\*.SEQ` bank in its owner model's glTF (§6.2.1):

- Each model writes `models\characters\<name>.gltf` + `.bin`; id `model.character.<name>`, named by the first enemy
  template, then Workshop entry, that shows it (`-2`, `-3` repeat; `untitled-<decimal number>` when none does;
  `Extract/ModelNaming.hpp`). `model.obj.<nn>` stays an alias. A model with its own texture also writes `<name>.png`,
  `.image.json` and `.palettes.png` (§6.4), image id `image.character.<name>`. A model that borrows another model's
  texture writes only the glTF and buffer; its glTF shows the lender's PNG and its manifest entry lists the lender's SHP
  as a dependency.
- The glTF has one skinned mesh, a `root` node turned 180° about X and one `bone<N>` node per SHP bone. Positions
  are the SHP's integer units (scale 1) with each bone's rest origin added. Primitives are grouped by how the game
  draws each polygon (flags 0x71 of a styled-part polygon: double-sided, semi-transparent, blend mode; triangle- and
  quad-part polygons draw one-sided and opaque), and each material is named for it (`one_sided_opaque`,
  `double_sided_add`, …). Each corner carries the custom `_VS_VERTEX` attribute (its SHP vertex number).
- Each primitive's `extras.vs.polygons` lists its polygons in triangle order as `{"order", "corners", "style",
  "unread"}`. `order` is the polygon's place in the file. Only styled-part polygons have a `style`: `sides` (`one`,
  `both`, or `split` for an uncoloured quad drawn as two triangles), `depth_offset` (-5, -1, 3 or 7; a split quad has
  none), `semi_transparent` and `blend` (`average`, `add`, `subtract`, `add_quarter`). `unread` holds values the game
  never reads that differ from the disc's usual ones (a plain polygon's `flags`, a split quad's `depth_bits`,
  `extra`).
- `asset.extras.vs` holds the payload (schema `vs.shp-model` version 7): source and hash, bones, `polygon_counts`
  (`triangles`, `quads`, `styled`), `body_part_polygons` (how many of each part's polygons, from its start, belong to
  each body part; one entry per body part that has any), the layout block as named fields (e.g. editable
  `collision_radius`) and `texture`. A buffer view holds the sound bytes. `sequence` is the SHP's embedded bank.
  `sequences` lists each owned `OBJ\*.SEQ` bank as `{id, animation}`, with the animation in `vs.actor-animation`
  form; `sequence_slots` names the bank each battle and special slot loads. `asset.generator` names the writing tool
  only; the converter version is the manifest's. [§6.2.6](SHP_FIELDS.md) explains every member; values no native
  code reads are kept under `unread` members for exact reconstruction, not as authoring controls.
- **The payload and the geometry are authoritative.** Materials, textures and images only preview the polygon flags.
  The reader rebuilds the SHP from those two sources and checks it against every value the payload records. Output
  must pass the Khronos glTF validator with no errors or warnings.
- A rerun leaves an unchanged SHP's files alone, so edits survive; `--force` rewrites every model.
- `VS.Extract authoring <datadir>` (and a non-forced `models` run) upgrades older outputs in place, keeping every other
  edit (`Extract/ModelAuthoring.hpp`): version 3 polygon entries (`shp-gltf` 3, `wep-gltf` 1, `zud-json` 3) to this
  form; version 4 SHP and `zud-json` bodies to stable bank references derived from `files.tsv` and the layout LBAs;
  motion commands and flags (below); `shp-gltf` 6, `zud-json` 6 and `wep-gltf` 2 payloads to the §6.2.6 form; then
  `shp-gltf` 7, `seq-gltf` 3 and `wep-gltf` 3 files and references to the semantic ids. Each entry and payload header
  must read back as the same values.
- [Ordinary loads](MODEL_GEOMETRY.md#owned-live-actor-geometry) use native bodies, textures and stable bank
  references; menu clones retain their current texture snapshot. Neither path reconstructs SHP/SEQ bytes.
- `Content::LoadConvertedModel` remains the explicit compatibility file reader. It matches LBA and rounded size,
  reports invalid edits with file/member and refuses larger-than-original reconstruction.
- [Typed room assembly](MODEL_GEOMETRY.md#native-room-assembly) and encyclopedia previews load bodies, equipment and
  banks without a ZUD reconstruction.
- **Round-trip limits.** Tested geometry edits: move a vertex by moving every glTF corner that shares its `_VS_VERTEX`
  number. Positions round to whole units and must stay within -32768 to 32767 of the bone's origin on each axis. A
  corner moved alone is refused. UVs round to texels 0 to 255 each way; colours (coloured models only) round to bytes.
  Each corner keeps one bone, weighted 1, in `JOINTS_0`/`WEIGHTS_0`. Bones are edited only in `asset.extras.vs.bones`.
  Nodes, skin and inverse bind matrices are derived from those bones; editing a node is refused, but scene, node and
  skin `extras` are kept as editor metadata. A file without `_VS_VERTEX`, the primitive entries or `asset.extras.vs`
  (Blender 5.1 re-export drops it), or with extra skin sets, is refused, not repaired. Topology edits are
  unsupported.

Weapons are §6.2.4 and ZUD enemy archetypes §6.2.5.

#### 6.2.1 Container, schema and optional extension

- **First delivery:** keep the existing `extras.vs` design and define its versioned contract in [actor-animation.schema.json](../../Native/Content/schemas/actor-animation.schema.json). VS.Content and Workshop must agree on IDs, units, track semantics and fixtures; do not build incompatible per-tool interpretations. CI checks the writer fixtures in `Native\Tests\data\animation\` against the schemas (`tools\test\test_content_schemas.py`).
  - **SEQ banks (#205):** schema `vs.actor-animation` version 3 (`Content/ActorAnimation.hpp`) writes one bank as its source, source hash, bone count and bank.
    - The bank lists its clips, the animation-to-clip map and the motion pool. Each pool element is a track (an optional initial key and named commands), an event script (one object per event: its frame, its op by name and the op's named fields, §6.2.2) or unread bytes (lowercase hex).
    - Commands are `{"frames":3,"delta_per_frame":{"x":1,"y":null,"z":-2}}`. Each present axis **replaces** its previous per-frame delta; null retains it. The delta is applied for the declared logical animation frames, not added to the previous delta. Clip `flags` is a unique list of `initial_scales` (an own clip initializes bone scales) and `scale_tracks` (advance their commands). Unknown/repeated names and unsupported bits are refused.
    - Clips name pool elements by number, so a track can be lengthened without recomputing offsets.
    - Units (`SequencePlayback.cpp`, `AnimationPose.cpp`, `ModelRendering.cpp`): bone `rotations` use 4096 units per
      turn and wrap at two turns. `root` is a linear model offset, not a rotation: at unit instance/actor scales,
      `ActorRootOffset` halves its keys. Imported `vector` keys double the stored words. Each update moves the
      actor's position by the `travel` key divided by 4. Deltas use their track's key units per logical frame. A
      scale key (`raw_scale`, `packed_scale`) is 64 for the bone's own size, and a bone's scale multiplies its
      parent's. `move-vertex` events move the SHP vertex in model units.
    - The JSON Schema checks types and ranges. Native validation checks references, clip flags and event lengths (`ValidateSeqBank`); `EncodeSeqBank` is the offline exact-preservation path, not a native authoring prerequisite.
    - Version 1 wrote each event as `[frame, op, arguments...]`; authoring rewrites such outputs (`shp-gltf` 2, `seq-gltf` 1, `esq-json` 1, `zud-json` 1) in place with named events, keeping other edits (`Extract/AnimationAuthoring.hpp`).
    - The motion stage upgrades flat commands/numeric flags in actor-animation 2, animation-set 3, SHP 5 and archetype 3. Converter versions are `seq-gltf` 3, `esq-json` 4, `shp-gltf` 6 and `zud-json` 6, before the readable stage. Files replace atomically and each stage publishes the manifest last; retry accepts already upgraded files without rewriting them. Earlier event/header/polygon stages remain explicit intermediate versions. Native readers accept only the current named form ([#607](https://github.com/JEschete/VS-NativePort/issues/607)).
  - **SEQ banks in their models (#205):** each bank is stored once, in `asset.extras.vs.sequences` of the one model that loads it.
    - Ownership comes from what the game reads, not from file names. A model owns the banks its layout block names (`battle_sequence_lbas`/`_sizes` and `special_sequence_lbas`/`_sizes`, LBA and size in bytes, a whole number of 2048-byte sectors). `OBJ\00.SHP` and `OBJ\02.SHP` also own the material and material-model banks that `BATTLE.PRG`'s tables name (`ShpModelConversion.cpp` `BankOwners`).
    - The extractor refuses a bank that no model or two models load, and a layout entry that names no listed SEQ.
    - Every bank gets a `seq-gltf` output, id `animation.<model name>.<role>` (`animation.sydney.sword`), that lists its owner's `.gltf` and `.bin`. Its dependencies are `BATTLE\BATTLE.PRG` (the event lengths) and the owner SHP at the hash the model output records. A bank with a changed source or owner reconverts its owner.
    - A battle bank's role is its slot's key (`common`, `dagger` ... `beyond-categories`), a special bank's `special-<n>`; the material banks are `<category>-material` and the material-model banks `<category>-special-<n>`. A repeated role takes `-2`, `-3`; `animation.obj.<bank>` stays an alias.
    - Production actor, material and category-special requests use [stable-ID typed readers](MODEL_READERS.md), which validate current authored snapshots without encoding. Explicit `LoadConvertedSequence` compatibility calls retain reconstruction and sector-size limits; they are not the native authoring path. Startup requires current `seq-gltf` outputs.
  - **ESQ shared animation sets (#206):** [shared-set contracts](SHARED_ANIMATION_SETS.md) cover `esq-json` version 8/`vs.animation-set` version 7, semantic set IDs named after the rooms that load them, explicit actor-model bindings, joint-parent compatibility and native texture regions, source-selector/track preservation, source-verified upgrades and typed production loading. Native banks share immutable definitions but own actor-local playback; native entry counts are not limited by ESQ's 15-entry table. Production inspection/export and [glTF animation previews](ANIMATION_PREVIEWS.md) are available; semantic actor/clip identities remain open.
  - **ETM actor texture sheets (#207, #515):** converter `etm-png` writes each `OBJ\E*.ETM` as one indexed PNG plus `.image.json` (§6.4) per model it textures, `textures\actors\<ETM>\<MODEL>.png` (output id `actor-texture.obj.<stem>`, image id `image.obj.<stem>.<model>`; `Content/EtmFile.hpp`, `Extract/EtmConversion.hpp`).
    - A sheet is a 4-byte header (marker and height) and lines of 64 halfwords that the game uploads below the actor textures. Which lines belong to which model comes from the ESQ set `BATTLE.PRG`'s tables pair with the sheet: each entry with a texture row starts a model's region, which runs to the next entry's row or the end of the sheet. The game binds a model to the first entry whose selector is its model number, so a texture row's selector is that number.
    - A region's depth is its model's SHP texture depth, and its preview palette is the model's own palette; a model that borrows another's texture uses the lender's. The sidecar names the palette's source, and the indices are authoritative.
    - Indices past the model's palette are drawn at run time from the rest of the model's CLUT row (a weapon's palette shares the row from column 160); the preview shows them transparent and the sidecar's note says so.
    - The extractor refuses a sheet entry that names no listed ETM or the wrong sector count, a sheet named by no entry or by two, an entry naming a sheet but no set, a set whose texture rows give no model line 0, repeat a model or a line or pass the sheet's end, and a region whose model is not a listed SHP. The output depends on `BATTLE.PRG`, the set and each region's model and lender; a change to any of them reconverts the sheet. A rerun leaves unchanged sheets and their edits alone; `--force` rewrites them.
    - `Content::LoadConvertedActorTexture` is offline reconstruction only. It rebuilds ETM from the region images, checking source identity, contiguous packed lines and the original read limit. Production paired and texture-only requests instead stage native sources without reading or uploading a packed sheet. `RequireConversions` refuses to start without the `etm-png` batch.
    - `Content::LoadActorTextureDefinition` resolves stable IDs to immutable images and model/base-palette owners,
      including current lenders. It validates current dependencies, depth and unique image/model bindings.
      Snapshots survive edits and store teardown. Region dimensions are independent; ETM packing and sheet limits
      apply only to the explicit reconstruction reader, which uses this API.
    - `Render::TextureInstance` owns current pixels/palettes over an immutable base. Complete rows or partial
      bindings use the base's entry capacity; direct images refuse palette replacement. Materials recheck unbound
      used entries at drawing. Pixel patches/restoration retain palettes; invalid updates change nothing.
      Coordinates are pixels, replacing patches restores old footprints, and later patches win overlaps.
    - `NativeTextureMaterial` binds owned images to typed polygons with explicit palette/blend selection and
      image-local UVs (transparent border), without source page uploads or CLUT lookup. Frames retain owners;
      packet encoding refuses native materials. [Actor texture bindings](MODEL_GEOMETRY.md#owned-texture-bindings)
      own the textures drawn by world actors and menu previews. Keyed/scripted copies, scrolling and restoration
      update those same instances before scene drawing. Initial palette publication and identity adapters remain
      [#207](https://github.com/JEschete/VS-NativePort/issues/207) work.
- **Extension evaluation (#206):** no extension is adopted. The payload stays in `extras.vs`. The gate's second consumer does not exist: Workshop writes its own glTF, does not read `extras.vs` and refuses nodes with extensions. [Animation previews](ANIMATION_PREVIEWS.md) carry an `extras` marker that every tested tool reads, and their native check reports a stripped or altered marker. A later extension needs a vendor namespace, a published schema, a tested fallback and both readers before the writer switches; it never goes in `extensionsRequired` while a standard preview exists. Do not invent a `KHR_` or `EXT_` standard.
- There is **one authoritative VS payload** per asset. A packaging change requires a schema/converter-version change and an explicit migration; do not emit independently editable copies in both `extras` and an extension. A native loader rejects missing required VS data or unsupported versions with an actionable error, even when a generic viewer can still show the baseline.
- Ordinary viewers need not execute facial tracks, event commands or VS rendering rules. Ignoring custom data is not a promise to preserve it on re-export. Before accepting an edited model, validate the VS payload and references; missing or altered metadata must be reported, not silently defaulted.
- Keep scene-wide scripts, room logic and gameplay catalogs in their existing JSON contracts. Model-local metadata belongs with the model, but glTF extensibility is not a reason to move all game data into it.

Open work: #205, #206 (semantic authoring, explicit skeleton identities and expanded scene/timing evidence), #207 (typed texture resources, glTF region references, texture tracks and edited-region pixel evidence).
