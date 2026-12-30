# Current Handoff

## Current state

`main` through `39f1f7bd9`. [Quality diagnostics](https://github.com/JEschete/VS-NativePort/issues/689#issuecomment-8189784560),
[ending animation](https://github.com/JEschete/VS-NativePort/issues/725#issuecomment-8190396049)
and [semantic authoring](https://github.com/JEschete/VS-NativePort/issues/520#issuecomment-8203524314)
are closed. The [combined roadmap](https://github.com/JEschete/VS-NativePort/issues/217#issuecomment-8204575548)
remains open. Use the [staged converter](pipeline/STAGED_CONVERSION.md) for a new tree and the
[scoped upgrades](pipeline/READABLE_NAMES.md) for existing edits. Phase 2 and the future installer are out of scope.

## Next observations

- Verify the converter-only ZIP on a clean supported Windows machine without developer tools, using
  the tester's own supported dump and FFmpeg. An isolated process on the build machine is not that test.
- Establish a legitimate route through the ending and clear-save handoff. The [existing route](https://github.com/JEschete/VS-NativePort/issues/62#issuecomment-7387758201)
  takes a diagnostic jump; do not treat it as uninterrupted progression. Check the
  [MAP136 copy refusal](https://github.com/JEschete/VS-NativePort/issues/726) on natural entry.

## Open limits

Runtime validation is not the [whole-file conversion gate](pipeline/MANIFEST_AND_TRACKING.md).
Module, executable and card-art sources still have partial coverage. The
[compatibility register](plan/EC_REGISTER_2.md) distinguishes typed loaders from remaining source
dependencies and the F01851 learned-action bitmap projection. Workshop room exports are static
previews, not a native animated authoring round trip. [MAP073](https://github.com/JEschete/VS-NativePort/issues/635#issuecomment-8147441992)
has uncovered source material references.
