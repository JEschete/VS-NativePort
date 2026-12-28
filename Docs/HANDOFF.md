# Current Handoff

## Current work

`main` revision `15cd164ad`: actors, attachments, equipment, gimmicks, shadows
and model previews use the native field scene. See
[#638 evidence](https://github.com/JEschete/VS-NativePort/issues/638#issuecomment-8150412029)
and [helper registry correction](https://github.com/JEschete/VS-NativePort/issues/682#issuecomment-8150325306).

## Next step

Continue [EC-01](plan/EC_REGISTER.md#ec-01-gpu-packet-interpreter-and-page-image-renderer)
with [effects and transitions](https://github.com/JEschete/VS-NativePort/issues/639#issuecomment-8150247558).
Start with exact line coverage and weather, then complete package materials,
particles, surfaces, trails, overlays and capture lifetimes before
[shared UI](https://github.com/JEschete/VS-NativePort/issues/636) and
[host integration and retirement](https://github.com/JEschete/VS-NativePort/issues/637).

## Open limits

- The shared scheduler interleaves unmigrated layers. Keep the [native field](https://github.com/JEschete/VS-NativePort/issues/635#issuecomment-8147441992)
  targets through the opposite-buffer swap and preserve immediate draws,
  display visibility, transparent isolated captures, clipping and cancellation. MAP073 still
  has uncovered source material references; stale zone pixels are not a fallback.
- The [title and ending](https://github.com/JEschete/VS-NativePort/issues/556#issuecomment-8144230422)
  hand off to shared file UI. No Phase 2 presentation changes.
- Existing roots need the [interface artwork upgrade](pipeline/TITLE_ART.md#upgrading-interface-artwork).
  The [module inventory](ledgers/MODULE_DATA.csv) and other [EC-04](plan/EC_REGISTER_2.md)
  dependencies are separate from renderer retirement.
