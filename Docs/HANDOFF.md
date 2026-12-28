# Current Handoff

## Current work

`main` code revision `22c4af91e`: [#502](https://github.com/JEschete/VS-NativePort/issues/502)
replaces the startup copies for effect plugins and shared battle styles with
native definitions. See [state and slot timing](https://github.com/JEschete/VS-NativePort/issues/502#issuecomment-8138438985),
[renderer templates](https://github.com/JEschete/VS-NativePort/issues/502#issuecomment-8139024826),
[engine rules](https://github.com/JEschete/VS-NativePort/issues/502#issuecomment-8139579494)
[battle styles and controller comparisons](https://github.com/JEschete/VS-NativePort/issues/502#issuecomment-8139956764)
and [integrated replays](https://github.com/JEschete/VS-NativePort/issues/502#issuecomment-8140072998).
No plugin address remains in the module snapshot registry. PLG074 keeps its
own native cursor, separate from PLG073.
No other workstream is active.

## Next step

On a root current through [#501](https://github.com/JEschete/VS-NativePort/issues/501),
run `VS.Extract effect-templates <datadir>` once, including on roots with only
the plugin library. Earlier roots need the [sequence upgrades](pipeline/AUDIO_SEQUENCE_CONTROL.md#upgrading-embedded-banks)
first. Fresh extraction includes both [effect documents](pipeline/EFFECTS.md#renderer-templates).
Run without `--force` to preserve edits. Missing schemas are
[repaired independently](https://github.com/JEschete/VS-NativePort/issues/675#issuecomment-8139956725);
resolve ownership or validation errors before continuing.

When another work item is requested, [the approved order](https://github.com/JEschete/VS-NativePort/issues/217#issuecomment-7878235171)
puts [#498 (UI and embedded images)](https://github.com/JEschete/VS-NativePort/issues/498) next, with
[#520](https://github.com/JEschete/VS-NativePort/issues/520) applied throughout.

## Open limits

- Filter [the module inventory](ledgers/MODULE_DATA.csv) by `load=module-copy`
  for remaining BATTLE and SLUS reads. The pointer tables are separate.
  Neither this work nor the earlier slot-3 change retires all of
  [EC-04](plan/EC_REGISTER_2.md): the asset catalog still checks PLG file
  metadata, and other catalogs still check BATTLE source hashes.
- Plugin and BATTLE effect tables reconstruct offline only. Do not gate
  native editing on byte-sized definition indices or a sixteen-face mesh.
  The procedural vertex roles, UV anchors and script register roles remain
  renderer and gameplay rules.
- Keep [ordered field layers](https://github.com/JEschete/VS-NativePort/issues/667#issuecomment-8118465794)
  live through the display swap. Software inputs still belong to
  [EC-01](plan/EC_REGISTER.md#ec-01-gpu-packet-interpreter-and-page-image-renderer).
  The independent targeting-volume guard still refuses combined weapon extents above 255.
