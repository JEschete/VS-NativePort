# Current Handoff

## Current state

The latest CI-verified revision is `3a330df79` (milestone M8 of
[#199](https://github.com/JEschete/VS-NativePort/issues/199)); its evidence
and CI are on #199. [#573](https://github.com/JEschete/VS-NativePort/issues/573)
is closed. The owner
authorized work through closure of #199, which remains open. Milestones follow
the [adopted design](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7533870481).

- **M1.** Room placements name their semantic `enemy`
  ([evidence](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7541280509)).
- **M2, M3.** `Actors::BuildEnemyTemplate` builds a `CharacterTemplate` from
  the catalog, and `RequireEnemyCatalog` refuses to start without the enemy
  graph ([evidence](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7553968826)).
- **M5.** Room spawns build their template with
  `Actors::BuildLiveEnemyTemplate(enemy_id)`
  ([evidence](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7554657139)).
- **M4a.** Zone loading reads typed records (`Content::LoadLiveZone`: music,
  room file extents and texture blocks) and never rebuilds or parses a ZND.
  Spawns load the ZUD of the template's `archetype`
  (`Content::ArchetypeFileExtent`) and use the template `model_id` for the
  body request. F00531 (`_loadZndEnemies`) is retired and EC-04-T-ZND is
  retired.
- **M4b-1.** Zones carry semantic IDs named after their area
  (`zone.wine-cellar`; `zone.untitled-NNN` or `zone.unused-NNN` otherwise),
  with `legacy_zone` (the number scripts, doors, field locations and saves
  use) and `dummy` columns. Zone tables are version 19 and field locations
  version 3; both upgrade in place, and the manifest keeps `zone.map.zoneNNN`
  as a compatibility alias.
- **M4b-2.** Zone rows name their `music` and `wave_bank` by audio asset ID
  (version 20, upgraded in place from `music_id`). Zone loading resolves them
  through the asset catalog (`Content::ZoneAudioOf`) and refuses a missing or
  wrong-table asset; `music_id` stays the number scripts compare.
- **M4c.** The zone-enemies, -limbs and -parts tables are import-only
  (version 21): `Extract::ReadSourceZoneTemplates` decodes them from the zone
  files, the converter still refuses any zone whose tables and templates do
  not rebuild it byte for byte, and the authoring upgrade deletes the
  published copies and their schemas. Zones, zone rooms, zone textures and
  enemy kinds stay published.
- **M6.** Catalog-built variants keep their own kill sub-type (Gremlin 54 in
  zone 30, 55 in zone 97; the bestiary range covers both), drops, AI word and
  equipment. They spawn after a zone transition, and a room's remembered
  enemies are restored on return. `RecordLiveEnemyKillScore` logs the recorded
  sub-type. The Gremlin's Numbing Hook keeps its refused special bank (#573).
- **M7.** A mod-layer variant (`enemy.gremlin.ashen`, extending
  `enemy.gremlin` with its own stats, loadout and loot) placed in a zone 9
  room without a template slot spawns through `BuildLiveEnemyTemplate`,
  fights, records its kill and drops its weapon in a controller replay.
  Values the live actor cannot hold are refused with actionable errors;
  lifting those limits is [#593](https://github.com/JEschete/VS-NativePort/issues/593).
- **M8.** Rooms reconvert when a bound enemy-imports row changes, and the
  full conversion chain is deterministic. The seeded enemy and zone cold read
  ([ENEMY_COLD_READ.md](pipeline/ENEMY_COLD_READ.md)) loads 25 edits through
  the typed graph and zone loading and checks the refusals it met.

## Next step

1. **M9.** Run the full gates, post the closing evidence and close #199.

## Open limits

- The CombatLab listing (`Field/EncounterCatalog.cpp`) still reads the
  original ZND (`ZoneFileHeader`, raw `CharacterInit`) as its import source.
- [#592](https://github.com/JEschete/VS-NativePort/issues/592): every process
  that opens data with the enemy catalog revalidates the whole graph.
- The event-music script command (`CommandLoadEventMusic`) reloads zone
  music through `music_id` and the original's wave-bank map, not the zone
  row's assets.
- The live special-slot resolver needs module data loaded
  (`content::LoadModuleData`).
- Do not close #199 until every original acceptance gate and its
  exact-revision CI are verified. Keep adjacent issue work out of scope unless
  its contract blocks these gates. Follow
  [ENEMY_IDENTITY.md](pipeline/ENEMY_IDENTITY.md),
  [ENEMY_CATALOGS.md](pipeline/ENEMY_CATALOGS.md),
  [ENEMY_BINDINGS.md](pipeline/ENEMY_BINDINGS.md) and
  [ZONES.md](pipeline/ZONES.md).
