# Current Handoff

## Current work

`main` revision `8613f8852`: [GIM artwork](https://github.com/JEschete/VS-NativePort/issues/636#issuecomment-8175887172)
uses retained sheets. The current slice removes shared upload mirrors and event
scanline packets and distinguishes [ordinary room entry](https://github.com/JEschete/VS-NativePort/issues/717)
from a continuing event.

## Next step

Continue [EC-01](plan/EC_REGISTER.md#ec-01-gpu-packet-interpreter-and-page-image-renderer)
with [UI adapter isolation and family verification](https://github.com/JEschete/VS-NativePort/issues/636) before
[host integration and retirement](https://github.com/JEschete/VS-NativePort/issues/637).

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
