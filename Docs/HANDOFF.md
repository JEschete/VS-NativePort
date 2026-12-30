# Current Handoff

## Current state

`main` through `a08c1b4a6`. The [MAP136 image copy issue](https://github.com/JEschete/VS-NativePort/issues/726#issuecomment-8206453004)
is closed. The MAP135 script now enters MAP136 and continues to MAP137 without invalid image
copies. Entry into MAP135 was assisted, not uninterrupted story progression.

The [combined roadmap](https://github.com/JEschete/VS-NativePort/issues/217#issuecomment-8204575548)
remains open. Use the [staged converter](pipeline/STAGED_CONVERSION.md) for a new tree and the
[scoped upgrades](pipeline/READABLE_NAMES.md) for existing edits.

## Next steps

- Address the separate [test fixture diagnostics](https://github.com/JEschete/VS-NativePort/issues/734)
  without changing lint thresholds or baselines.
- Verify the converter-only ZIP on a clean supported Windows machine without developer tools, using
  the tester's own supported dump and FFmpeg. An isolated process on the build machine is not that test.
- Establish a legitimate route through the ending and clear-save handoff. The [existing route](https://github.com/JEschete/VS-NativePort/issues/62#issuecomment-7387758201)
  takes a diagnostic jump.

## Open limits

Runtime validation is not the [whole-file conversion gate](pipeline/MANIFEST_AND_TRACKING.md).
Module, executable and card-art sources still have partial coverage. The
[compatibility register](plan/EC_REGISTER_2.md) distinguishes typed loaders from remaining source
dependencies and the F01851 learned-action bitmap projection. Workshop room exports are static
previews, not a native animated authoring round trip. [MAP073](https://github.com/JEschete/VS-NativePort/issues/635#issuecomment-8147441992)
has uncovered source material references. Phase 2 and the future installer are out of scope.
