# Asset Pipeline: field locations and countable rooms (#62)

[Asset pipeline index](../ASSET_PIPELINE.md)

### 4.9 Native field locations and countable rooms (#62)

`VS.Extract field-locations <datadir>` imports two tables: the 512 two-byte location entries SLUS_010.40 holds at
`0x3F8CC` (G01913) and the 64-byte countable-room mask BATTLE.PRG holds at `0x7FD08` (G00038). `extract` and `tables`
run it too. Bundle `field-locations-csv` (`catalog.world.field-locations`) writes `catalogs\world\field-locations.csv`.
Its schema is committed in [schemas/catalogs/world](../../Native/Content/schemas/catalogs/world/), and it must equal
the generated one.

| Column | Rules |
|---|---|
| `id` | `location.<room id without its kind>`: the location leading to `room.workers-breakroom` is `location.workers-breakroom`. Version 2 names rooms by semantic id ([§6.3](ROOMS.md#63-rooms-mpd--room-json--gltf-198)); the conversion renames a version 1 table's disc-file ids (`room.map.map027`, `location.map.map027`) in place and keeps its other edits; version 3 likewise renames `zone.map.zone009` zone ids. |
| `location` | 0-511, unique. Doors, teleports and events name it, and the save's visited-room flags keep its bit (16 words, so the save format is unchanged). A number without a row leads nowhere. |
| `zone` | A zone of `zones.csv` ([§6.9](ZONES.md#69-zones-znd--csv-tables-199-517)) by id; its `legacy_zone`, at most 255, is the zone number the game stores. |
| `room` | A room of that zone's room table (`zone-rooms.csv`) in a slot of at most 255. No two locations lead to the same room. |
| `map_completion` | `counted` or `not-counted`. |

The disc gives 421 rows, and 361 of them are counted. The other 91 entries name slots that no room of the zone tables
holds: the debug zone's truncated slots 416-426, 431-505 and 507-511. They have no row, so a door, teleport or lookup
naming them leads nowhere.

Map completion is the counted locations visited, times 100, divided by the number counted, in the game's integer
arithmetic. Location 55 visited also counts as location 54. A catalog that counts nothing gives 0%. Every share reads
the countable set and its total through `Field::LiveCountableRooms` (`Content::CountableRooms`):

- the field map;
- the save file presentation;
- the Score screen and the gazette;
- the game-clear results;
- the ending results.

An authored catalog that counts more or fewer locations changes all of them the same way (test `An authored field
locations catalog changes every map completion share`). Room lookups and teleports read the location rows through
`Field::LiveFieldLocations`.

`catalogs\world\import\field-locations.json` keeps every source byte offline: the 512 zone and slot pairs, including
the 91 unreachable ones, and the mask words. The importer refuses a source whose counted bits name a location without
a row. Rebuilding the import gives the original bytes.

`DataStore::FieldLocations()` publishes the checked catalog. A raw SLUS_010.40 without this conversion stops the store
from opening. With no catalog open, no room counts, every share is 0% and the ending refuses the clear.
The module data entries for both tables and the field globals `countableRoomMask` and `locationDestinations` are
removed. Both disc files stay partially converted (CONTENT_LEDGER).

### 4.9.1 Seeded field-locations cold read

Python `random.Random("62:field-locations:1").sample(rows, 5)` over the converted disc's table selected these records.

| Record | Values | Meaning and edit intent |
|---|---|---|
| `location.scene-picnic-vision` | 212; `zone.scene-picnic-vision`, slot 0; not counted | The only room of a one-room zone. Counting it raises the total to 362, so every share is computed over 362. |
| `location.wine-magnates-chambers` | 15; `zone.wine-cellar`, slot 6; counted | A room of zone 9, the zone of the first save point. Marking it `not-counted` removes it from every share. |
| `location.lead-sprinkler` | 399; `zone.iron-maiden-b2`, slot 17; counted | One of the highest counted locations; the highest is 411. |
| `location.those-who-fear-the-light` | 144; `zone.temple-of-kiltia`, slot 5; counted | Moving it to another slot of zone 30 must name a room that zone's table holds. |
| `location.the-washing-womans-way` | 229; `zone.undercity-west-2`, slot 9; counted | Changing its `location` moves its visited bit, so saves that visited it no longer count it. |

Edits are validated through the schema, the catalog's checks and the map, save, score, clear and ending tests. No
controller run has used an edited table yet.
