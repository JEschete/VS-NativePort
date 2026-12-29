# Current Handoff

## Current state

`main` through `a4d315ab8`: [quality diagnostics](https://github.com/JEschete/VS-NativePort/issues/689#issuecomment-8189784560)
and the [ending animation binding](https://github.com/JEschete/VS-NativePort/issues/725#issuecomment-8190396049)
are closed. [Semantic authoring](https://github.com/JEschete/VS-NativePort/issues/520)
is in progress. The [action edits](https://github.com/JEschete/VS-NativePort/issues/520#issuecomment-8191326902),
[event identities](https://github.com/JEschete/VS-NativePort/issues/520#issuecomment-8192353180)
and [typed room conditions](https://github.com/JEschete/VS-NativePort/issues/520#issuecomment-8193430921)
precede the [shared scene set upgrade](pipeline/SHARED_ANIMATION_SETS.md#semantic-set-ids).

## Next step

Continue [#520](https://github.com/JEschete/VS-NativePort/issues/520) before
the [roadmap audit](https://github.com/JEschete/VS-NativePort/issues/217).
Resolve remaining model, bank, enemy, effect, room and zone identities with
their consumers, old-ID mappings and seeded edits. Distinguish unused records
from active variants. Check [the readability gate](pipeline/VALIDATION.md#72-authoring-readability-gate-d26-owner-chose-4)
and the EC-04 adoption evidence before closure.

## Open limits

- [MAP073](https://github.com/JEschete/VS-NativePort/issues/635#issuecomment-8147441992)
  has uncovered source material references. Never sample stale zone or package images.
- [MAP136 room image ownership](https://github.com/JEschete/VS-NativePort/issues/726)
  is separate from MAP138 playback. The assisted ending route is not a full story run.
- [EC-01](https://github.com/JEschete/VS-NativePort/issues/637#issuecomment-8180603780)
  is closed; the comparison renderer stays test-only. Phase 2 is out of scope.
