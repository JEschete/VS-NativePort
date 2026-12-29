# Current Handoff

## Current work

`main` revision `31ad1668b`: [shared UI](https://github.com/JEschete/VS-NativePort/issues/636)
is in progress. [Score, encyclopedia and item controls](https://github.com/JEschete/VS-NativePort/issues/636#issuecomment-8170121205)
followed the [Rename keyboard](https://github.com/JEschete/VS-NativePort/issues/636#issuecomment-8169131965).
The current slice covers Manual topic artwork, local clipping, page fades and
[control hint shading](https://github.com/JEschete/VS-NativePort/issues/706).

## Next step

Continue [EC-01](plan/EC_REGISTER.md#ec-01-gpu-packet-interpreter-and-page-image-renderer)
with text box ordering, frames, dialogue and fonts, then results and file screens before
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
