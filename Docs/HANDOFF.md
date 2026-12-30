# Current Handoff

## Current state

`feature/launcher-card-transfer` through `669b3ba86800cec2fb88d7656bdcf0c49f20cd39`,
based on `main` at `f57bbaa50`. The [launcher transfer](TESTER_RELEASE.md#transfer-saves)
and preparation changes are on this branch only. See [#741 transfer verification](https://github.com/JEschete/VS-NativePort/issues/741#issuecomment-8212443351),
[#741 overwrite consent](https://github.com/JEschete/VS-NativePort/issues/741#issuecomment-8212807799)
and [#740 Debug Play and console progress](https://github.com/JEschete/VS-NativePort/issues/740#issuecomment-8213322659).
The three Phase 1 blockers remain closed.

## Next step

Review the Windows picker and Play experience before integration. Use copies
of cards and a private state directory. The separate in-game `card-import-export`
enhancement remains planned; no gameplay switch or other Phase 2 behavior was enabled.

## Open limits

The transfer tool supports raw USA `.srm` and `.mcd` cards, not save states
or every regional or modded edition. Imported saves use natural door spawn.
Use Release for large transfer catalogs. Debug Play builds and runs the optimized
converter, but offline transfers still open the catalogs in the launcher process.
The Windows dialogs were not manually exercised.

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
