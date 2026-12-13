# Asset Pipeline: seeded character model cold read (#203)

[Asset pipeline index](../ASSET_PIPELINE.md) · [Character models](CHARACTER_MODELS.md) · [SHP fields](SHP_FIELDS.md)

The cold read covers the 202 converted character models (`models\characters\<name>.gltf`, payload `vs.shp-model` 7 in
`asset.extras.vs`, schema [shp-model.schema.json](../../Native/Content/schemas/shp-model.schema.json)). Records fall
into two families:

- **Layout:** what the actor record holds. Kinds are the layout values (202), a texture overlay (169), a texture cell
  origin (108), a texture scroll window (7) and a sequence slot (650).
- **Model:** what the game draws and looks up. Kinds are a styled polygon (11,945), a body part's polygon counts
  (616), a bone (4,483) and the texture (202).

Only used rows are records. The game skips an overlay with no size, a cell origin with no columns and a scroll layer
with no width. A triangle- or quad-part polygon's entry holds only its place and corner count, so only styled-part
polygons are records.

For each family, Python `random.Random("203:model-<family>:1")` put the kinds in a seeded order. It then picked one
record of each kind in that order, five records per family (`model_cold_read_sample`,
`tools\test\test_content_schemas.py`).

Each table row gives:
- the record, by its model and JSON pointer;
- its values;
- what the game does with them;
- one authoring edit.

[shp-cold-read-edits.json](../../Native/Tests/data/models/shp-cold-read-edits.json) holds each edit's old and new
value. The meanings come from the schema, [SHP_FIELDS](SHP_FIELDS.md), [CHARACTER_MODELS](CHARACTER_MODELS.md) and the
native consumers they cite. Model names are the glTF `display_name`. Texel positions are in the model's texture, and
overlay numbers count from 1, as cell sheets name them.

#### Layout

| Record | Values | Meaning and edit intent |
|---|---|---|
| `model.character.untitled-153` ("Actor model OBJ/99.SHP") `/asset/extras/vs/layout/texture_cell_origins/0` | `x` 0, `y` 18, `columns` 3 | Animation channel 0's default frame sheet, used when an event sets none. Frame n is cell n of a sheet from texel (0, 18), three cells a row, each the size of overlay 5, which the frames fill (`ChannelCellSheet`, `TextureAnimationLive.cpp` `UploadLiveActorTextureFrame`). Lay the frames out two a row: `columns` 2. |
| `model.character.ashley-riot` (Ashley Riot) `/asset/extras/vs/sequence_slots/battle/crossbow` | `bank` `animation.ashley-riot.crossbow`, `source` LBA 98536, 30,720 bytes | The bank Ashley's weapon animations load from while she holds a crossbow (`QueueActorWeaponSequenceLoad`, `ActorAssetsLive.cpp` `ResolveNativeBodySequenceRequest`). Give the crossbow the polearm's animations: `bank` `animation.ashley-riot.polearm`. |
| `model.character.untitled-005` ("Actor model OBJ/05.SHP") `/asset/extras/vs/layout/texture_overlays/6` | `x` 4, `y` 24, `width` 40, `height` 12 | Overlay 7: the rectangle texture animation copies frames into when a sheet or event names it. Channel 1's default sheet fills it. Copy two rows fewer: `height` 10. |
| `model.character.slime` (Poison Slime / Slime) `/asset/extras/vs/layout/texture_scroll_bounds/0` | `x` 2, `y` 1, `width` 95, `height` 90, initial step (0, 1), `bounces` true, `interval` 1 | Scroll layer 0: a window that starts at (2, 1) and moves one texel down a step inside the 95 × 90 area, copied into overlay 1. At an edge it reverses (`TextureAnimation.cpp` `StepTextureScrolling`). Wrap it instead, back to (2, 1): `bounces` false. |
| `model.character.iron-golem` (Iron Golem) `/asset/extras/vs/layout` | `collision_radius` 293, `collision_height` 586, `occupancy_radius` 115, `occupancy_height` 568, `target_point_height` 577, `anchor_height` -670, `floor_lit` true, `shadow_radius` 168, `shadow_scale_x` 4915, `shadow_scale_z` 3276, `menu_camera_distance` 400; no texture animation rows | The Golem's body is 293 units in radius against terrain, and the floor light under it tints it (`ActorCollision.cpp`, `ModelDrawingLive.cpp`). Widen its terrain body and stop the tint: `collision_radius` 320, `floor_lit` false. |

#### Model

| Record | Values | Meaning and edit intent |
|---|---|---|
| `model.character.harpy` (Harpy) `/meshes/0/primitives/1/extras/vs/polygons/3` | `order` 358, 4 corners, `style` `sides` split, `semi_transparent` false, `blend` average; `unread.depth_bits` 1 | Styled polygon 22 (the styled part starts after 301 triangles and 35 quads): an uncoloured quad drawn opaque as two triangles. Draw it see-through, averaged with what is behind it: `semi_transparent` true. |
| `model.character.iron-crab` (Iron Crab) `/asset/extras/vs/body_part_polygons/0` | `body_part` 0, `triangles` 169, `quads` 59, `styled` 0; parts 0-5 hold 169, 170, 9, 177, 124 and 123 of the 772 triangles | Triangles 0-168 belong to body part 0. When battle targeting picks the part, its polygons pulse (`Targeting.cpp`, `ModelGeometry.cpp` `MeshLimbPalette`). Give the last one to part 1: `triangles` 168. |
| `model.character.zombie-2` (Zombie) `/asset/extras/vs/texture` | `image` `image.character.zombie-2`, `palette_row_colors` 160 | This Zombie wears its own 128 × 128 indexed-8 texture, keeping 160 colours of each palette row. Wear the other Zombie's (`model.character.zombie`, the same size): `{"lender": "model.character.zombie", "legacy_lender": 12, "uv_scale": [128, 128]}`. |
| `model.character.goblin-leader` (Goblin Leader) `/asset/extras/vs/bones/18` | `length` -28, `parent` 14, `tag` 0, `body_part` null, `limb_group` null, `auxiliary_tag` 0, `pose_lock_slot` 0; `unread.reserved5` 4 | A short bone between bone 14 (tag 3, body part 1) and bone 22, which holds tag 241. Tags 240 and 241 name the two anchor bones of a gimmick the actor holds, carries or drops (`ModelRenderingLive.cpp` `kSecondAnchorTag`, `AppearanceTransitionLive.cpp`, `GimmickPlacement.cpp`). Move the second anchor to bone 18: `tag` 241. A tag finds the first bone that holds it (`Skeleton.cpp` `FindBoneTag`). |
| `model.character.untitled-005` ("Actor model OBJ/05.SHP") `/meshes/0/primitives/1/extras/vs/polygons/28` | `order` 514, 4 corners, `style` `sides` both, `depth_offset` -1, `semi_transparent` false, `blend` average | Styled polygon 166: a double-sided opaque quad, sorted at its corners' mean depth minus 1 (`ModelGeometry.cpp`). Sort it 4 ordering steps farther back, so polygons just in front draw over it: `depth_offset` 3. |

#### How the edits are checked

The `[extract]` test "Each seeded character model cold-read edit reads back and plays"
(`Native\Tests\src\ShpColdReadTests.cpp`) applies each record's edits to the extracted glTF. It requires that:

- the value before each edit is the recorded one;
- the unedited model reads as `LoadCharacterModelDefinition` reads it;
- the edited model differs and writes back to the edited payload (`ShpModelPayload`, apart from the `display_name`
  label);
- undoing the edits gives the original glTF;
- the original model encodes to its SHP file byte for byte, and the edited model's encoding decodes to it. This is an
  offline preservation check; production never encodes.
- a layout edit reaches the actor record (`ApplyActorModelLayout`). A texture animation row also changes what the
  actor's texture animation copies: the default sheets' first 16 frames, a copy into each overlay, and 512 ticks of
  scrolling;
- the edited crossbow slot loads the bank the polearm slot loads, and the layout block is unchanged;
- the mesh production builds (`BuildActorGeometry`) gives back an edited polygon's entry, with different drawn flags;
- the mesh's body-part ranges give back the edited counts. Triangle 168 moves from part 0 to part 1, and the last
  triangle, 771, leaves part 5;
- tag 241 finds bone 18 after the edit and bone 22 before it;
- the edited Zombie resolves its lender, with the recorded `legacy_lender` and `uv_scale`, the same colour mode and
  UV scale, and no texture of its own.

`ModelColdReadTests` in `tools\test\test_content_schemas.py` repeats the seeded sampling. It requires the sample to
pick the fixture's records, then validates each edited payload against the schema. A converter change that moves the
sampled records fails it, and the records are read again. `ShpModelSchemaTests` checks that the schema refuses edits
the native reader refuses and accepts the native writer's fixture.

#### Findings

- Model IDs name the character (#203, D26), e.g. `model.character.ashley-riot`; a model no template or label names is
  `model.character.untitled-<decimal number>`. The old source-number IDs (`model.obj.<nn>`) stay aliases in
  `manifest.json`. Models OBJ/05.SHP and OBJ/99.SHP, three of the ten records, carry only their file labels. The
  readings identify them by what they hold, not by name.
- `sequence_slots` banks are native-only. The SHP layout keeps each slot's original LBA (`source`), so the crossbow
  edit encodes to the unchanged SHP file; production loads by `bank`.
- `body_part_polygons` counts run on from the previous part's end, so one count edit moves every later boundary.
  Shrinking part 0 by one triangle gives triangle 168 to part 1 and leaves the last triangle in no part. Moving one
  polygon between two parts takes two count edits.
- A bone's `length` and `parent` shape the skeleton; the reader refuses glTF nodes or a skin that disagree with them
  ([SHP_FIELDS](SHP_FIELDS.md)). The other bone members, such as `tag`, change only the payload.
- The reader takes a polygon's style from its entry, not from its primitive's material. The Harpy polygon stays in
  its opaque primitive; converting the edited model again would group it with the semi-transparent polygons.
- The reader refuses a `palette_row_colors` that drops a colour the image keeps. Both palette rows of model 0D's image
  use entry 159, the last of 160, so the texture edit borrows a texture rather than trimming colours.
- No controller run has used these cold-read edits; the native shape edit on #203 played an edited model in game.
  The owner covers runtime behaviour by playtesting.
