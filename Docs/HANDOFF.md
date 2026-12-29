# Current Handoff

## Current state

`main` through `c009f53c6`: [quality diagnostics](https://github.com/JEschete/VS-NativePort/issues/689#issuecomment-8189784560)
and the [ending animation binding](https://github.com/JEschete/VS-NativePort/issues/725#issuecomment-8190396049)
are closed. [Semantic authoring](https://github.com/JEschete/VS-NativePort/issues/520) is at its final
verification gate, including [effect images](https://github.com/JEschete/VS-NativePort/issues/520#issuecomment-8201984649),
[zone materials](https://github.com/JEschete/VS-NativePort/issues/520#issuecomment-8202354382),
[audio selectors](https://github.com/JEschete/VS-NativePort/issues/520#issuecomment-8202885172) and
[native PCM timing](https://github.com/JEschete/VS-NativePort/issues/733#issuecomment-8203337772).
Use the [scoped upgrades](pipeline/READABLE_NAMES.md) rather than replacing existing edits.

## Next step

Finish [#520](https://github.com/JEschete/VS-NativePort/issues/520) before the
[roadmap integration audit](https://github.com/JEschete/VS-NativePort/issues/217).
Keep Phase 2 out of scope.

## Open limits

- [EC-04](plan/EC_REGISTER_2.md) tracks original source mappings separately from typed runtime adoption.
  Combat Lab's source encounter list is not the production spawn path. Effects still require a published
  package binding. An editable weapon instance has the [Rename limits](pipeline/ITEM_DEFINITIONS.md).
- [MAP073](https://github.com/JEschete/VS-NativePort/issues/635#issuecomment-8147441992)
  has uncovered source material references. Do not sample stale zone images.
- The [MAP136 copy refusal](https://github.com/JEschete/VS-NativePort/issues/726) is independent of
  MAP138 playback. The assisted ending route is not a full story traversal.
