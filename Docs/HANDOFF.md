# Current Handoff

## Current state

The latest CI-verified revision is `c086710d4` (milestone M4a of
[#199](https://github.com/JEschete/VS-NativePort/issues/199)). The commit that
carries this handoff adds M4b-1; its evidence and CI are on #199. The owner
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

## Next step

1. **M4b-2.** Zone rows name their music and wave bank by audio asset ID.
2. **M4c.** Stop publishing the zone-enemies, -limbs and -parts tables; keep
   the byte-exact ZND rebuild (`LoadConvertedZone`) as an offline test; delete
   vs.zone v1.
3. **M6.** Kills, the bestiary, AI, saves and transitions use the catalog
   identity ([#573](https://github.com/JEschete/VS-NativePort/issues/573)).
4. **M7.** Fight a native variant outside its source zone in a controller
   replay. A placement with no template slot (`kRoomNoTemplateSlot`) is still
   refused by `SpawnEnemyPlacement`.
5. **M8.** Verify determinism and invalidation.
6. **M9.** Run the full gates, post the closing evidence and close #199.

## Open limits

- The CombatLab listing (`Field/EncounterCatalog.cpp`) still reads the
  original ZND (`ZoneFileHeader`, raw `CharacterInit`) as its import source.
- [#592](https://github.com/JEschete/VS-NativePort/issues/592): every process
  that opens data with the enemy catalog revalidates the whole graph.
- A room's bound `enemy` is not yet a recorded dependency of its
  `enemy-imports.csv` row; after an identity migration only
  `VS.Extract rooms <dir> --force` binds the rooms again (M8).
- The live special-slot resolver needs module data loaded
  (`content::LoadModuleData`).
- Persisted enemy-state restoration and zone and room transitions remain
  unverified.
- Do not close #199 until every original acceptance gate and its
  exact-revision CI are verified. Keep adjacent issue work out of scope unless
  its contract blocks these gates. Follow
  [ENEMY_IDENTITY.md](pipeline/ENEMY_IDENTITY.md),
  [ENEMY_CATALOGS.md](pipeline/ENEMY_CATALOGS.md),
  [ENEMY_BINDINGS.md](pipeline/ENEMY_BINDINGS.md) and
  [ZONE_DEFINITIONS.md](pipeline/ZONE_DEFINITIONS.md).
