# Asset Pipeline: seeded weapon model cold read (#204)

[Asset pipeline index](../ASSET_PIPELINE.md) · [Weapons and archetypes](WEAPONS_AND_ARCHETYPES.md) · [Character models](CHARACTER_MODELS.md) · [SHP cold read](SHP_COLD_READ.md)

The cold read covers the 127 converted weapon models (`models\weapons\<name>.gltf`, payload `vs.wep-model` 4 in
`asset.extras.vs`, schema [wep-model.schema.json](../../Native/Content/schemas/wep-model.schema.json)). Records fall
into two families:

- **Skeleton:** how the game poses the weapon. Kinds are a bone (381) and a rest rotation (254). Bone 0's rotation is
  not read, so rotations are the other bones'.
- **Surface:** what the game draws. Kinds are a styled polygon (324) and a material palette row (889: seven rows of
  each weapon's `.palettes.png`, addressed as `/palettes/<row>`).

As for character models, only styled-part polygons are records: a triangle or quad entry holds only its place and
corner count.

For each family, Python `random.Random("204:weapon-<family>:1")` put the kinds in a seeded order. It then picked a
record of each kind in that order, redrawing a record already picked, five records per family
(`weapon_cold_read_sample`, `tools\test\test_content_schemas.py`).

Each table row gives the record (model and JSON pointer), its values, what the game does with them and one authoring
edit. [wep-cold-read-edits.json](../../Native/Tests/data/models/wep-cold-read-edits.json) holds each edit's old and new
value, the glTF node edits the skeleton requires (`with`) and the bone moves (`moves`). The meanings come from the
schema, [WEAPONS_AND_ARCHETYPES](WEAPONS_AND_ARCHETYPES.md), [SHP_FIELDS](SHP_FIELDS.md) and the native consumers
they cite. Model names are the glTF `display_name`. Positions are model-space X, in the units the bone lengths use.

Every weapon here has three bones: bone 0 at the hand, bone 1 from it and bone 2 at bone 1's tip. A bone's origin is
its parent's minus the parent's `length`; the game turns each later bone by the Z, then Y, then X turn of the low 12
bits of its angles (4096 to a turn) and places it at its parent's tip (`ModelRendering.cpp` `PoseWeaponBones`).

#### Skeleton

| Record | Values | Meaning and edit intent |
|---|---|---|
| `model.weapon.gastraph-bow-shape-15` ("Equipment model OBJ/7E.WEP") `/asset/extras/vs/bone_rotations/1` | `x` 0, `y` 0, `z` 0 | Bone 1's rest turn. Bone 1 holds the whole model (x -16 to 192); bone 2 (`length` -30) holds no vertex. Turn the weapon a quarter turn about Z in the hand: `z` 1024. Node `bone1` gains the rotation (0, 0, 0.7071, 0.7071). |
| `model.weapon.arbalest-shape` ("Equipment model OBJ/5B.WEP") `/asset/extras/vs/bones/1` | `length` -153, `parent` 0, `tag` 0, `body_part` null, `limb_group` null, `auxiliary_tag` 0, `pose_lock_slot` 0 | The shaft. Bone 1 holds the grip (x -30 to 138); bone 2, turned `z` 3970, holds the head (x 165 to 205) 153 units out. Lengthen the shaft by 27: `length` -180. Node `bone2` moves to x 180, and bone 2's inverse bind matrix and vertex positions move 27 with it. |
| `model.weapon.sabre-mace` (Sabre Mace) `/asset/extras/vs/bone_rotations/1` | `x` 0, `y` 4095, `z` 0 | Bone 1's rest turn: one 4096th of a turn about Y. Bone 2 holds the head (x 234 to 303). Flip the mace over its length: `x` 2048, a half turn about X. |
| `model.weapon.chamkaq` (Chamkaq) `/asset/extras/vs/bones/1` | `length` -132, `parent` 0, `tag` 0, `body_part` null, `limb_group` null, `auxiliary_tag` 0, `pose_lock_slot` 0 | The hilt. Bone 1 holds the grip (x -39 to 131); bone 2, turned `z` 3815, holds the blade (x 133 to 289). Shorten the hilt by 20: `length` -112. Node `bone2` moves to x 112, and bone 2's vertices move -20 with it. |
| `model.weapon.siege-bow` (Siege Bow) `/asset/extras/vs/bone_rotations/1` | `x` 0, `y` 4095, `z` 0 | Bone 1's rest turn, as on the Sabre Mace. Bone 1 holds the bow (x -31 to 149), bone 2 the part beyond it (x 156 to 183). Turn the bow a quarter turn about Y: `y` 3072. |

#### Surface

| Record | Values | Meaning and edit intent |
|---|---|---|
| `model.weapon.jazeraint-shield` (Jazeraint Shield) `/meshes/0/primitives/1/extras/vs/polygons/1` | `order` 19, 4 corners, `style` `sides` both, `depth_offset` 3, `semi_transparent` false, `blend` average | Styled polygon 9 (the styled part starts after 6 triangles and 4 quads): an opaque quad drawn from both sides, in the `double_sided_opaque` primitive. Cull its back: `sides` one. |
| `model.weapon.rapier` (Rapier) `/palettes/1` | 48 colours: entries 0-15 the handle's, 16-47 bronze. Entry 17 is (33, 24, 16), used by 161 texels | The bronze row. For a bronze blade the game copies the row BATTLE.PRG's material map names after the handle (`ActorAssets.cpp` `ParseNativeWeapon`, `LoadWeaponMaterialPalette`). Lighten the dark bronze: entry 17 (74, 66, 49). |
| `model.weapon.spiked-shield` (Spiked Shield) `/meshes/0/primitives/0/extras/vs/polygons/24` | `order` 24, 3 corners, `style` `sides` one, `depth_offset` -5, `semi_transparent` false, `blend` average | Styled polygon 1 (after 3 triangles and 20 quads): a one-sided opaque triangle. Draw it see-through, averaged with what is behind it: `semi_transparent` true. |
| `model.weapon.footmans-mace-2` (Footman's Mace) `/palettes/1` | 96 colours (a double palette): entries 0-31 the handle's, 32-95 bronze. Entry 35 is (41, 33, 16), used by 325 texels | The bronze row of the second Footman's Mace model. Make that shade pale grey: entry 35 (140, 140, 132). |
| `model.weapon.tower-shield` (Tower Shield) `/meshes/0/primitives/0/extras/vs/polygons/24` | `order` 24, 4 corners, `style` `sides` one, `depth_offset` -5, `semi_transparent` false, `blend` average | Styled polygon 0 (after 6 triangles and 18 quads): a one-sided opaque quad sorted 5 ordering steps nearer than its corners' mean depth (`ModelGeometry.cpp`). Sort it behind that depth instead: `depth_offset` 3, the next value but one (-5, -1, 3 and 7 are the values a polygon holds). |

#### How the edits are checked

The `[extract]` test "Each seeded weapon model cold-read edit reads back and draws"
(`Native\Tests\src\WepColdReadTests.cpp`) applies each record's edits to the extracted files: payload and polygon edits
to the glTF, `with` edits to its nodes, `moves` to the bone's inverse bind matrix and vertex positions in the `.bin`
(and the POSITION bounds), and colour edits to `.palettes.png` through the image writer. It requires that:

- the value before each edit is the recorded one;
- the unedited weapon reads as `LoadWeaponModelDefinition` reads it;
- the edited weapon differs and writes back to the edited payload (`WepModelPayload`, apart from `display_name`);
- undoing the edits gives the original glTF, `.bin` and `.palettes.png` byte for byte, and the image writer leaves
  the texture PNG unchanged;
- the original weapon encodes to its WEP file byte for byte, and the edited weapon's encoding decodes to it. This is
  an offline preservation check; production never encodes;
- a skeleton payload edit without its node edit is refused ("is not the skeleton asset.extras.vs gives");
- the geometry production builds (`BuildWeaponGeometry`) carries the new angle or length. Posed from the hand
  (`PoseWeaponBones`), a rotation edit turns bone 1 and a length edit moves bone 2, and every vertex keeps its place
  on its bone;
- the mesh gives back an edited polygon's entry, with different drawn flags;
- the bronze row resolves for `material.bronze`, the copied material colours hold the new colour at the edited entry
  and nothing else changes, and texels use that entry.

`WeaponColdReadTests` in `tools\test\test_content_schemas.py` repeats the seeded sampling and requires it to pick the
fixture's records. It applies each edit and node edit from its recorded value, validates each edited payload against
the schema, and checks that each new colour is a 15-bit colour inside the material part of the row.
`WepModelSchemaTests` checks that the schema refuses edits the native reader refuses and accepts the native writer's
fixture.

#### Findings

- Weapon bones carry only `length` and `parent` meaning. `tag`, `body_part`, `limb_group`, `auxiliary_tag` and
  `pose_lock_slot` are 0 or null on every weapon, and no weapon code reads them; weapon code reaches a bone through
  selector 0x40 plus its index (`Skeleton.hpp` `IsWeaponBoneSelector`, `SkeletonLive.cpp`).
- A skeleton edit is not a payload edit alone. The reader rebuilds the glTF skeleton from the payload and refuses
  nodes or inverse bind matrices that differ, and its message ("edit the bones there") points only at the payload.
  A rotation also needs the node's quaternion; a length also needs the child's translation and inverse bind matrix,
  and the child's vertex positions if its part is to move with it. No converter command yet rebuilds nodes and skin
  from an edited payload.
- The reader takes a polygon's style from its entry, not from its primitive's material, so the Jazeraint Shield and
  Spiked Shield edits leave their primitives' preview materials stale. A palette edit likewise leaves the material
  previews (`<name>.<material>.preview.png`) stale; regenerating previews remains open.
- `depth_offset` holds only -5, -1, 3 or 7; the reader refuses other values. The payload schema does not see mesh
  polygon entries, so only the native reader enforces this.
- Footman's Mace model 2 (OBJ/43) keeps magenta (255, 0, 255) at entries 16-32 and 64 of its bronze row, and no texel
  uses them: placeholder colours the import preserves.
- For models without an item or enemy name, `-shape` identifies the single named weapon with identical
  geometry, joint data and rest rotations, not an item assignment. OBJ/5B–5F match the Arbalest;
  OBJ/70–7F match the Gastraph Bow shape but use different texture data (48 rather than 96 palette
  colours per row). Each keeps its own editable files, original selector and both old aliases.
  `VS.Extract weapon-shape-authoring <datadir>` moves registered files and updates bindings together.
  The source path determines sample order, not the spelling of the new ID.
- No controller run has used these cold-read edits. The native palette edit on #204 changed a weapon's appearance in
  game; the owner covers runtime behaviour by playtesting.
