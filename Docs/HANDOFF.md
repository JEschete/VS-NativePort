# Current Handoff

## Current state

Latest CI-verified revision: `e2f499251fa9da0cecfed4de646106e304e98800`.
[#199](https://github.com/JEschete/VS-NativePort/issues/199) (step 22 of
[#217](https://github.com/JEschete/VS-NativePort/issues/217)) is closed; its
acceptance map and evidence are in the
[closing comment](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7569313946).

Work is in progress on step 16, [#203](https://github.com/JEschete/VS-NativePort/issues/203).
Blender 5.1 re-export drops required `asset.extras.vs`; the native reader refuses
the result. The regression and local verification are recorded in the
[#203 progress checkpoint](https://github.com/JEschete/VS-NativePort/issues/203#issuecomment-7569830263).

## Next step

Continue #203 by adopting typed SHP model documents in the production actor
request path and supporting the model sound data. Then verify production poses,
attachments, targeting and actor isolation; keep the shared character inspector
and playback checkpoint coordinated across steps 18-20 (#205-#207).
Steps 17-21 (#204-#207, #200) remain open. After step 22, steps 23-26 are
closed; the next open step is 27, [#202](https://github.com/JEschete/VS-NativePort/issues/202).

## Open limits

- SHP documents are not yet supplied to gameplay actor requests; the current
  production path still reconstructs legacy SHP bytes. Native model sound
  programs are refused by the native request path.
- [#593](https://github.com/JEschete/VS-NativePort/issues/593): the enemy
  catalog accepts values the live actor refuses at spawn (16-bit HP/MP, byte
  stats, 6 parts, 4 actions per part, 24-byte names, drops drawn out of 255).
- [#592](https://github.com/JEschete/VS-NativePort/issues/592): every process
  that opens data with the enemy catalog revalidates the whole graph.
- The CombatLab listing (`Field/EncounterCatalog.cpp`) still reads the
  original ZND (`ZoneFileHeader`, raw `CharacterInit`) as its import source.
- The event-music script command (`CommandLoadEventMusic`) reloads zone music
  through `music_id` and the original's wave-bank map, not the zone row's assets.
- The live special-slot resolver needs module data loaded
  (`content::LoadModuleData`).
