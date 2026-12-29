# Asset Pipeline: seeded SEQ bank cold read (#205)

[Asset pipeline index](../ASSET_PIPELINE.md) · [Character models](CHARACTER_MODELS.md#621-container-schema-and-optional-extension) · [Animation set cold read](ANIMATION_SETS_COLD_READ.md)

The cold read covers the 700 `OBJ\*.SEQ` banks that 147 of the 202 character glTFs carry
(`models\characters\<name>.gltf`, `asset.extras.vs.sequences`, schema `vs.actor-animation` 4). Records fall into two
families:

- **Selection:** which clip an animation plays and what a clip reads. Kinds are a map slot (55,552) and a clip
  header (14,491).
- **Motion:** what the clips read. Kinds are a vector track (252,107), a commands-only track (2,659), a scale track
  (7,492) and an event of an event script (20,405).

An event script's closing `end` belongs to its script. Unread pool bytes hold nothing to read, so neither is a record.

For each family, Python `random.Random("205:seq-<family>:1")` put the kinds in a seeded order. It then picked one
record of each kind in that order, five records per family (`seq_cold_read_sample`,
`tools\test\test_content_schemas.py`).

Each table row gives:
- the record, by its model, bank and JSON pointer below `asset/extras/vs/sequences/<n>/animation/bank`;
- its values;
- what the game does with them;
- one authoring edit.

[seq-cold-read-edits.json](../../Native/Tests/data/animation/seq-cold-read-edits.json) holds each edit's old and new
value. The meanings come from the schema, [CHARACTER_MODELS §6.2.1](CHARACTER_MODELS.md#621-container-schema-and-optional-extension),
[ACTOR_ANIMATION](ACTOR_ANIMATION.md) and the native consumers they cite. Model names are the models' glTF
`display_name`.

A map slot is a stance-relative animation number. In a battle bank (`_BT<n>`) slot *i* plays while the weapon is
drawn, as animation 100 + *i*; in the common bank (`_COM`) it plays while sheathed (`AnimationControl.cpp`
`kDrawnAnimationOffset`, `StanceAnimation`). A null slot plays nothing: `PlayActorAnimation` falls back to
animation 0.

#### Selection

| Record | Values | Meaning and edit intent |
|---|---|---|
| Crimson Blade, `animation.crimson-blade.great-sword` (`OBJ/54_BT3.SEQ`, 26 bones) `/clips/2` | 12 frames, own keys, `events` 74: `play-surface-contact-sound` at 8, `next-animation` at 12 | The first walk stride (slot 13; slot 17, the right turn, plays it too). It plays a footstep at frame 8, then the next animation number, the second stride (clip 3), which returns with `previous-animation`. Give it the back-walk stride's script (clip 4, slot 15), which steps a frame earlier: `events` 118. Script 74 is then read by no clip. |
| Silver Wolf, `animation.silver-wolf.bare-hands` (`OBJ/7E_BTA.SEQ`, 27 bones) `/map/1` | clip 0: 60 frames, `initialize-pose` at 60 | The drawn idle (animation 1, `kIdleAnimation`) loops clip 0, as slot 2 does. Play the 10-frame kneel loop of slots 98 (`kKneelAnimation`) and 100 instead: `23`. |
| "Actor model OBJ/91.SHP", `animation.picnic-vision-texture-borrower.sword` (`OBJ/91_BT2.SEQ`, 25 bones) `/clips/17` | 31 frames, own keys; bone 1 rotation track 349 (15 commands, 26 frames); `events` 371: `play-model-sound` 11 at 18, `finish-action` at 31 | The action of slot 70. Bone 1 turns by its own track's 26 frames of commands. Read bone 1 from track 2 instead, clip 0's 30-frame idle motion for that bone: `rotations/1` 2. Track 349 is then read by no clip. |
| "Actor model OBJ/84.SHP", `animation.manor-standoff-short-rig.heavy-mace` (`OBJ/84_BT7.SEQ`, 4 bones) `/map/3` | null (34 of the 100 slots are null; slots 0 and 3 among them) | Drawn animation 3 has no clip, so playing it falls back to animation 0. Play clip 0, the 30-frame loop that slots 1 and 2 play (it fades the weapon trails at frame 0): `0`. |
| "Bejart / Crimson Blade / Sarjik", `animation.crimson-blade-2.dagger` (`OBJ/94_BT1.SEQ`, 26 bones) `/clips/25` | 10 frames, own keys, `events` 513: `initialize-pose` at 10 | Slot 87 loops this clip: the script restarts the pose at its last frame. Without a script the clip plays once and holds its last frame (`AdvanceSkeletalAnimation`): `events` null. Script 513 is then read by no clip, and the track before it, 512, has no terminator (#618). |

#### Motion

| Record | Values | Meaning and edit intent |
|---|---|---|
| Ghost, `animation.ghost.bare-hands` (`OBJ/1A_BTA.SEQ`, 14 bones) `/motion/73` | 180 commands, no key | Clip 7 (slot 85, 40 frames, based on clip 1's keys) reads its root from command 0 and each bone's rotation from a later command: bone 1 from command 27 (3 frames of delta [7, 8, 10]) through 40. Command 28 keeps x, so bone 1 turns 7 units a frame about x for 6 frames. Turn it twice as fast: command 27 `delta_per_frame.x` 14. |
| "Actor model OBJ/78.SHP", `animation.garden-memory-picnic-actor.common` (`OBJ/78_COM.SEQ`, 24 bones) `/motion/532/events/1` | `frame` 20, `next-animation` | The script of clip 26 (slot 60, sheathed, 20 frames) plays a surface contact sound at 12, then animation 61 at the clip's last frame. Start animation 61 four frames sooner, cutting the clip short: `frame` 16. |
| Zombie Fighter, `animation.zombie-fighter.sword` (`OBJ/13_BT2.SEQ`, 26 bones) `/motion/347` | `vector` [3296, 782, 1394] and its commands | Bone 9's rotation in clip 16 (slot 72, 61 frames), whose script plays sound pair 88 at 27, model sound 4 and the impact at 32, then animation 1 at 61. The bone starts at that key (4096 units a turn). Start it a quarter turn further about y: `vector[1]` 1806. |
| "Actor model OBJ/A9.SHP", `animation.plateia-lumitar-rue-crimnade-actor.sword` (`OBJ/A9_BT2.SEQ`, 30 bones) `/motion/720` | `raw_scale` [64, 64, 64]; 6 frames of delta 0, then growth | Bone 8's scale in clip 25 (slots 85 and 86, 31 frames, flags `initial_scales` and `scale_tracks`). 64 is the bone's own size. Start the bone a quarter wider along x: `raw_scale[0]` 80. |
| Zombie Knight, `animation.zombie-knight-2.dagger` (`OBJ/14_BT1.SEQ`, 26 bones) `/motion/451` | commands only; command 0: 3 frames of delta [-37, -4, -28] | Clip 23 (slots 99 and 101, 100 frames, based on clip 22's keys, then `play-animation-1` at 100) reads bone 1 from command 0, bone 2 from 38, bone 3 from 70 and further bones from later commands. Turn bone 1 twice as fast about x for its first 3 frames: command 0 `delta_per_frame.x` -74. |

#### How the edits are checked

The `[extract]` test "Each seeded SEQ bank cold-read edit reads back and plays" (`Native\Tests\src\SeqColdReadTests.cpp`)
applies each record's edits to the extracted glTF. It requires that:

- the value before each edit is the recorded one;
- the unedited model reads as `LoadCharacterModelDefinition` reads it, and the record's bank as
  `LoadCharacterAnimationDefinition` reads it;
- the edited model and bank differ from the originals, and undoing the edits gives the original glTF;
- the original bank encodes to its disc file byte for byte;
- the edited bank passes `ValidateSeqBank` and encodes to a SEQ file that plays as it does: the same bones and map,
  and every clip the same keys and events. This is an offline preservation check; production never encodes.
- an edited map slot resolves to its new clip (`ResolveSeqMapping`), and null stays no clip;
- for a clip or motion record, the clip played with `StartNativePoseTracks`, `ApplyNativePoseTracks` and
  `NativePoseEvents` yields a different pose or event script, and no track overruns.

`SeqColdReadTests` in `tools\test\test_content_schemas.py` repeats the seeded sampling. It requires the sample to pick
the fixture's records, then validates each edited glTF payload against its schema. A converter change that moves the
sampled records fails it, and the records are read again.

#### Findings

- Clip and animation identities stay source positions: clip 25, slot 87. Slot numbers are the game's stance-relative
  animation numbers, so the readings name a slot's role only where `AnimationControl.cpp` names that number (idle 1,
  walk and back-walk strides 13-16, right turn 17, kneel 98). Banks and models carry semantic IDs (plan D26).
- Clips share motion. A commands-only track holds the commands of many bones; each clip header names the command a
  bone starts from, so an edit to one command (the Ghost and Zombie Knight records) changes every clip that reads it.
  Two records turned a script or track into one no clip reads.
- Editing what a clip reads can leave pool elements no clip reads. They stay in the authored bank and playback never
  reaches them. The offline encoder keeps them, but the SEQ file names only the elements its clips read, so they
  decode as unread bytes. Record 5 also left an unterminated track before such a script, and the encoder refused the
  bank. It now writes the terminator, which playback never reaches, and checks that its output plays alike (#618).
- Four of the ten records use scene roles for their model. The source and the bank's slot still
  identify the same sampled motion; editing the actor's label does not rename a bank.
- No controller run has used these cold-read edits. The owner covers runtime behaviour by playtesting.
