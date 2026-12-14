### 6.10.1 Seeded event script cold read (#202)

[Asset pipeline index](../ASSET_PIPELINE.md) · [Event scripts](EVENTS.md) · [Room cold read](ROOMS_COLD_READ.md)

The cold read covers the 102 typed event documents in `events\` (`vs.event-script` 1): the 101 converted
`EVENT\NNNN.EVT` scripts and BATTLE.PRG's subroutine. Records fall into two families:

- **Instruction:** one instruction, `/script/instructions/<n>`. The kinds are the operations the corpus uses (180
  of them, 33,592 instructions).
- **Table:** what instructions name by number. The kinds are a dialog line (`/script/text/<n>`, 761), a text box
  frame style (`/script/frame_styles/<style>`, 10) and a vibration pattern (`/script/vibrations/<pattern>`, 57).

For each family, Python `random.Random("202:event-<family>:1")` put the kinds in a seeded order. It then picked one
record of each kind in that order over the documents sorted by id, five records per family
(`event_cold_read_sample`, `tools\test\test_content_schemas.py`).

Each table row gives:
- the record, by its event and JSON pointer;
- its values;
- what the game does with them;
- one authoring edit.

[cold-read-edits.json](../../Native/Tests/data/events/cold-read-edits.json) holds each edit's old and new value. The
meanings come from the schema's argument descriptions, the opcode catalog (`Content/EventOpcodeCatalog.hpp`) and the
native consumers they cite. Events 0504 to 0507 are the debug MAP select menus; their lines name rooms by file.

#### Instruction

| Record | Values | Meaning and edit intent |
|---|---|---|
| event-0065 `/script/instructions/5` `play_vibration_pattern` | `pattern_selector` 0 | The event opens with a screen-capture flash and plays its pattern 0 (the 8-frame large-motor envelope event-0043 also defines). The selector is a pattern (mask 0x7, 8 patterns) plus a buffered bit (0x8); 255 (`kStopVibrationSelector`) stops vibration. event-0504 instruction 243 loads the event. Play no vibration: `pattern_selector` 255. |
| event-0507 `/script/instructions/196` `init_dialog_box` | box 5, `shaped_frame`, frame part 8, `x` 30, `y` 170, 21 characters × 1 line, speaker 0x2002 | Opens debug menu box 5 at screen x = 30 × 2 − 32 = 28 and y = 170 − 32 = 138. A speaker of 0x2000 or more leaves the portrait texture unchanged. Move the box 20 px right: `x` 40. |
| event-0033 `/script/instructions/130` (`label-14`) `walk_actor_to_tile` | actor 0, tile (2, 2), layer 0, facing 0, `move_rate` 0, `turn_rate` 0 | Actor 0 is model 0, Ashley (`OBJ/00.SHP`). Rates of 0 place her at once instead of walking. This branch places her at (2, 2) and actor slot 2 at (6, 6) and sets flag 303 to 4; the other branch uses (2, 6) and (6, 2) with flag 303 = 3. Place her one tile further along x: `tile_x` 3. |
| event-0014 `/script/instructions/356` `scale_actor` | actor 131, scale 4096 × 3, `steps` 0 | Actor 131 (0x83) is Sydney. 4096 is unit scale (`kUnitScale`) and 0 steps applies it at once: instructions 355 and 356 undo the close-up scales (4352, 4864, 5120, 5632) used earlier. Leave him 1/16 larger: `scale_x`, `scale_y`, `scale_z` 4352. |
| event-0054 `/script/instructions/147` `move_camera_position_linear` | `easing` `ease_out`, `duration` 80 | Moves the camera to the destination instruction 146 set (`set_camera_position_facing_bone_destination`: actor 0x1002, slot 2; bone tag 253; offset 192, −84, −36) over 80 frames, slowing at the end; `wait_frames` 16 follows. event-0506 instruction 114 loads the event. Move twice as fast: `duration` 40. |

#### Table

| Record | Values | Meaning and edit intent |
|---|---|---|
| event-0507 `/script/text/8` | `{glyph-cost:0}MAP266{spacing:12}{glyph:BB}"{glyph:CC}d{glyph:E0}{code:ED,68}{code:F0,48}` | A debug menu row naming room file MAP266, followed by glyphs with no English identity and two controls the codec does not name (the text box skips them). Instruction 62 shows it. Relabel the row: `MAP266` → `ROOM266`. |
| event-0069 `/script/frame_styles/9` | 42 vertices, `base_vertices` 41, 29 faces, no parts; vertex 13 = [255, 35] | A burst speech bubble. Vertices are in 256ths of the box's width and height (`ScalePoint`); vertex 13 is the rightmost spike of the outline. Instruction 123 draws it with `frame_part` 4; the style has no parts, so the part falls back to 0 (`DrawTextBoxFrame`). Pull the spike in by 1/8 of the width: `vertices/13/0` 223. |
| event-0043 `/script/vibrations/0` | small motor: no steps, end 0; large motor: steps [1, 0], [5, 82], [2, 230], end 100 | Pattern 0, played by instruction 8. The large motor rises 0 → 82 over 1 frame, to 230 over 5 frames and to the end level over 2 frames; only the large motor interpolates (`Controller.cpp`). event-0065's pattern 0 is the same; event-0507 instruction 694 loads the event. End at full strength instead of dropping back: `large_motor/end_level` 230. |
| event-0505 `/script/text/12` | `{glyph-cost:0}MAP282{code:F6,EB}173{spacing:12}{code:F0,22}{code:EF,78}{code:EE,EE}` | A debug menu row. `{spacing:12}` (control 0xFA) moves the pen 12 px right; values of 240 and above move it back. Instruction 70 shows it. Shift the rest of the row 12 px further: `{spacing:24}`. |
| event-0014 `/script/frame_styles/15` | 60 vertices, `base_vertices` 59, 42 faces, no parts; vertex 14 = [190, 0] | A jagged frame; vertex 14 is its highest peak, on the box's top edge. Instruction 221 draws it. Lower the peak by 1/16 of the box's height: `vertices/14/1` 16. |

#### How the edits are checked

The `[extract]` test "Each seeded event cold-read edit reads back and builds its program"
(`Native\Tests\src\EventColdReadTests.cpp`) applies each record's edits to the extracted JSON. It requires that:

- the value before each edit is the recorded one;
- the unedited document reads as `LoadEventScript` reads it;
- the edited document parses to a different script that passes `ValidateEventScript`, and writes back the JSON it read;
- `MakeScriptProgram` builds the edited program, the edited record holds its new value (the instruction's argument,
  the line's game-encoded text, the frame vertices or the motor level) and every other command, line, frame style
  and vibration pattern is the original's.

`EventColdReadTests` in `tools\test\test_content_schemas.py` repeats the seeded sampling. It requires the sample to
pick the fixture's records, then validates each edited document against the schema. A converter change that moves
the sampled records fails it, and the records are read again.

#### Findings

- Every sampled value had a meaning from the schema, the catalog and the cited consumers. An actor argument names a
  model when its top nibble is 0 (actor 131 is model 0x83) and a slot when it is 1 (0x1002 is slot 2); other values
  pass unchanged (`ResolveScriptActorReference`).
- Both frame styles end with an unused [0, 0] vertex past their outline and parts. The import keeps it.
- A `frame_part` past the style's parts falls back to part 0, and a walk or turn rate of 0 (`kInstant`, which a skip
  also uses) is an instant placement.
- Events 0504 to 0507 are debug menus; three of the ten records come from them. Their text mixes named markup with
  glyphs and controls the codec does not name, which `{glyph:XX}` and `{code:XX}` keep.
- The cold read corrected two source comments: the frame vertex unit (256ths of the box, not pixels) and the
  pipeline section number.
- No controller run has used these cold-read edits. The production edit demonstration in [EVENTS](EVENTS.md) plays an
  edited event file through the live VM.
