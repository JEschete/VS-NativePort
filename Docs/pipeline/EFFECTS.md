# Asset Pipeline: effect packages

[Asset pipeline index](../ASSET_PIPELINE.md) · [Cold read](EFFECTS_COLD_READ.md) · [Images](IMAGES.md) · [Audio](AUDIO_VIDEO.md)

### 6.11 Effect packages (#216)

Each `EFFECT\ENNN.P` converts to one typed effect definition
([#216](https://github.com/JEschete/VS-NativePort/issues/216)). The package's sprites, sprite programs, timelines,
curves, particle emitters, effect script, parameters, transforms, vibration patterns and sounds are named JSON. Its
texture pages and palette are the converted FBT/FBC images (§6.4), and its sample stream is the converted AKAO
stream (§6.5). Effect behaviours stay native code (plan §9.7). The package only selects and parameterizes them.

#### Files

- `effects\<slug>.json` (`vs.effect-package` 1,
  [schema](../../Native/Content/schemas/effects/effect-package.schema.json), `$id`
  `https://vs-nativeport/schemas/effects/effect-package.schema.json`, copied to `effects\effect-package.schema.json`).
  It holds `schema`, `schema_version`, `id`, `source` with `source_sha256` (the disc file) and `package`.
- `effects\import\<slug>.json` (`vs.effect-package-import` 1) holds the original size, the block payload sizes the
  canonical encoding does not reproduce, and the byte patches for reserved fields, ignored bits, gaps and padding.
  Offline exactness checks read it. The game does not.

Ids:

- `effect.<action>`: named after the first action in the executable's action table that plays the package.
  `action.bear-claw` gives `effect.bear-claw`.
- `effect.resident`: package 0.
- `effect.scene-<role>`: a package selected by a scene without a titled action.
  Other stock packages take their timeline or signal role. Distinct packages
  with the same role keep distinct IDs, even when their bytes match.

`VS.Extract effect-authoring <datadir>` upgrades the old `effect.untitled-NNN`
owners, including their imports and sound slots, action references, event and
room programs, and renderer template keys. It refuses collisions and publishes
the registered changes together. Use the manifest's fileless `alias_of`
mappings to update separate mod layers. Aliases are not additional packages.
The original scene, track or action establishes an ID once; editing a script,
display name or timeline does not reassign it.

**Effect image identities (#520):** A bound page takes the package ID and its upload slot
(`image.effect.ignis-wheel.page-3`), not its position in the page list. The package's single palette
is `image.effect.ignis-wheel.palette`; the palette slot still sets the first row. `images` and `effects`
derive the same names from original package bindings and action/scene roles, in either conversion order.
For an existing complete extraction use `VS.Extract effect-image-authoring <datadir>` to migrate the
manifest, sidecars, preview palettes, package bindings and sprite references together. The original
physical paths stay stable. Both the previous filename ID and each shared page's logical ID point
directly to the physical owner. Partial, isolated image imports without package naming inputs retain
source IDs until the full binding context is available.

`Content::EffectPackageNumber` keeps the disc number as provenance. Actions (`actions.csv` `effect_package`, §4.7)
and event and room scripts (`play_actor_effect`'s `effect`, §6.10) name effects by these ids. The runtime still keys
an effect by its package number (`Content::EffectIds`), which every published effect has.

`VS.Extract effects <datadir> [--force]` converts the packages (`p-json` 5, `Extract/EffectPackageConversion.hpp`),
and `VS.Extract authoring` runs it too. An output is published only after its JSON and import rebuild the original
byte for byte and the JSON reloads to the same definition. Each output records `EFFECT\EFFPURGE.BIN` (the texture
binding and behaviors) and `SLUS_010.40` (the names) as dependencies. A rerun reuses unchanged outputs, and the data
store refuses to start on a package from an earlier version, whose sprites lose their semi-transparency
([#627](https://github.com/JEschete/VS-NativePort/issues/627)).

When a package or dependency changes, the store refuses to open until a rerun converts it again
(`run VS.Extract effects <dir>`). The rerun records the new hashes when the files already hold the text it writes.
Otherwise it refuses to replace them without `--force`, so authored edits are kept. A data directory with no `.P`
files records the converter with no outputs.

#### Renderer templates

`VS.Extract effect-templates <datadir>` publishes `effects/templates/library.json`
([schema](../../Native/Content/schemas/effects/templates/library.schema.json);
`vs.effect-templates` 1). `extract` and `authoring` include this step. Run it
once on a root from before [#502](https://github.com/JEschete/VS-NativePort/issues/502).
A normal repeat validates both the edited library and the shared styles
without exporting either to a module. Missing generated schemas are repaired
without replacing edited documents. Invalid edits block publication of both.
The manifest records the plugin files as import sources only. Keep the library
and schema together; don't overwrite authored changes with `--force`.

IDs name the first associated effect and the renderer role. The engine's
[bindings](../../Native/Game/src/Boot/EffectTemplateBindings.cpp) map these IDs
to the native inputs used by [each behavior](../../Native/Game/src/Effects/Behaviors.cpp).
Identical initial values aren't a reason to combine independent tables. Existing
shared bindings remain shared: the Demonscale, Riskbreak, Sunder, Death Wail
and HP Up renderers use the corresponding Meteor, Thunderbolt, Acid Flow,
Judgment and Iron Ripper palettes. `meteor-1.unbound-ring` preserves the
additional original palette with no registered reader. Scene templates use the
same role as the package. An invalid or missing binding rejects the
library before changing any renderer. The independent emission cursors reset
to zero at boot; they aren't palette or mesh data.

| Dictionary | What to edit |
|---|---|
| `ring_palettes` | Eight entries selected by the low three bits of `transparency`. `inner`, `middle`, `outer` are row intensities 0–255, **not** RGB channels. Each multiplies the row's three colour curves (`RingCore.cpp`, `ColorRows`). |
| `surface_profiles` | A grid of five rows of sixteen points around the vertical axis, in sweep order. `x_q12`, `y_q12`, `z_q12` are signed fixed-point coordinates (4096 = one unit) before scaling. The mirrored renderer derives the other rows. |
| `meshes` | The ten-point procedural effect renderer (`Mesh10.cpp`) scales vertices 0–3 by the sampled extent and 4–9 by attraction jitter. Points use the same Q12 axes. `color_curve` selects `primary` or `secondary`. Each ordered triangle has three corners, each naming its zero-based `vertex` and `uv` anchor on the animated sprite. Change `top-center` to `bottom-center` to move that corner down a full sprite height. Native draw order follows the triangle list, not a 16-face buffer. |

The [source map](../../Native/Tools/Extract/include/Extract/EffectTemplateSources.hpp)
gives the file and offset of each original. Only the offline codec reads
the reserved fourth palette byte, surface padding, mesh colour halfwords
and texture-pair byte offsets. It verifies zero padding, valid selectors,
and reconstruction of every original extent. It rejects unknown values
instead of normalizing them. Sixteen triangles is a source-format limit;
the ten vertex roles and six texture anchors are renderer rules. These are
parameters of a procedural effect, not standalone character models.

#### Shared battle styles

The same command publishes `effects/templates/styles.json`
([schema](../../Native/Content/schemas/effects/templates/styles.schema.json);
`vs.effect-styles` 1). The two documents publish together. Updating a root
with only the plugin library adds the styles without replacing library edits.

- `additive_trail` and `distortion_trail` supply the eight textured and seven
  distortion trail RGB colours before fading. `TrailPaletteColor` in
  `BoneTrail.cpp` also resolves additive selectors 8–14 to distortion 0–6.
- `register_by_action_variant` supplies the four byte values that
  `LoadActionVariantRegister` writes to script register 3, indexed by variant.
- `particle_presets` uses the seven selected affinities from
  `GameplayDomains.hpp` (`ActionPreview.cpp`, `SecondaryEffectRequests.cpp`).
  `paired` sets definitions 0 and 1. Each of the five ordered `assignments`
  names a zero-based `definition` and its `curves`; a later assignment wins.
  The script checks **all** target definitions before changing any.
  The RGB curve fields name zero-based curve indices in the active package;
  `null` means no curve. The script uses one-biased selectors internally.
  Native assignments may address definitions beyond 255. Reconstructing the
  original BATTLE data rejects those indices and verifies the padding and
  both source ranges without touching the intervening handler or cursor.

#### Package form

`package` holds one member per block. A block the package does not have is `null`.

| Member | Block | Contents |
|---|---|---|
| `texture_binding` | EFFPURGE | `pages` (`slot` 0-7, VRAM page 24 + slot, image id) and `palette` (`slot` 0-4, rows 240 + slot from x 768, image id) |
| `behaviors` | EFFPURGE | the native behavior each renderer slot runs (`PLG045.ParticleDispatch`; at most 8), `null` for a slot the original left empty; `[]` for an effect that runs none |
| `sprites` | 1 | `channels` of `frames` (`first`, `count`) and `sprites`: page and palette by image id, `u`/`v`/`width`/`height`, `depth`, `blend` and whether it applies (`semi_transparent`), four `corners` |
| `sprite_programs` | 2 | `steps`: `show_frame` (`frame`, `hold`, `depth`), `move`, `restart`, `stop` |
| `timelines` | 3 | `tracks` by `type`: `particles`, `sounds`, `children`, `renderers`, `vibrations`, `colours`, `actions`, `shakes`, each with timed `keys` (`due`, `duration` and the track's fields), or `idle` (`kind` and `key_count` only) |
| `curves` | 4 | samples 0-128. A range's value is `start + (end - start) * sample / 128`, or `start` with no curve |
| `particles` | 5 | emitters: sprite program and channel, anchor, shape, distribution, direction mode, flags, and named ranges (`position`, `extent`, `direction`, `force`, ...) with an optional curve |
| `script` | 8 | instructions `{"op": <name>, <operand>: <value>, ...}` with optional `"label"`; branch operands name a label |
| `parameters` | 9 | `gravity`, `drag`, `track_count`, `timeline_map` (2 or 4 entries) and `transform_count` when block 10 is absent |
| `transforms` | 10 | attachment, target and motion rules: sources by role (`emitter`, `receiver`), bones, facing, flags |
| `vibrations` | 11 | per motor (`small_motor`, `large_motor`) the `steps` (`frames`, `level`) and `end_level` |
| `sound_programs` | 12 | [Sequence IDs](AUDIO_SEQUENCE_CONTROL.md) by sound number (`null` for unset entries) |
| `audio_stream` | 13 | the converted AKAO stream's id (`audio\streams\akao\<id>`) |
| `dangling_references` | - | JSON pointers to the original's references to entries it lacks; the converter lists them |

The script catalog (`Content::FindEffectOpcode`) covers opcodes 0-48. The gaps are named `invalid`, as in the
interpreter, which reports them and yields. An opcode from 49 ends the instance and is refused.
`Content::FindEffectActionCommand` names the 16 action commands. Branch operands are instruction indices.
`load_timeline_and_loop` (opcode 7) loops to the instruction at script byte 0xB7, which the interpreter fixes, so its
`loop` stores no bytes. Block 9's byte 0x15 counts block 10's transforms, so the typed form keeps that count only
when block 10 is absent.

`ValidateEffectPackage` refuses the following:

- more than 32 curves, 4 sprite channels or 16 transforms (block 10's or the parameters' count)
- a page slot past 7 or a palette slot past 4
- a sprite frame past the sprites, or a sprite page or palette image that `texture_binding` does not bind
- an opcode from 49
- a branch past the last instruction
- a timeline map of other than 2 or 4 entries
- a transform count beside block 10
- a set entry 0 or an unset later entry in `sound_programs`
- a reference to an entry the package lacks, unless `dangling_references` lists its pointer: sprite channels and
  programs, end and tick particles, curves (an empty curve too), the particle, vibration and shake keys of timelines,
  the script's particle, timeline and curve operands, the timeline map, and transform slots past 15 (emitters,
  attraction when the emitter attracts to a transform, positioned sound keys)

A block the package lacks is the previous package's, as in the runtime, so references into it are aliases and are not
checked. The converter lists the originals' dangling references: 9 pointers in `trap-clear`, `scene-gemsword-blackmarket` and
`scene-merlose-appeal`. A listed pointer that is not dangling, or is listed twice, is refused. Loading and conversion both run
it, so the game never publishes a refused package.

#### Corpus

290 packages, all converted. 195 are named and 95 are untitled. Every package has a script: 6,264 instructions in
total.

| Block | Packages | Bytes | Patched bytes |
|---|---:|---:|---:|
| 1 sprites | 278 | 374,232 | 0 |
| 2 sprite programs | 278 | 82,316 | 0 |
| 3 timelines | 288 | 141,296 | 2,587 |
| 4 curves | 278 | 92,448 | 295 |
| 5 particles | 278 | 872,968 | 519 |
| 8 script | 290 | 13,168 | 173 |
| 9 parameters | 289 | 10,124 | 1,020 |
| 10 transforms | 278 | 84,616 | 0 |
| 11 vibrations | 274 | 16,072 | 436 |
| 12 sound programs | 188 | 111,232 | 0 |
| 13 audio stream | 113 | 1,852,864 | 0 |

The patched bytes hold bits the typed form does not, which the import restores. The largest document is
`effects\resident.json` (426,058 bytes).

#### Loading

`Content::LoadEffectPackages(store)` loads every published effect into an `EffectPackageCatalog`. Lookups go by id
(`Find`) or by disc number (`FindPackage`). Every output must be current and must validate, and the catalog refuses a
repeated id or two documents from one package file.

The game binds each package from its definition. `Content::LoadEffectPackage(store, number)` reads the converted
document, and `Effects::BindLiveEffectPackage` builds the runtime views (sprites against their bound page and palette
images, particles, curves, script, parameters, transforms, timelines, vibrations, the sound bank and the audio
stream) before it binds any of them. A refused package (a missing or stale document, a sprite outside its loaded
palette, an unbuildable sound bank) is logged and binds nothing. A package replaces only the blocks it holds. The
game reads no `.P` bytes and needs no repacking, so an edited document plays as written.

[Animated sprite particles](https://github.com/JEschete/VS-NativePort/issues/639) use the
decoded index sheets and emitted palette rows. The system sheet and colors supply slot zero
between loads. Eight-bit sprites can cross into an adjacent 128-pixel sheet; four-bit sheets
are already 256 pixels wide. Each sprite binds its sheet, palette slice, blend and
transparency alongside its geometry; packed selectors are reconstruction-only.
A draw retains its image and colors across palette replacement
or release. Unavailable sheets and colors refuse the entire sprite run, not just one quad.
Ribbons, rings, repeating rings, five- and nine-sample trails, grids, Analyze grids,
meshes and animated sheets submit their projected faces with explicit native materials.
The grid selects its sheet and palette row from the low three bits of the segment and
position selectors; the transparency selector supplies two blend bits and an index-depth bit.
The loader publishes one decoded sheet or palette per poll, zero-filling unused palette
rows through slot four. It does not reserve or mirror texture pages. Bone trails use the
system sheet with additive or subtractive blending; distortion samples an owned copy of
the displayed frame with a signed, 64-pixel-aligned horizontal origin.

Unforced conversion migrates the previous block 12 programs to separately
editable `.seq.json` tracks. The original `.P` layout is reconstruction-only.
