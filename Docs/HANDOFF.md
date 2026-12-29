# Current Handoff

## Current work

`main` revision `4a1ef9f4d`: [shared image and scanline work](https://github.com/JEschete/VS-NativePort/issues/636#issuecomment-8176533136)
preserves the loading strip on ordinary room entry and continuing event imagery
on matching layouts. The current slice isolates the remaining UI packet encoders
in the comparison suite.

## Next step

Continue [EC-01](plan/EC_REGISTER.md#ec-01-gpu-packet-interpreter-and-page-image-renderer)
with [host integration and frame retirement](https://github.com/JEschete/VS-NativePort/issues/637)
after [UI family acceptance](https://github.com/JEschete/VS-NativePort/issues/636).

## Open limits

- The mixed scheduler still resolves row and capture boundaries. Preserve
  immediate draws through the opposite
  buffer swap, [history on target replacement](https://github.com/JEschete/VS-NativePort/issues/691#issuecomment-8156617948)
  and the distinction between empty capture pixels and drawn black.
  Do not remove the shared bridges before the EC-01 consumer gate.
- MAP073 still has uncovered source material references. Do not sample stale
  zone or package images. [Transitive tidy findings](https://github.com/JEschete/VS-NativePort/issues/689)
  are separate from renderer acceptance.
- The [title and ending](https://github.com/JEschete/VS-NativePort/issues/556#issuecomment-8144230422)
  hand off to shared file UI. Track the separate [actor cleanup warnings](https://github.com/JEschete/VS-NativePort/issues/712).
  No Phase 2 presentation changes.
- Existing roots need the [interface artwork upgrade](pipeline/TITLE_ART.md#upgrading-interface-artwork).
  The [module inventory](ledgers/MODULE_DATA.csv) and other [EC-04](plan/EC_REGISTER_2.md)
  dependencies are separate from renderer retirement.
