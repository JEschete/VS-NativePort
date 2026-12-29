# Asset Pipeline: seeded shared animation set cold read (#206)

[Asset pipeline index](../ASSET_PIPELINE.md) · [Shared animation sets](SHARED_ANIMATION_SETS.md)

The cold read covers the 97 converted shared animation sets (`models\animation-sets\<slug>.json`, schema
`vs.animation-set` 7 with banks in the `vs.actor-animation` form). Records fall into two families:

- **Binding:** what an actor plays from a set. Kinds are an entry (355), an entry's actor model (366) and a bank map
  slot (1,970).
- **Motion:** what a clip plays. Kinds are a clip (1,877), a track (41,353) and an event of an event script (3,348).

An event script's closing `end` belongs to its script. Unread pool bytes hold nothing to read, so neither is a record.

For each family, Python `random.Random("206:animation-set-<family>:1")` put the kinds in a seeded order. It then
picked one record of each kind in that order, five records per family (`set_cold_read_sample`,
`tools\test\test_content_schemas.py`).

Each table row gives:
- the record, by its set, JSON pointer and the actor models it animates;
- its values;
- what the game does with them;
- one authoring edit.

[cold-read-edits.json](../../Native/Tests/data/animation/cold-read-edits.json) holds each edit's old and new value.
The meanings come from the schemas, [SHARED_ANIMATION_SETS](SHARED_ANIMATION_SETS.md),
[ACTOR_ANIMATION](ACTOR_ANIMATION.md) and the native consumers they cite. Model names are the models' glTF
`display_name`.

#### Binding

| Record | Values | Meaning and edit intent |
|---|---|---|
| `animation-set.torture-without-end` (`OBJ\E02A.ESQ`, request 42, texture `actor-texture.torture-without-end`) `/entries/2/actor_models/0` | `model.character.snow-dragon` (Snow Dragon), `legacy_model_id` 65, `texture_region` null; entry 2: 39 bones, 5 clips | An actor whose model is the Snow Dragon binds entry 2 when a shared bank holds the set (`BindNativeSharedSequence`), with no effect texture region. Give these animations to the Arch Dragon (`model.character.arch-dragon`, legacy 66), which has the same 39-joint hierarchy: `model` and `legacy_model_id`. |
| `animation-set.truth-and-lies` (`E02B`, request 43, no texture) `/entries/0/bank/map/1` | clip 1; entry 0 animates Ashley Riot (`model.character.ashley-riot`, 24 bones), map 0-4 | Animation 1 of this bank plays clip 1 (`ResolveSeqMapping`). Play clip 0 for it too: `0`. |
| `animation-set.starvation` (`E023`, request 35, no texture) `/entries/4` | source selector 103; actor models Asura (`model.character.asura`, legacy 103, no region); 32 bones; 7 clips | Asura's animations in this set. The other entries animate Ashley, the Iron Golem, the Wraith, Ravana and the Dark Dragon. Kali (`model.character.kali`, legacy 56) has Asura's 32-joint hierarchy, so add her to `actor_models` and she plays the same entry. |
| `animation-set.scene-picnic-vision-3` (`E049`, request 73, texture `actor-texture.scene-picnic-vision-3`) `/entries/4/actor_models/0` | Sydney (`model.character.sydney`, legacy 131), `texture_region` `{model.character.sydney, origin_y 0}`; entry 4: 30 bones, 5 clips, map 0, 1, 2, 3, 3, 4 | Sydney's effect texture region is the E049 region of model 83 (an indexed-8 image of 128 by 64 pixels) from row 0. Production checks Sydney's texture depth against it before binding. Bind Sydney with no effect texture: `texture_region` null. |
| `animation-set.scene-battle-mode-transition` (`E020`, request 32, no texture) `/entries/2/bank/map/1` | clip 0; entry 2 animates `model.character.nothing-4` ("nothing", legacy 175, texture lent by model 79), 40 bones, 11 clips, map 0, 0, 1-10 | Animations 0 and 1 both play clip 0. Give animation 1 the clip after it: `1`. |

#### Motion

| Record | Values | Meaning and edit intent |
|---|---|---|
| `animation-set.scene-demo-escape` (`E012`, request 18) `/entries/1/bank/motion/31` | `vector` [5496, 14, 1858]; 22 commands for 91 frames, `terminated` false | The rotation track of bone 9 in clip 1 (animation 1, 91 frames) of `model.character.dinas-walk-demo-actor`, labelled only "Actor model OBJ/82.SHP". The bone starts at that key (4096 units a turn) and the commands turn it frame by frame. Start it a quarter turn further about z: `vector[2]` 2882. |
| `animation-set.scene-blood-sin-theft-entry` (`E059`, request 89) `/entries/0/bank/clips/2` | `length` 1, `base` 0; the root reads track 0 and every rotation track 1, from command 0; neither track has commands | Joshua's (`model.character.joshua`) one-frame pose for animation 3. It starts from clip 0's initial keys and adds no motion. Clips 0 and 1 are one-frame poses with their own keys. Hold clip 1's pose instead: `base` 1. |
| `animation-set.chamber-of-reason-2` (`E030`, request 48) `/entries/4/bank/motion/120/events/3` | `frame` 171, `play-effect-sound`, `sound` 23 | The event script of clip 4 (animation 4, 267 frames) of `model.character.chamber-of-reason-texture-owner` plays effect sound 23 at the actor's pan and volume at frames 20, 68, 119, 171, 203 and 254. Play the fourth sound earlier: `frame` 160, still after 119. |
| `animation-set.the-withered-spring` (`E03F`, request 63) `/entries/1/bank/motion/28` | `vector` [7462, 7882, 240]; 26 commands for 90 frames; command 0: 8 frames of delta [0, 7, 0] | The rotation track of bone 27 in Sydney's clip 0 (animation 0, 90 frames). For its first 8 frames the bone turns 7 units a frame about y. Turn it faster: command 0 `delta_per_frame.y` 10. |
| `animation-set.hewn-from-nature` (`E048`, request 72) `/entries/2/bank/clips/1` | `length` 61, `events` 36 (frame 0: `move-vertex-y` vertex 62 by 5), own root and rotation tracks | Ashley's clip for animation 2. When it starts, it moves vertex 62 of her model 5 units along y, and unwinding reverses the move. Clip 11 uses the same script. Play clip 1 without the move: `events` null. |

#### How the edits are checked

The `[extract]` test "Each seeded animation set cold-read edit reads back and binds"
(`Native\Tests\src\AnimationSetColdReadTests.cpp`) applies each record's edits to the extracted set file. It requires
that:

- the value before each edit is the recorded one;
- the unedited file reads as `LoadAnimationSetDefinition` reads it;
- the edited set differs, passes `ValidateAnimationSetDefinition` and writes back to the edited file
  (`AnimationSetJson`, apart from the `display_name` label);
- undoing the edits gives the original file;
- the original set encodes to its ESQ file byte for byte, and the edited set's ESQ encoding decodes to it. This is an
  offline preservation check; production never encodes.
- the set publishes with the effect texture its request row pairs (`ResolveAnimationSetTextures`);
- every actor model of the record's entry, built from its native model and texture depth as production builds it,
  binds that entry through `BindSharedActorSequence`, with a texture region exactly when the set gives it one;
- an edited mapping resolves to its new clip;
- for a motion record, the clip played with `StartNativePoseTracks`, `ApplyNativePoseTracks` and `NativePoseEvents`
  yields a different pose or event script, and no track overruns.

`AnimationSetColdReadTests` in `tools\test\test_content_schemas.py` repeats the seeded sampling. It requires the
sample to pick the fixture's records, then validates each edited file against the animation-set schema. A converter
change that moves the sampled records fails it, and the records are read again.

#### Findings

- Clip and animation identities stay source positions: clip 4, animation 1. No reading named a clip after what it
  shows, and none was invented. Sets, actor models and textures carry semantic IDs (plan D26). Request numbers stay
  compatibility keys in the [request catalog](SHARED_ANIMATION_SETS.md#shared-set-request-catalog).
- `actor_models` and `texture_region` are native-only: the three binding edits leave the entries' `source_selector`
  and `source_texture_row` unchanged. The game's tables do not record which models play an entry, so the ESQ encoding
  cannot carry the Arch Dragon, Kali or Sydney edits. The edited set still encodes, but offline reconstruction
  restores the original associations. Production never reads them.
- Unread pool elements (239 across the corpus) are bytes no clip reads: gaps between the pieces clips reference and
  track commands cut off by the next element. They stay in the pool, in file order, as import provenance for exact
  reconstruction. Native validation refuses a reference to one and a clip that would play into one, so authored
  playback cannot reach them.
- Four of the ten records use scene roles because no named room loads those sets. Models
  `model.character.dinas-walk-demo-actor` and `model.character.chamber-of-reason-texture-owner` carry only their file labels ("Actor model
  OBJ/82.SHP"). The readings identify them by what they play, not by name.
- No controller run has used these cold-read edits; the production native-edit demonstration on #206 played an edited
  set in game. The owner covers runtime behaviour by playtesting.
