### 6.11.1 Seeded effect package cold read (#216)

[Asset pipeline index](../ASSET_PIPELINE.md) · [Effect packages](EFFECTS.md) · [Event cold read](EVENTS_COLD_READ.md)

The cold read covers the 290 typed effect documents in `effects\` (`vs.effect-package`), one for each
`EFFECT\ENNN.P`. Records fall into three families:

- **Instruction:** one script instruction with a value operand, `/package/script/<n>`. The kinds are its ops (9 of
  them, 1,461 instructions). Instructions whose operands are all labels (jumps, target-only branches) have nothing to
  edit but their target, so they are not sampled.
- **Key:** one timeline key, `/package/timelines/<t>/tracks/<k>/keys/<n>`. The kinds are the track types (7 of them,
  16,848 keys).
- **Definition:** one entry of a definition block (`sprites/sprites`, `sprite_programs`, `curves`, `particles`,
  `transforms`, `vibrations`) or a package's `parameters`. The kinds are the blocks (7 of them, 26,213 records).

For each family, Python `random.Random("216:effect-<family>:1")` put the kinds in a seeded order. It then picked one
record of each kind in that order over the documents sorted by ID at sampling time
(the manifest retains the earlier IDs as aliases), five records per family
(`effect_cold_read_sample`, `tools\test\test_content_schemas.py`).

Each table row gives:
- the record, by its effect (and source file) and JSON pointer;
- its values;
- what the game does with them, and one authoring edit;
- what the record's native consumer does before and after the edit.

[cold-read-edits.json](../../Native/Tests/data/effects/cold-read-edits.json) holds each edit's old and new value and
the two consumer views. The meanings come from the schema, the opcode table (`FindEffectOpcode`,
`Content/EffectPackage.hpp`) and the native consumers in `Native\Game\src\Effects\`.

#### Instruction

| Record | Values | Meaning and edit intent | Consumer before → after |
|---|---|---|---|
| resident (E000) `/package/script/391` `attach_renderer` | `renderer` 0, `parameter` 268439552 (0x10001000) | Attaches script renderer 0, the bone trail, with its parameter; instruction 54 (effect 54, `kBoneTrailEffectId`) jumps here. The operand applies only when the instance has no parameter of its own (`AttachScriptRenderer`). Unpacked (`BoneTrailConfig`), it is actor 0, bone 16, colour 0, texture 0, life 16. Make the default trail last twice as long: `parameter` 536875008 (life 32). | attach renderer 0 parameter 0x10001000 → 0x20001000 |
| resident (E000) `/package/script/83` `branch_if_register_equal` | `register` 0, `value` 0, `target` label-123 | Instruction 80 sets register 0 to 1, so the script falls through to instruction 84, which jumps to 89 when register 0 is 1. Send register value 1 straight to `tick_particles` at 123, skipping 84 to 122: `value` 1. | for register values 0, 1, 2, 3 the script continues at 123 84 84 84 → 84 123 84 84 |
| resident (E000) `/package/script/307` `set_particle_color_curves` | `particle` 2, `red` 3, `green` 3, `blue` 1 | Particle emitter 2 takes its red and green from curve 3 and its blue from curve 1. The JSON names the curve; the stored operand is curve + 1, 0 being none. Make blue follow curve 3 too: `blue` 3. | particle 2 curves 4 4 2 → 4 4 4 |
| scene-hostage-report-actions (E207) `/package/script/3` `set_register` | `register` 1, `value` 0 | Entries 0, 1 and 2 (instructions 0 to 2) set register 1 to 0, 1 and 2; instruction 10, `load_register_timeline`, then loads the timeline the register picks through `parameters.timeline_map` [0, 1, 2, null]. Make entry 0 play timeline 1: `value` 1. | register 1 = 0; load timeline 0 → register 1 = 1; load timeline 1 |
| resident (E000) `/package/script/155` `load_timeline_and_loop` | `timeline` 28 | Loads timeline 28 and returns to the shared loop at instruction 61 (the fixed target at byte 0xB7, which the JSON leaves out). Play the next timeline instead: `timeline` 29. | load timeline 28; next 61 → load timeline 29; next 61 |

#### Key

| Record | Values | Meaning and edit intent | Consumer before → after |
|---|---|---|---|
| clearance (E038) `/package/timelines/0/tracks/3/keys/0` (vibrations) | `due` 3, `pattern` 0, `audience` `target_is_player` | The only vibration key: on frame 3, vibration pattern 0 plays if an endpoint is the player (`IsPlayer`: an actor-part endpoint, actor 0). Vibrate whoever the effect targets: `audience` `all`. | with no player endpoint: nothing → on frame 3, vibrate pattern 0 |
| lotus-palm (E167) `/package/timelines/0/tracks/10/keys/2` (actions) | `due` 32, `command` `resume_transform_motion`, `transform` 3 | The last action key resumes transform 3's motion on frame 32. Resume it 2 frames later: `due` 34. | frame 32: resume transform 3 → frame 34 |
| heavy-shot (E022) `/package/timelines/0/tracks/12/keys/1` (sounds) | `due` 5, `sound` 1, `source` `room`, `position` `transform`, `transform` 0 | On frame 5, sound 1 of the room's SFX bank plays at transform 0's position. Play it unpositioned, at the centre: `position` `centre`. | frame 5: room sound 1 at transform 0 (16, 32, 48 in the trace) → frame 5: room sound 1 |
| scene-prisoner-summoning (E291) `/package/timelines/0/tracks/5/keys/1` (renderers) | `due` 172, `renderer` 0, `parameter` 1310 | On frame 172, renderer 0 (the package's trail emitter, `PlanTrailEmitter`) starts with parameter 1310 = particle 5 × 256 + lifetime 30. Double the trail's lifetime: `parameter` 1340. | frame 172: trail, lifetime 30, particle 5 → lifetime 60 |
| explosion-3 (E055) `/package/timelines/0/tracks/17/keys/0` (shakes) | `due` 4, `channels` 3, `curve` 0, `amplitude` 12, `step` 60, `random` 26 | On frame 4, the camera shakes on channels 3 with amplitude 12, stepping 60 and a random 26. The track takes its channels from its first key. Shake twice as hard: `amplitude` 24. | frame 4: shake channels 3 curve 0 amplitude 12 step 60 random 26 → amplitude 24 |

#### Definition

| Record | Values | Meaning and edit intent | Consumer before → after |
|---|---|---|---|
| meteor-4 (E080) `/package/curves/0` | 16 samples, 128 falling by 8 to 8 | A linear fade over 16 steps (`SampleEffectCurve`). End fully faded: sample 15 = 0. | 128 120 … 16 8 → 128 120 … 16 0 |
| bonecrusher (E155) `/package/transforms/2` | attached to the receiver (actor 2, bone 0), facing the saved target, no motion; `rotation_x` 64512, `rotation_y` 0, `rotation_z` 65024 | Rotations are 4096 to a turn: −90° about x and −45° about z (`TransformDefinitionOf`). Turn it a further 45° about z: `rotation_z` 64512. | rotation 64512 0 65024 → 64512 0 64512 |
| ignis-wheel (E157) `/package/sprites/sprites/39` | page `image.effect.ignis-wheel.page-3`, u 68, v 177, 59 × 58, `indexed8`, `semi_transparent`, `blend` `subtract`, palette row 1 entry 0 | A 59 × 58 sprite drawn subtractively. Bound (`PackageTextureOf`), its page is slot 27 (24 + page 3), so tpage = 27 + blend × 32 + depth × 128; its CLUT is at x 768 (column 48), y 242 (240 + palette slot 1 + row 1), plus 0x8000 because it is semi-transparent. Draw it additively instead: `blend` `add`. | clut 48304 tpage 219 uv 68 177 size 59 58 → tpage 187 |
| heavens-scorn (E164) `/package/parameters` | gravity x [0, 0], y [2176, 0], z [0, 0], no curve; drag [128, 0]; `timeline_map` unused | The particle forces (`UpdateParticleGravityAndDrag`): a curve would blend each axis from its first value to its second; with none, the gravity is (0, 2176, 0) and the drag 128. Double the y pull: `gravity/y/0` 4352. | gravity 0 2176 0 drag 128 → gravity 0 4352 0 drag 128 |
| terra-ward (E049) `/package/sprite_programs/4` | move 0 0; show frames 8, 7, 6 (hold 2 each), 6 (hold 0); stop | A sprite animation counting down from frame 8. A step's hold counts down by 2 per advance (`AdvanceTextureAnimation`), so hold 2 shows a frame for one advance. Hold frame 8 twice as long: `steps/1/hold` 4. | frames per advance: 8 7 6 6 stop → 8 8 7 6 6 stop |

#### How the edits are checked

The `[effects][extract]` test "Each seeded effect cold-read edit reads back and plays as read"
(`Native\Tests\src\EffectColdReadTests.cpp`) applies each record's edits to the extracted JSON. It requires that:

- the value before each edit is the recorded one;
- the unedited document reads as `LoadEffectPackage` reads it for the battle;
- the edited document parses to a different package that passes `ValidateEffectPackage`, and writes back the JSON it
  read, less the informational label;
- restoring the edited record from the original gives the original package, so nothing else changed;
- the record's consumer gives the recorded view before and after the edit.

The consumers are the native code the game runs:

- **Instructions:** the opcode's handler in `Effects/EffectScript.hpp`, run on a cursor already past the instruction,
  as the script loop runs it, with a recording host.
- **Keys:** the track's tick (`TickSoundTrack`, `TickRendererTrack`, `TickVibrationTrack`, `TickCameraShakeTrack`,
  `TickActionControlTrack`), run from frame 0 until the key moves on, with a host that records each call and its
  frame.
- **Definitions:** the reader the game binds or runs: `SampleEffectCurve`, `TransformDefinitionOf`,
  `PackageTextureOf`, `UpdateParticleGravityAndDrag` and the sprite program's `RestartTextureAnimation` and
  `AdvanceTextureAnimation`.

`EffectColdReadTests` in `tools\test\test_content_schemas.py` repeats the seeded sampling. It requires the sample to
pick the fixture's records, then validates each edited document against the schema. A converter change that moves
the sampled records fails it, and the records are read again.

#### Findings

- Every sampled value had a meaning from the schema, the opcode table and the cited consumers, and every predicted
  consumer view matched on the first run.
- `attach_renderer`'s parameter is only a default: an effect started with its own parameter overrides it.
- Register 0 is written and read only by scripts; resident instruction 80 sets it to 1 before the branch at 83.
  `set_script_selector` writes a global no native code reads.
- `branch_if_particle_count` is an equality test, and so are the due frames of sound, renderer, vibration and action
  keys (`DueOn`). A track stays on its key until the key fires, so a due frame moved before the frame its track
  reaches the key leaves that key, and the rest of its track, waiting.
- The camera shake track takes its channels from its first key, whichever key is due.
- The JSON operand roles: a curve operand is written as the curve (stored − 1, null for 0), a branch target as a
  label, and `load_timeline_and_loop`'s fixed loop target is left out.
- No controller run has used these cold-read edits. `EffectProductionTests` plays edited effect JSON (PLG134's
  trail, a renderer key 8 frames sooner, a sprite moved a texel) through the production load and playback.
