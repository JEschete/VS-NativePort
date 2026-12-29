# Asset Pipeline: seeded room cold read (#198)

[Asset pipeline index](../ASSET_PIPELINE.md)

### 6.3.1 Seeded room cold read

The cold read covers the four families of a converted room ([ROOMS](ROOMS.md#63-rooms-mpd--room-json--gltf-198)).
For each family, Python `random.Random("198:room-<family>:1")` over the 512 extracted rooms put the family's record
kinds in a seeded order, then picked one record of each kind in that order, five records a family (`cold_read_sample`,
`tools\test\test_content_schemas.py`). A kind is a list member, such as a placement or a floor light, or a single
record, such as the camera bounds or the entry script. Geometry has three kinds (group, material, primitive), so its
fourth and fifth records are a second material and a second group. Each table names a record by its room and
member, gives its values, says what the game does with them and names one authoring edit.
[cold-read-edits.json](../../Native/Tests/data/rooms/cold-read-edits.json) holds the records with each edit's old and
new value. The meanings come from the room schemas and the native consumers they cite.

#### Geometry (`geometry.gltf`, `extras.vs`)

| Record | Values | Meaning and edit intent |
|---|---|---|
| `room.natures-womb` material 2 | `image.zone.snowfly-forest-east.texels-01`; `image.zone.snowfly-forest-east.palette-07` row 2 from colour 16; `opaque` (`alphaMode` MASK) | Its polygons read zone 41's texture page through the 16 colours from colour 16 of that palette row and draw opaque. Make it semi-transparent: `blend` `average` with `alphaMode` BLEND, which the reader requires of a blending material. |
| `room.scene-dragon-and-dullahan` node 33 | group 32; `culled_camera_yaws` 0, 45, 90, 135, 315; `depth_bias` -12; `subdivision` 2 | Outside first-person view the group is skipped while the camera faces one of those yaws (`IsGroupSkipped`). It sorts 12 nearer than its polygons' depth and subdivides at level 2 in first person. Draw it at yaw 315 too: drop 315. |
| `room.the-reapers-victims` mesh 26 primitive 0 | `polygons` triangles 1 and 2; material 10 (`image.zone.catacombs.texels-05`, `image.zone.catacombs.palette-09` row 0 from colour 32) | The primitive draws its group's triangles 1 and 2, the numbers texture effects name them by. Recolour them with material 9, which reads the same page through `image.zone.catacombs.palette-08` row 0 from colour 0: `material` 9. |
| `room.the-fallen-hall` material 4 | `image.zone.limestone-quarry.texels-04`; `image.zone.limestone-quarry.palette-07` row 0 from colour 0; `opaque` | Read the page through the palette image's second row, which other materials of the room use: `row` 1. |
| `room.parting-regrets` node 17 | group 16; `culled_camera_yaws` 0, 45, 315; `full_precision` (corner offsets in whole units) | Start the group hidden (flag 0x100): it is not drawn, nor its view updated, until an effect shows it. `hidden` true. |

#### Navigation (`room.json` `navigation`)

| Record | Values | Meaning and edit intent |
|---|---|---|
| `room.patrol-and-trap-grid` AI patrol route 0 | tiles [6, 14], [6, 9], [13, 9], [13, 14] | The waypoint row an actor whose spawn group selects row 0 walks (`UpdateWaypointPatrol`). Bring its last waypoint into the room: point 3 becomes [7, 7]. |
| `room.scene-low-sun-transition` camera bounds | min [9, 9], max [22, 22] tiles | The camera's look-at point is clamped to these tiles (`ClampCameraLookAtToZone`). Stop it two tiles sooner along x: `max` [20, 22]. |
| `room.into-holy-battle` platform 0 | group 2; `needs_rider`; `hidden`; `freeze_tint`; `dock_waypoint` 1; waypoints [576, 576, 704] and [576, 1600, 704], 60 ticks each; `travel_ticks` 128, 128 | Geometry group 2 runs between the waypoints only while an actor rides it, starts hidden until its visibility is set, docks at waypoint 1 and swaps colours when frozen (`UpdateMovingPlatforms`). Hold it longer at waypoint 1: `wait_ticks` 90. |
| `room.rue-volnac` view occlusion 69 | tile [7, 2], layer 0; `camera_yaw` 315; camera `far`; `hide_groups` 12, 19, 22, 25, 26, 39, 40, 41, 42 | While the far camera at yaw 315 looks at that tile, the game stops drawing those geometry groups. Keep group 42 drawn there: drop 42. |
| `room.the-colds-bridle` floor trigger 2 | tile [5, 8], layer 0; trap `action.poison-panel`, `ai_mark` `flag_100`, not disabled | An actor on the tile starts the Poison Panel action; enemies with terrain preset 1-3 do not step on it. Make it a paralysis trap: `action.paralysis-panel` (action 14 of `catalogs\battle\actions.csv`). |

#### Effects (`room.json` `effects`)

| Record | Values | Meaning and edit intent |
|---|---|---|
| `room.the-oven-at-neisse` floor light 7 | corners [1088, 1792], [1152, 896], [768, 1216]; colours [71, 87, 67], [20, 20, 20], [39, 54, 36] | An actor inside the triangle takes the colour interpolated from its corners; colour 0 belongs to the first corner (`InterpolateRoomLightTriangle`). Warm that corner: colour 0 [110, 87, 67]. |
| `room.traitors-parting` lighting fallback | `rgb` [45, 43, 41] | The colour an actor takes where no light triangle covers it (`SampleRoomLighting`). Double it: [90, 86, 82]. |
| `room.noble-gold-and-silk` texture effect 1 | `swing`, not active; group 6 about `y`; start 0, rest 3072, initial velocity 0, acceleration -2, damping shift 2 | Geometry group 6 swings about y and settles at angle 3072 once a script's start-effect starts it. Start it at room load: `active` true. |
| `room.scene-character-models-credit` effect script 2 | not active; objects 9 and 11; `velocity` 0 with spin [0, 42, 0]; `advance-motion` 16 ticks `damped`; `skip` | Once started, the script turns geometry groups 9 and 11 about y at 42/4096 of a turn a tick for 16 damped ticks. Turn them twice as fast: spin [0, 84, 0]. |
| `room.the-lunatic-veins` floor light 23 | corners [512, 0], [512, 384], [768, 128]; colours [20, 20, 20], [60, 60, 100], [33, 30, 51] | Colour 1 belongs to the third corner, [768, 128], not the second. Make that corner bluer: colour 1 [60, 60, 160]. |

#### Gameplay (`room.json` `gameplay`)

| Record | Values | Meaning and edit intent |
|---|---|---|
| `room.corridor-of-tales` minimap room 0, door 1 | vertex 9; `links_to` null; `state` `hidden-1`; gate 0 | The current room's map draws no marker for this door (`DrawDoor`). Show it as a grey cross: `state` []. |
| `room.passage-of-the-refugees-alternate` placement 8 | object; gimmick `sliding`; material `wood`; `visible_if` flag 244 from 0 to 0; tile x 5, z 0, layer 0; `raised_tiles` 0; facing quadrant 0 | A wooden gimmick that slides one tile when Ashley pushes it, present while script flag 244 is 0. Move it one tile along x: `tile.x` 6, inside the room's 12 by 18 tiles. |
| `room.scene-pursuit` entry script | `instructions` begin `load_sound_bank` bank `asset.se.sep00007.dat` slot 1, `wait_for_sound_bank_load` slot 1, `select_sound_bank` slot 1 | On entry the script loads sound-effect bank 7 (`SE\SEP00007.DAT`) into slot 1, holds until slot 1 has loaded and selects slot 1. Load bank 8: instruction 0 `bank` `asset.se.sep00008.dat`. |
| `room.bandits-hideout` loot item 1 | `consumable.eye-of-argon`, count 3; difficulties `difficulty-0`, `normal` | The room's loot gives three Eyes of Argon. Give five: `count` 5. |
| `room.the-end-of-the-line` door script 0 | `show_dialog_text` shows text `line-0`, "The door is locked!" in a 3-line information box | The message the door's script shows. Change "locked" to "sealed" in `text[0].markup`. |

#### How the edits are checked

The `[extract]` test "Each seeded room cold-read edit reads back and loads" (`Native\Tests\src\RoomColdReadTests.cpp`)
applies each record's edits to the extracted `room.json` or `geometry.gltf` and requires that:
- the value before each edit is the recorded one, and the edit changes the room the game reads
  (`Content::ConvertedRoomOf`, which `LoadConvertedRoom` uses);
- the edited room writes back to the same `room.json`, and its written files read back to the same room;
- the room encodes to an MPD that decodes to it, an offline preservation check that the game's loading never runs;
- the section loader installs it as the room instance with the edit in place; a load after play changed the
  instance, and a load after the room was freed, start again from the edited records; and the unedited room loads as
  before.

`RoomColdReadTests` in `tools\test\test_content_schemas.py` repeats the seeded sampling over the extracted rooms and
requires it to pick the fixture's records, then validates each edited file against the room or glTF schema. A
converter change that moves the sampled records fails it, and the records are read again.

#### Findings

- `room.patrol-and-trap-grid` (MAP000)'s patrol route lies outside its 9 by 9 tile map, whose AI bounds are [1, 1] to
  [8, 8]. The conversion keeps it as the disc has it.
- A material edit leaves the glTF preview behind: the game reads `extras.vs` and ignores the material's image URI, so a
  standard viewer still shows the preview bound to the old palette.
- No controller run has used these cold-read edits; the MAP027 production edit on #198 did play an edited room. The
  owner covers runtime behaviour by playtesting.

#### Trigger conditions

`random.Random("520:trigger-conditions:1").sample(pool, 5)` selects from `room.json`
files in sorted path order, then trigger and condition order. The [same fixture](../../Native/Tests/data/rooms/cold-read-edits.json)
records the changes under `conditions`. Indices in this table are zero-based.
Each row changes one predicate; a trigger still requires its other conditions.

| Room, trigger / condition | Meaning and edit |
|---|---|
| `the-beasts-domain` 1 / 3 | On actor-state change, door script 1 needs slot 3's HP percentage to be zero (`not`, no store). Test slot 2 instead. |
| `the-fallen-hall` 5 / 3 | Door script 1 needs no hostile actors. Change the count to `neutral`, keeping negation. |
| `scene-manor-occupation` 1 / 1 | Door script 2 checks for zero HP percent in slot 2. Change to slot 3. An absent actor is not a zero reading. |
| `the-chair-of-spikes` 2 / 1 | Door script 1 needs an interaction at (15, 1). Move the interaction one tile left to (14, 1). |
| `the-heros-winehall` 2 / 0 | `event.heros-winehall-camera-roll` checks the player in X 0-4, Z 6-9. Reduce width from 5 to 4 to exclude X 4. |
