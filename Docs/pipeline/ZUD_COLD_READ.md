# Asset Pipeline: seeded enemy archetype cold read (#200)

[Asset pipeline index](../ASSET_PIPELINE.md) · [Enemy archetypes](WEAPONS_AND_ARCHETYPES.md#625-enemy-archetypes-zud--json-200-516) · [SEQ bank cold read](SEQ_COLD_READ.md)

The cold read covers the 455 archetypes converted from `MAP\*.ZUD` (`models\archetypes\<name>.json`, schema
`vs.actor-archetype` 6). Records fall into three families:

- **Header:** the seven identity members of every archetype (455 records of each kind).
- **Parts:** the body, weapon, shield, common and battle bank of every archetype, whatever each holds (455 of
  each).
- **Motion:** the records of the banks an archetype holds itself (`{"bones", "bank"}`), counted as the SEQ cold
  read counts a bank's: map slots (31,250), clip headers (7,292), vector tracks (134,788), events (10,409), scale
  tracks (5,494) and commands-only tracks (1,597). A bank the archetype names belongs to its model's SEQ cold read.

For each family, Python `random.Random("200:zud-<family>:1")` put the kinds in a seeded order. It then picked one
record of each kind in that order, five records per family (`zud_cold_read_sample`,
`tools\test\test_content_schemas.py`). The header picks skipped `model_id` and `blade`, and the motion picks
skipped clip headers.

Each table row gives the record (archetype, source ZUD and JSON pointer), its values, what the game does with them
and one authoring edit. [zud-cold-read-edits.json](../../Native/Tests/data/models/zud-cold-read-edits.json) holds each
edit's old and new value and the identity bytes and preview requests it changes. The meanings come from the schema,
[§6.2.5](WEAPONS_AND_ARCHETYPES.md#625-enemy-archetypes-zud--json-200-516), the
[SEQ cold read](SEQ_COLD_READ.md) and the native consumers cited below.

Two consumers read an archetype. The encyclopedia preview (`QueueNativeEnemyParts`, `EncyclopediaPreview.cpp`)
queues the body, weapon, shield, battle bank and common bank in that order, reusing one request record:

- the body request carries `movement_class` as its material byte, which the body load reads as placement flags
  (`ActorAssets.cpp`);
- the weapon request carries the weapon part as its model and `weapon_material`;
- the shield request carries the shield part and `shield_material`;
- the battle bank request carries `weapon_category` as its model id, which becomes the actor's sequence model id;
- the common bank request carries model id 0.

A room spawn takes the blade, shield, materials and movement from the zone's `CharacterTemplate`
(`ActorSpawning.cpp`) and only the parts from the archetype. The header feeds the preview and the archetype's
identity bytes.

#### Header

| Record | Values | Meaning and edit intent |
|---|---|---|
| Lich Lord, `archetype.lich-lord-4` (`MAP/Z056U12.ZUD`) `/header/movement_class` | `walk` | How the room places the Lich Lord: walk is flag 0x02 of the placement movement flags. The preview passes the class to the body request as its material byte. Make it run: `run`. Identity byte 6 and the body request's material change. |
| Dark Elemental, `archetype.dark-elemental-4` (`MAP/Z234U09.ZUD`) `/header/shield` | `null` | The shield the Dark Elemental holds, by item id; `null` for none. A header shield needs a shield part to draw, so give it a buckler: `shield.buckler`, with `shield_material` `wood` and the part `{"model": "model.weapon.buckler"}`. Identity bytes 4 and 5 change, and the preview queues a shield. |
| Zombie Mage, `archetype.zombie-mage-5` (`MAP/Z048U04.ZUD`) `/header/weapon_material` | `iron` | The material of the Zombie Mage's Summoner Baton, which the weapon request passes on to colour it. Make it silver: `silver`. Identity byte 3 and the weapon request's material change. |
| Ghost, `archetype.ghost-2` (`MAP/Z013U01.ZUD`) `/header/shield_material` | `none` | The material of the Ghost's shield. It holds none, so no request reads the material. Make it iron: `iron`. Only identity byte 5 changes. |
| Water Elemental, `archetype.water-elemental-3` (`MAP/Z053U00.ZUD`) `/header/weapon_category` | `bare-hands` | The battle bank's sharing key: the blade's category, or `bare-hands` (10) for none. The preview's battle bank request carries it as its model id. Make it a sword: `sword`. Identity byte 2 and the battle request's model id change. |

#### Parts

| Record | Values | Meaning and edit intent |
|---|---|---|
| Wraith, `archetype.wraith-6` (`MAP/Z055U19.ZUD`) `/battle_animation` | its own bank: 14 bones, 102 slots, 16 clips, 166 motion elements | The Wraith's battle bank, held inline because no `OBJ` bank equals it. Name the converted ghost bank, which has the same 14 bones: `{"animation": "animation.ghost.bare-hands"}`. |
| Crimson Blade, `archetype.crimson-blade-2` (`MAP/Z009U09.ZUD`) `/common_animation` | `null` | The bank the preview queues with model id 0 after the battle bank; `null` for none. Give this Crimson Blade one of its model's banks (26 bones, as the body): `{"animation": "animation.crimson-blade-2.bare-hands"}`. The preview queues a common bank. |
| Mummy, `archetype.mummy` (`MAP/Z013U15.ZUD`) `/body` | `{"model": "model.character.mummy"}` | The character model the Mummy draws. Draw the zombie instead, which has the same 22 bones: `{"model": "model.character.zombie"}`. |
| Crimson Blade, `archetype.crimson-blade-2` `/weapon` | `{"model": "model.weapon.gastraph-bow"}` | The weapon model the Crimson Blade holds. Hold the Siege Bow instead: `{"model": "model.weapon.siege-bow"}`. The header still names the Gastraph Bow blade. |
| Gremlin, `archetype.gremlin-2` (`MAP/Z030U05.ZUD`) `/shield` | `{"model": "model.weapon.tower-shield"}` | The shield model the Gremlin holds. Hold the Kite Shield instead: `{"model": "model.weapon.kite-shield"}`. |

#### Motion

Pointers are below the archetype's `/battle_animation/bank`. Rotations are in 4096ths of a turn; a scale of 64 is
the bone's own size; times are frames.

| Record | Values | Meaning and edit intent |
|---|---|---|
| Dark Crusader, `archetype.dark-crusader-3` (`MAP/Z056U22.ZUD`, 28 bones) `/motion/406` | `vector` [x, 1786, z] and its commands | A rotation track of clip 15 (74 frames, flag `scale_tracks`, script 429): the start key and the per-frame commands. Start the bone a quarter turn further about y: `vector[1]` 2810. |
| Orc, `archetype.orc-7` (`MAP/Z051U09.ZUD`, 24 bones) `/motion/88/events/0` | `frame` 5, `play-surface-contact-sound` | The first step of clip 3's script (10 frames, flag `initial_scales`). Play the surface contact sound two frames earlier: `frame` 3. |
| Crimson Blade, `archetype.crimson-blade-6` (`MAP/Z032U06.ZUD`, 26 bones) `/map/66` | clip 16 | Drawn animation 66 plays clip 16. Play clip 15 instead: `15`. |
| Nightstalker, `archetype.nightstalker-2` (`MAP/Z049U01.ZUD`, 28 bones) `/motion/343` | commands only; command 0 `delta_per_frame.x` -12 | A rotation track of clip 16 (71 frames, based on clip 15's keys, script 341) with no start key: each command adds its per-frame delta for its frames. Turn twice as fast about x for the first command: `delta_per_frame.x` -24. |
| Fire Elemental, `archetype.fire-elemental-6` (`MAP/Z098U03.ZUD`, 28 bones) `/motion/607` | `raw_scale` [64, …] and its commands | A scale track of clip 22 (16 frames, flags `initial_scales` and `scale_tracks`, script 609). Start the bone a quarter wider along x: `raw_scale[0]` 80. |

#### How the edits are checked

The `[extract]` test "Each seeded archetype cold-read edit resolves and previews"
(`Native\Tests\src\ZudColdReadTests.cpp`) applies each record's edits to the extracted archetype JSON. It requires
that:

- the value before each edit is the recorded one, and undoing the edits gives the original JSON;
- the edited and original documents write back as they read (`ActorArchetypeJson`);
- the original document resolved through `ActorModelResourceScope::ResolveArchetype` equals the archetype the
  production loader reads, and the edited one resolves;
- exactly the recorded identity bytes and preview requests change. The preview is the production one
  (`QueueEnemyModelRead`, `LoadEnemyModelParts`) on a fake host;
- an edited part is the definition its new reference names (`Character`, `Weapon`, `Animation`);
- for a motion record, the original bank encodes to its ZUD section byte for byte; the edited bank passes
  `ValidateSeqBank`, encodes and plays as it does; an edited map slot resolves to its new clip; and the edited clip
  plays a different pose or script. Encoding is an offline preservation check; production never encodes.

`ZudColdReadTests` in `tools\test\test_content_schemas.py` repeats the seeded sampling. It requires the sample to pick
the fixture's records, then validates each edited archetype against its schema. A converter change that moves the
sampled records fails it, and the records are read again.

#### Findings

- The header and the parts can disagree. The header names a blade and shield by item id; the parts name the models
  drawn. A weapon part edit keeps the header's blade, and a header shield without a shield part draws none.
  `shield_material` is inert without a shield.
- The header's movement, equipment and materials reach the encyclopedia preview only; a room spawn reads the zone
  template's.
- Banks are checked against the body's skeleton. The resolver refuses a common bank whose bone count differs from
  the body's. A battle bank of another skeleton stays preserved but unbound, as in the original: one archetype has
  one (`MAP/Z027U04.ZUD`, a 29-bone bank on a 40-bone body), and its parse logs the skip.
- No sampled record held an unknown meaning. Motion records keep source clip positions (clip 15, slot 66), as the SEQ
  cold read describes.
- No controller run has used these cold-read edits. The production binding edit (zombie fighter hand-axe to
  battle-axe) is the runtime evidence on #200.
