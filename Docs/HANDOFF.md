# Current Handoff

## Current state

Latest CI-verified revision: `389c0aa746f0413331f795174e89c3623500aad7`
([Source Quality CI](https://github.com/JEschete/VS-NativePort/actions/runs/48437468142)).

[#199](https://github.com/JEschete/VS-NativePort/issues/199) (step 22 of
[#217](https://github.com/JEschete/VS-NativePort/issues/217)) is closed; its
acceptance map and evidence are in the
[closing comment](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7569313946).

Work continues on step 16, [#203](https://github.com/JEschete/VS-NativePort/issues/203).
Blender 5.1 re-export drops required `asset.extras.vs`; the native reader
refuses the result. Typed actor resources now retain and play `shp.sound`, with
release stopping the bank after the last same-ID actor. Evidence is in the
[#203 progress comments](https://github.com/JEschete/VS-NativePort/issues/203#issuecomment-7570236829)
and [metadata checkpoint](https://github.com/JEschete/VS-NativePort/issues/203#issuecomment-7569830263).

## Next step

Wire archetype body and secondary-body stable IDs into production actor
requests, replacing the ZUD shape-byte request. Resolve borrowed-texture
identity and resident-resource ownership without silent legacy fallback.
Then verify production poses, attachments, targeting and actor isolation;
coordinate the shared inspector/playback checkpoint across steps 18-20
(#205-#207).

Steps 17-21 (#204-#207, #200) remain open. After step 22, steps 23-26 are
closed; the next open step is 27, [#202](https://github.com/JEschete/VS-NativePort/issues/202).

## Open limits

- Room spawning still submits `kActorModelParse` with the ZUD shape section;
  `BuildLiveEnemyTemplate` does not supply the typed body document. Borrowed
  textures require a currently registered native lender resource. Secondary
  bodies have stable catalog references but are still requested as
  `model_id + 1`.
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
