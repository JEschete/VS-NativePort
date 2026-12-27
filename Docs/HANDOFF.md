# Current Handoff

## Current work

`main` code revision `ee3632aba`: [#501](https://github.com/JEschete/VS-NativePort/issues/501)
uses owned native tracks for music and for shared, selected, model, effect-package
and room sounds. See [production adoption](https://github.com/JEschete/VS-NativePort/issues/501#issuecomment-8130169715),
[embedded conversions](https://github.com/JEschete/VS-NativePort/issues/501#issuecomment-8129501120)
and [shutdown lifetime](https://github.com/JEschete/VS-NativePort/issues/674#issuecomment-8130635879).
No other workstream is active.

## Next step

For an extraction current through [#500](https://github.com/JEschete/VS-NativePort/issues/500),
run the [sequence upgrades](pipeline/AUDIO_SEQUENCE_CONTROL.md#upgrading-embedded-banks)
in order: `VS.Extract audio-sequences <datadir>`, then `model-sounds`, `effects`
and `rooms` on the same root. Do not force overwrites; resolve any ownership or
validation error first. A fresh extraction runs the converters directly.

When another work item is requested, [the approved order](https://github.com/JEschete/VS-NativePort/issues/217#issuecomment-7878235171)
puts [#502](https://github.com/JEschete/VS-NativePort/issues/502) next, with
[#520](https://github.com/JEschete/VS-NativePort/issues/520) applied throughout.

## Open limits

- The byte reader is a comparison control, not a publication path. Offline
  reconstruction needs the original import sidecars. Unsupported reachable
  instructions stop import rather than guessing their widths or meanings.
- Keep the shared menu bank's loading boundary before BATTLE. Selected slots
  use game-clock updates, not poll counts. Mixer voice budgets, sample banks,
  original script selectors and unrelated [EC-04](plan/EC_REGISTER_2.md)
  module data are separate from the sequence program format. Control-tick
  equivalence is not a claim of identical physical audio output.
- Keep [ordered field layers](https://github.com/JEschete/VS-NativePort/issues/667#issuecomment-8118465794)
  live through the display swap. Software inputs still belong to
  [EC-01](plan/EC_REGISTER.md#ec-01-gpu-packet-interpreter-and-page-image-renderer).
  The independent targeting-volume guard still refuses combined weapon extents above 255.
