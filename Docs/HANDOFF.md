# Current Handoff

## Current work

`main` revision `0d028ab69`: [native UI acceptance](https://github.com/JEschete/VS-NativePort/issues/636#issuecomment-8177901039).
The current [EC-01 integration](https://github.com/JEschete/VS-NativePort/issues/637)
replaces mixed traversal with explicit field layers and native display ownership.
The four registered comparison files moved to the test target after the original
consumer check reached zero shipping dependencies.

## Next step

Complete paired host verification and check [Game Over reload ownership](https://github.com/JEschete/VS-NativePort/issues/712#issuecomment-8178475898)
before retiring [EC-01](plan/EC_REGISTER.md#ec-01-gpu-packet-interpreter-and-page-image-renderer).

## Open limits

- Preserve immediate draws through the opposite buffer swap,
  [history on target replacement](https://github.com/JEschete/VS-NativePort/issues/691#issuecomment-8156617948),
  the [loading and event handoff](https://github.com/JEschete/VS-NativePort/issues/636#issuecomment-8176533136)
  and the distinction between empty capture pixels and drawn black.
- MAP073 still has uncovered source material references. Do not sample stale
  zone or package images. [Transitive tidy findings](https://github.com/JEschete/VS-NativePort/issues/689)
  are separate from renderer acceptance.
- No Phase 2 presentation changes.
- Existing roots need the [interface artwork upgrade](pipeline/TITLE_ART.md#upgrading-interface-artwork).
  The [module inventory](ledgers/MODULE_DATA.csv) and other [EC-04](plan/EC_REGISTER_2.md)
  dependencies are separate from renderer retirement.
