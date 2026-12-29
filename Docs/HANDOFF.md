# Current Handoff

## Current work

`main` revision `233a116c5`: [immediate text fades](https://github.com/JEschete/VS-NativePort/issues/636#issuecomment-8172370027)
use the waiting picture. [Shared UI](https://github.com/JEschete/VS-NativePort/issues/636)
now draws MENUF results with retained per-screen artwork and a local reel clip.

## Next step

Continue [EC-01](plan/EC_REGISTER.md#ec-01-gpu-packet-interpreter-and-page-image-renderer)
by removing the results upload mirrors and migrating file screens before
[host integration and retirement](https://github.com/JEschete/VS-NativePort/issues/637).

## Open limits

- The mixed scheduler still interleaves UI, resolves capture boundaries and
  warps remaining UI polygons. Preserve immediate draws through the opposite
  buffer swap, [history on target replacement](https://github.com/JEschete/VS-NativePort/issues/691#issuecomment-8156617948)
  and the distinction between empty capture pixels and drawn black.
  Do not remove the shared bridges before the EC-01 consumer gate.
- MAP073 still has uncovered source material references. Do not sample stale
  zone or package images. [Transitive tidy findings](https://github.com/JEschete/VS-NativePort/issues/689)
  are separate from renderer acceptance.
- The [title and ending](https://github.com/JEschete/VS-NativePort/issues/556#issuecomment-8144230422)
  hand off to shared file UI. No Phase 2 presentation changes.
- Existing roots need the [interface artwork upgrade](pipeline/TITLE_ART.md#upgrading-interface-artwork).
  The [module inventory](ledgers/MODULE_DATA.csv) and other [EC-04](plan/EC_REGISTER_2.md)
  dependencies are separate from renderer retirement.
