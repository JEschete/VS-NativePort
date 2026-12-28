# Current Handoff

## Current work

`main` code revision `ce6b5a31f`: the title menu, credits and clear results use
native GPU targets. The shared interpolation fix preserves base texel and
tint rounding. See [#556 acceptance](https://github.com/JEschete/VS-NativePort/issues/556#issuecomment-8144230422)
and [#677](https://github.com/JEschete/VS-NativePort/issues/677).

## Next step

Continue [EC-01](plan/EC_REGISTER.md#ec-01-gpu-packet-interpreter-and-page-image-renderer)
with [#635](https://github.com/JEschete/VS-NativePort/issues/635): resolve
owned room textures and animated palettes, then integrate room, sky and FAR
draws with the remaining field layers. Preserve the room tint and warp
post-passes, ordering and double-buffer lifetime through the display swap.
Follow with [actors](https://github.com/JEschete/VS-NativePort/issues/638),
[effects](https://github.com/JEschete/VS-NativePort/issues/639),
[shared UI](https://github.com/JEschete/VS-NativePort/issues/636) and
[host integration and retirement](https://github.com/JEschete/VS-NativePort/issues/637).

## Open limits

- The title hands off to the shared file picker. Gameplay still uses mixed
  rendering; keep [ordered field layers](https://github.com/JEschete/VS-NativePort/issues/667#issuecomment-8118465794)
  until their consumers migrate. No Phase 2 presentation changes.
- The ending route starts at the documented zone jump, not a full story playthrough.
- Existing roots need the [interface artwork upgrade](pipeline/TITLE_ART.md#upgrading-interface-artwork).
  The [module inventory](ledgers/MODULE_DATA.csv) and other [EC-04](plan/EC_REGISTER_2.md)
  dependencies are separate from renderer retirement.
