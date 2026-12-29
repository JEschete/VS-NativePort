# Asset Pipeline: actor texture animation

[Asset pipeline index](../ASSET_PIPELINE.md)

Character model conversion (§6.2, §6.2.1) is in [CHARACTER_MODELS.md](CHARACTER_MODELS.md).

### Reading a pose request

An animation request, a bank's `map` index and an index into `clips` are different numbers.
To change one use, edit its map entry, not a clip shared by other entries. To change the
motion everywhere that clip plays, edit its tracks and check which other clips share them.

`Actors/AnimationControl.cpp::StanceAnimation` resolves requests below 100. A motion lock
changes idle or neutral to 8. Airborne idle becomes 35 when jumping, otherwise 48;
an ordinary jump changes idle to 31 and walk to 32. A drawn weapon then adds 100.
When carrying with the weapon sheathed, idle becomes 75 and walk becomes 84.
Request 0 does not start a new animation; a missing requested clip can select the
owned pose via the separate lookup of 0. An unavailable import is an error, not a missing clip.

| Resolved ID | Bank and zero-based map index (`Actors/AnimationPose.cpp::SelectAnimationEntry`) |
|---|---|
| 0 | Embedded bank, index 0 |
| 1-99 | Common bank, index equals ID |
| 100-201 | Equipped battle bank, ID minus 100 |
| 202-219 | Material work bank, ID minus 202 |
| 220-253 | Selected shared set's actor binding, ID minus 220 |
| 254 | Special slot 3, `(sequence_model_id - 1) * 3 + 31` |
| 255 | Special slot 3, `(sequence_model_id - 1) * 3 + pitch`; actor slot 0 and model 2 use just `pitch` |

The formulas using `sequence_model_id` require a nonzero value. Bank selection is
independent of which [weapon or special bank the model loads](SHP_FIELDS.md).
For example, a drawn walk request 13 selects battle map entry 13 via ID 113.
The same index in a shared set has no universal walk meaning.

| Use in `AnimationControl.cpp` | Request or tested animation IDs |
|---|---|
| Idle, neutral, locked idle | 1, 6, 8 |
| Draw and sheathe | 9/10 and 11/12 by mode |
| Forward and backward strides | 13/14 and 15/16 |
| Turn right and left; run strides | 17/18; 19/20 |
| Ready, guard, brace | 28, 29, 30 |
| Climb and turn; hang and turn | 36/39; 41/59 |
| Knock-back tile release for actor slot 0 (`ReleaseReactionTile`) | 71-74 and 76 release one tile back; 79-82 release two |

Reaction IDs here describe the observed movement rule, not names for every hit clip.
An individual clip can serve multiple requests. [Seeded bank examples](SEQ_COLD_READ.md)
show how to trace the map, track and event references before editing.

#### 6.2.2 Event and facial texture animation contract

Treat skeletal pose, texture overlays and event synchronization as related but separate data. A correct ESQ bone pose alone does not prove facial playback, and texture-based expressions do not prove that every facial movement excludes bone animation.

An ETM file skips a 16-bit word, holds a 16-bit height and 128 bytes per row; the converter ([EtmConversion.cpp](../../Native/Tools/Extract/src/EtmConversion.cpp)) reads it and the runtime publishes only the converted image (`UpdateSequenceEffectTextureLoad`, #206). [Native texture animation](../../Native/Game/src/Actors/TextureAnimation.cpp) selects rectangular frames and handles packed texture addressing. The sheet-to-model binding (which lines each model uses, at which depth and with which palette) is established and converted (§6.2.1, `etm-png`). A frame's cell comes from the model's layout (`texture_overlays` and `texture_cell_origins`, §6.2.1) and is read from the region its set's `texture_region` names, from that binding's `origin_y` ([ETM_COLD_READ.md](ETM_COLD_READ.md)); event scripts name their ops (below). The frame timelines are still the BATTLE.PRG tables the game reads at run time.

| Contract component | Required content |
|---|---|
| Provenance and association | Source paths/hashes, legacy model/bank/clip IDs and evidence for the ESQ/ETM/SHP association. Preserve source meaning without using executable addresses as native IDs. |
| Atlas binding | Stable binding ID, glTF image reference, actor/model association, index depth and palette selection. Resolve 4-bit/8-bit interpretation per binding; do not assume an entire ETM uses one depth or carries its own palette. |
| Texture patches | Logical destination texture/region, source and destination rectangles in integer pixel coordinates, atlas columns/frame ordering and overlay-slot identity. Validate bounds and packing; keep original layout/offset provenance separate from native texture ownership. |
| Tracks and clock | Integer frame durations, declared tick rate, clip/event associations, start/stop commands, looping and synchronization with skeletal clips. Derive boundary/order semantics from the original scheduler rather than inferring them from filenames or a viewer's frame rate. |
| Lifecycle | Base-texture restoration, bank/clip switching, actor-local mutable texture state and cleanup on cancellation, scene exit and repeat entry. Shared immutable images must not make one actor's expressions change another actor. |

The character glTF carries the model-local contract: its layout's texture overlays and cell origins. A model reads a different region in each shared set that draws it (Ashley in 45), so the set binds the image (`texture_region`), not the model. The images are written once as `textures\actors\<set>\<model>.png` plus `.image.json` (§6.4) and shared by the runtime, Workshop and editors; there is no second copy. Preserve palette indices, all consumed palette entries and transparency/STP information, not only a baked RGBA appearance. A chosen-palette RGBA PNG or individual expression-frame PNG is a convenient additional export, not a lossless replacement for the indexed data.

Resolve colors from the verified character palette binding; never guess a palette or interpret index bytes as RGB. Missing/ambiguous bindings remain explicit errors or `unconverted` entries with diagnostics, not plausible-looking successful exports. Inventory unresolved regions and aliases until their consumption is understood. Multiple characters may reference the same source bank without duplicating meshes; §8 tracks every dependency that contributes to each output.

**Event scripts (#520).** A bank's event script (§6.2.1) writes each event as an object: `frame` (the clip frame it runs at), `op` (its name) and the op's named fields, in the order the game reads its argument bytes (`Content/SeqEventForms.cpp`, after the handlers in `Actors/AnimationEvents.cpp`). Fields are bytes (0–255) unless a range is given. An op the game does not run keeps its number and ends the script, as `end` does. Arguments that do not fill an op's fields are written as `bytes`, as are those of `ignored` and `ignored-long`, which the game steps over. The reader refuses an unknown name, a named op written as its number, a field out of range, a member the op does not take and `bytes` beside a named field. "Reloads" means the script starts again from the (new) animation's first event.

| Op (number) | Fields | What the game does |
|---|---|---|
| `end` (0) | — | Ends the script. |
| `initialize-pose` (1) | — | Resets the pose and reloads. |
| `impact` (2) | — | Queues the action's impact effects, or else plays animation 1 and reloads. |
| `play-sound-pair` (4) | `sound` | Plays an actor sound (group 0x7E) below height 3000; sound 88 plays the drawn weapon's sound. |
| `play-actor-sound` (5), `play-effect-sound-at-volume` (8) | `sound`, `volume` | Plays an actor sound (group 0x7E) or an effect-tag sound (bank 0xFF000) at the actor's pan and this volume; 0 plays nothing. |
| `play-effect-sound` (7) | `sound` | Plays an effect-tag sound (bank 0xFF000) at the actor's pan and volume. |
| `stop-actor-sound` (6), `stop-effect-sound` (9) | `sound` | Stops the actor or effect-tag sound. |
| `play-model-sound` (10), `play-surface-contact-sound` (11) | `sound`, — | Plays a sound of the model's bank (4: a random step sound 4–7; 8: a random impact); the surface contact sound. |
| `start-effect-track` (12), `source-effect` (63) | `track` (0–31), — | Starts a pending track of the action's effect package; spawns the source effect. Both do nothing while the event flag is set. |
| `restart-unless-advanced` (13) | — | While effects run and no advance is requested, acts as `initialize-pose`. |
| `start-weapon-trail` (14), `fade-weapon-trails` (15) | `bone`, `frames` | Starts a weapon trail following the bone; fades the trails, which ignores `frames`. |
| `play-animation-13` (19), `play-animation-1` (20) | `blend_frames` | Plays animation 13 or 1, blending over the frames, and reloads. |
| `play-animation` (21), `play-blended-animation` (22) | `animation`, `blend_frames` (22 only) | Plays the animation and reloads. |
| `previous-animation` (23), `next-animation` (24) | — | Plays the animation before or after the current one and reloads. |
| `weapon-pose-on` (25), `weapon-pose-off` (64) | — | Sets or clears the actor's action lock. |
| `show-weapons` (26), `hide-weapons` (27) | `frames` | Scales the attached weapons in or out over the frames. |
| `gimmick-interaction` (28), `palette-fade` (29) | `command`, — | Applies a gimmick command: `lift` (0), `drop` (1) or `push` (2); starts the palette fade. Numbers 3–255 also lift and stay numbers, so their bytes survive; 0–2 must be written as their names. |
| `cell-sheet-0` (30), `cell-sheet-1` (31) | `overlay` (1-based), `source_x`, `source_y` (texels), `columns` | Sets texture cell sheet 0 or 1: the overlay its cells cover, the first cell and the cells per row. |
| `play-timeline-1` (32), `stop-timeline-1` (33), `play-timeline-0` (34), `stop-timeline-0` (35) | — | Plays or stops a texture animation timeline. |
| `texture-overlay` (44) | `overlay` (0–7), `source_x`, `source_y` (texels) | Copies the cell at the source texels of the effect texture region over the overlay. |
| `move-vertex-x` (36), `-y` (37), `-z` (38) | `vertex` (0–511), `delta` (−64–63) | Moves the model vertex along the axis; unwinding reverses it. |
| `move-vertex` (39) | `vertex` (0–511), `x` (−64–63), `y`, `z` (−128–127) | Moves the vertex on all three axes. |
| `ignored` (40), `ignored-long` (41) | `bytes` | Stepped over. |
| `shadow-expand` (51), `shadow-shrink` (52) | `rate` (0–65535), `frames` | Blends that shadow radius rate to `rate` over the frames (0: at once). |
| `shadow-radius` (53) | `expand_rate`, `shrink_rate` (0–65535), `frames` | Blends both rates. |
| `shadow-level` (54) | `level` (0–65535, 4096 a turn), `frames` | Turns the shadow level the shorter way over the frames. |
| `shadow-point` (60) | `point` (0–7) | Blends to the rates and level of that row of the shadow-point table. |
| `wait` (55) | `frames` | Holds the script for the frames. |
| `unlock-bone` (56), `lock-bone` (57) | `bone` | Unlocks or locks the bone's pose. |
| `finish-action` (58), `reset-movement` (59) | — | Marks the action animation finished; resets the actor's movement. |
| `normal-speed` (61), `fast-speed` (62) | — | Plays animations at normal or fast speed. |

#### 6.2.3 Bounded implementation packages

All packages below are **planned**, not completed by this document. Their prerequisites describe technical dependencies, not permission to reorder tracker #4. They are incremental implementation slices within the up-front conversion architecture; runtime lazy conversion remains prohibited.

| Package | Prerequisite | Deliverable and acceptance gate |
|---|---|---|
| AP1: establish source bindings | Asset work reaches its place in #4 | Trace original loaders, event producers and texture-frame consumers. Record exact SHP/ESQ/ETM/CLUT/region/clip mappings and scheduler/reset behavior for at least two actors covering 4-bit and 8-bit bindings. Keep observed header relations and same-stem filenames separate from verified pixel/timing evidence. |
| AP2: typed decode and schema | AP1 | Extend the existing content decoders and define the §6.2.1 schema. Fixtures cover indices/palettes, rectangle addressing, duration boundaries and association rules. Reject truncated data, invalid references, unsupported depth, out-of-bounds patches and ambiguous palettes without partially publishing an asset. Keep reference code read-only; native implementations belong in existing content/actor systems. |
| AP3: inspection and PNG export | AP2 | Extend Workshop's existing viewer/export path: show source IDs, actor/bank/clip/region/palette selection, decoded atlas and individual frames; provide readable playback/pause/step controls for skeletal and texture tracks together. Export palette-correct atlas/frame PNGs, label unsupported event/render behavior, and distinguish manual frame preview from verified event playback. |
| AP4: conversion and native loading | AP2 | Implement versioned glTF/PNG writers and VS.Content readers from the same typed contract, reusing Workshop decoder findings rather than a second guessed parser. Pass exact decoded-data comparisons and schema/glTF validation. Two unchanged extraction runs produce byte-identical outputs with no unnecessary rebuild; changing any consumed SHP/SEQ/ESQ/ETM/palette dependency rebuilds affected outputs. |
| AP5: production playback and fidelity | AP4 | Connect typed tracks to the existing native actor/event lifecycle, not a new hardware-shaped bridge. Exercise normal scene/event flow with synchronized body and expression playback, loops, cancellation, bank switching, two actors sharing source data and repeated scene entry. Prove patch pixels and unchanged pixels outside the target, then compare named scene/event states against the reference. Record inspection, preservation and rendering results separately (§7.1). |

AP3 and AP4 can proceed independently after AP2. The two-actor slice establishes the contract, not full coverage: before the content gate passes, inventory every ESQ/ETM and settle each consumed binding or record a justified skip. Do not claim universal viewer support or facial fidelity from a single successful clip.

**Rendering boundary:** the unlit glTF baseline and baked preview colors are not the final lighting implementation. Preserve vertex colors, per-primitive lighting/blend flags, palette changes and scene lighting inputs for the native renderer. Standard `alphaMode: BLEND` does not express every PS1 blend operation. For a reported cutscene rim/backlight effect, trace the specific shot's texture, lighting, vertex-color and event inputs before choosing its native representation; do not assume it is an animated texture.
