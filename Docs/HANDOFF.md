# Current Handoff

## Current state

`feature/launcher-card-transfer` through `8e472f61c261a8fab1f4339ede429c9fc0348f4a`,
based on `main` at `f57bbaa50`. Branch integration is tracked by
[#743](https://github.com/JEschete/VS-NativePort/pull/743). The Phase 1 release blockers remain closed.

The [launcher transfer](TESTER_RELEASE.md#transfer-saves) uses scoped, read-only
save catalogs rather than opening the full game. See [transfer compatibility](https://github.com/JEschete/VS-NativePort/issues/741#issuecomment-8212443351),
[overwrite consent](https://github.com/JEschete/VS-NativePort/issues/741#issuecomment-8212807799)
and [transfer performance](https://github.com/JEschete/VS-NativePort/issues/744#issuecomment-8225586387).
[Debug build order](https://github.com/JEschete/VS-NativePort/issues/742#issuecomment-8214545350)
and [Play preparation](https://github.com/JEschete/VS-NativePort/issues/740#issuecomment-8213322659)
are fixed on the branch.

Playthrough fixes cover [intro audio continuity](https://github.com/JEschete/VS-NativePort/issues/747#issuecomment-8226155731),
[the residence skyline](https://github.com/JEschete/VS-NativePort/issues/745#issuecomment-8226315519),
[Chain and Defense cursor placement](https://github.com/JEschete/VS-NativePort/issues/746#issuecomment-8226475803)
and [the two title attract animation bindings](https://github.com/JEschete/VS-NativePort/issues/748#issuecomment-8232704918).

## Next step

Review the branch for integration. Retain the distinction between
[playback aliases and authored maps](pipeline/SHARED_ANIMATION_SETS.md#shared-set-definitions-and-publication).

## Open limits

The separate child-release, camera and weapon attachment warnings in the
playthrough remain unverified. No link to the corrected animations was established.

The transfer tool supports raw USA `.srm` and `.mcd` cards, not save states
or every regional or modded edition. Imported saves use natural door spawn.
The Windows transfer dialogs were not manually exercised. The separate in-game
`card-import-export` enhancement remains planned; no Phase 2 behavior was enabled.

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
