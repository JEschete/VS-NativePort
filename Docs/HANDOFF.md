# Current Handoff

## Current state

The latest CI-verified revision is `5bbb160e2` (milestone M3 of
[#199](https://github.com/JEschete/VS-NativePort/issues/199); exact-revision
[run 48321350336](https://github.com/JEschete/VS-NativePort/actions/runs/48321350336)
succeeded). The commit that carries this handoff adds M5; its evidence and CI
are on #199. The owner authorized work through closure of #199, which remains
open. Milestones follow the
[adopted design](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7533870481).

- **M1.** Room placements name their semantic `enemy`
  ([evidence](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7541280509)).
- **M2.** `Actors::BuildEnemyTemplate` builds a `CharacterTemplate` from the
  catalog; all 455 imported rows match their ZND-decoded templates.
- **M3.** `RequireEnemyCatalog` refuses to start without the enemy graph
  ([M2+M3 evidence](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7553968826)).
- **M5.** Room spawns build their template with
  `Actors::BuildLiveEnemyTemplate(enemy_id, template slot)`; the special
  animation slots resolve at run time like Extract's binding. A definition the
  template cannot hold is refused (`RoomLoadRefusal::kEnemyDefinition`). The
  `[extract]` test checks the live build equals the reference build for all
  455 imports, and that each template's `zud_index` equals its slot.

EC-04-T-ZND stays active: zone loading still rebuilds a ZND for the room and
ZUD file tables, textures and music, and `ZoneEnemyModel`/`ZoneEnemyCount`
(`ActorSpawningLive.cpp`) still read the zone's enemy table for the body model.

## Next step

1. **M4.** Zone records get semantic IDs (with `legacy_zone`) and audio by
   asset ID. First move `ZoneEnemyModel`/`ZoneEnemyCount` and the ZUD extents
   off the zone enemy tables, then stop publishing them; `EncounterCatalog.cpp`
   (CombatLab) still reads raw `CharacterInit`. Delete vs.zone v1. Retire
   EC-04-T-ZND only when room loading no longer rebuilds or parses a ZND.
2. **M6.** Kills, the bestiary, AI, saves and transitions use the catalog
   identity ([#573](https://github.com/JEschete/VS-NativePort/issues/573)).
3. **M7.** Fight a native variant outside its source zone in a controller
   replay. A placement with no template slot (`kRoomNoTemplateSlot`) is still
   refused by `SpawnEnemyPlacement`.
4. **M8.** Verify determinism and invalidation.
5. **M9.** Run the full gates, post the closing evidence and close #199.

## Open limits

- [#592](https://github.com/JEschete/VS-NativePort/issues/592): every process
  that opens data with the enemy catalog revalidates the whole graph (Debug data
  stage 55.0 s against 5.70 s without it).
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