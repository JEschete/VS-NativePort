# Current Handoff

## Current state

`feature/launcher-card-transfer` through `69ad17d9b893548d6d0a3d20927cbc8afa67c4cf`,
based on `main` at `f57bbaa50`. The [launcher transfer](TESTER_RELEASE.md#transfer-saves)
is implemented on this branch only. See [#113](https://github.com/JEschete/VS-NativePort/issues/113#issuecomment-8212266481)
for verification and limits. The three Phase 1 blockers remain closed.

## Next step

Review the launcher workflow before integration. The separate in-game
`card-import-export` enhancement remains planned; no gameplay switch or other
Phase 2 behavior was enabled.

## Open limits

The transfer tool supports raw USA `.srm` and `.mcd` cards, not save states
or every regional or modded edition. Imported saves use natural door spawn.
The [roadmap](https://github.com/JEschete/VS-NativePort/issues/217#issuecomment-8207524626)
waivers still apply: an independent clean Windows package trial and uninterrupted progression
through the ending, credits and clear save for roadmap closure. Neither was demonstrated.
The [MAP135 to MAP136 transition](https://github.com/JEschete/VS-NativePort/issues/726#issuecomment-8206453004)
ran its real script after assisted entry into MAP135.

Default `validate` checks [source accounting](pipeline/MANIFEST_AND_TRACKING.md), not the
absence of binary dependencies. `--strict-no-binary-deps` still rejects [module data](ledgers/MODULE_DATA.csv),
queued program images and intro save snapshots. Ported code is not a whole-file asset conversion.
Workshop room previews are static. [MAP073](https://github.com/JEschete/VS-NativePort/issues/635#issuecomment-8147441992)
has uncovered source material references.
