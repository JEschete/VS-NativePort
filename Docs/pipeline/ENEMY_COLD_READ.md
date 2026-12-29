# Asset Pipeline: seeded enemy and zone cold read (#199)

[Asset pipeline index](../ASSET_PIPELINE.md)

### 6.9.1 Seeded enemy and zone cold read

The cold read covers five families of the converted enemy, equipment and zone tables
([ZONES](ZONES.md#69-zones-znd--csv-tables-199-517), [ENEMY_CATALOGS](ENEMY_CATALOGS.md),
[EQUIPMENT_TEMPLATES](EQUIPMENT_TEMPLATES.md)). For each family, Python `random.Random("199:enemy-<family>:1")` put
the family's tables in a seeded order, then picked one row of each table in that order, five rows a family
(`enemy_cold_read_sample`, `tools\test\test_content_schemas.py`). A family with fewer than five tables wraps round
its order. The families and tables (under `Native\data\catalogs\`) are:

- identity: `enemies/` species, body-parts, enemy-kinds, enemy-actor-bindings, bestiary;
- variant: `enemies/` enemies, enemy-parts, enemy-damage-shares, enemy-actions, enemy-mobility-parts;
- loadout: `enemies/` loadouts, loadout-armor; `items/` weapon-, blade-, grip-, gem-, armor- and shield-loadouts,
  equipment-gem-sockets;
- spawn: `enemies/` enemy-imports, loot-rolls;
- zone: `world/` zones, zone-rooms, zone-textures.

Tables of ids only (body-plans, loot, enemy-action-sets, enemy-mobility-sets, equipment-gem-sets) are reference
targets and hold no record to read. A row is named by its `id`, or by zone and position in zone-rooms and
zone-textures. [cold-read-edits.json](../../Native/Tests/data/enemies/cold-read-edits.json) holds each record's edits
with the old and new cell, and the loaded value where it differs from the cell. The meanings come from the table
schemas (`*.schema.json` beside each table) and the native consumers they cite.

#### Identity

| Record | Values | Meaning and edit intent |
|---|---|---|
| body-parts `bodyplan.zombie.head` | bone 8; name `HEAD` | The zombie plan's head part, anchored on bone 8; the name is the part's display name. Rename it: `name` `SKULL`. |
| enemy-actor-bindings `enemy.nothing-6` | legacy_model_id 6; model_less `disabled` | The enemy's copied script and model consumers see model 6, and it is drawn. Make it a model-less actor: `model_less` `enabled`. |
| bestiary `bestiary.snow-dragon` | kinds 160 and 161 (`first_defeated_kind` 160, `defeated_kind_count` 2) | The Gazette entry unlocks once either kind is defeated. The species `species.snow-dragon` spawns as kind 161, so count that kind alone: `first_defeated_kind` 161, `defeated_kind_count` 1. |
| species `species.zombie-knight-3` | plan `bodyplan.mandel`; archetype `archetype.zombie-knight-10`; kind 19; class `undead` | The class selects the class ratings weapons and armour apply against it and its status text. Make it `evil`. |
| enemy-kinds `enemy-kind.skeleton-knight` | legacy_id 28 | Names kind 28 for the zone tables. Renumber it to the unused 29. Spawned actors take their kind from the species' `legacy_kind` (`EnemyTemplates.cpp`), so no loaded definition changes; the tables must still refuse a number another kind holds. |

#### Variant

| Record | Values | Meaning and edit intent |
|---|---|---|
| enemy-actions `actions.enemy.death.head.2` | set `actions.enemy.death.head` (curse, poison mist, radial surge 4, recharge 25 MP); action `action.radial-surge-4` | The third action Death's head part can choose. Use the weaker Radial Surge: `action.radial-surge-3`. |
| enemy-damage-shares `damage-share.enemy.snow-dragon.tail.right-leg` | percent 0 | Damage to the Snow Dragon's tail passes none of itself to its right leg; typed shares are sparse, so a zero share loads as no share. Pass on a quarter: `percent` 25. |
| enemies `enemy.nothing-7` | stationary marker; hp 0; view_angle 360 | The marker sees all round. Narrow its view to the half in front: `view_angle` 180. |
| enemy-parts `part-stats.enemy.skeleton-3.variant-3.right-arm` | every stat blank (inherited from `enemy.skeleton-3`, whose right arm has hp 63); actions `actions.enemy.air-elemental-2.body` (four empty slots) | The variant inherits the parent's arm and clears its actions. Give the arm its own HP: `hp` 40 (loaded 63 becomes 40). |
| enemy-mobility-parts `mobility.enemy.gargoyle-2.parts.0` | part wings; status_check `enabled` | Movement planning reads the wings, and so does the live cripple check. Exclude them from that check: `status_check` `disabled`. The set is shared with gargoyle, gremlin, gremlin-2 and imp, which change with it. |

#### Loadout

| Record | Values | Meaning and edit intent |
|---|---|---|
| loadout-armor `loadout-armor.enemy.dark-skeleton.variant-10.right-arm` | armor `armor-loadouts.enemy.blood-lizard.variant-13.armor.left-arm` (Hagane Rondanche, shared by 21 rows) | The armour the variant wears on its right arm, which its loot may drop. Wear the Hagane Vambrace instead: `armor-loadouts.enemy.blood-lizard.variant-10.armor.right-arm`. |
| shield-loadouts `shield-loadout.enemy.crimson-blade-9.shield` | base `armor-loadouts.enemy.crimson-blade-10.variant-2.shield`; gems `gem-set.enemy.crimson-blade-9.shield` (two sockets) | Remove the shield's gem sockets: `gems` `none` (two sockets become none). |
| loadouts `loadout.enemy.lizardman.variant-2` | weapon `weapon-loadout.enemy.crimson-blade-5.variant-2.weapon` | Arm the variant with Crimson Blade 3's variant weapon: `weapon-loadout.enemy.crimson-blade-3.variant-2.weapon`. |
| armor-loadouts `armor-loadouts.enemy.dark-skeleton.variant-8.armor.legs` | Iron Jambeau; DP 10800; type_edged 7 (shared with `gremlin` legs) | The leg armour's edged-damage rating. Raise it: `type_edged` 12. |
| weapon-loadouts `weapon-loadout.enemy.crimson-blade-3.variant-2.weapon` | blade `…variant-2.weapon.blade`; grip `grip-loadouts.enemy.crimson-blade-3.variant-2.weapon.grip` (Short Hilt) | Fit Crimson Blade 3's Swept Hilt: `grip-loadouts.enemy.crimson-blade-3.weapon.grip`. |

#### Spawn

| Record | Values | Meaning and edit intent |
|---|---|---|
| loot-rolls `loot-roll.enemy.blood-lizard.variant-10.accessory` | order 2; equipped accessory; chance 0/255 (loot shared by 10 enemies) | The loadout has no accessory, so the roll holds the slot with chance 0. Draw it out of 128: `chance_den` 128. |
| enemy-imports `enemy-import.map.zone250.6` | enemy `enemy.earth-elemental`; MAP/ZONE250.ZND template 6, kind 97 | Room placements that name this template spawn the enemy. Spawn Earth Elemental 2 instead: `enemy` `enemy.earth-elemental-2`; the rooms naming the import reconvert. |
| loot-rolls `loot-roll.enemy.dark-crusader.armor.left-arm` | equipped armour, left arm; chance 0/255 | No left-arm armour is equipped. Draw out of 100: `chance_den` 100. |
| enemy-imports `enemy-import.map.zone048.0` | enemy `enemy.giant-crab`; MAP/ZONE048.ZND template 0, kind 139 | Spawn the crab variant with the `archetype.giant-crab-2` archetype: `enemy` `enemy.giant-crab.variant-2`. |
| loot-rolls `loot-roll.enemy.dark-crusader-2.variant-3.accessory` | equipped accessory; chance 0/255 | No accessory is equipped. Draw out of 64: `chance_den` 64. |

#### Zone

| Record | Values | Meaning and edit intent |
|---|---|---|
| zone-textures `zone.scene-producer-director-credit/7` | `image.zone.scene-producer-director-credit.palette-07` | Eighth upload, a palette at (768,224). Select `image.zone.scene-producer-director-credit.palette-08` to load the next palette at (832,224) instead. |
| zones `zone.scene-dark-coast-transition` | legacy_zone 58; one room slot; no music | Play Wine Cellar's music in it: `music_id` 57, `music` `asset.sequence.music.zone.wine-cellar-2`, `wave_bank` `asset.audio.bank.zone.wine-cellar`. |
| zone-rooms `zone.city-walls-north/10` | room `room.the-invaders-are-found` | Room slot 10, the room a saved (zone 28, slot 10) location loads. Load slot 18's room there: `room.a-welcome-invasion`. |
| zone-textures `zone.wine-cellar-3/0` | `image.zone.wine-cellar-3.texels-00` | First upload, texels at (320,0). Load `image.zone.wine-cellar-3.texels-01` at (384,0) instead. |
| zones `zone.unused-114` | legacy_zone 114; dummy; no room slots | Give the unused zone one empty room slot: `room_slots` 1. |

#### How the edits are checked

The `[extract]` test "Each seeded enemy and zone cold-read edit loads as the game reads it"
(`Native\Tests\src\EnemyColdReadTests.cpp`) applies every edit to the extracted tables and requires that:
- each cell holds the recorded old value, every table writes back unchanged when parsed and formatted, and undoing the
  edits gives the extracted files byte for byte;
- the edited catalog tables compile through their schemas (`CatalogDatabase::Preview`, as the converters validate
  pending tables) and load as the typed enemy graph and bestiary the game builds actors from
  (`LoadEnemyCatalogGraph`, `LoadBestiary`), and the zone tables pass `ReadZoneTables`;
- each edit changes exactly its loaded value, which the unedited tables load as the old value;
- each edited zone resolves as `LoadLiveZone` resolves it: its audio indices, room files and texture rectangles.

Two more cases check refusals: the first loot roll's chance numerator raised to 64 (accessory absent) is refused with
"positive drop chance from absent equipment", and the kinds edit to 30, which Ghost already holds, is refused with
"also names kind 30". `EnemyColdReadTests` in `tools\test\test_content_schemas.py` repeats the seeded sampling and
requires it to pick the fixture's records, and each edit's old value. A converter change that moves the sampled rows
fails it, and the records are read again.

#### Findings

- The loot rolls of absent equipment hold their slot with chance 0, and the graph refuses a positive chance for them
  ("positive drop chance from absent equipment"). The first edits chosen for three loot rolls and one armour binding
  (raising a chance; removing armour that drops) were refused for this reason. Removing the grip of a weapon its loot
  drops is refused as well ("positive drop chance from blade-only weapon"). The edits above were chosen instead.
- Shared definitions are named after their lexically first owner ([ENEMY_SOURCE](ENEMY_SOURCE.md)), so a row's
  name can belong to another enemy: `loadout.enemy.air-elemental` arms Earth Elemental and Giant Crab, and the loot
  and armour above are shared by 10 and 21 rows. An edit to a shared row changes every user.
- The enemy-kinds table has no runtime consumer beyond zone-table validation; a spawned actor's kind comes from its
  species' `legacy_kind`.
- The catalog accepts any drop denominator, but the live template draws out of 255 and refuses another one when the
  enemy spawns ("denominator 256; the live draw is out of 255", `[enemy-templates]`). The three `chance_den` edits
  above load in the graph, and a room spawning those enemies is refused until #593 lifts the limit.
- `enemy.nothing-6`'s species kind is 265, beyond the 256 kinds that have defeat flags.
- An enemy-imports edit changes the rooms whose placements name the import, which reconvert (M8 dependency on #199).
- No controller run has used these cold-read edits; #199 cites its replay evidence for live spawns. The owner covers
  runtime behaviour by playtesting.
