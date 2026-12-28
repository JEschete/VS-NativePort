# Current Handoff

## Current work

`main` code revision `a4af0ce30`: [#498](https://github.com/JEschete/VS-NativePort/issues/498)
binds title, menu, save, credits and system artwork by role. The file-list
atlas, preview palettes and credits timing keys use the same image identities
as the native readers. See [ownership and preservation](https://github.com/JEschete/VS-NativePort/issues/498#issuecomment-8142200882),
[authored edits and controller comparisons](https://github.com/JEschete/VS-NativePort/issues/498#issuecomment-8142201678)
and [grouped reimport protection](https://github.com/JEschete/VS-NativePort/issues/676#issuecomment-8142200859).
No other workstream is active.

## Next step

On a root current through [#502](https://github.com/JEschete/VS-NativePort/issues/502),
run `VS.Extract ui-authoring <datadir>` once. The [scoped upgrade](pipeline/TITLE_ART.md#upgrading-interface-artwork)
does not relabel unrelated audio or room assets. For older roots, first follow
the [sequence upgrades](pipeline/AUDIO_SEQUENCE_CONTROL.md#upgrading-embedded-banks)
and run `VS.Extract effect-templates <datadir>`. Fresh extraction includes
these steps. Preserve edits and resolve missing or conflicting files before
reimporting; `--force` replaces owned content.

This is the last item in the [approved post-catalog sequence](https://github.com/JEschete/VS-NativePort/issues/217#issuecomment-7878235171).
Consult [#4](https://github.com/JEschete/VS-NativePort/issues/4) and
[#217](https://github.com/JEschete/VS-NativePort/issues/217) before starting
another workstream. [#520](https://github.com/JEschete/VS-NativePort/issues/520)
still applies across all asset families.

## Open limits

- The [module inventory](ledgers/MODULE_DATA.csv) still lists non-image
  BATTLE and SLUS copies; other source hash and catalog checks remain
  [EC-04](plan/EC_REGISTER_2.md) dependencies. Checkpoint icon coverage is
  not whole-save conversion.
- The [staff roll](pipeline/ENDING_ART.md) uses fixed upload rectangles
  and reuses five illustration slots. Its test route enters the ending
  events through the documented zone jump, not a full story playthrough.
- Keep [ordered field layers](https://github.com/JEschete/VS-NativePort/issues/667#issuecomment-8118465794)
  live through the display swap. Software inputs still belong to
  [EC-01](plan/EC_REGISTER.md#ec-01-gpu-packet-interpreter-and-page-image-renderer).
  The independent targeting-volume guard still refuses combined weapon extents above 255.
