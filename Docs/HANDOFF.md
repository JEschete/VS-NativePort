# Current Handoff

## Current state

`main` through `e075c6bf4aae512f056247b794fdce69af71b43f`. The three Phase 1
release blockers are closed in order:

- [Runtime failures and teardown](https://github.com/JEschete/VS-NativePort/issues/736#issuecomment-8208776766):
  rejected checkpoints do not enter battle, failed overlays can retry, and
  both presentation hosts distinguish a submitted skip from an error.
- [Launcher preservation](https://github.com/JEschete/VS-NativePort/issues/737#issuecomment-8208977492):
  invalidation does not authorize replacement. Follow the
  [backup and recovery instructions](TESTER_RELEASE.md#data-saves-and-failures)
  for an old or edited tree.
- [Converter integrity](https://github.com/JEschete/VS-NativePort/issues/738#issuecomment-8211040914):
  incomplete sets protect survivors and converter registration shares the
  payload rollback batch. The [sequence label blocker](https://github.com/JEschete/VS-NativePort/issues/739#issuecomment-8210849300)
  found during full repeat verification is also closed.

## Next step

No Phase 1 assignment is in progress. Phase 2 has not started; await a separate
assignment. Use the [staged converter](pipeline/STAGED_CONVERSION.md) for a new
tree and [scoped upgrades](pipeline/READABLE_NAMES.md) for existing edits.

## Open limits

Converter rollback covers one nonconcurrent publication, not a crash or an
entire sequence of converters. The [roadmap](https://github.com/JEschete/VS-NativePort/issues/217#issuecomment-8207524626)
waivers still apply: an independent clean Windows package trial and uninterrupted progression
through the ending, credits and clear save for roadmap closure. Neither was demonstrated.
The [MAP135 to MAP136 transition](https://github.com/JEschete/VS-NativePort/issues/726#issuecomment-8206453004)
ran its real script after assisted entry into MAP135.

Default `validate` checks [source accounting](pipeline/MANIFEST_AND_TRACKING.md), not the
absence of binary dependencies. `--strict-no-binary-deps` still rejects [module data](ledgers/MODULE_DATA.csv),
queued program images and intro save snapshots. Ported code is not a whole-file asset conversion.
Workshop room previews are static. [MAP073](https://github.com/JEschete/VS-NativePort/issues/635#issuecomment-8147441992)
has uncovered source material references.
