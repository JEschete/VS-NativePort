# Current Handoff

## Current state

The latest CI-verified revision is `749d935f8`. [#199](https://github.com/JEschete/VS-NativePort/issues/199)
(step 22 of [#217](https://github.com/JEschete/VS-NativePort/issues/217)) is
closed; its acceptance map, gates and CI are in the
[closing evidence](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7569313946).

Zones load from typed records with semantic IDs, and room spawns build each
enemy from the relational enemy catalog (`Actors::BuildLiveEnemyTemplate`). The
ZND template tables are import-only, and EC-04-T-ZND is retired. The enemy
authoring documents are [ENEMY_IDENTITY.md](pipeline/ENEMY_IDENTITY.md),
[ENEMY_CATALOGS.md](pipeline/ENEMY_CATALOGS.md),
[ENEMY_BINDINGS.md](pipeline/ENEMY_BINDINGS.md),
[ENEMY_COLD_READ.md](pipeline/ENEMY_COLD_READ.md) and
[ZONES.md](pipeline/ZONES.md).

## Next step

1. Resume the #217 order at its first open step: 16,
   [#203](https://github.com/JEschete/VS-NativePort/issues/203). Steps 16-21
   (#203-#207, #200) are open; after 22, steps 23-26 are closed and the next
   open one is 27, [#202](https://github.com/JEschete/VS-NativePort/issues/202).

## Open limits

- [#593](https://github.com/JEschete/VS-NativePort/issues/593): the enemy
  catalog accepts values the live actor refuses at spawn (16-bit HP/MP, byte
  stats, 6 parts, 4 actions per part, 24-byte names, drops drawn out of 255).
- [#592](https://github.com/JEschete/VS-NativePort/issues/592): every process
  that opens data with the enemy catalog revalidates the whole graph.
- The CombatLab listing (`Field/EncounterCatalog.cpp`) still reads the
  original ZND (`ZoneFileHeader`, raw `CharacterInit`) as its import source.
- The event-music script command (`CommandLoadEventMusic`) reloads zone
  music through `music_id` and the original's wave-bank map, not the zone
  row's assets.
- The live special-slot resolver needs module data loaded
  (`content::LoadModuleData`).
