# Current Handoff

## Current work

`main` code revision `21ea73922`: room, sky, FAR, trigger markers and the
zone-dependent rain splash use the native field targets. See
[#635 evidence](https://github.com/JEschete/VS-NativePort/issues/635#issuecomment-8147441992)
and [ordered field history](https://github.com/JEschete/VS-NativePort/issues/635#issuecomment-8146180502).

## Next step

Continue [EC-01](plan/EC_REGISTER.md#ec-01-gpu-packet-interpreter-and-page-image-renderer)
with [actors](https://github.com/JEschete/VS-NativePort/issues/638). Check
gimmick sampling against the owned zone image first. Preserve per-hand
appearance, pose and projection, clipping, shadows and model previews.
Then finish
[effects](https://github.com/JEschete/VS-NativePort/issues/639),
[shared UI](https://github.com/JEschete/VS-NativePort/issues/636) and
[host integration and retirement](https://github.com/JEschete/VS-NativePort/issues/637).

## Open limits

- The shared scheduler interleaves unmigrated layers. Keep the native field
  targets through the opposite-buffer swap and preserve immediate draws,
  display visibility, captures, clipping and cancellation. MAP073 still
  has uncovered source material references; stale zone pixels are not a fallback.
- The [title and ending](https://github.com/JEschete/VS-NativePort/issues/556#issuecomment-8144230422)
  hand off to shared file UI. No Phase 2 presentation changes.
- Existing roots need the [interface artwork upgrade](pipeline/TITLE_ART.md#upgrading-interface-artwork).
  The [module inventory](ledgers/MODULE_DATA.csv) and other [EC-04](plan/EC_REGISTER_2.md)
  dependencies are separate from renderer retirement.
